/// 盯着当前这一单：什么时候查、查到以后改哪几处、该告诉谁、什么时候清掉。
///
/// 「车到底叫上没有」以滴滴为准。查不通时状态留着不动，也不说是最新的；不知道叫没叫成时只查，从不重下。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../act/phone.dart' show kBannerStay;
import '../api.dart';
import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'ride_book.dart';
import 'ride_text.dart';
import 'util.dart';

/// 刚下单后第一次查单（docs/08 第 5 节）。
const Duration _kFirstPoll = Duration(seconds: 5);

/// 背夹来叫醒时，离该查的时刻只差这么一点就现在查，不然这一轮就空过了。
const Duration _kPokeEarly = Duration(seconds: 5);

/// 找了多久还没司机，问一句「继续等还是取消」。和背夹同一个数（pn_ride.c 的 LONG_MATCH_MS）。待样机定。
const Duration _kSlowMatch = Duration(minutes: 5);

/// 下单没回音，查了多久都没有这一单，才敢说没叫成。待样机定。
const Duration _kGiveUp = Duration(minutes: 10);

/// 连着几次查不到这一单，才说查不到。
const int _kMaxMiss = 3;

/// 被限流后最多放慢到几倍。
const int _kMaxSlow = 4;

/// 车还要多少分钟到，大于这个数是坏数据。
const int _kMaxEta = 600;

/// 「去哪个」问了这么久没人挑，就不问了。
const Duration _kAskKeep = Duration(minutes: 30);

/// 这一步之后，这张单还留多久。完成后 30 分钟清掉（任务书）；其余待样机定。
Duration _keep(RideJob j) => switch (j.st) {
  ERideSt.estimate || ERideSt.expired || ERideSt.phone || ERideSt.pay => const Duration(minutes: 30),
  ERideSt.cancelled => Duration(minutes: j.byMe ? 5 : 30),
  ERideSt.unknown => const Duration(hours: 2),
  // 正常的单子早该走完了。一直查不通时不能挂一辈子。
  _ => const Duration(hours: 12),
};

final class RideWatch {
  RideWatch(this.k, this.book, {required this.onTaken, required this.onChanged});
  final Kernel k;
  final RideBook book;

  /// 叫上车了，或者交给手机滴滴了：这场日程的出发卡收掉，也不再推。
  final Future<void> Function(RideJob j) onTaken;

  /// 这一单变了，手机上的几处要跟着换。
  final void Function() onChanged;

  /// 估价、下单、取消、认领挨个来：后一件要看前一件的结果。
  final line = Serial();
  Timer? _timer;
  Timer? _bannerOff;
  AppBanner? _banner;
  DateTime? _nextPoll;
  Future<bool>? _polling;

  /// 被限流后放慢几倍。查通一次就恢复。
  int _slow = 1;

  /// 给背夹发过几次。它来问的时候，靠这个看刚才有没有顺带发过。
  int _puts = 0;

  /// 上次摆出去的价格，写的是不是「确认叫车」。
  bool? _direct;

  RideService? get svc => k.hub.ride;

  /// 能在背夹上直接下单。
  bool get direct => svc?.canOrder ?? false;
  bool alive(RideJob j) => identical(j, book.cur);

  /// 背夹上看到的这一单。
  RideInfo? get info {
    final j = book.cur;
    return j == null ? null : rideInfo(j, direct: direct, later: _canLater(j), slow: _slow);
  }

  /// 有日程、而且 10 分钟后再走还来得及，才给「10 分钟后再提醒」。
  bool _canLater(RideJob j) {
    final p = book.plans[j.eventId];
    return p != null && p.start.difference(k.now()) > kCardAhead * 2;
  }

  Future<void> start() async {
    final j = book.cur;
    _nextPoll = k.now();
    if (j != null && j.st == ERideSt.submit) {
      // 上次正在下单时 App 没了，请求发没发出去不知道。只查，不重下。
      j.turn(ERideSt.unknown, k.now());
      await book.save();
    }
    _arm();
  }

  void stop() {
    _timer?.cancel();
    _timer = null;
    _hideBanner();
    _nextPoll = null;
    _polling = null;
    _slow = 1;
  }

  /* ================= 查 ================= */

  /// 看滴滴里有没有没走完的一单。[sure] = 这次查通了；没查通时不能当成「没有」。
  Future<({bool sure, RideOrder? order})> look(RideService svc, String id, {bool traced = false}) async {
    try {
      final o = traced
          ? await k.svc(
              TraceName.rideCheck,
              svc.query,
              s: id,
              ok: (o) => (a: null, b: o == null ? 0 : 1, c: null),
            )
          : await svc.query();
      final over = o == null || o.phase == RidePhase.finished || o.phase == RidePhase.cancelled;
      return (sure: true, order: over ? null : o);
    } on Object {
      return (sure: false, order: null);
    }
  }

  /// 到了该查的时候才查；[now] = 马上查。返回这次有没有查通，没到时候也算通。
  Future<bool> poll({bool now = false}) {
    final j = book.cur, next = _nextPoll, t = k.now();
    if (j == null || pollGap(j.st) == null) return Future.value(true);
    // next 远得离谱，说明手机的钟往回拨过。
    final early =
        next != null && next.isAfter(t.add(_kPokeEarly)) && next.difference(t) <= kPollSlow * _kMaxSlow;
    if (!now && early) return Future.value(true);
    // 定时器和背夹的叫醒会撞在一起，只查一次。
    final busy = _polling;
    if (busy != null) return busy;
    late final Future<bool> me;
    me = _poll(j).whenComplete(() {
      if (identical(_polling, me)) _polling = null;
    });
    return _polling = me;
  }

  Future<bool> _poll(RideJob j) async {
    final s = svc, gap = pollGap(j.st)!;
    if (s == null) return false;
    _nextPoll = k.now().add(gap * _slow);
    final was = j.st, since = j.stAt;
    try {
      // 知道单号就查那一单；不知道叫没叫成、等人在滴滴里点「呼叫」时，查「没走完的那一单」。
      final id = _searching(j) ? '' : j.orderId ?? '';
      final o = await k.svc(TraceName.ridePoll, () => s.query(id.isEmpty ? null : id));
      // 查的工夫里已经换了状态（刚取消、刚确认），这份结果就旧了。
      if (!alive(j) || j.st != was || j.stAt != since) return true;
      _slow = 1;
      await (o == null ? _missing(j) : seen(j, o));
      return true;
    } on BrainError catch (e) {
      // 查不通：状态留着，at 不动，背夹自己会写「N 分钟前更新」。
      if (e.code == ServiceErr.rateLimit.name && _slow < _kMaxSlow) {
        _slow *= 2;
        _nextPoll = k.now().add(gap * _slow);
      }
      return false;
    } on Object {
      // 回来的东西看不懂，当没查通。
      return false;
    } finally {
      if (alive(j)) _arm();
    }
  }

  /// 下一次隔多久再查。
  void next(Duration gap) => _nextPoll = k.now().add(gap);

  /// 还不知道滴滴里有没有这一单。
  static bool _searching(RideJob j) => j.st == ERideSt.unknown || j.st == ERideSt.phone;

  /// 查到了。原来不知道有没有的，现在认下来。
  Future<void> seen(RideJob j, RideOrder o) async {
    final found = _searching(j);
    if (found && (o.phase == RidePhase.cancelled || o.phase == RidePhase.finished)) return _missing(j);
    final lost = j.st == ERideSt.unknown;
    if (lost) k.trace(TraceName.rideOrder, s: j.actId);
    await apply(j, o);
    if (!found || !alive(j)) return;
    await onTaken(j);
    // 说过「没确认」的，要把话说回来；别的几步 [apply] 里已经说了。
    if (j.st == ERideSt.match) lost ? tell(j, NoteKind.result) : say(j);
  }

  Future<void> _missing(RideJob j) async {
    final now = k.now();
    if (_searching(j)) {
      j.at = now;
      if (j.st == ERideSt.unknown && passed(j.sentAt ?? j.stAt, _kGiveUp, now)) {
        await _lost(j, j.note.isEmpty ? '刚才那次没叫成' : j.note);
      }
      return;
    }
    if (++j.misses < _kMaxMiss) {
      await book.save();
      return;
    }
    k.trace(TraceName.rideMatch, ok: false, s: ServiceErr.notFound.name);
    j.sentAt = now;
    await unsure(j, '滴滴里查不到这一单了');
  }

  /// 不知道有没有这一单：停在「没确认」，隔一会儿再查，查到就认领。[why] 空着就是下单没回音。
  Future<void> unsure(RideJob j, [String why = '']) async {
    j
      ..note = why
      ..turn(ERideSt.unknown, k.now());
    next(kPollFast);
    await show(j);
    tell(j, NoteKind.confirm);
  }

  /* ================= 查到以后 ================= */

  /// 刚下完单，或者刚确认其实下成了。
  Future<void> placed(RideJob j, RideOrder o) async {
    next(_kFirstPoll);
    await apply(j, o);
    if (!alive(j) || !j.live) return;
    await onTaken(j);
    if (j.st == ERideSt.match) say(j);
  }

  /// 认下一单不是从这里叫的车：用户自己在滴滴里叫的，或者换过手机、记录丢了。
  Future<RideJob> adopt(RideOrder o, String actId) async {
    final j = RideJob(actId: actId, cardId: cut('cr-$actId', 32), st: ERideSt.unknown, stAt: k.now());
    await swap(j);
    next(kPollFast);
    await apply(j, o, quiet: true);
    return j;
  }

  /// 按查到的改。[quiet] = 刚认下的单子，前面那几步不补说、不补记。
  Future<void> apply(RideJob j, RideOrder o, {bool quiet = false}) async {
    final was = j.st, now = k.now(), eta = o.etaMin;
    final st = switch (o.phase) {
      RidePhase.matching => ERideSt.match,
      RidePhase.accepted => ERideSt.called,
      RidePhase.arrived => ERideSt.arrived,
      RidePhase.onTrip => ERideSt.trip,
      RidePhase.finished => ERideSt.pay,
      RidePhase.cancelled => ERideSt.cancelled,
    };
    final old = (j.etaMin, j.plate, j.car, j.driver, j.slow);
    j
      ..misses = 0
      ..orderId = o.id.isEmpty ? j.orderId : cut(o.id, 96)
      ..etaMin = eta == null || eta < 0 || eta > _kMaxEta ? null : eta;
    if (st == ERideSt.cancelled) {
      k.trace(TraceName.rideCancel, b: was == ERideSt.match ? 3 : 2, s: j.actId);
      // 滴滴只说取消了，不说是谁取消的，所以不写「司机取消了」。
      return _lost(j, was == ERideSt.match ? '没有司机接单' : '叫好的车取消了');
    }
    final left = st == ERideSt.match && (was == ERideSt.called || was == ERideSt.arrived);
    if (left) {
      // 原来的司机不来了，滴滴在重新找。旧车牌不能留着，人会认错车。
      j
        ..plate = ''
        ..car = ''
        ..driver = ''
        ..note = '原来的司机不来了，正在重新找车';
    } else {
      if (o.plate.isNotEmpty) j.plate = cut(o.plate, 24);
      if (o.car.isNotEmpty) j.car = cut(o.car, 48);
      if (o.driver.isNotEmpty) j.driver = cut(o.driver, 48);
      if (st != was) j.note = '';
    }
    if (st != was) {
      if (!quiet) _steps(j, was, st);
      j
        ..slow = false
        ..turn(st, now);
    } else {
      j.at = now;
      if (st == ERideSt.match && passed(j.stAt, _kSlowMatch, now)) j.slow = true;
    }
    if (st != was || old != (j.etaMin, j.plate, j.car, j.driver, j.slow)) {
      await show(j);
    } else {
      await book.save();
    }

    final big = st == ERideSt.called || st == ERideSt.arrived || st == ERideSt.pay || left;
    // 车牌换了也要说：他可能正盯着原来那辆。
    final other = st == ERideSt.called && old.$2.isNotEmpty && old.$2 != j.plate;
    if (!quiet && alive(j) && ((big && st != was) || other)) {
      tell(j, st == ERideSt.arrived ? NoteKind.arrive : NoteKind.result);
    }
  }

  /// 埋点：查得没那么勤，中间的步骤可能一眼跨过去，跨过的补上，不然会显示断在那里。
  void _steps(RideJob j, ERideSt was, ERideSt st) {
    const order = [ERideSt.match, ERideSt.called, ERideSt.arrived, ERideSt.trip, ERideSt.pay];
    final from = order.indexOf(was), to = order.indexOf(st);
    for (final (at, step, a) in [
      (1, TraceName.rideMatch, j.etaMin),
      (2, TraceName.rideArrive, null),
      (4, TraceName.rideDone, null),
    ]) {
      if (from < at && at <= to) k.trace(step, a: a, s: j.actId);
    }
  }

  /// 车没了：接了单又取消、没人接、查下来没叫成。这次行程还能再叫，但不替他叫。
  Future<void> _lost(RideJob j, String why) async {
    j
      ..note = why
      ..turn(ERideSt.cancelled, k.now());
    await show(j);
    tell(j, NoteKind.result);
  }

  /* ================= 告诉人 ================= */

  /// 往主页的对话里记一句，背夹和手机都留（docs/08 第 5 节第 6 条）。
  void say(RideJob j) => aside(k.talk.say(rideNext(j), head: rideState(j)));

  /// 该让人马上知道的几步，再弹一条通知。同一趟车用同一个编号，后一条盖掉前一条。
  void tell(RideJob j, NoteKind kind) {
    say(j);
    final n = rideNote(j);
    aside(k.acts.notify(j.cardId, kind, n.title, n.text, route: kTodayPage));
  }

  /// 为它叫车的那场日程变了。[why] 是变成什么样了，如「日程取消了」。
  /// 只是估过价的收掉；车已经叫了的不替人取消，提醒一句。
  Future<void> eventOff(String why) async {
    final j = book.cur;
    if (j == null || j.lone) return;
    if (j.priced || j.st == ERideSt.phone) return drop(j, note: '$why，这个价格不算数了。');
    if (!const {ERideSt.match, ERideSt.called, ERideSt.arrived}.contains(j.st)) return;
    j
      ..lone = true
      ..note = '$why，这辆车还叫着。不坐了记得取消';
    await show(j);
    aside(k.talk.say('${j.note}。', head: rideState(j)));
    aside(k.acts.notify(j.cardId, NoteKind.confirm, rideNote(j).title, '${j.note}。', route: kTodayPage));
  }

  /* ================= 跟背夹对 ================= */

  /// 背夹来问 [actId] 这一单怎么样了。每次都要回一份：连着几次没回，它会说「手机 App 没在运行」。
  /// 返回这次有没有弄清楚。[now] = 不管到没到时候都去查一次。
  Future<bool> asked(String? actId, {bool now = false}) async {
    final id = actId ?? '';
    // 正在等滴滴回话，等它有结果了再答。
    if (book.cur?.st == ERideSt.submit) await line.run(() async {});
    final j = book.cur;
    if (j == null) return id.isEmpty || await _claim(id);
    if (j.priced || (id.isNotEmpty && id != j.actId)) {
      // 它问的那一单没下过，或者早就换掉了。手上只有价格时不发价格：人没在等它。
      await gone(id.isEmpty ? j.actId : id);
      if (j.live) await push();
      return true;
    }
    final n = _puts, ok = await poll(now: now);
    if (n == _puts) await push();
    return ok;
  }

  /// 背夹记着一单，手机上没有（重装过、清空过、换了手机）：问滴滴有没有。没问通就不答，等它下次再问。
  Future<bool> _claim(String id) => line.run(() async {
    final s = svc;
    if (book.cur != null || s == null) return false;
    final life = book.life, got = await look(s, id, traced: true);
    if (!got.sure || life != book.life) return false;
    final o = got.order;
    o == null ? await gone(id) : await adopt(o, id);
    return true;
  });

  /// 换成新的一单。背夹手上还有没走完的旧单时不收新估价，要先告诉它那一单没有了。
  Future<void> swap(RideJob next) async {
    final old = book.cur, ask = book.ask;
    book
      ..cur = next
      ..ask = null;
    if (ask != null) _askDone(ask);
    if (old != null && (old.live || old.st == ERideSt.pay)) await gone(old.actId);
  }

  /// 把这一单清掉。[note] 是背夹正等着看这一单时，上面写的话。
  Future<void> drop(RideJob j, {String? note}) async {
    if (!alive(j)) return;
    book.cur = null;
    _nextPoll = null;
    await keep();
    aside(k.acts.unnotify(j.cardId));
    // 只有价格的不点名：他换条件时背夹正等着，手上那份可能是更早的一次估价。
    await gone(j.priced ? '' : j.actId, note: note);
  }

  /// 告诉背夹没有这一单了。送不到不要紧：它手上还有单的话，过一会儿会来问。
  /// [bad] = 出了问题，背夹上给「再试一次」；不然只给「好」。
  Future<void> gone(String actId, {String? note, bool bad = false}) async {
    if (!k.clip.ready.value) return;
    final text = note == null ? null : cut(note, 96);
    try {
      await k.clip.call(
        RidePutReq(
          ride: RideInfo(
            actId: actId,
            st: ERideSt.none,
            at: toSec(k.now()),
            note: text,
            err: bad ? text : null,
          ),
        ),
      );
    } on BrainError {
      // 见上。
    }
  }

  /// 这一单变了：先存，再改手机上的，最后告诉背夹。
  Future<void> show(RideJob j, {bool traced = false}) async {
    if (!alive(j)) return;
    await keep();
    if (alive(j)) await push(traced: traced);
  }

  /// 存盘，手机上的几处跟着换，到点的事重新排。
  Future<void> keep() async {
    await book.save();
    onChanged();
    _arm();
  }

  /// 「允许直接叫车」的开关变了：主按钮要跟着换。
  Future<void> recheck() async {
    final j = book.cur;
    if (j != null && j.priced && _direct != direct) await show(j);
  }

  /// 连上以后对一遍。放久了的价格不补：背夹会当成刚估的，给人按「确认叫车」。
  Future<void> resend() async {
    final j = book.cur;
    if (j != null && j.priced && passed(j.shownAt, kQuoteTtl, k.now())) return;
    await push();
  }

  /// 把这一单发给背夹。没连着就等连上再发；发失败也不重试，下次有变化或者它来问时会带上最新的。
  /// 「正在下单」不发：背夹按下确认时自己写上了；在手机上下的单，有了结果再告诉它，免得没叫成时它还干等着。
  /// [traced] = 背夹正等着看的估价，没送到要记下来。
  Future<void> push({bool traced = false}) async {
    _direct = direct;
    final ride = info;
    if (ride == null || ride.st == ERideSt.submit || (!traced && !k.clip.ready.value)) return;
    _puts++;
    try {
      await k.clip.call(RidePutReq(ride: ride));
      if (traced) k.trace(TraceName.ridePut, s: ride.actId);
    } on BrainError catch (e) {
      if (traced) k.trace(TraceName.ridePut, ok: false, s: e.code);
    }
  }

  /* ================= 到点 ================= */

  /// 到点的事只排最近的一件：该查单了，该清掉了，或者过了零点（见 [keepUp]）。
  void _arm() {
    _timer?.cancel();
    _timer = null;
    final j = book.cur, now = k.now();
    // 正在等滴滴回话的不清，见 [due]。
    final ends = [
      if (j != null && j.st != ERideSt.submit) j.stAt.add(_keep(j)),
      ?book.ask?.at.add(_kAskKeep),
    ];
    if (j != null && pollGap(j.st) != null && svc != null) ends.add(_nextPoll ??= now);
    if (ends.isEmpty) return;
    ends.add(midnight(now));
    final wait = ends.reduce((a, b) => a.isBefore(b) ? a : b).difference(now);
    _timer = Timer(wait.isNegative ? Duration.zero : wait, due);
  }

  /// 到点了：过期的清掉，该查的查。手机在后台时定时器不走，回到前台、背夹来叫醒时也从这里补一遍。
  Future<void> due() async {
    final now = k.now(), ask = book.ask;
    if (ask != null && passed(ask.at, _kAskKeep, now)) await dropAsk(ask);
    final j = book.cur;
    if (j != null && j.stAt.isAfter(now.add(const Duration(minutes: 1)))) j.stAt = now;
    // 正在等滴滴回话的不清，等它有结果。
    if (j != null && j.st != ERideSt.submit && passed(j.stAt, _keep(j), now)) return drop(j);
    await poll();
    onChanged();
    _arm();
  }

  /// 「去哪个」先记下来，等人在「今天」里挑。他这会儿多半不在那一页：App 开着就放一条横幅，没开着就弹通知。
  Future<void> ask(RideAsk a) async {
    book.ask = a;
    await keep();
    final text = '有 ${a.options.length} 处都像，点这里挑一个。';
    if (!k.host.opener.foreground) {
      aside(k.acts.notify(a.cardId, NoteKind.confirm, '要去的是哪一个？', text, route: kTodayPage));
      return;
    }
    _hideBanner();
    k.banner.value = _banner = AppBanner('去哪个「${a.words}」？', text, route: kTodayPage);
    _bannerOff = Timer(kBannerStay, _hideBanner);
  }

  /// 不挑了，或者挑好了。
  Future<void> dropAsk(RideAsk a) async {
    if (!identical(book.ask, a)) return;
    book.ask = null;
    await keep();
    _askDone(a);
  }

  void _askDone(RideAsk a) {
    _hideBanner();
    aside(k.acts.unnotify(a.cardId));
  }

  /// 只收自己放的那条。
  void _hideBanner() {
    _bannerOff?.cancel();
    if (_banner != null && identical(k.banner.value, _banner)) k.banner.value = null;
    _banner = null;
  }
}

/// 比价：要出远门的日程，先替人比好机票；选了哪一班，就在手机上打开那家平台。不下单、不付钱。
///
/// 途牛一天只能查 50 次（调研 02），所以能不查就不查：10 分钟内的直接用；自动查的每趟每天最多两次，
/// 先记次数再去查；查成过就不再自动查；给用户自己问的留一些。
/// [PriceScout] 看哪几场要买票，[PriceFinder] 去问，数据都在 [PriceBook]。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../cards/cards.dart' show kDoneOnPhone;
import '../kernel.dart';
import '../live.dart';
import 'out.dart';
import 'price_book.dart';
import 'price_find.dart';
import 'price_pick.dart';
import 'price_scout.dart';
import 'price_text.dart';
import 'util.dart';

/// 只在白天主动查、主动推（docs/08 第 4 节）。
const int _kOpen = 9, _kShut = 21;

/// 同一趟一天最多自动查几次（任务书），两次至少隔这么久。间隔待样机定。
const int _kAutoPerDay = 2;
const Duration _kAutoGap = Duration(hours: 1);

/// 今天只剩这么几次的平台，留给用户自己问。待样机定。
const int _kKeepBack = 10;

/// 一遍只查一趟，隔这么久再查下一趟：途牛一分钟只给查 5 次。
const Duration _kNextTrip = Duration(minutes: 1);

/// 「助理在跟进」最多放几条机票的：全部模块加起来最多 6 条。
const int _kTracks = 1;

const _stale = BrainError('这份方案已经过时了，重新查一次。', code: 'stale');

class PriceModule extends BrainModule implements PricePort, CardOwner {
  PriceModule(super.k);

  late final PriceBook _book = PriceBook(k);
  late final PriceScout _scout = PriceScout(k, _book);
  late final PriceFinder _finder = PriceFinder(k, _book, _scout, onFound: _paint);
  final _subs = <StreamSubscription<Object?>>[];
  final _line = Serial();
  Future<void> _loaded = Future.value();
  Future<void>? _next;

  /// 下一次该看一遍是什么时候，和到点叫醒的定时器。手机在后台时定时器不走，靠背夹来叫醒时对一眼。
  DateTime? _at;
  Timer? _timer;
  bool _wired = false;
  bool _live = false;

  /// 日程这次启动后读出来过没有。没读出来时列表是空的，不能当成「日程都没了」。
  bool _dayRead = false;

  /// 上次看到的：会影响「要不要查」的几样。
  late Object _had;

  Object get _has {
    final p = k.prefs.value;
    return (
      k.hub.flights.map((s) => s.platform).join('|'),
      k.hub.map != null,
      p.homeCity,
      p.office,
      p.home,
      _wanted,
    );
  }

  /// 背夹上的「比价提醒」开着没有。
  bool get _wanted => k.clip.settings.value.pushPrice != false;

  /* ================= 起停 ================= */

  @override
  Future<void> start() async {
    _live = true;
    final load = _loaded = _book.load();
    _wire();
    await load;
    if (!_live) return;
    _had = _has;
    // 只在要紧的几样真的变了时重看：每查一次，服务的状态都可能变，跟着变会自己叫自己。
    void look(Object? _) {
      if (_had == _has) return;
      _had = _has;
      _sweep();
    }

    _subs.addAll([
      k.agenda.events.changes.listen((_) {
        _dayRead = true;
        _sweep();
      }),
      k.prefs.changes.listen(look),
      k.hub.changes.listen(look),
      k.clip.settings.changes.listen(look),
      k.host.opener.foregroundChanges.listen((front) {
        if (front) _tick();
      }),
    ]);
    _dayRead = k.agenda.events.value.isNotEmpty;
    _paint();
    _sweep();
  }

  /// 推送、动作、推送卡只能登记一次，停掉再启动也不重来。
  void _wire() {
    if (_wired) return;
    _wired = true;
    k.cards.own(ECardKind.price, this);
    k.acts
      ..on(ERun.priceQuery, (a) => _do(a, '正在查机票', _query))
      ..on(ERun.pricePick, (a) => _do(a, '正在打开', _pick));
    k.clip
      ..on<PushPoke>((_) async => _tick())
      ..onReady(70, (_) async {
        await _loaded;
        if (_live) await _resend();
      });
  }

  Future<void> _do(Act a, String title, Future<Out> Function(Act a) work) async {
    await _loaded;
    if (_live) await perform(a, title, () => work(a));
  }

  @override
  Future<void> stop() async {
    _live = false;
    _halt();
    _book.close();
    final subs = [..._subs];
    _subs.clear();
    for (final s in subs) {
      await s.cancel();
    }
  }

  @override
  Future<void> wipe() async {
    _halt();
    _book.clear();
    _paint(save: false);
  }

  void _halt() {
    _timer?.cancel();
    _timer = null;
    _at = null;
    _next = null;
    _finder.stop();
    _scout.forget();
  }

  /* ================= 自己看有没有要比的 ================= */

  /// 到点没有。背夹来叫醒、App 回到前台时对一眼，没到点什么都不做。
  void _tick() {
    final at = _at;
    if (at != null && !k.now().isBefore(at)) _sweep();
  }

  /// 看一遍。已经排着一遍还没开始的，等它就行：它开始时看到的就是最新的。
  void _sweep() {
    _next ??= _line.run(() {
      _next = null;
      return _pass();
    });
    unawaited(_next);
  }

  Future<void> _pass() async {
    if (!_live || !_dayRead) return;
    final life = _book.life, now = k.now();
    // 过了零点再看：可能有新的日程进了 14 天，「今天」里那张也要换个说法。查价格的事留到早上，见 [_due]。
    final times = [midnight(now)];
    await _tidy(now);
    // 没有能查的平台、也没有要收的卡时，不用去管哪场在外地。
    final idle = _auto.isEmpty && !_book.trips.values.any((t) => t.auto);
    final needs = idle ? null : await _scout.needs();
    if (life != _book.life) return;
    if (needs != null) {
      await _drop(needs);
      var more = _scout.more;
      for (final n in needs) {
        if (_book.trips[n.e.id]?.settled ?? false) continue;
        final t = _finder.tripOf(n.e, from: n.from, to: n.to);
        if (t.at != null) {
          await _offer(t);
          continue;
        }
        final at = _due(t, now);
        if (at.isAfter(now)) {
          times.add(at);
        } else {
          if (!more && _auto.isNotEmpty) await _look(t);
          more = true;
        }
        if (life != _book.life) return;
      }
      if (more && _auto.isNotEmpty) times.add(k.now().add(_kNextTrip));
    }
    await _book.save();
    if (life != _book.life) return;
    _paint();
    _arm([...times, for (final t in _book.trips.values) ..._turns(t, k.now())]);
  }

  /// 这一趟画出来的样子什么时候会变：列着的哪一班来不及去机场了，或者日程开始了。
  /// 到时候要重看一遍，不然「今天」里会一直挂着已经飞走的航班。
  static Iterable<DateTime> _turns(PriceTrip t, DateTime now) =>
      [for (final c in t.picks(now)) c.f.o.dep.subtract(kToAirport), ?t.start].where((at) => at.isAfter(now));

  void _arm(List<DateTime> times) {
    final at = _at = times.reduce((a, b) => a.isBefore(b) ? a : b), wait = at.difference(k.now());
    _timer?.cancel();
    _timer = Timer(wait < _kNextTrip ? _kNextTrip : wait, _sweep);
  }

  /// 可以拿来自动查的几家。用户关了比价提醒就一家也不用。
  List<FlightService> get _auto => [
    if (_wanted)
      for (final s in k.hub.flights)
        if ((s.leftToday ?? _kKeepBack) >= _kKeepBack) s,
  ];

  /// 日程没了、开始了的不再管；改了时间、地点的，结果不算数了，重新来。
  Future<void> _tidy(DateTime now) async {
    for (final t in [..._book.trips.values]) {
      final id = t.eventId, e = id == null ? null : k.agenda.byId(id);
      if (id == null) {
        if (t.day.isBefore(dateOf(now))) await _forget(t);
      } else if (e == null || calledOff(e.raw) || begun(e.raw, now)) {
        await _forget(t);
      } else if (!PriceFinder.fits(t, e.raw)) {
        await _forget(t);
        // 留着自动查过几次：日程改来改去，也不能多花次数。
        _book.trips[t.id] = _finder.tripOf(e, from: t.from, to: t.to)
          ..autoAt = t.autoAt
          ..autoN = t.autoN;
      }
    }
  }

  /// 自己找到的，现在不用买票了（日程里有了票、人已经到了那边、来不及了）：收掉。
  Future<void> _drop(List<Need> needs) async {
    final ids = {for (final n in needs) n.e.id};
    for (final t in [..._book.trips.values]) {
      if ((t.auto || t.at == null) && !t.settled && !ids.contains(t.id)) await _forget(t);
    }
  }

  Future<void> _forget(PriceTrip t) async {
    _book.trips.remove(t.id);
    await k.cards.del(priceCardId(t), why: 'gone');
  }

  /// 什么时候可以自动查这一趟。
  static DateTime _due(PriceTrip t, DateTime now) {
    final last = t.autoAt;
    var at = now;
    if (last != null && dateOf(last) == dateOf(now)) {
      if (t.autoN >= _kAutoPerDay) {
        at = midnight(now);
      } else if (!passed(last, _kAutoGap, now)) {
        at = last.add(_kAutoGap);
      }
    }
    final open = DateTime(at.year, at.month, at.day, _kOpen);
    return at.isBefore(open)
        ? open
        : at.hour < _kShut
        ? at
        : DateTime(at.year, at.month, at.day + 1, _kOpen);
  }

  Future<void> _look(PriceTrip t) async {
    final now = k.now(), last = t.autoAt;
    t
      ..autoN = last != null && dateOf(last) == dateOf(now) ? t.autoN + 1 : 1
      ..autoAt = now;
    _book.trips[t.id] = t;
    // 先记次数再查。记不下来就不查，不然每重启一次就多花一次。
    if (!await _book.save()) return;
    try {
      await _finder.find(t, _auto);
    } on BrainError {
      return;
    }
    t.auto = true;
    await _offer(t);
  }

  /// 自己查到的，有赶得上的就推卡；都赶不上的不推，不拿坏消息打扰人。
  /// 每看一遍都推一次：一样的不会重发，查完还没来得及推、App 就没了的，靠它补上。
  Future<void> _offer(PriceTrip t) async {
    final c = t.auto ? _card(t) : null;
    if (c != null) await k.cards.put(c);
  }

  /// 这一趟的卡。挑哪三个按查到的那一刻算，什么时候重画都一样，卡才不会过期了又弹一次。
  PushCard? _card(PriceTrip t) {
    final at = t.at, now = k.now();
    final picks = at == null ? const <Choice>[] : t.picks(at);
    if (at == null || picks.isEmpty || picks.first.late) return null;
    final ends = cardEnds(picks.first.f, at);
    return ends == null || !ends.isAfter(now) ? null : priceCard(t, picks, now, ends: ends);
  }

  /// 他自己看过、选过了，不用再拿卡提醒。从那张卡点进来的留着，背夹自己会在上面写结果。
  Future<void> _spare(PriceTrip t, {String? from, bool phone = false}) async {
    if (from != priceCardId(t)) await k.cards.del(priceCardId(t), why: phone ? kDoneOnPhone : 'done');
  }

  /* ================= 来问的 ================= */

  @override
  Future<String> query({String? eventId, String? to, DateTime? day, bool? directOnly}) async {
    await _loaded;
    final t = await _finder.ask(await _finder.aim(id: eventId ?? '', to: to, day: day), traced: true);
    if (directOnly != null) await _only(t, directOnly);
    await _spare(t);
    await _push(t, asked: true);
    return priceAnswer(t, k.now());
  }

  /// 背夹上点的，或者手机上「看方案」。
  Future<Out> _query(Act a) async {
    final q = a.req, ref = q.ref ?? '', arg = q.arg ?? '', card = k.cards.get(q.cardId ?? '')?.ref;
    final want = await _finder.aim(
      id: ref.isNotEmpty
          ? ref
          : arg.isNotEmpty
          ? arg
          : card ?? '',
    );
    // 背夹拿它问的编号来认结果；问的不是这场日程的编号，就不写是哪场，免得它当成别人的丢掉。
    final event = ref.isEmpty || ref == want.eventId;
    final t = await _finder.ask(
      want,
      actId: q.actId,
      traced: !a.fromPhone,
      // 背夹等 20 秒就说「手机没回应」，告诉它还在查，它会接着等。
      onSlow: () => _send(priceAsking(want, q.actId, k.now(), event: event)),
    );
    await _spare(t, from: q.cardId, phone: a.fromPhone);
    await _push(t, asked: !a.fromPhone, event: event);
    final now = k.now(), n = t.picks(now).length;
    return Out(EActSt.success, n == 0 ? '没查到合适的航班' : '${tripName(t, now)} · $n 个方案', priceAnswer(t, now));
  }

  /// 「只看直飞」：只在查到的里面筛，不重新查（docs/03 D15）。
  Future<void> _only(PriceTrip t, bool direct) async {
    t
      ..direct = direct
      ..said = true;
    await _book.save();
    _paint();
  }

  /* ================= 选定一班 ================= */

  /// 在手机上打开那一班。只是打开，下单在平台自己的页面上。
  Future<Out> _pick(Act a) async {
    final q = a.req, id = q.arg ?? '', now = k.now();
    // 背夹手上可能还是前一份列表，同一班的编号没变就照样认。
    final has = _book.trips.values.where((t) => t.found.any((f) => f.id == id));
    final t = has.where((t) => t.actId == q.ref).firstOrNull ?? has.firstOrNull;
    if (t == null) throw _stale;
    final f = t.found.firstWhere((f) => f.id == id), o = f.o, home = kShopHome[o.platform], was = t.pick;
    k.trace(TraceName.pricePick, a: t.picks(now).indexWhere((c) => c.f.id == id) + 1, s: t.actId);
    if (o.link == null && home == null) {
      throw BrainError('打不开${o.platform}。自己搜一下 ${o.no}。', code: 'no_link');
    }
    // 没有这一班的链接时先把航班号复制好：一打开平台，App 就到后台去了，那时不一定写得进剪贴板。
    final copied = o.link == null && k.host.opener.foreground && await _copy(o.no);
    // 先记下再打开：一切走，App 随时可能被杀。说过「我自己订」又回来选的，以后一次为准。
    t
      ..pick = id
      ..own = false;
    await _book.save();
    final EActSt st;
    try {
      st = await k.svc(
        TraceName.priceOpen,
        () => k.acts.openOnPhone(
          o.link ?? home!,
          fallback: o.link == null ? null : home,
          title: '去${o.platform}看这一班',
          text: '点一下打开，价格以${o.platform}里的为准。',
        ),
        s: t.actId,
      );
    } on BrainError catch (e) {
      k.trace(TraceName.priceOpen, ok: false, s: e.code);
      t.pick = was;
      await _book.save();
      rethrow;
    }
    _paint();
    await _spare(t, from: q.cardId, phone: a.fromPhone);
    final open = st == EActSt.handedOff;
    final how = o.link != null
        ? ''
        : open && copied
        ? '航班号已经复制好，在${o.platform}里粘贴就能搜到'
        : '打开以后搜 ${o.no}';
    final name = flightName(f, t, now);
    final text = [open ? '已在手机上打开${o.platform}' : '去手机上点一下通知，就会打开${o.platform}', '，还没下单。', dot(how)].join();
    aside(k.talk.say(text, head: name));
    // 在背夹上选的它听到结果自己会换。再发一次会多振一下，还会把「去手机上点一下通知」冲掉（pn_price.c 的 handed），
    // 所以只在打开了、又有话要补时才发。
    if (a.fromPhone || (open && how.isNotEmpty)) await _push(t, hint: how);
    return Out(st, name, text);
  }

  Future<bool> _copy(String s) async {
    try {
      await k.host.opener.copy(s);
      return true;
    } on Object {
      return false;
    }
  }

  /* ================= 推送卡 ================= */

  /// 「看 3 个方案」不用管：背夹随后会发 price_query 来。
  @override
  Future<void> onKey(PushCard c, PushCardAck a) async {
    await _loaded;
    final t = _book.trips[c.ref];
    if (a.key == ECardKey.no && t != null) await _refuse(t);
  }

  /// 「我自己订」：这一趟不再提。docs/08 第 4 节只说当天不再推，可票订了就是订了，明天再问是打扰。
  Future<void> _refuse(PriceTrip t) async {
    t.own = true;
    if (t.eventId == null) _book.trips.remove(t.id);
    await _book.save();
    _paint();
  }

  @override
  Future<CardEdit> onEdit(PushCard c, {String? chip, String? words}) async {
    await _loaded;
    final t = _book.trips[c.ref], said = words ?? '';
    if (t == null || t.at == null) return CardEdit(null, _stale.text);
    final bool want;
    if (chip == kChipDirect) {
      // 按他看到的那张卡翻过来。同一下点击重复送来时，结果还是一样。
      want = !(c.chips?.where((x) => x.key == kChipDirect).firstOrNull?.sel ?? false);
    } else if (RegExp('不.{0,3}直飞|中转也|都看|全部').hasMatch(said)) {
      want = false;
    } else if (said.contains('直飞')) {
      want = true;
    } else if (RegExp('(前|提前|早)一?(天|晚)|头天').hasMatch(said)) {
      return _onDay(t, DateTime(t.on.year, t.on.month, t.on.day - 1));
    } else if (said.contains('当天')) {
      return _onDay(t, t.on);
    } else {
      return const CardEdit(null, '没听懂要改什么。可以说「只看直飞」「提前一天走」。');
    }
    if (want && !t.found.any((f) => f.o.direct)) return const CardEdit(null, '没有直飞的，都要中转。');
    await _only(t, want);
    return _edited(t, want ? '只看直飞了。' : '要中转的也一起看。');
  }

  Future<CardEdit> _onDay(PriceTrip old, DateTime day) async {
    final now = k.now(), e = k.agenda.byId(old.id);
    if (day.isBefore(dateOf(now))) return const CardEdit(null, '那一天已经过了。');
    if (e == null) return CardEdit(null, _stale.text);
    try {
      final t = await _finder.ask(_finder.tripOf(e, from: old.from, to: old.to, day: day));
      return await _edited(t, '换成${tripName(t, now)}的了。');
    } on BrainError catch (e) {
      // 没查成，原来那份还在。
      return CardEdit(null, dot(e.text));
    }
  }

  Future<CardEdit> _edited(PriceTrip t, String text) async {
    final now = k.now(), c = _card(t);
    if (c == null) {
      return CardEdit(null, t.picks(now).isEmpty ? emptyText(t, now) : '${tripName(t, now)}的都赶不上。');
    }
    await _push(t);
    return CardEdit(c, text);
  }

  /* ================= 手机上看得见的几处 ================= */

  /// 「今天」那张卡上的按钮，走和背夹一样的路（[ActPort.run]）：去重、记录、同步都只有一份。
  Future<void> _tap(String cardId, String key) async {
    final t = _book.trips.values.where((t) => priceCardId(t) == cardId).firstOrNull;
    if (t == null) throw _stale;
    if (key == 'no') {
      await _refuse(t);
      return k.cards.del(cardId, why: kDoneOnPhone);
    }
    final r = key == 'again'
        ? await k.acts.run(ERun.priceQuery, ref: t.actId)
        : await k.acts.run(
            ERun.pricePick,
            ref: t.actId,
            arg: key == 'back' ? t.pick : key.substring(kPick.length),
            confirmed: true,
          );
    if (r.st == EActSt.failed || r.st == EActSt.unknown) throw BrainError(r.text, code: 'act_failed');
  }

  void _paint({bool save = true}) {
    if (!_live) return;
    final now = k.now(), trips = _book.trips.values.toList()..sort((a, b) => a.day.compareTo(b.day));
    final changed = _book.board.paint(
      cards: [for (final t in trips) ?priceToday(t, now)],
      hints: _dayRead ? {for (final t in trips) ?t.eventId: ?priceHint(t, now)} : null,
      tracks: [for (final t in trips) ?priceTrack(t, now)].take(_kTracks).toList(),
      onTap: _tap,
    );
    if (changed && save) unawaited(_book.save());
  }

  /* ================= 跟背夹对 ================= */

  /// 把这一趟的结果发给背夹。[asked] = 它正等着看；不是的话，只在它手上那份就是这一趟时才换，
  /// 别把他正看着的另一趟顶掉。
  Future<void> _push(PriceTrip t, {bool asked = false, bool event = true, String? hint}) async {
    if (!asked && _book.last != t.id) return;
    final ok = await _send(priceInfo(t, k.now(), event: event, hint: hint));
    if (asked) k.trace(TraceName.pricePut, ok: ok == null, s: ok ?? t.actId);
    _book
      ..last = t.id
      ..owe = ok != null;
    await _book.save();
  }

  /// 送到了返回 null，没送到返回原因。
  Future<String?> _send(PriceInfo p) async {
    try {
      await k.clip.call(PricePutReq(price: p));
      return null;
    } on BrainError catch (e) {
      return e.code ?? 'unknown';
    }
  }

  /// 连上以后，把断开时没送到的那份补上。放久了的价格不补，它点开时会重新问。
  Future<void> _resend() async {
    final t = _book.trips[_book.last];
    if (_book.owe && t != null && (t.fresh(k.now()) || t.picked != null)) await _push(t);
  }
}

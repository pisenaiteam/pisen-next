/// 叫车模块的门面：接日程、背夹、办事、推送卡、「今天」这几路，分给三个人办。
/// [RidePlanner] 管什么时候提醒出发，[RideDesk] 管要人点头的几步，[RideWatch] 盯着叫好的车。
/// 数据都在 [RideBook]；手机上看得见的几处，全由 [RideModule._paint] 照着它画。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../kernel.dart';
import '../live.dart';
import 'out.dart';
import 'places.dart';
import 'ride_book.dart';
import 'ride_desk.dart';
import 'ride_geo.dart';
import 'ride_planner.dart';
import 'ride_text.dart';
import 'ride_watch.dart';
import 'util.dart';

/// 「助理在跟进」最多放几条打车的：全部模块加起来最多 6 条。
const int _kTracks = 2;

const _stale = BrainError('这张卡已经过时了，看最新的那张。', code: 'stale_card');

typedef _Work = Future<Out> Function(Act a);

class RideModule extends BrainModule implements RidePort, CardOwner {
  RideModule(super.k);

  late final RideBook _book = RideBook(k);
  late final RideGeo _geo = RideGeo(k, _book);
  late final RidePlanner _planner = RidePlanner(k, _book, _geo, onChanged: _paint, onMoved: _moved);
  late final RideWatch _watch = RideWatch(k, _book, onTaken: _planner.taken, onChanged: _paint);
  late final RideDesk _desk = RideDesk(k, _book, _watch, _geo);
  final _subs = <StreamSubscription<Object?>>[];

  /// 存盘读出来之前，背夹可能已经来问了：等读完再答，不然会说「没有这一单」。
  Future<void> _loaded = Future.value();
  bool _wired = false;
  bool _live = false;

  /// 日程这次启动后读出来过没有。
  bool _dayRead = false;

  /// 上次看到的：高德、滴滴接上了没有；常用地点和多留几分钟。
  late (bool, bool) _had;
  late (Place?, Place?, String, int) _kept;

  (bool, bool) get _has => (k.hub.map != null, k.hub.ride != null);
  (Place?, Place?, String, int) get _keep {
    final p = k.prefs.value;
    return (p.office, p.home, p.homeCity, p.spareMin);
  }

  @override
  RideInfo? get current => _watch.info;

  /* ================= 起停 ================= */

  @override
  Future<void> start() async {
    _live = true;
    final load = _loaded = _book.load();
    _wire();
    await load;
    if (!_live) return;
    _had = _has;
    _kept = _keep;
    _subs.addAll([
      k.agenda.events.changes.listen((_) => _dayChanged()),
      k.prefs.changes.listen((_) {
        if (_kept == _keep) return;
        _kept = _keep;
        _planner
          ..respare()
          ..retryRough(now: true);
        unawaited(_planner.sweep());
      }),
      k.hub.changes.listen((_) {
        unawaited(_watch.recheck());
        // 只在「刚接上」时重算。每调一次服务状态都可能变，跟着变就会自己叫自己，停不下来。
        final had = _had;
        _had = _has;
        if ((_had.$1 && !had.$1) || (_had.$2 && !had.$2)) {
          _planner.retryRough(now: true);
          unawaited(_catchUp());
        }
      }),
      k.host.opener.foregroundChanges.listen((front) {
        if (!front) return;
        _planner.retryRough();
        unawaited(_catchUp());
      }),
    ]);
    _dayRead = k.agenda.events.value.isNotEmpty;
    _paint();
    await _watch.start();
    unawaited(_planner.sweep());
  }

  /// 推送、动作、推送卡只能登记一次，停掉再启动也不重来。
  void _wire() {
    if (_wired) return;
    _wired = true;
    k.cards.own(ECardKind.ride, this);
    for (final (run, title, work) in <(ERun, String, _Work)>[
      (ERun.rideEstimate, '正在估价', _estimate),
      (ERun.rideOrder, '正在下单', (a) => _desk.order(a.req, fromPhone: a.fromPhone)),
      (ERun.rideCancel, '正在取消', (a) => _desk.cancel(a.req)),
      (ERun.rideOpen, '正在打开滴滴', (a) => _desk.open(a.req, fromPhone: a.fromPhone)),
      (ERun.rideCheck, '正在查', (a) => _desk.check(a.req)),
      (ERun.nav, '正在打开地图', (a) => _nav(a.req)),
    ]) {
      k.acts.on(run, (a) => _do(a, title, work));
    }
    k.clip
      // 先应答再办：查一次要几秒，背夹等不到应答会以为没送到。
      ..on<PushPoke>((p) async => unawaited(_poked(p)))
      ..on<PushActDo>((p) async => unawaited(_letGo(p)))
      ..onReady(70, (_) async {
        await _loaded;
        if (!_live) return;
        await _watch.resend();
        unawaited(_catchUp());
      });
  }

  /// 背夹上的「不叫了」，在等人去滴滴里点「呼叫」的那一屏（pn_ride.c 的 secondary）。它不带确认，ActPort 会先拦下来
  /// 问一句「要取消吗」，到不了 [RideDesk.cancel]；可这时还没有下单，没有东西要取消，直接收掉。
  Future<void> _letGo(PushActDo q) async {
    if (q.run != ERun.rideCancel || q.confirmed) return;
    await _loaded;
    final j = _book.cur;
    if (_live && j != null && j.st == ERideSt.phone && j.actId == q.ref) await _desk.letGo(j);
  }

  /// 背夹到点来叫醒（手机在后台时定时器不走，全靠它）。问的是车，就一定要回它一份。
  Future<void> _poked(PushPoke p) async {
    await _loaded;
    if (!_live) return;
    if (p.why == EPokeWhy.ridePoll) await _watch.asked(p.actId);
    await _catchUp();
  }

  /// 把到点没办的补上。
  Future<void> _catchUp() async {
    await _watch.due();
    await _planner.sweep();
  }

  void _dayChanged() {
    if (!_dayRead) {
      _dayRead = true;
      _paint();
    }
    final j = _book.cur, id = j?.eventId;
    if (j != null && id != null) {
      final e = k.agenda.byId(id)?.raw;
      final why = e == null
          ? '日程里没有这一场了'
          : e.cancelled
          ? '日程取消了'
          : e.myReply == Reply.declined
          ? '你回复了不参加'
          : e.place != j.place
          ? '日程换了地点'
          : null;
      if (why != null) unawaited(_watch.eventOff(why));
    }
    unawaited(_planner.sweep(events: true));
  }

  @override
  Future<void> stop() async {
    _live = false;
    _watch.stop();
    _planner.stop();
    _book.close();
    final subs = [..._subs];
    _subs.clear();
    for (final s in subs) {
      await s.cancel();
    }
  }

  /// 车还在路上的单子也丢掉：清空以后手机上不该留着去过哪。滴滴里的单子不受影响，背夹再来问时会重新认领。
  @override
  Future<void> wipe() async {
    _watch.stop();
    _planner.stop();
    _book.clear();
    _paint(save: false);
  }

  /* ================= 别的模块来叫 ================= */

  @override
  Future<String> estimate({String? eventId, String? dest, DateTime? depart, String? product}) async {
    await _loaded;
    final said = (dest ?? '').trim();
    final r = await _desk.estimate(
      eventId: eventId ?? (said.isEmpty ? _planner.coming.firstOrNull?.eventId : null),
      words: said.isEmpty ? null : said,
      depart: depart,
      lux: product == null || product.isEmpty ? null : isLux(product),
      ask: said.isEmpty ? 3 : 2,
    );
    unawaited(_planner.sweep());
    if (r.st == EActSt.needPhone) return r.text;
    // 没有估价，是因为已经有一辆车了。日程页只看得到抛出来的错，所以不能当成一句平常的结果。
    if (_book.cur?.live ?? false) throw BrainError('${r.title}。${r.text}', code: 'ride_busy');
    return '${r.title}。${r.text}';
  }

  /* ================= 办事 ================= */

  Future<void> _do(Act a, String title, _Work work) async {
    await _loaded;
    if (_live) await perform(a, title, () => work(a));
  }

  /// 这条日程叫得了车，才算数：背夹带来的可能是早就结束的那场，也可能根本不是日程编号。
  String? _ridable(String? id) => (k.agenda.byId(id ?? '')?.canRide ?? false) ? id : null;

  Future<Out> _estimate(Act a) async {
    final q = a.req, chips = q.chips, said = (q.arg ?? '').trim(), ref = q.ref ?? '', card = q.cardId ?? '';
    final plan = _planner.byCard(card) ?? _book.plans[ref];
    if (!a.fromPhone && (chips?.contains(kChipLater) ?? false)) return _later(plan);

    final ev = plan?.eventId ?? _ridable(ref) ?? _ridable(k.cards.get(card)?.ref);
    // 车没了、价格放久了，在那张画面上按「重新估价」：带来的是上一单的编号，或者什么都不带，去的还是上一单那里。
    final j = _book.cur;
    final again = said.isEmpty && ev == null && j != null && !j.live && j.st != ERideSt.pay && j.to != null;
    final last = again && (card.isEmpty || card == j.cardId) ? j : null;
    final lastEv = _ridable(last?.eventId);
    final r = await _desk.estimate(
      eventId: ev ?? lastEv ?? (said.isEmpty && last == null ? _planner.coming.firstOrNull?.eventId : null),
      words: said.isNotEmpty
          ? said
          : lastEv == null
          ? last?.to?.name
          : null,
      to: last?.to,
      // 弹层上的条件一个都没选，就是不要专车；没有条件这回事（null）才按原来的。
      lux: a.fromPhone || chips == null ? null : chips.contains(kChipLux),
      actId: q.actId,
      ask: a.fromPhone ? 3 : 1,
    );
    unawaited(_planner.sweep());
    return r;
  }

  /// 弹层上点了「10 分钟后再提醒」。背夹正等着价格，要告诉它先不叫了，不然会一直转圈。
  Future<Out> _later(RidePlan? p) async {
    final r = p == null ? null : await _planner.later(p), card = r?.card;
    if (r == null || card == null) {
      return Out(EActSt.failed, '没改成', r?.text ?? '这场日程的提醒已经没有了。', err: _stale.code);
    }
    await k.cards.put(card);
    await _watch.gone('', note: r.text);
    return Out(EActSt.success, r.text, '');
  }

  /// 用高德地图导航，没装会在网页里打开。没有坐标就只带名字去搜，让人自己选。
  Future<Out> _nav(PushActDo q) async {
    final said = (q.arg ?? '').trim(), ref = q.ref ?? '', card = q.cardId ?? '';
    final any = said.isEmpty && ref.isEmpty && card.isEmpty, j = _book.cur;
    final plan = _book.plans[ref] ?? _planner.byCard(card) ?? (any ? _planner.coming.firstOrNull : null);
    final mine = any || ref == j?.actId || (ref.isNotEmpty && ref == j?.eventId);
    final words = said.isEmpty ? placeWords(k.agenda.byId(ref)?.raw.place ?? '') : placeWords(said) ?? said;
    final known = said.isNotEmpty ? null : (mine ? j?.to : null) ?? plan?.dest;
    final to = known ?? (words == null ? null : _geo.named(words));
    if (to == null && words == null) throw const BrainError('还不知道要去哪。给日程填上地点再试。', code: 'no_dest');
    final name = to?.name ?? words!;
    final uri = to == null
        ? Uri.https('uri.amap.com', '/search', {'keyword': name, 'callnative': '1'})
        : Uri.https('uri.amap.com', '/navigation', {
            'to': '${to.lng.toStringAsFixed(6)},${to.lat.toStringAsFixed(6)},${name.replaceAll(',', ' ')}',
            'mode': 'car',
            'coordinate': to.crs == 'wgs84' ? 'wgs84' : 'gaode',
            'callnative': '1',
          });
    final st = await k.acts.openOnPhone(uri, title: '在地图里看怎么去', text: '点一下，在高德地图里打开。');
    return Out(st, st == EActSt.handedOff ? '已在手机上打开地图' : '去手机上点一下', '去$name');
  }

  /* ================= 推送卡 ================= */

  @override
  Future<void> onKey(PushCard c, PushCardAck a) async {
    // 「办」不用管：真正去办的是随后那条 act_do。先放着、过期，背夹自己收。
    if (a.key != ECardKey.no) return;
    await _loaded;
    final j = _book.cur, ev = _planner.byCard(c.id)?.eventId ?? c.ref;
    if (j != null && j.cardId == c.id && j.priced) await _watch.drop(j);
    if (ev != null) await _planner.refuse(ev, onClip: true);
  }

  @override
  Future<CardEdit> onEdit(PushCard c, {String? chip, String? words}) async {
    await _loaded;
    final p = _planner.byCard(c.id);
    if (p == null) return CardEdit(null, _stale.text);
    if (chip == kChipLater) return _planner.later(p);
    if (chip == kChipLux) {
      // 按他看到的那张卡翻过来。同一下点击重复送来时，结果还是一样。
      final on = c.chips?.where((x) => x.key == kChipLux).firstOrNull?.sel ?? false;
      return _planner.lux(p, !on);
    }
    if (chip != null && chip.startsWith(kChoose)) return _planner.choose(p, _nth(chip));
    return _planner.edit(p, words ?? '');
  }

  static int _nth(String key) => int.tryParse(key.substring(kChoose.length)) ?? -1;

  /// 换了地点、晚点再走：为这场日程估过的价不算数了。
  Future<void> _moved(String eventId, String why) async {
    final j = _book.cur;
    if (j != null && j.eventId == eventId && j.priced) await _watch.drop(j, note: why);
  }

  /* ================= 「今天」那张卡上的按钮 ================= */

  /// 走和背夹一样的路（[ActPort.run]）：去重、记录、同步都只有一份。
  /// 叫车、取消这两颗花钱的，页面先问过一句才会传进来（docs/10 第 1 节第 6 条），所以直接算点过头。
  /// 卡上已经看得出结果的不用再说；没办成的抛出来，页面会弹一句。
  Future<void> _run(ERun run, {String? ref, bool confirmed = false}) async {
    final r = await k.acts.run(run, ref: ref, confirmed: confirmed);
    if (r.st == EActSt.failed || r.st == EActSt.unknown) throw BrainError(r.text, code: 'act_failed');
    if (r.st == EActSt.needConfirm && run == ERun.rideCancel) {
      throw BrainError('${dot(r.text)}还要取消就再按一次。', code: 'need_confirm');
    }
  }

  Future<void> _tap(String cardId, String key) async {
    final ask = _book.ask?.cardId == cardId ? _book.ask : null;
    final j = _book.cur?.cardId == cardId ? _book.cur : null;
    final p = _planner.byCard(cardId);
    if (key.startsWith(kChoose)) return _choose(ask, p, _nth(key));
    switch (key) {
      case 'go' when p != null:
        await _run(ERun.rideEstimate, ref: p.eventId);
      case 'no' when ask != null:
        await _watch.dropAsk(ask);
      case 'no' when j != null && !j.live:
        await _desk.letGo(j);
      case 'no' when p != null:
        await _planner.refuse(p.eventId, onClip: false);
      case 'again' when j != null:
        await _run(ERun.rideEstimate, ref: j.actId);
      case 'lux' when j != null:
        await _desk.setLux(!isLux(j.quote?.name ?? ''));
        // 推送卡上那颗「专车」跟着变。
        if (p != null) p.lux = isLux(j.quote?.name ?? '');
        unawaited(_planner.sweep());
      case 'order' when j != null:
        await _run(ERun.rideOrder, ref: j.actId, confirmed: true);
      case 'cancel' when j != null:
        await _run(ERun.rideCancel, ref: j.actId, confirmed: true);
      case 'open' when j != null:
        await _run(ERun.rideOpen, ref: j.actId, confirmed: true);
      case 'check' when j != null:
        await _run(ERun.rideCheck, ref: j.actId);
        if (_book.cur?.st == ERideSt.unknown) {
          throw const BrainError('滴滴里还没看到这一单。过一会儿会自动再查，先别再叫。', code: 'still_unknown');
        }
      default:
        throw _stale;
    }
  }

  Future<void> _choose(RideAsk? ask, RidePlan? p, int i) async {
    if (ask == null) {
      if (p == null) throw _stale;
      final r = await _planner.choose(p, i);
      if (r.card != null) return k.cards.put(r.card!);
      // 挑的那处很近、在外地，不用叫车，也要说一声。
      throw BrainError(r.text, code: 'no_ride');
    }
    if (i < 0 || i >= ask.options.length) throw _stale;
    final to = ask.options[i];
    if (p != null && p.options.isNotEmpty) {
      final r = await _planner.goTo(p, to);
      if (r.card != null) await k.cards.put(r.card!);
    }
    // 估成了，问题才算答完；没估成的留着，再点一次就行。
    await _desk.estimate(
      eventId: _ridable(ask.eventId),
      words: ask.words,
      to: to,
      lux: ask.lux,
      cardId: ask.cardId,
      ask: 3,
    );
  }

  /* ================= 手机上看得见的几处 ================= */

  void _paint({bool save = true}) {
    if (!_live) return;
    final now = k.now(), j = _book.cur, ask = _book.ask, plans = _planner.coming;
    // 同一场日程只留一张：正在问「去哪个」的最新，其次是手上这一单，最后才是「该出发了」。
    final cards = <String, TodayCard>{
      for (final p in plans)
        if (p.options.isNotEmpty || !p.shows.isAfter(now)) rideCardId(p.eventId): planToday(p, now),
      if (j != null) j.cardId: rideToday(j, now, direct: _watch.direct),
      if (ask != null) ask.cardId: choiceToday(ask.cardId, ask.words, ask.options, keepUp(ask.at, now)),
    };
    final ride = j == null ? null : rideTrack(j), state = j == null ? null : rideHint(j);
    k.clip.busy('ride', j?.live ?? false);
    final changed = _book.board.paint(
      cards: cards.values,
      hints: _dayRead ? {for (final p in plans) p.eventId: planHint(p), ?j?.eventId: ?state} : null,
      tracks: [
        ?ride,
        for (final p in plans)
          if (ride == null || p.eventId != j?.eventId) planTrack(p, now),
      ].take(_kTracks).toList(),
      onTap: _tap,
    );
    if (changed && save) unawaited(_book.save());
  }
}

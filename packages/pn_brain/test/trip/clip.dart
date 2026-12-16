/// 一台背夹的替身：叫车那一屏和比价那一屏。规则照固件搬：firmware/core/src/serve/pn_ride.c、pn_ride_view.c、pn_price.c，
/// 办事的进度照 agenda/pn_act.c。它只认协议里的消息，所以「谁先到、内容对不对得上」在这里会直接看出来。
///
/// App 被杀、断线时背夹还是那一台，状态都留着；重新打开的 App 用 [Clip.attach] 接上。
library;

import 'dart:async';

import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';

import '../cards/sim_clip.dart';
import 'proto_check.dart';

/// 交给手机的一件事。[waiting] = 手机还一句话都没说过。
class Slot {
  Slot(this.req);
  final PushActDo req;
  EActSt st = EActSt.accepted;
  bool waiting = true;
  String title = '', text = '', err = '';
  ClipButton? yes, no;

  /// 没办成是因为账号没填、过期、没权限、额度用完：左键改成带他去手机上填（pn_need_setup）。
  bool get setup => const {'notConfigured', 'auth', 'denied', 'quota'}.contains(err);
}

class Clip {
  late FakeWorld w;
  final slots = <String, Slot>{};

  /// 收下的，按先后。
  final rides = <RideInfo>[];
  final prices = <PriceInfo>[];
  final acts = <ActPutReq>[];

  /// 卡上写的结果：推送卡编号 → 文字。
  final onCard = <String, String>{};

  /// 背夹上的推送卡。接了真的推送卡模块才有；没接就看假模块收着的那几张。
  SimClip? held;
  PushCard? card(String? id) => held == null ? w.cards.cards[id] : held!.slots[id];
  late final ride = RideScreen(this), price = PriceScreen(this);
  int _n = 0;

  int get nowS => toSec(w.now());
  bool get linked => w.bus.ready.value;

  void attach(FakeWorld world) {
    w = world;
    final bus = w.bus;
    // App 换过一次以后，老的那一头再说什么都不作数。
    Ack take(String op, Map<String, dynamic> json, void Function() f) {
      if (!identical(bus, w.bus)) return const Ack();
      checkReq(op, json);
      f();
      return const Ack();
    }

    bus
      ..on_<RidePutReq>(
        (q) => take(q.op, q.toJson(), () {
          rides.add(q.ride);
          ride.onPut(q.ride);
        }),
      )
      ..on_<PricePutReq>(
        (q) => take(q.op, q.toJson(), () {
          prices.add(q.price);
          price.onPut(q.price);
        }),
      )
      ..on_<ActPutReq>((q) => take(q.op, q.toJson(), () => _news(q)));
  }

  /// 在卡上写结果，卡收进「已处理」，告诉手机（pn_card.c 的 pn_card_result）。
  /// [counted] = 真办成了：先说过不办、又从「已处理」里点开办成的，要改口。
  void result(String id, String text, {bool counted = false}) {
    if (id.isEmpty) return;
    onCard[id] = text;
    final h = held, d = h?.done[id];
    if (h == null) return;
    if (h.slots.containsKey(id)) {
      unawaited(h.press(id, ECardKey.yes));
    } else if (d != null && d.key == ECardKey.no && counted) {
      h.done[id] = (card: d.card, key: ECardKey.yes, at: nowS);
      push(PushCardAck(id: id, rev: d.card.rev, key: ECardKey.yes, at: nowS, via: EVia.touch));
    }
  }

  /// 蓝牙连上、断开。先让 App 那边补发，背夹马上来问一次。
  void session(bool on) {
    ride.onSession(on);
    price.onSession(on);
  }

  void push(ClipPush p) => unawaited(w.bus.push(p));

  /// 请手机办一件事，返回编号；没连着返回 null。
  String? act(
    ERun run, {
    String? card,
    String? ref,
    String? arg,
    List<String>? chips,
    bool confirmed = false,
  }) {
    if (!linked) return null;
    String? nz(String? s) => s == null || s.isEmpty ? null : s;
    final id = 'ac-clip${++_n}';
    final req = PushActDo(
      actId: id,
      run: run,
      cardId: nz(card),
      ref: nz(ref),
      arg: nz(arg),
      chips: chips ?? _picked(run, nz(card)),
      confirmed: confirmed,
      at: nowS,
    );
    checkPush(req.type, req.toJson());
    slots[id] = Slot(req);
    push(req);
    return id;
  }

  /// 现在选中的条件：叫车的弹层上有就以它为准，没有看按的那张卡（pn_act.c 的 pick_chips）。
  List<String>? _picked(ERun run, String? card) {
    final rideRun = run.index >= ERun.rideEstimate.index && run.index <= ERun.rideCheck.index;
    final on = rideRun && ride.has && ride.r.chips != null && ride.r.chips!.isNotEmpty
        ? ride.r.chips
        : this.card(card)?.chips;
    return on == null || on.isEmpty
        ? null
        : [
            for (final c in on)
              if (c.sel ?? false) c.key,
          ];
  }

  void _news(ActPutReq q) {
    acts.add(q);
    final s = slots[q.actId];
    if (s == null) return;
    const good = {EActSt.handedOff, EActSt.submitted, EActSt.success};
    final ended = good.contains(s.st) || s.st == EActSt.failed || s.st == EActSt.unknown;
    if (!s.waiting && s.st == EActSt.success && q.st != EActSt.success) return;
    if (!s.waiting && q.st.index <= EActSt.running.index && ended) return;
    s
      ..waiting = false
      ..st = q.st
      ..title = q.title ?? ''
      ..text = q.text ?? ''
      ..err = q.err ?? ''
      ..yes = q.yes
      ..no = q.no;
    ride.onAct(q.actId, s);
    price.onAct(q.actId, s);
  }

  /// 没等到手机的话，背夹自己判的。
  void silent(String id, EActSt st) {
    final s = slots[id]!;
    if (!s.waiting) return;
    s.st = st;
    ride.onAct(id, s);
    price.onAct(id, s);
  }
}

enum RideWait { no, ask, hand, cancel, setup }

/// 叫车那一屏。
class RideScreen {
  RideScreen(this.c);
  final Clip c;

  late RideInfo r;
  ERideSt st = ERideSt.none;
  bool get has => st != ERideSt.none;
  String cardId = '', eventId = '';
  RideWait wait = RideWait.no;
  String? waitId, orderId, checkId;
  bool slow = false, checked = false, heard = false, gone = false;
  bool askCancel = false, cancelSent = false, tap = false, ours = false, told = false, long = false;

  /// 「没确认」的这一单原来是叫到过的。
  bool ran = false;

  /// 没估成、没叫成是因为手机上账号没弄好。
  bool setup = false;

  /// 没有单时说的话；[bad] 是出了问题，不然只是说一声。等手机确认时是手机说的下一步。
  String why = '';
  bool bad = false;

  /// 提示行临时换成的那句。
  String msg = '';
  int miss = 0;
  int _since = 0, _estAt = 0, _matchAt = 0;

  /// 价格刚换时落下的手指不算确认（PN_GUARD_MS）。
  DateTime? _guard;

  /// 点条件之前是怎么选的，没估成要还原。
  List<CardChip>? _was;

  /// 正看着这一屏。
  bool open = false;

  /// 震过、弹过几次，和弹的时候是什么状态。
  final noticed = <ERideSt>[];
  Timer? _tWait, _tOrder, _tPoll;

  static const _outside = {
    ERideSt.submit,
    ERideSt.match,
    ERideSt.called,
    ERideSt.arrived,
    ERideSt.trip,
    ERideSt.pay,
    ERideSt.unknown,
    ERideSt.phone,
  };
  static const _taken = {ERideSt.match, ERideSt.called, ERideSt.arrived, ERideSt.trip, ERideSt.pay};
  bool get going => _outside.contains(st);

  String get scene {
    switch (wait) {
      case RideWait.ask:
        return 'ask';
      case RideWait.hand || RideWait.setup:
        return 'hand';
      case RideWait.cancel:
        return 'cancelling';
      case RideWait.no:
        break;
    }
    if (askCancel) return 'cancelAsk';
    return switch (st) {
      ERideSt.estimate || ERideSt.expired => c.nowS - _estAt < 300 ? 'est' : 'old',
      ERideSt.match => long ? 'long' : 'match',
      ERideSt.cancelled => cancelSent ? 'cancelled' : 'lost',
      _ => st.name,
    };
  }

  /// 屏上的大字和正文，照 pn_ride_view.c 拼。
  ({String kicker, String title, String body, String yes}) get text {
    String p() => [r.product ?? '', r.priceText ?? ''].where((s) => s.isNotEmpty).join(' · ');
    final note = _on?.note ?? '', direct = (_on?.direct ?? false) && (_on?.priceText ?? '').isNotEmpty;
    switch (scene) {
      case 'none':
        return (
          kicker: '叫车',
          title: why.isEmpty ? '现在没有叫车' : (bad ? '没估出来' : '先不叫'),
          body: why,
          yes: setup ? '去手机上填' : '',
        );
      case 'est' when st == ERideSt.expired:
        return (
          kicker: '价格变了',
          title: '刚才的估价过期了',
          body: '我重新估了一次：${p()}${note.isEmpty ? '' : '，$note'}。',
          yes: direct ? '按新价格叫车' : '去手机滴滴确认',
        );
      case 'est':
        return (
          kicker: '叫车 · 滴滴估价',
          title: p(),
          body: '$note${note.isEmpty ? '' : '。'}${direct ? '确认后马上开始叫车，不是预约。' : ''}',
          yes: direct ? '确认叫车' : '去手机滴滴确认',
        );
      case 'old':
        return (kicker: '这个价放太久了', title: p(), body: '估价只管几分钟，重新估一次再叫。', yes: '重新估价');
      case 'match':
        return (kicker: '叫车 · 滴滴', title: '正在找司机', body: note.isEmpty ? '有司机接单我马上告诉你。' : note, yes: '回主页等');
      case 'called':
        return (
          kicker: '司机已接单',
          title: r.etaMin == null ? '司机在路上' : '${r.etaMin} 分钟后到',
          body: note.isNotEmpty
              ? note
              : r.pickup == null
              ? ''
              : '上车点：${r.pickup}',
          yes: '好',
        );
      case 'arrived':
        return (kicker: '司机到了', title: r.pickup ?? '在上车点等你', body: note, yes: '好');
      case 'unknown' when ran:
        return (
          kicker: '叫车 · 滴滴',
          title: '滴滴里查不到这一单了',
          body: '可能已经取消了，也可能坐完了。先去手机滴滴看看，别急着再叫。',
          yes: '去滴滴 App 看看',
        );
      case 'unknown':
        return (
          kicker: '叫车结果没确认',
          title: '下单超时了',
          body: '没收到结果，别重复下单，先去手机看看。我没有再叫一次，免得叫出两辆车。',
          yes: '去滴滴 App 看看',
        );
      case 'phone':
        return (
          kicker: '等你在手机上确认',
          title: tap ? '去手机上点一下通知' : '已在手机上打开滴滴',
          body: why.isEmpty ? '在滴滴里点「呼叫」才会叫车。' : why,
          yes: '好',
        );
      case 'trip':
        return (kicker: '行程中', title: r.dest == null ? '在路上' : '去${r.dest}', body: note, yes: '好');
      case 'cancelled':
        return (kicker: '叫车 · 滴滴', title: '已取消', body: note, yes: '好');
      case 'lost':
        return (
          kicker: '叫车 · 滴滴',
          title: note.isEmpty ? '这一单取消了' : note,
          body: '没有替你再叫。再叫一次吗？先看新的估价。',
          yes: '重新估价',
        );
      default:
        return (kicker: scene, title: '', body: '', yes: '');
    }
  }

  RideInfo? get _on => has ? r : null;

  void _set(ERideSt s) {
    st = s;
    tap = false;
    _since = c.nowS;
    msg = '';
  }

  void _reset() {
    _tWait?.cancel();
    _tOrder?.cancel();
    _tPoll?.cancel();
    st = ERideSt.none;
    wait = RideWait.no;
    waitId = orderId = checkId = null;
    slow = checked = heard = gone = askCancel = cancelSent = tap = ours = told = long = ran = setup = false;
    miss = 0;
    msg = why = '';
  }

  void _explain(String s, {required bool bad}) {
    why = s;
    this.bad = bad;
    setup = false;
  }

  /* ---------- 请手机办 ---------- */

  void _waitFor(RideWait w, String? id) {
    if (id == null) {
      wait = w;
      return _waitFail('手机没连上，连上以后再按一次');
    }
    wait = w;
    waitId = id;
    _patience();
  }

  /// 最多再等 20 秒。手机隔十秒报一声「正在办」，它还在说话就接着等。
  void _patience() {
    _tWait?.cancel();
    _tWait = Timer(const Duration(seconds: 20), () => _waitFail('手机没回应，去手机上看看'));
  }

  void _waitEnd() {
    wait = RideWait.no;
    waitId = null;
    _tWait?.cancel();
  }

  void _waitFail(String s) {
    final page = wait == RideWait.setup;
    if (wait == RideWait.ask && has && _was != null) r = r.copyWith(chips: _was);
    _waitEnd();
    has || page ? msg = s : _explain(s, bad: true);
  }

  /// 手上那份先留着给人看，条件没估成还能还原。
  void _askAgain() {
    _was = r.chips;
    _ask();
  }

  void _ask() {
    why = msg = '';
    _waitFor(RideWait.ask, c.act(ERun.rideEstimate, card: cardId, ref: eventId));
  }

  void _askNew() {
    _reset();
    _ask();
  }

  void _hand() {
    final id = _do(ERun.rideOpen, confirmed: true);
    // 手机的回话丢了，他照样可能在滴滴里点了「呼叫」：之后叫到车，卡上还是要写。
    if (id != null && !going) {
      ours = true;
      told = false;
    }
    _waitFor(RideWait.hand, id);
  }

  String? _do(ERun run, {required bool confirmed}) =>
      c.act(run, card: cardId, ref: r.actId, confirmed: confirmed);

  /// 从卡上（[card]）、从日程里（[event]）打开。
  void show({String card = '', String event = ''}) {
    open = true;
    askCancel = false;
    final same = event.isNotEmpty ? event == eventId : card.isEmpty || card == cardId;
    if (going && (same || st != ERideSt.pay)) return; // 只差付款的不挡着下一趟
    if (card.isEmpty && event.isEmpty && scene == 'lost') return;
    if (same && (wait != RideWait.no || (scene == 'est' && _sameChips(card)))) {
      if (card.isNotEmpty) cardId = card;
      return;
    }
    if (card.isNotEmpty || event.isNotEmpty) {
      cardId = card;
      eventId = event;
    }
    _askNew();
  }

  bool _sameChips(String card) {
    for (final k in c.card(card)?.chips ?? const <CardChip>[]) {
      final mine = r.chips?.where((x) => x.key == k.key).firstOrNull?.sel ?? false;
      if (mine != (k.sel ?? false)) return false;
    }
    return true;
  }

  /// 弹层上点一颗条件。
  void chip(String key) {
    _was = r.chips;
    r = r.copyWith(
      chips: [
        for (final x in r.chips ?? const <CardChip>[])
          x.key == key ? CardChip(key: x.key, label: x.label, sel: !(x.sel ?? false)) : x,
      ],
    );
    _ask();
  }

  /// 左键。
  void left() {
    if (_guard?.isAfter(c.w.now()) ?? false) return;
    switch (scene) {
      case 'ask' || 'hand' || 'submit' || 'cancelling':
        return;
      case 'est' when !((r.direct ?? false) && (r.priceText ?? '').isNotEmpty):
        _hand();
      case 'est':
        if (!c.linked) {
          msg = '手机没连上，现在叫不了车。连上以后再按一次';
          return;
        }
        _set(ERideSt.submit);
        ours = true;
        slow = told = checked = heard = gone = cancelSent = false;
        orderId = _do(ERun.rideOrder, confirmed: true);
        _alive();
      case 'old':
        _askAgain();
      case 'none' when setup:
        _waitFor(RideWait.setup, c.act(ERun.openPhone, arg: 'setup:', confirmed: true));
      case 'lost' || 'none':
        _askNew();
      case 'pay' || 'unknown':
        _hand();
      case 'cancelAsk':
        askCancel = false;
      case 'long':
        _matchAt = c.nowS;
        long = false;
      case 'cancelled':
        _reset();
      default:
        open = false;
    }
  }

  /// 第二颗钮：取消、不叫了。
  void second() {
    switch (scene) {
      case 'cancelAsk':
        askCancel = false;
        _waitFor(RideWait.cancel, _do(ERun.rideCancel, confirmed: true));
        cancelSent = true;
      case 'match' || 'long' || 'called' || 'arrived':
        askCancel = true;
      case 'phone' || 'lost':
        // 手机也别再等他点「呼叫」了。不带确认：他要是刚在滴滴里点过，这不算同意取消。
        if (st == ERideSt.phone) _do(ERun.rideCancel, confirmed: false);
        _reset();
        open = false;
      default:
        open = false;
    }
  }

  void _alive() {
    _tOrder?.cancel();
    _tOrder = Timer(Duration(seconds: slow ? 15 : 3), _late);
  }

  void _late() {
    if (orderId == null) return;
    if (slow) return _toUnknown();
    slow = true;
    _tOrder = Timer(const Duration(seconds: 12), _late);
  }

  void _toUnknown() {
    orderId = null;
    _tOrder?.cancel();
    slow = checked = heard = ran = false;
    _set(ERideSt.unknown);
    _check();
    _arm();
    noticed.add(st);
  }

  void _toPhone(bool tap, String said) {
    orderId = null;
    _tOrder?.cancel();
    told = false;
    ours = true;
    miss = 0;
    _set(ERideSt.phone);
    this.tap = tap;
    why = said;
    _card('发到手机滴滴了');
    _arm();
  }

  void _notPlaced(String s, {bool setup = false}) {
    _reset();
    _explain(s, bad: true);
    this.setup = setup;
    noticed.add(ERideSt.none);
  }

  /// 「没确认」的那一单，现在知道滴滴里没有。叫到过的只收掉，不能说成没叫成。
  void _noSuch(String s) {
    if (!ran) return _notPlaced(s.isEmpty ? '滴滴里没有这一单，刚才没有叫成' : s);
    _reset();
    open = false;
  }

  void _placed() {
    if (!ours || told) return;
    told = true;
    c.result(cardId, '已叫车', counted: true);
  }

  void _card(String s) => c.result(cardId, s);

  void _check() {
    if (checked || !c.linked) return;
    checkId = _do(ERun.rideCheck, confirmed: false);
    checked = checkId != null;
  }

  /* ---------- 定时催 ---------- */

  int get _pollS {
    final base = switch (st) {
      ERideSt.match || ERideSt.called || ERideSt.unknown || ERideSt.phone => 30,
      ERideSt.arrived || ERideSt.trip => 60,
      ERideSt.pay => 300,
      _ => 0,
    };
    return base == 0 ? 0 : (r.pollS ?? 0).clamp(base, 600);
  }

  void _arm() {
    _tPoll?.cancel();
    if (_pollS > 0 && c.linked) {
      _tPoll = Timer(Duration(seconds: _pollS), () {
        if (_pollS == 0 || !c.linked) return;
        poke();
        _arm();
      });
    }
  }

  void poke() {
    if (st == ERideSt.unknown && !checked) return _check();
    miss++;
    c.push(PushPoke(why: EPokeWhy.ridePoll, actId: r.actId));
  }

  /// 「手机 App 没在运行」。
  bool get lost => miss > 2;

  void onSession(bool on) {
    if (!on) {
      _tPoll?.cancel();
      if (wait == RideWait.ask) _waitFail('手机断开了，没估出来。连上以后再试');
      return;
    }
    miss = 0;
    if (!heard) checked = false;
    if (_pollS > 0) {
      poke();
      _arm();
    }
  }

  /* ---------- 手机说进展 ---------- */

  void onAct(String id, Slot a) {
    final said = a.text.isNotEmpty && !a.waiting ? a.text : null;
    final dead = a.st == EActSt.failed || a.st == EActSt.unknown;
    if (id == orderId) {
      switch (a.st) {
        case EActSt.accepted || EActSt.running:
          _alive();
        case EActSt.submitted || EActSt.success:
          orderId = null;
          _tOrder?.cancel();
          slow = false;
          _set(ERideSt.match);
          _matchAt = c.nowS;
          _placed();
          _arm();
        case EActSt.handedOff || EActSt.needPhone:
          _toPhone(a.st == EActSt.needPhone, a.text);
        case EActSt.needConfirm:
          _askNew();
        case EActSt.failed when !a.waiting:
          _notPlaced(said ?? '没有叫成，去手机上看看', setup: a.setup);
        default:
          _toUnknown();
      }
    } else if (id == checkId && st == ERideSt.unknown) {
      if (a.st == EActSt.success) {
        heard = true;
        if (gone) _noSuch('');
      }
    } else if (wait != RideWait.no && id == waitId) {
      final onPhone = a.st == EActSt.needPhone || a.st == EActSt.handedOff;
      if (a.st == EActSt.accepted || a.st == EActSt.running) {
        if (!a.waiting) _patience();
        return;
      }
      switch (wait) {
        case RideWait.ask:
          if (!dead && !onPhone) return;
          _waitFail(said ?? '手机没回应，去手机上看看');
          setup = !has && a.setup;
        case RideWait.setup:
          if (dead) return _waitFail(said ?? '手机没回应，去手机上看看');
          _waitEnd();
          _explain(a.st == EActSt.needPhone ? '去手机上点一下通知，填好以后再试一次。' : '已在手机上打开，填好以后再试一次。', bad: bad);
        case RideWait.hand:
          if (dead) return _waitFail(said ?? '手机没回应，去手机上看看');
          if (!onPhone && a.st != EActSt.success) return;
          _waitEnd();
          if (!going || st == ERideSt.phone) return _toPhone(a.st == EActSt.needPhone, a.text);
          msg = a.st == EActSt.needPhone ? '去手机上点一下通知，就能打开滴滴' : '已在手机上打开滴滴';
        case RideWait.cancel:
          if (a.st == EActSt.success) {
            _cancelled('叫了车，又取消了');
          } else if (a.st == EActSt.needConfirm) {
            _waitEnd();
            cancelSent = false;
            askCancel = true;
            msg = said ?? '滴滴说要再确认一次';
          } else if (dead) {
            if (a.st == EActSt.failed && !a.waiting) cancelSent = false;
            _waitFail(said ?? '取消没收到回音，去手机滴滴看看');
            poke();
          }
        case RideWait.no:
          break;
      }
    }
  }

  void _cancelled(String card) {
    _waitEnd();
    askCancel = false;
    cancelSent = true;
    _set(ERideSt.cancelled);
    if (ours) _card(card);
    _tPoll?.cancel();
  }

  /* ---------- 手机发来的状态 ---------- */

  bool _wanted(RideInfo q) {
    final same = has && q.actId == r.actId, known = _taken.contains(st);
    if (same && q.at < r.at && r.at - q.at <= 600) return false;
    if (q.st == ERideSt.pay && !same && wait == RideWait.ask) return false;
    switch (q.st) {
      case ERideSt.none:
        if (q.actId.isNotEmpty && !same) return false;
        if (st == ERideSt.cancelled) return false;
        if (st == ERideSt.submit || (st == ERideSt.unknown && q.actId.isEmpty && !heard)) {
          gone = true;
          return false;
        }
        return true;
      case ERideSt.estimate:
        return !going || st == ERideSt.phone;
      case ERideSt.unknown:
        return !known || same;
      case ERideSt.expired || ERideSt.submit || ERideSt.phone:
        return !known;
      case ERideSt.cancelled:
        return going || st == ERideSt.cancelled;
      default:
        return !(st == ERideSt.cancelled && cancelSent && c.nowS - _since < 10);
    }
  }

  void onPut(RideInfo q) {
    miss = 0;
    if (!_wanted(q)) return;
    switch (q.st) {
      case ERideSt.none:
        _none(q);
      case ERideSt.estimate || ERideSt.expired:
        final mine =
            wait == RideWait.ask ||
            (going && st != ERideSt.phone) ||
            (has && q.actId == r.actId) ||
            (q.eventId != null && q.eventId == eventId);
        if (!mine) cardId = '';
        if (!mine || q.eventId != null) eventId = q.eventId ?? '';
        if (wait != RideWait.hand) _reset();
        r = q;
        _set(q.st);
        _estAt = c.nowS;
        _guard = c.w.now().add(const Duration(seconds: 1));
      case ERideSt.cancelled:
        final was = st;
        if (was == ERideSt.cancelled) return;
        r = q;
        if (cancelSent || (q.byMe ?? false) || was == ERideSt.phone) {
          return _cancelled(was == ERideSt.phone ? '没有叫车' : '叫了车，又取消了');
        }
        _waitEnd();
        _tOrder?.cancel();
        orderId = null;
        askCancel = false;
        _set(ERideSt.cancelled);
        if (ours) _card(q.note ?? '这一单取消了');
        _tPoll?.cancel();
        noticed.add(st);
      default:
        _trip(q);
    }
  }

  void _none(RideInfo q) {
    final asked = wait == RideWait.ask;
    final price = asked || st == ERideSt.estimate || st == ERideSt.expired;
    final note = q.note ?? '', err = q.err ?? '';
    if (st == ERideSt.unknown) return _noSuch(err);
    if (!has && !asked) return;
    _reset();
    if (price && open && (asked || note.isNotEmpty)) {
      _explain(
        err.isNotEmpty
            ? err
            : note.isEmpty
            ? '没估出来，去手机上看看'
            : note,
        bad: err.isNotEmpty || note.isEmpty,
      );
    } else {
      open = false;
    }
  }

  void _trip(RideInfo q) {
    final was = st, newCar = was == q.st && was == ERideSt.called && q.plate != r.plate;
    final same = was == q.st && !newCar, on = _taken.contains(was);
    final word = same && (q.note ?? '').isNotEmpty && q.note != r.note;
    if (q.eventId != null) eventId = q.eventId!;
    if (wait == RideWait.ask || wait == RideWait.setup) _waitEnd();
    r = q;
    if (!same) {
      _set(q.st);
      why = '';
    }
    if (q.st == ERideSt.submit) {
      _alive();
    } else {
      orderId = null;
      slow = false;
      _tOrder?.cancel();
    }
    if (const {ERideSt.trip, ERideSt.pay, ERideSt.unknown}.contains(q.st)) askCancel = false;
    if ((q.st == ERideSt.trip || q.st == ERideSt.pay) && wait == RideWait.cancel) _waitEnd();
    if (_taken.contains(q.st)) _placed();
    _arm();
    // 状态没变，手机有话要说（「日程取消了，这辆车还叫着」）：轻轻振一下。
    if (word) noticed.add(q.st);
    if (same) return;
    if (q.st == ERideSt.match) {
      _matchAt = c.nowS;
      long = false;
    }
    if (q.st == ERideSt.unknown) {
      checked = true;
      ran = on;
    }
    if (const {ERideSt.called, ERideSt.arrived, ERideSt.unknown}.contains(q.st) ||
        (q.st == ERideSt.match && _taken.contains(was))) {
      noticed.add(q.st);
    }
  }

  /// 每分钟看一眼（minute）。
  void minute() {
    if (st == ERideSt.match && !long && c.nowS - _matchAt >= 300) long = true;
  }
}

/// 比价那一屏。
class PriceScreen {
  PriceScreen(this.c);
  final Clip c;
  PriceInfo? p;
  String cardId = '', eventId = '';

  /// '' 'ask' 'pick'
  String wait = '';
  String? waitId;
  bool picked = false, tap = false, setup = false;
  bool? directOnly;
  String pick = '', why = '', msg = '';
  int buzz = 0;
  Timer? _tWait;

  List<FlightOption> get _rows => [
    for (final f in p?.items ?? const <FlightOption>[])
      if (!(directOnly ?? false) || (f.direct ?? false)) f,
  ];
  FlightOption? get _best {
    final ok = _rows.where((f) => !(f.late ?? false)).toList();
    return ok.where((f) => f.rec ?? false).firstOrNull ?? ok.firstOrNull;
  }

  String get scene {
    if (wait.isNotEmpty) return wait;
    final x = p;
    if (x == null) return 'none';
    if (x.st == EPriceSt.handed) return 'handed';
    if (x.items.isEmpty) return 'empty';
    if (x.st == EPriceSt.expired || c.nowS - x.at >= 600) return 'old';
    if (_rows.isEmpty) return 'hidden';
    return _best == null ? 'late' : 'list';
  }

  /// 每一行怎么写（fill_rows）。
  List<String> get rows => [
    for (final f in _rows)
      '${f.carrier} ${f.no} ${_hm(f.dep)} → ${_hm(f.arr)}${f.direct ?? false ? '' : ' · 中转'} · ${f.platform}'
          '${f.late ?? false ? ' · 赶不上' : ''} ${f.priceText}${f.rec ?? false ? ' *' : ''}',
  ];
  static String _hm(int s) {
    final t = DateTime.fromMillisecondsSinceEpoch(s * 1000);
    return '${'${t.hour}'.padLeft(2, '0')}:${'${t.minute}'.padLeft(2, '0')}';
  }

  /// 列表下面那句：没查到的 · 推荐的理由。
  String get body => [p?.note ?? '', _best?.why ?? ''].where((s) => s.isNotEmpty).join(' · ');

  void _waitFor(String w, String? id) {
    msg = '';
    if (w == 'ask') {
      why = '';
      setup = false;
    }
    if (id == null) return _waitFail(w == 'ask' ? '手机没连上，现在查不了价。连上以后再试' : '手机没连上，连上以后再按一次');
    wait = w;
    waitId = id;
    _arm();
  }

  void _arm() {
    _tWait?.cancel();
    _tWait = Timer(const Duration(seconds: 20), () => _waitFail('手机没回应，去手机上看看'));
  }

  void _waitEnd() {
    wait = '';
    waitId = null;
    _tWait?.cancel();
  }

  void _waitFail(String s) {
    _waitEnd();
    p == null && !setup ? why = s : msg = s;
  }

  void query() => _waitFor('ask', c.act(ERun.priceQuery, card: cardId, ref: eventId));

  void show({String card = '', String event = ''}) {
    final same = event.isNotEmpty ? event == eventId || event == p?.actId : card.isEmpty || card == cardId;
    final look = scene == 'handed' && (card.isNotEmpty || event.isNotEmpty || c.nowS - p!.at < 600);
    if (same && (wait.isNotEmpty || look || const {'list', 'hidden', 'late'}.contains(scene))) {
      if (card.isNotEmpty) cardId = card;
      return;
    }
    if (!same) {
      p = null;
      cardId = card;
      eventId = event;
    }
    query();
  }

  /// 点一行；不给就是左键选推荐的。
  void choose([FlightOption? f]) {
    if (scene == 'old') return query();
    final x = f ?? _best!;
    if (x.late ?? false) {
      msg = '这一班赶不上。真要选它，去手机上看';
      return;
    }
    _waitFor('pick', c.act(ERun.pricePick, card: cardId, ref: p!.actId, arg: x.id, confirmed: true));
    if (wait.isEmpty) return;
    picked = true;
    pick = x.id;
  }

  void onSession(bool on) {
    if (!on && wait == 'ask') _waitFail('手机断开了，没查完。连上以后再试');
  }

  void onAct(String id, Slot a) {
    if (id != waitId) return;
    final onPhone = a.st == EActSt.handedOff || a.st == EActSt.needPhone;
    if (a.st == EActSt.accepted || a.st == EActSt.running) {
      if (!a.waiting) _arm();
      return;
    }
    if (a.st == EActSt.failed || a.st == EActSt.unknown || (wait == 'ask' && onPhone)) {
      final ask = wait == 'ask';
      if (!a.waiting) {
        picked = false;
        pick = '';
      }
      if (a.err == 'stale') p = p?.copyWith(st: EPriceSt.expired); // 左键换成「重新查一次」
      _waitFail(a.text.isNotEmpty && !a.waiting ? a.text : '手机没回应，去手机上看看');
      setup = ask && p == null && a.setup;
      return;
    }
    if (wait == 'ask' || (!onPhone && a.st != EActSt.success)) return;
    _handed(a.st == EActSt.needPhone);
  }

  void _handed(bool tap) {
    _waitEnd();
    final f = p!.items.where((x) => x.id == pick).firstOrNull;
    if (picked) buzz++; // 在手机上选的、手机又补一句话的，不振
    if (picked) c.result(cardId, tap ? '发到手机上了' : '已在手机上打开${f?.platform ?? ''}', counted: true);
    picked = false;
    this.tap = tap;
    msg = '';
    p = p!.copyWith(st: EPriceSt.handed);
  }

  void onPut(PriceInfo q) {
    final same = q.actId == p?.actId, asked = wait == 'ask';
    final was = same && tap && p!.st == EPriceSt.handed;
    if (same && q.at < p!.at && p!.at - q.at <= 600) return;
    if (asked && q.eventId != null && eventId.isNotEmpty && q.eventId != eventId) return;
    if (q.st == EPriceSt.none) {
      if (p != null && q.actId.isNotEmpty && !same) return;
      p = null;
      _waitEnd();
      if (asked) why = q.note ?? '没查到，去手机上看看';
      return;
    }
    if (q.st == EPriceSt.querying) {
      if (asked) _arm();
      return;
    }
    if (wait == 'pick' && same && q.st != EPriceSt.handed) return;
    if (!asked && q.eventId != null && q.eventId != eventId) cardId = '';
    if (q.eventId != null) eventId = q.eventId!;
    pick = q.pick ?? (same ? pick : '');
    if (!same || q.directOnly != null) directOnly = q.directOnly;
    if (!same) picked = false;
    _waitEnd();
    p = q.st == EPriceSt.handed && same && q.items.isEmpty ? p!.copyWith(st: q.st) : q;
    tap = false;
    msg = why = '';
    if (q.st == EPriceSt.handed) _handed(was);
  }
}

/// 演示的「今天」：要你定的卡、办过的事，还有叫车和比价这两条能走完的流程。
/// 文案和先后照原型（phone.js 的 pToday、next.js 的 OV.ride、OV.price）。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../files/words.dart' show kDiskCard, kStorageRoute;
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import 'agenda.dart';
import 'todos.dart';
import 'world.dart';

/* 叫车每一步隔多久。前两步照原型；后面真实要等几分钟，演示里压到几秒。 */
const int _kMatchMs = 1100;
const int _kCalledMs = 1900;
const int _kArriveMs = 8000;
const int _kTripMs = 6000;
const int _kPayMs = 8000;

/// 接到单以后一步步往下走。
const List<(int, ERideSt)> _kRideSteps = [
  (_kMatchMs, ERideSt.match),
  (_kCalledMs, ERideSt.called),
  (_kArriveMs, ERideSt.arrived),
  (_kTripMs, ERideSt.trip),
  (_kPayMs, ERideSt.pay),
];

/// 叫专车故意没有回音，过这么久写「没确认」。真的要等滴滴超时，演示里短一些。
const int _kNoReplyMs = 4000;

/// 估价过多久作废。滴滴没写准，原型写「几分钟内有效」，待样机定。
const Duration _kQuoteTtl = Duration(minutes: 5);

/// 快车、专车多少钱，[_kFareUp] 是估价过期以后涨的（都照原型）。
const int _kFare = 38;
const int _kLuxFare = 62;
const int _kFareUp = 3;

/// 出发前多久提醒叫车（docs/08 第 4 节）。
const Duration _kRemindAhead = Duration(minutes: 10);

const String _kGo = '去鹿港小镇';
const String _kCar = '白色比亚迪秦 · 粤B·D2741';
const String _kFrom = '公司南门';
const String _kMaybeFee = '现在取消，可能要付取消费。';

typedef DemoFlight = ({
  String id,
  String name,
  String no,
  String time,
  int price,
  String shop,
  ServiceId via,
  String note,
});

/// 原型里推荐的那班 09:55 才落地，赶不上 10:00 的拜访（调研 02 第 6.2 节），所以换成早一点的。
const List<DemoFlight> _kFlights = [
  (
    id: 'A',
    name: '东航',
    no: 'MU5331',
    time: '06:30 → 08:35',
    price: 620,
    shop: '飞猪',
    via: ServiceId.relay,
    note: '推荐',
  ),
  (
    id: 'B',
    name: '南航',
    no: 'CZ3595',
    time: '06:15 → 08:40',
    price: 580,
    shop: '途牛',
    via: ServiceId.tuniu,
    note: '经停',
  ),
  (
    id: 'C',
    name: '吉祥',
    no: 'HO1172',
    time: '08:05 → 10:15',
    price: 690,
    shop: '同程',
    via: ServiceId.relay,
    note: '赶不上 10:00',
  ),
];

/// 现在能查到的几班。少接一家就少几班；没网时给上次查到的。
List<DemoFlight> flightsOf(DemoWorld w) => [
  for (final f in _kFlights)
    if (w.connect.had(f.via))
      if (!w.prefs.value.value.directOnly || f.note != '经停') f,
];

typedef _Run = Future<void> Function();

final class _Entry {
  const _Entry(this.card, {this.on = const {}});
  final TodayCard card;

  /// 按钮的 key → 点了做什么。
  final Map<String, _Run> on;

  /// 等你拍板的排在最前面。怎么算和真的一样（cards/today.dart）：有主按钮的，或者出了问题的。
  bool get needsYou =>
      card.level == Level.warn || card.level == Level.bad || card.actions.any((a) => a.primary);
}

final class DemoToday implements TodayApi {
  DemoToday(this.w) {
    if (w.seeded) _seed();
    publish();
  }

  final DemoWorld w;
  final _cards = <String, _Entry>{};

  /// 正在办的按钮，连点两下只办一次。
  final _busy = <String, Future<void>>{};

  ERideSt _ride = ERideSt.none;
  bool _lux = false;

  /// 估价过期以后按新价格算。
  bool _later = false;

  /// 取消的时候司机已经接单了。
  bool _hadDriver = false;
  Timer? _rideNext;
  String? _picked;
  late DateTime _pricedAt;

  @override
  final Cell<List<TodayCard>> cards = Cell(const []);
  @override
  final Cell<List<TrackItem>> tracks = Cell(const []);

  static const String _rideId = 'cr-dinner';
  static const String _priceId = 'cp-trip';

  void _seed() {
    final now = w.now();
    _pricedAt = now.subtract(Duration(minutes: w.online ? 2 : 25));
    _tripOpen = _dinnerOpen = true;
    _putPrice();
    putMinutes(w.records.talkedId);
    final missed = w.calls.missed;
    putCall(missed.id, missed.name, missed.number, missed.at, missed.line);
    for (final t in w.todos.items.value) {
      follow(t.todo);
    }
    final peer = w.badge.peers.value.first;
    _put(
      _Entry(
        TodayCard(
          id: 'bg-${peer.id}',
          kind: TodayKind.badge,
          kicker: '名片',
          title: '${peer.name} · ${peer.org}',
          lines: [peer.title, '碰了一下你的背夹，把名片回给你了。'],
          at: peer.at,
          route: '/card/received',
        ),
      ),
    );
  }

  /* ---------------- 公共 ---------------- */

  void _put(_Entry e) {
    _cards[e.card.id] = e;
    publish();
  }

  void _drop(String id) {
    if (_cards.remove(id) != null) publish();
  }

  /// 重新排一遍。多留几分钟这种偏好改了，跟进里的出发时间也要跟着变。
  void publish() {
    final now = w.now();
    // 过了当天就收起，等你拍板的除外。
    bool keep(_Entry e) => e.needsYou || fmtDay(e.card.at, now) == '今天';
    final all = _cards.values.where(keep).toList()
      ..sort((a, b) {
        if (a.needsYou != b.needsYou) return a.needsYou ? -1 : 1;
        final c = b.card.at.compareTo(a.card.at);
        return c != 0 ? c : a.card.id.compareTo(b.card.id);
      });
    cards.value = [for (final e in all) e.card];
    tracks.value = _trackList();
  }

  @override
  Future<void> run(String cardId, String actionKey) {
    final key = '$cardId $actionKey', doing = _busy[key];
    if (doing != null) return doing;
    final c = _cards[cardId], f = c?.on[actionKey];
    if (f == null || !c!.card.actions.any((a) => a.key == actionKey)) {
      return Future.error(const BrainError('这张卡已经过期了，看看最新的。', code: 'stale_card'));
    }
    return _busy[key] = f().whenComplete(() {
      // 不能写成箭头函数，见 files.dart 的 transfer。
      _busy.remove(key);
    });
  }

  @override
  Future<void> dismiss(String cardId) async {
    if (cardId == _rideId && _ride == ERideSt.estimate) _stopRide();
    if (cardId == kDiskCard) _diskOff = true;
    _drop(cardId);
  }

  void wipe() {
    _cards.clear();
    _stopRide();
    _tripOpen = _dinnerOpen = false;
    publish();
  }

  /* ---------------- 助理在跟进 ---------------- */

  bool _tripOpen = false;
  bool _dinnerOpen = false;

  List<TrackItem> _trackList() {
    final p = w.plan;
    // 叫上车以后，跟进的就是这一趟车；说法和真的一样（trip/ride_text.dart）。
    final car = w.agenda.hints[kDinnerId];
    final leave = p.dinner.subtract(Duration(minutes: kRideMin + w.prefs.value.value.spareMin));
    final flights = w.agenda.flights;
    return [
      if (_dinnerOpen)
        TrackItem(
          id: 'tk-$_rideId',
          title: car == null ? '${fmtDay(p.dinner, w.now())}$_kGo' : '$_kGo · 打车',
          hint: car ?? '${fmtClock(leave)} 出发正好 · ${fmtClock(leave.subtract(_kRemindAhead))} 提醒你叫车',
          act: ClipAction(type: EActionType.ride, label: car == null ? '叫车' : '看一下', arg: kDinnerId),
        ),
      if (_tripOpen)
        TrackItem(
          id: 'tk-trip',
          title: '${p.tripDay}去上海 · 机票',
          hint: w.agenda.hints[kTripId] ?? (flights == 0 ? '还没订' : '比了 $flights 个航班 · 还没订'),
          act: const ClipAction(type: EActionType.price, label: '看方案', arg: kTripId),
        ),
      if (w.seeded && _dinnerOpen)
        const TrackItem(id: 'tk-review', title: '产品评审的纪要', hint: '会后出三句话和待办 · 在手机确认'),
    ];
  }

  void _hint(String eventId, String? text) {
    if (text == null) {
      w.agenda.hints.remove(eventId);
    } else {
      w.agenda.hints[eventId] = text;
    }
    w.agenda.publish();
    publish();
  }

  /* ---------------- 叫车 ---------------- */

  ERideSt get ride => _ride;

  bool get _rideBusy => const {
    ERideSt.submit,
    ERideSt.match,
    ERideSt.called,
    ERideSt.arrived,
    ERideSt.trip,
    ERideSt.unknown,
  }.contains(_ride);

  /// 叫过几次车。对话里那颗「确认取消」按得晚了，靠它认出说的是不是眼下这一趟。
  int _orders = 0;
  int get orders => _orders;

  /// 车已经叫了，还没下车。
  bool get riding => _rideBusy;

  /// 已经叫着的、没听到准信的，都不能再估一次：会叫出第二辆。
  void _needFree() {
    if (_ride == ERideSt.unknown) {
      // 卡可能被划掉了。话里叫他点「再查一次」，就得有地方点。
      _rideTo(ERideSt.unknown);
      throw const BrainError('刚才那一单还没确认，先别再叫。去滴滴看看有没有，或者点「再查一次」。', code: 'ride_unknown');
    }
    if (_rideBusy) throw const BrainError('这趟车已经叫了，在「今天」里看司机到哪了。', code: 'ride_busy');
  }

  /// 估一次价，结果是一张等你确认的卡。
  Future<void> estimate() async {
    _needFree();
    w.needNet();
    if (!w.connect.ok(ServiceId.didi)) {
      throw const BrainError(
        '估价要先接上滴滴。去「连接与授权」看一下滴滴的 key。',
        fix: Fix.configure,
        arg: 'didi',
        code: 'no_didi',
      );
    }
    if (!w.agenda.has(kDinnerId)) {
      throw const BrainError('没听出要去哪。在日程里写上地点，或者说「打车去」加上地名。', code: 'no_place');
    }
    await w.pause(kOverNet);
    // 等价的时候他可能已经在上一张估价上点了「确认叫车」。
    _needFree();
    _later = _lux = false;
    _quote();
  }

  String get car => _lux ? '专车' : '快车';
  int get fare => (_lux ? _kLuxFare : _kFare) + (_later ? _kFareUp : 0);

  void _quote() {
    _rideTo(_later ? ERideSt.expired : ERideSt.estimate);
    if (_later) return;
    _rideNext = w.after(_kQuoteTtl, () {
      _later = true;
      _rideTo(ERideSt.expired);
    });
  }

  Future<void> _switchCar() async {
    _lux = !_lux;
    _quote();
  }

  void _needQuote() {
    if (_ride == ERideSt.estimate || _ride == ERideSt.expired) return;
    throw const BrainError('这个估价已经用过了。要叫车就重新估一次。', code: 'stale_quote');
  }

  /// 去手机滴滴里确认。
  Future<void> toDidi() async {
    _needQuote();
    await _openDidi();
  }

  Future<void> order() async {
    _needQuote();
    w.needNet();
    if (!w.connect.canOrder) return _openDidi();
    _orders++;
    _rideTo(ERideSt.submit);
    if (_lux) {
      // 好看见没有回音时怎么办：不会再叫第二辆，点「再查一次」接着走。
      _rideNext = w.after(ms(_kNoReplyMs), () => _rideTo(ERideSt.unknown));
    } else {
      _chain(_kRideSteps);
    }
  }

  Future<void> _checkRide() async {
    w.needNet();
    await w.pause(kOverNet);
    if (_ride != ERideSt.unknown) return;
    _rideTo(ERideSt.match);
    _chain(_kRideSteps.sublist(1));
  }

  void _chain(List<(int, ERideSt)> steps) {
    if (steps.isEmpty) return;
    final (gap, st) = steps.first;
    _rideNext = w.after(ms(gap), () {
      _rideTo(st);
      _chain(steps.sublist(1));
    });
  }

  /// 上了车的、没听到准信的，这里取消不了。
  void checkCancel() {
    if (_ride == ERideSt.trip || _ride == ERideSt.pay) {
      throw const BrainError('已经上车了，不能在这里取消。要改行程，去滴滴 App。', code: 'on_trip');
    }
    if (_ride == ERideSt.unknown) {
      throw const BrainError('滴滴还没回音，这里取消不了。去滴滴看看有没有这一单。', code: 'ride_unknown');
    }
  }

  /// 现在取消要不要付钱。按下去之前就要告诉他。
  String get cancelFee =>
      _ride == ERideSt.called || _ride == ERideSt.arrived ? _kMaybeFee : '司机接单以后再取消，可能要付钱。';

  Future<void> cancelRide() async {
    checkCancel();
    if (!_rideBusy) return;
    w.needNet();
    _hadDriver = _ride == ERideSt.called || _ride == ERideSt.arrived;
    w.cancel(_rideNext);
    await w.pause(kOverNet);
    _rideTo(ERideSt.cancelled);
  }

  /// 估了价、又不叫了。已经叫上的不归这里管：对话里那颗旧的「先不叫」不能把它抹掉。
  Future<void> dropRide() async {
    if (_rideBusy || _ride == ERideSt.pay) return;
    _stopRide();
    _drop(_rideId);
  }

  void _stopRide() {
    w.cancel(_rideNext);
    _rideNext = null;
    _ride = ERideSt.none;
    _hint(kDinnerId, null);
  }

  void _rideTo(ERideSt st) {
    w.cancel(_rideNext);
    _rideNext = null;
    _ride = st;
    final eta = fmtClock(w.now().add(const Duration(minutes: kRideMin)));
    final direct = w.connect.canOrder;
    const cancel = [TodayAction('cancel', '取消叫车')];
    // 说法和真的叫车（trip/ride_text.dart）一样。
    final (
      String title,
      List<String> lines,
      Level level,
      List<TodayAction> acts,
      String? hint,
    ) = switch (st) {
      ERideSt.estimate => (
        '$car · 约 ¥$fare',
        [
          '$_kGo · 约 $kRideMin 分钟 · 上车点 $_kFrom',
          direct ? '你确认后马上开始叫车，估价几分钟内有效。' : '要在手机滴滴里确认。确认前不会下单、不会产生费用。',
        ],
        Level.plain,
        [
          direct
              ? const TodayAction('order', '确认叫车', primary: true)
              : const TodayAction('open', '去手机滴滴确认', primary: true),
          TodayAction('lux', _lux ? '换成快车' : '换成专车'),
          const TodayAction('no', '先不叫'),
        ],
        null,
      ),
      ERideSt.expired => (
        '刚才的估价过期了',
        ['重新估了一次：$car约 ¥$fare，比刚才贵 ¥$_kFareUp。', '要你再确认一次，不会按旧价格下单。'],
        Level.warn,
        [
          direct
              ? const TodayAction('order', '按新价格叫车', primary: true)
              : const TodayAction('open', '去手机滴滴确认', primary: true),
          const TodayAction('no', '先不叫'),
        ],
        null,
      ),
      ERideSt.submit => ('正在下单', const [_kGo, '滴滴回话之前，不会再叫第二辆。'], Level.busy, cancel, '正在叫车'),
      ERideSt.match => ('正在叫车', ['$_kGo · $car 约 ¥$fare', '有司机接单，背夹会告诉你。'], Level.busy, cancel, '正在叫车'),
      ERideSt.called => (
        '司机已接单 · 3 分钟到',
        const ['$_kGo · $_kCar', '上车点 $_kFrom。$_kMaybeFee'],
        Level.ok,
        cancel,
        '已叫车 · 司机 3 分钟到',
      ),
      ERideSt.arrived => (
        '司机到了 · $_kFrom',
        const ['$_kGo · $_kCar', '上车点 $_kFrom。$_kMaybeFee'],
        Level.ok,
        cancel,
        '司机到了 · $_kFrom',
      ),
      ERideSt.trip => (
        '行程中 · $eta 到',
        const ['$_kGo · $_kCar'],
        Level.ok,
        const <TodayAction>[],
        '行程中 · $eta 到',
      ),
      ERideSt.pay => (
        '到了，去滴滴付款',
        const [_kGo, '付款在滴滴 App 里，背夹不碰钱。'],
        Level.warn,
        const [TodayAction('open', '打开滴滴', primary: true)],
        '到了',
      ),
      ERideSt.phone => (
        '等你在滴滴里点「呼叫」',
        const ['$_kGo · 目的地已经填好', '在滴滴里点「呼叫」才会叫车。'],
        Level.warn,
        const [TodayAction('open', '打开滴滴', primary: true), TodayAction('no', '不叫了')],
        '等你在滴滴里点「呼叫」',
      ),
      ERideSt.unknown => (
        '叫车结果没确认',
        const ['滴滴一直没回音，没有再叫一次，免得叫出两辆车。', '去滴滴看看有没有这一单。'],
        Level.bad,
        const [TodayAction('open', '打开滴滴', primary: true), TodayAction('check', '再查一次')],
        '叫车结果没确认',
      ),
      _ => (
        '这趟车取消了',
        [_kGo, _hadDriver ? '有没有取消费，以滴滴里写的为准。' : '没有司机接单，不用付钱。'],
        Level.plain,
        const <TodayAction>[],
        null,
      ),
    };
    _put(
      _Entry(
        TodayCard(
          id: _rideId,
          kind: TodayKind.ride,
          kicker: '打车 · 滴滴',
          title: title,
          lines: lines,
          level: level,
          at: w.now(),
          actions: acts,
        ),
        on: {
          'order': order,
          'cancel': cancelRide,
          'no': dropRide,
          'open': _openDidi,
          'lux': _switchCar,
          'check': _checkRide,
        },
      ),
    );
    _hint(kDinnerId, hint);
  }

  Future<void> _openDidi() async {
    w.say('这是演示', '真的用起来，这里会在手机上打开滴滴。');
    if (_ride == ERideSt.estimate || _ride == ERideSt.expired) return _rideTo(ERideSt.phone);
    if (_ride != ERideSt.pay) return;
    _put(
      _Entry(
        TodayCard(
          id: _rideId,
          kind: TodayKind.ride,
          kicker: '打车 · 滴滴',
          // 实付多少滴滴不告诉我们，不写数字（调研 02 第 6.2 节）。
          title: '到了 · 鹿港小镇',
          lines: const ['付没付款，以滴滴 App 里为准。'],
          at: w.now(),
        ),
      ),
    );
    _hint(kDinnerId, '到了');
    _ride = ERideSt.none;
  }

  /* ---------------- 比价 ---------------- */

  /// 说「帮我看看机票」时用：把那张卡重新放到最前面。
  Future<String> price() async {
    w.needNet();
    if (!w.connect.ok(ServiceId.tuniu) && !w.connect.ok(ServiceId.relay)) {
      throw const BrainError(
        '比价要先接上途牛，或者飞猪和同程。去「连接与授权」填一家。',
        fix: Fix.configure,
        arg: 'tuniu',
        code: 'no_shop',
      );
    }
    await w.pause(kSlow);
    final best = flightsOf(w).firstOrNull;
    if (best == null) {
      throw const BrainError('没查到直飞的航班。在偏好里关掉「只看直飞」，再查一次。', code: 'no_flight');
    }
    _picked = null;
    _pricedAt = w.now();
    w.agenda.flights = flightsOf(w).length;
    _tripOpen = true;
    _hint(kTripId, null);
    _putPrice();
    return '${best.name} ${best.time.substring(0, 5)} · ¥${best.price}';
  }

  void _putPrice() {
    final p = w.plan;
    final list = flightsOf(w);
    final got = list.where((f) => f.id == _picked).firstOrNull;
    if (got != null) {
      _put(
        _Entry(
          TodayCard(
            id: _priceId,
            kind: TodayKind.price,
            kicker: '比价 · 已在平台打开',
            title: '${got.name} ${got.no} · ¥${got.price}',
            lines: ['${got.time} · ${got.shop}', '还没下单。在平台页面订好后，行程会回到${p.tripDay}那条日程。'],
            at: w.now(),
            actions: [TodayAction('back', '回到${got.shop}')],
          ),
          on: {'back': () async => w.say('这是演示', '真的用起来，这里会回到${got.shop}的页面。')},
        ),
      );
      return;
    }
    if (list.isEmpty) return _drop(_priceId);
    final missing = {
      for (final f in _kFlights)
        if (w.online && !w.connect.ok(f.via)) f.shop,
    };
    _put(
      _Entry(
        TodayCard(
          id: _priceId,
          kind: TodayKind.price,
          kicker: '比价 · 要你定',
          title: '${p.tripDay}去上海 · ${list.length} 个方案',
          lines: [
            for (final f in list)
              '${f.name} ${f.no} · ${f.time} · ¥${f.price} · ${f.shop}${f.note.isEmpty ? '' : '（${f.note}）'}',
            if (missing.isNotEmpty) '${missing.join('、')}这次没查到，去「连接与授权」看一下。',
            '${fmtClock(_pricedAt)} 查的，价格以平台详情页为准。',
          ],
          at: _pricedAt,
          actions: [
            for (final f in list)
              TodayAction('pick:${f.id}', '${f.name} ¥${f.price}', primary: f == list.first),
            const TodayAction('no', '我自己订'),
          ],
        ),
        on: {
          for (final f in list) 'pick:${f.id}': () => _pick(f),
          'no': () async {
            _drop(_priceId);
            _hint(kTripId, '你自己订票');
          },
        },
      ),
    );
  }

  Future<void> _pick(DemoFlight f) async {
    w.needNet();
    await w.pause(kOverNet);
    _picked = f.id;
    _hint(kTripId, '${f.name} ${f.no} ¥${f.price} · 已在手机上打开${f.shop} · 还没出票');
    _putPrice();
    // 途牛没有单个航班的链接，只能打开首页（调研 02 第 6.2 节）。
    final how = f.via == ServiceId.tuniu ? '打开途牛，航班号已经复制好' : '在手机上打开${f.shop}的详情页';
    w.say('这是演示', '真的用起来，这里会$how。');
  }

  /* ---------------- 别的模块放进来的 ---------------- */

  /// 说法和真的一样（join/join_text.dart）。
  void putMeeting(CalEvent e) => _put(
    _Entry(
      TodayCard(
        id: 'cj-${e.id.substring(3)}',
        kind: TodayKind.meeting,
        kicker: '钉钉会议',
        title: '已在钉钉打开 · ${e.title}',
        lines: ['${fmtClock(e.start)} · ${e.organizer}发起 · ${e.people} 人', '进没进会，以钉钉里为准。'],
        level: Level.ok,
        at: w.now(),
        actions: const [TodayAction('join', '再打开一次')],
        route: '/today/event?id=${e.id}',
      ),
      on: {'join': () => w.agenda.join(e.id)},
    ),
  );

  /// 一场会的纪要出来了，或者待办处理掉几条以后，更新这张卡。
  void putMinutes(String recId) {
    final d = w.records.detail(recId).value;
    final id = 'mn-$recId';
    if (d == null || d.row.stage != RecStage.ready) return _drop(id);
    final left = [
      for (final t in d.todos)
        if (!t.added && !t.dropped) t.idx,
    ];
    _put(
      _Entry(
        TodayCard(
          id: id,
          kind: TodayKind.minutes,
          kicker: '纪要 · ${d.row.title}',
          title: left.isEmpty ? '三句话 · 待办都处理了' : '三句话 · ${left.length} 条待办',
          lines: d.lines,
          at: (d.row.start ?? w.now()).add(d.row.dur),
          actions: [if (left.isNotEmpty) TodayAction('accept', '${left.length} 条都记下', primary: true)],
          route: '/records/minutes?id=$recId',
        ),
        on: {'accept': () => w.records.acceptTodos(recId, left)},
      ),
    );
  }

  /// 只更新已经在页面上的那张，翻出很久以前的会时不往「今天」里加。
  void refreshMinutes(String recId) {
    if (_cards.containsKey('mn-$recId')) putMinutes(recId);
  }

  void dropRecord(String recId) {
    _drop('mn-$recId');
    _drop('cc-$recId');
  }

  /// [demo] 模拟出来的来电，标题上写明是演示。
  void putCall(String recId, String name, String number, DateTime at, String line, {bool demo = false}) =>
      _put(
        _Entry(
          TodayCard(
            id: 'cc-$recId',
            kind: TodayKind.call,
            kicker: '来电',
            title: '$name${demo ? '（演示）' : ''} · ${fmtClock(at)}',
            lines: [line, number],
            at: at,
            actions: const [TodayAction('dial', '回拨'), TodayAction('todo', '记个待办')],
            route: '/records/call?id=$recId',
          ),
          on: {
            'dial': () async => w.say('这是演示', '真的用起来，这里会打开拨号盘，不会直接拨出去。'),
            'todo': () async {
              w.todos.addFrom(
                TodoDraft('给$name回电话'),
                src: TodoSrc(type: ESrcType.call, ref: 'call:$recId', who: name),
              );
              _drop('cc-$recId');
            },
          },
        ),
      );

  /// 到点的那条待办，改了什么这张卡就跟着变：做完、推迟、删掉就收起，撤销了再放回来。
  void follow(Todo t) {
    if (t.id != kDueTodo) return;
    final due = t.state == ETodoState.open && t.snoozeUntil == null && t.due == toSec(w.plan.due);
    due ? _putTodo(t) : _drop('rm-${t.id}');
  }

  /// 用户划掉过录音盘那张提醒。清出地方之前不再冒出来。
  bool _diskOff = false;

  /// 录音盘要不要提醒、怎么说，都听真模块的（files/words.dart）；null = 没什么好提醒的。
  void disk(({String title, String line, Level level})? n) {
    if (n == null) {
      _diskOff = false;
      return _drop(kDiskCard);
    }
    if (_diskOff) return;
    _put(
      _Entry(
        TodayCard(
          id: kDiskCard,
          kind: TodayKind.notice,
          kicker: '存储',
          title: n.title,
          lines: [n.line],
          level: n.level,
          at: _cards[kDiskCard]?.card.at ?? w.now(),
          route: kStorageRoute,
        ),
      ),
    );
  }

  void dropPeer(String peerId) => _drop('bg-$peerId');

  void _putTodo(Todo t) => _put(
    _Entry(
      TodayCard(
        id: 'rm-${t.id}',
        kind: TodayKind.todo,
        kicker: '待办 · 到点了',
        title: t.title,
        lines: [if ((t.note ?? '').isNotEmpty) t.note!],
        at: w.plan.due,
        actions: const [TodayAction('done', '做完了', primary: true), TodayAction('later', '一小时后再说')],
        route: '/records/todo?id=${t.id}',
      ),
      on: {'done': () => w.todos.setDone(t.id, true), 'later': () => w.todos.later(t.id, TodoLater.hour)},
    ),
  );
}

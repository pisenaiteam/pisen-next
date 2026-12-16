/// 叫车、比价的测试台：一部手机（可以被杀掉重开）、一台背夹、外面几家服务。
/// 叫车、比价、办事三个模块是真的，其余是假的；[Rig.cards] 为真时推送卡和「今天」也换成真的。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/act/act.dart';
import 'package:pn_brain/src/cards/cards.dart';
import 'package:pn_brain/src/plan/rules.dart' show isRealPlace;
import 'package:pn_brain/src/trip/price.dart';
import 'package:pn_brain/src/trip/ride.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import '../cards/sim_clip.dart';
import 'clip.dart';
import 'proto_check.dart';
import 'shops.dart';

Uint8List utf8Bytes(String s) => utf8.encode(s);

/// 2026-11-26 是周四。
final DateTime t0 = DateTime(2026, 11, 26, 14);

const luyang = Place('鹿港小镇（福田店）', 22.6000, 114.1100, address: '福田路 8 号', city: '深圳');
const cafe = Place('楼下咖啡馆', 22.5450, 114.0550, address: '科苑路 1 号', city: '深圳');
const sbA = Place('星巴克（科苑店）', 22.5600, 114.1000, address: '科苑路 15 号', city: '深圳');
const sbB = Place('星巴克（海岸城店）', 22.5900, 114.0000, address: '文心五路 33 号', city: '深圳');
const sbC = Place('星巴克（万象城店）', 22.6200, 114.1300, address: '宝安南路 1881 号', city: '深圳');
const hongqiao = Place('虹桥站', 31.1940, 121.3200, address: '申贵路 1500 号', city: '上海');
const office = Place('科兴科学园', 22.5400, 114.0500, city: '深圳');
const home = Place('龙华家园', 22.6500, 114.0300, city: '深圳');

/// 周二上午 10 点。周五在上海有个会。
final tue = when('11-24 10:00');

/// 周五的航班，三家各有各的。
List<Shop> three() => [
  Shop('途牛', [
    flight('途牛', 'MU5331', '11-27 07:50', '11-27 09:55', 620),
    flight('途牛', 'CZ3525', '11-27 08:30', '11-27 10:45', 700, airline: '南方航空'),
    flight('途牛', 'MU2158', '11-26 19:30', '11-26 21:40', 540),
  ]),
  Shop('飞猪', [
    flight('飞猪', 'MU5331', '11-27 07:50', '11-27 09:55', 600, link: 'https://www.fliggy.com/f/MU5331'),
    flight('飞猪', 'HO1888', '11-27 07:00', '11-27 11:50', 430, direct: false, airline: '吉祥航空'),
  ]),
  Shop('同程', [flight('同程', 'CA1806', '11-27 09:00', '11-27 11:20', 880)]),
];

DayEvent meet(String at, {String id = 'ev-1', String place = '上海虹桥站', String title = '和陈总见面'}) =>
    event(id, at, place: place, title: title);

/// [at] 写「11-26 16:00」。
DateTime when(String at) => DateTime.parse('2026-$at:00');

DayEvent event(
  String id,
  String at, {
  String title = '和张总吃饭',
  String place = '鹿港小镇（福田店）',
  int minutes = 60,
  bool allDay = false,
  Reply reply = Reply.none,
  bool cancelled = false,
  String source = 'dingtalk',
  Uri? join,
}) {
  final start = when(at);
  return DayEvent(
    id,
    CalEvent(
      id: 'raw-$id',
      source: source,
      title: title,
      start: start,
      end: allDay ? start.add(const Duration(days: 1)) : start.add(Duration(minutes: minutes)),
      allDay: allDay,
      place: place,
      myReply: reply,
      cancelled: cancelled,
      joinUrl: join,
    ),
    canRide: !cancelled && reply != Reply.declined && isRealPlace(place),
  );
}

void tripTest(String name, void Function(FakeAsync t) body) => test(name, () {
  protoErrors.clear();
  _rigs.clear();
  fakeAsync(body);
  for (final c in _rigs.expand((r) => r.clip.held?.slots.values ?? const <PushCard>[])) {
    checkType('card', c.toJson());
  }
  expect(protoErrors, isEmpty, reason: '发给背夹的东西不合协议');
  _rigs.forEach(_checkWords);
});

/// 这条测试里开过的几份 App。
final _rigs = <Rig>[];

/// 不许用的词（调研 01 第 0.4 节的换词表），和拼坏了的句子。
final _bad = RegExp(r'小光|工牌|约车|圆键|长条键|首页|首屏|null|Instance of|Exception|[。，：]{2}|。」|「」|· ·|^ ?·|· ?$|¥¥|¥$');

/// 锁着屏也看得见的地方不许写的：去哪、从哪走、和谁、电话。
const _secret = ['鹿港小镇', '星巴克', '虹桥', '科兴', '龙华', '咖啡馆', '上海', '王师傅', '13800138000'];

/// 每条测试结束时顺带查一遍：话有没有说坏；通知不带去哪、和谁见面；埋点只有编号和原因名。
void _checkWords(Rig r) {
  final w = r.w;
  final cards = [...w.cards.cards.values, ...?r.clip.held?.slots.values];
  final today = [...w.today.cards.values, ...?r.cardsModule?.today.cards.value];
  final said = [
    for (final n in w.host.notes) ...[n.title, n.body],
    for (final s in w.talk.said) ...[s.head, s.text],
    for (final a in r.clip.acts) ...[a.title, a.text, a.yes?.label, a.no?.label],
    for (final x in r.clip.rides) ...[x.note, x.err],
    for (final p in r.clip.prices) ...[p.title, p.note, for (final f in p.items) f.why],
    for (final c in cards) ...[c.pill, c.title, c.body, c.facts, c.say, c.yes, c.no],
    for (final c in today) ...[c.kicker, c.title, ...c.lines, for (final a in c.actions) a.label],
    ...w.agenda.hints.values,
    for (final t in w.agenda.tracks.values.expand((l) => l)) ...[t.title, t.hint],
  ];
  for (final s in said.nonNulls) {
    expect(_bad.hasMatch(s), isFalse, reason: '这句话不对：$s');
  }
  for (final n in w.host.notes) {
    for (final s in [..._secret, for (final e in w.agenda.events.value) e.raw.title]) {
      if (s.isNotEmpty) expect('${n.title}${n.body}', isNot(contains(s)), reason: '通知锁着屏也看得见');
    }
  }
  for (final s in w.trace.steps) {
    expect(s.s ?? '', matches(RegExp(r'^[0-9A-Za-z_:.-]{0,40}$')), reason: '${s.step} 只许带编号和原因名');
  }
}

class Rig {
  /// [bare] = 什么服务都没接。
  Rig(
    this.t, {
    DateTime? at,
    bool up = true,
    bool bare = false,
    this.cards = false,
    this.shops = const [],
    Prefs? prefs,
    void Function(Rig r)? before,
  }) : amap = Amap([luyang, cafe, sbA, sbB, sbC, hongqiao]),
       clip = Clip(),
       _hooked = !bare {
    didi = Didi(amap, () => w.now());
    _boot(at ?? t0, const {}, prefs ?? const Prefs(homeCity: '深圳', office: office), before);
    if (up) this.up();
  }

  Rig._again(Rig old, void Function(Rig r)? before)
    : t = old.t,
      cards = old.cards,
      amap = old.amap,
      clip = old.clip,
      shops = old.shops,
      _hooked = old._hooked {
    didi = old.didi;
    _boot(old.w.now(), old.w.store.files, old.w.k.prefs.value, (r) {
      r.w.agenda.events.value = old.w.agenda.events.value;
      r.w.bus.settings.value = old.w.bus.settings.value;
      r.w.host
        ..front = old.w.host.front
        ..place = old.w.host.place;
      before?.call(r);
    });
  }

  void _boot(DateTime at, Map<String, Uint8List> files, Prefs prefs, void Function(Rig r)? before) {
    w = FakeWorld(at: at, real: {'ride', 'price', 'acts', if (cards) 'cards', if (cards) 'today'});
    _rigs.add(this);
    files.forEach((name, b) => w.store.files[name] = b);
    w.k.prefs.value = prefs;
    if (_hooked) hook();
    if (cards) clip.held = SimClip(w, from: clip.held);
    clip.attach(w);
    acts = ActModule(w.k);
    w.k.acts = acts;
    ride = RideModule(w.k);
    w.k.ride = ride;
    price = PriceModule(w.k);
    w.k.price = price;
    if (cards) {
      final m = cardsModule = CardsModule(w.k);
      w.k.cards = m;
      w.k.today = m.today;
      m.start();
    }
    before?.call(this);
    acts.start();
    ride.start();
    price.start();
    settle();
  }

  final FakeAsync t;
  final bool cards;
  final Amap amap;
  final Clip clip;
  late Didi didi;

  /// 卖机票的几家。
  List<Shop> shops;
  final bool _hooked;
  final _wire = Wire();

  late final FakeWorld w;
  late final ActModule acts;
  late final RideModule ride;
  late final PriceModule price;
  CardsModule? cardsModule;

  /// 接上高德、滴滴、几家卖票的。
  void hook() => w.hub
    ..map = amap.on(_wire)
    ..ride = didi.on(_wire)
    ..flights = [for (final s in shops) s.on(_wire)];

  void settle([Duration d = const Duration(milliseconds: 60)]) => t.elapse(d);
  void pass({int days = 0, int hours = 0, int min = 0, int sec = 0}) =>
      t.elapse(Duration(days: days, hours: hours, minutes: min, seconds: sec));

  /// 快进到 [at]，「11-26 16:00」。
  void till(String at) => t.elapse(when(at).difference(w.now()));

  void up() {
    w.bus.up();
    settle();
    clip.session(true);
    // 断线时按过的，等 App 对完账再倒出来。
    if (clip.held case final h?) unawaited(h.flush());
    settle();
  }

  void down() {
    w.bus.down();
    clip.session(false);
    settle();
  }

  /// App 被系统杀掉，过 [gap] 又打开。盘上的还在，内存里的没了，没回来的请求再也回不来；滴滴、高德、背夹还是原来的。
  Rig killed({Duration gap = const Duration(seconds: 5), bool up = true, void Function(Rig r)? before}) {
    _wire.dead = true;
    down();
    t.elapse(gap);
    final r = Rig._again(this, before);
    if (up) r.up();
    return r;
  }

  void day(List<DayEvent> events) {
    w.agenda.events.value = events;
    settle();
  }

  /// 手机切到后台、回到前台。
  void front(bool on) {
    w.host
      ..front = on
      ..frontC.add(on);
    settle();
  }

  /* ---------- 在背夹上按 ---------- */

  /// 从推送卡上点「叫车」，等估好价，再看上一秒（价格刚换时按键不算）。
  void ask({String card = 'cr-1', String event = 'ev-1'}) {
    clip.ride.show(card: card, event: event);
    pass(sec: 1);
  }

  /// 弹层上点一颗条件。
  void chip(String key) {
    clip.ride.chip(key);
    pass(sec: 1);
  }

  /// 左键。
  void press() {
    clip.ride.left();
    settle();
  }

  /// 估价、确认，车叫上。
  void hail() {
    ask();
    press();
  }

  /// 从推送卡上点「看 3 个方案」。
  void compare({String card = 'cp-1', String event = 'ev-1'}) {
    clip.price.show(card: card, event: event);
    pass(sec: 1);
  }

  /// 选一班；不给就是左键选推荐的。
  void choose([String? no]) {
    final p = clip.price;
    p.choose(no == null ? null : p.p!.items.firstWhere((f) => f.no == no));
    settle();
  }

  /* ---------- 看 ---------- */

  /// 盘上记着的这一单。
  Map<String, dynamic>? get job => file('ride.json')['cur'] as Map<String, dynamic>?;

  /// 盘上记着的那几趟机票。
  List<Map<String, dynamic>> get trips => [
    for (final t in file('price.json')['trips'] as List<dynamic>? ?? const []) t as Map<String, dynamic>,
  ];

  /// 几家一共被查了几次。
  int get asked => shops.fold(0, (n, s) => n + s.asked);

  /// 背夹收到的状态，按先后。
  List<String> get rides => [for (final x in clip.rides) x.st.wire];

  List<PushCard> get shown => w.cards.cards.values.toList();

  /// 那张推送卡，顺手按协议查一遍。
  PushCard card(String id) {
    final c = w.cards.cards[id]!;
    checkType('card', c.toJson());
    return c;
  }

  /// 背夹上的推送卡，[cards] 为真时才有。
  SimClip get held => clip.held!;

  TodayCard today(String id) =>
      cards ? cardsModule!.today.cards.value.firstWhere((c) => c.id == id) : w.today.cards[id]!;
  Iterable<String> keys(String id) => today(id).actions.map((a) => a.key);

  /// 在「今天」上点一颗按钮，返回页面会弹的那句；没出错是 null。
  String? tap(String id, String key) {
    String? why;
    (cards ? cardsModule!.today.run(id, key) : w.today.tap(id, key)).onError<BrainError>((e, _) {
      why = e.text;
    });
    settle();
    return why;
  }

  Map<String, dynamic> file(String name) {
    final b = w.store.files[name];
    return b == null ? const {} : jsonDecode(utf8.decode(b)) as Map<String, dynamic>;
  }

  /// 埋点：步骤名，出错的前面带「!」。
  List<String> get steps => [for (final s in w.trace.steps) '${s.ok ? '' : '!'}${s.step}'];
  List<String> stepsOf(String part) => steps.where((s) => s.contains(part)).toList();

  /// 对话里说过的，「标题｜正文」。
  List<String> get said => [for (final s in w.talk.said) '${s.head}｜${s.text}'];

  /// 弹过的通知，「标题｜正文」。
  List<String> get notes => [for (final n in w.host.notes) '${n.title}｜${n.body}'];
}

/// 等一个结果。时间自己走，出错返回 [BrainError]。
Object? wait(Rig r, Future<Object?> f, [Duration most = const Duration(minutes: 2)]) {
  Object? got = #none;
  f.then((v) => got = v, onError: (Object e) => got = e);
  for (var d = Duration.zero; got == #none && d < most; d += const Duration(milliseconds: 250)) {
    r.t.elapse(const Duration(milliseconds: 250));
  }
  if (got == #none) fail('等了 $most 还没有结果');
  return got;
}

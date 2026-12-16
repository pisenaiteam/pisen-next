/// 说话模块测试共用：装好真说话模块的假世界，三场日程、三条待办，和一个照 docs/07 第 6 节按键的用户。
library;

import 'dart:async';
import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/act/act.dart' show kAskFirst;
import 'package:pn_brain/src/voice/intent.dart';
import 'package:pn_brain/src/voice/voice_module.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

/// 2026-11-26 是周四。和 FakeWorld 的开始时间一样。
final kNow = DateTime(2026, 11, 26, 14);

DayEvent event(
  String id,
  String title,
  DateTime start, {
  int minutes = 60,
  String place = '',
  String source = 'dingtalk',
  Reply reply = Reply.none,
  bool canJoin = false,
  bool cancelled = false,
  bool allDay = false,
  String hint = '',
}) => DayEvent(
  id,
  CalEvent(
    id: 'x-$id',
    source: source,
    title: title,
    start: start,
    end: start.add(Duration(minutes: minutes)),
    place: place,
    myReply: reply,
    cancelled: cancelled,
    allDay: allDay,
  ),
  canJoin: canJoin,
  hint: hint,
);

List<DayEvent> someEvents() => [
  event('e1', '产品评审', DateTime(2026, 11, 26, 14, 30), canJoin: true),
  event('e2', '和王总吃饭', DateTime(2026, 11, 26, 18, 30), place: '海底捞科技园店', source: 'phone'),
  event('e3', '客户拜访', DateTime(2026, 11, 27, 10), place: '南山智园'),
];

Todo todo(String id, String title, {DateTime? due, ClipAction? action}) => Todo(
  id: id,
  title: title,
  due: due == null ? null : toSec(due),
  state: ETodoState.open,
  createdAt: toSec(kNow) - 3600,
  updatedAt: toSec(kNow) - 3600,
  action: action,
);

List<Todo> someTodos() => [
  todo('t1', '交产品评审报告', due: DateTime(2026, 11, 26, 17)),
  todo('t2', '给张三回电话'),
  todo('t3', '买牛奶'),
];

/// 规则表、时间表用的那一刻。
Scene scene({
  DateTime? now,
  DateTime? said,
  List<DayEvent>? events,
  List<Todo>? todos,
  String page = '',
  String card = '',
  String? eventId,
  String? todoId,
  String? callId,
  RideInfo? ride,
  bool asking = false,
  String topic = '',
}) => Scene(
  now: now ?? kNow,
  said: said,
  events: events ?? someEvents(),
  todos: todos ?? someTodos(),
  page: page,
  card: card,
  eventId: eventId,
  todoId: todoId,
  callId: callId,
  ride: ride,
  asking: asking,
  topic: topic,
);

/// 办事：和真的 act 模块一样，花钱、对外承诺的没带确认就拦下来反问，到不了办事的人那里。
class Acts extends FakeActs {
  @override
  Future<({EActSt st, String text})> run(
    ERun run, {
    String? cardId,
    String? ref,
    String? arg,
    List<String> chips = const [],
    bool confirmed = false,
  }) async {
    if (kAskFirst.contains(run) && !confirmed) {
      runs.add((run: run, cardId: cardId, ref: ref, arg: arg, chips: chips, confirmed: confirmed));
      return (st: EActSt.needConfirm, text: '司机已经接单的，滴滴可能会收取消费。');
    }
    return super.run(run, cardId: cardId, ref: ref, arg: arg, chips: chips, confirmed: confirmed);
  }
}

/// 记下叫车、比价到底带了什么。
class Trips extends FakeTrip {
  final rides = <({String? eventId, String? dest, String? product})>[];
  final prices = <({String? eventId, String? to, DateTime? day, bool? direct})>[];

  /// 估完价当前那一单变成什么样。每估一次换一个编号：ac-ride、ac-ride-2……空的 = 没估出来，手里还是原来那一单。
  RideInfo? after;
  Object? fail;

  @override
  Future<String> estimate({String? eventId, String? dest, DateTime? depart, String? product}) async {
    rides.add((eventId: eventId, dest: dest, product: product));
    await Future<void>.delayed(const Duration(milliseconds: 200));
    if (fail != null) throw fail!;
    if (after case final a?) {
      current = rides.length == 1 ? a : a.copyWith(actId: '${a.actId}-${rides.length}');
    }
    return answer;
  }

  @override
  Future<String> query({String? eventId, String? to, DateTime? day, bool? directOnly}) async {
    prices.add((eventId: eventId, to: to, day: day, direct: directOnly));
    if (fail != null) throw fail!;
    return '最便宜 ¥680。东航，明天 08:00 起飞，在背夹上能看 3 个方案。';
  }
}

/// 待办：记下每次加、改时给的整份内容，也能演办不成、办得慢。
class Todos extends FakeTodos {
  Todos(super.now) : _clock = now;
  final DateTime Function() _clock;
  final drafts = <TodoDraft>[];
  final edits = <(String, TodoDraft)>[];
  final laters = <(String, DateTime)>[];
  Object? fail;
  Duration took = Duration.zero;

  /// 加好了却一直不回话：App 正好在这时被杀。
  bool mute = false;

  Future<void> _wait() async {
    if (took > Duration.zero) await Future<void>.delayed(took);
    if (fail != null) throw fail!;
  }

  @override
  Future<Todo> add(TodoDraft d, {String? id, TodoSrc? src, ClipAction? action, String from = ''}) async {
    await _wait();
    drafts.add(d);
    final t = await super.add(d, id: id, src: src, action: action, from: from);
    _ring(t.id, d);
    if (mute) await Completer<void>().future;
    return byId(t.id)!;
  }

  /// 跟真的待办模块一样：没写提醒就到点提醒，只有日子的早上九点提醒，已经过了的不响。
  void _ring(String id, TodoDraft d) {
    final due = d.due, i = all.indexWhere((t) => t.id == id);
    final at = d.remindAt ?? (due != null && d.allDay ? DateTime(due.year, due.month, due.day, 9) : due);
    if (d.allDay) all[i] = all[i].copyWith(allDay: true);
    if (at != null && at.isAfter(_clock())) all[i] = all[i].copyWith(remindAt: toSec(at));
  }

  @override
  Future<void> edit(String id, TodoDraft d) async {
    await _wait();
    edits.add((id, d));
    await super.edit(id, d);
    _ring(id, d);
  }

  @override
  Future<void> later(String id, DateTime at) async {
    await _wait();
    laters.add((id, at));
    await super.later(id, at);
  }

  @override
  Future<void> remove(String id) async {
    await _wait();
    await super.remove(id);
  }
}

/// 记录：能演哪一步办不成。
class Records extends FakeRecords {
  Object? noteFail, stopFail, saveFail, removeFail;
  final started = <({String? title, String? eventId})>[];
  int stops = 0;

  @override
  Future<void> start({String? title, String? eventId}) {
    started.add((title: title, eventId: eventId));
    return super.start(title: title, eventId: eventId);
  }

  @override
  Future<void> stop() async {
    stops++;
    await super.stop();
    if (stopFail != null) throw stopFail!;
  }

  @override
  Future<void> note(String recId, Duration at, String text) async {
    if (noteFail != null) throw noteFail!;
    await super.note(recId, at, text);
  }

  @override
  Future<void> save(RecItem r, {String body = '', List<String> facts = const []}) async {
    if (saveFail != null) throw saveFail!;
    await super.save(r, body: body, facts: facts);
  }

  @override
  Future<void> remove(String id) async {
    if (removeFail != null) throw removeFail!;
    await super.remove(id);
  }
}

RideInfo ride(
  ERideSt st, {
  String actId = 'ac-ride',
  bool? direct,
  String dest = '虹桥机场',
  String? cancelFee,
}) => RideInfo(
  actId: actId,
  st: st,
  dest: dest,
  pickup: '公司南门',
  product: '快车',
  priceText: '约 ¥38',
  routeS: 2100,
  direct: direct,
  cancelFee: cancelFee,
  at: 0,
);

/// 背夹上开着的一张推送卡。
PushCard cardOf({ECardKind kind = ECardKind.info, String? ref, bool? lux}) => PushCard(
  id: 'cd-1',
  kind: kind,
  pri: 1,
  showAt: 0,
  expireAt: 0,
  pill: '',
  title: '该出发了',
  yes: '好',
  ref: ref,
  chips: lux == null ? null : [CardChip(key: 'lux', label: '换专车', sel: lux)],
  rev: 1,
);

/// 叫车卡的主人：只认换车型。
class CarOwner implements CardOwner {
  /// 听懂了的那几句。
  final words = <String>[];
  @override
  Future<CardEdit> onEdit(PushCard c, {String? chip, String? words}) async {
    if (words == '换专车' || words == '换快车') {
      this.words.add(words!);
      final lux = words == '换专车';
      return CardEdit(
        c.copyWith(
          chips: [CardChip(key: 'lux', label: '换专车', sel: lux)],
        ),
        lux ? '改成专车了，约 ¥72。' : '改成快车了，约 ¥38。',
      );
    }
    return const CardEdit(null, '没听懂要改什么，你可以说「换专车」。');
  }

  @override
  Future<void> onKey(PushCard c, PushCardAck a) async {}
}

class Rig {
  Rig(this.t, {Rig? from, void Function(Rig r)? before})
    : w = FakeWorld(at: from?.w.now(), real: {'talk', 'ride', 'price', 'todos', 'records', 'acts'}),
      trips = from?.trips ?? Trips() {
    todos = Todos(w.now);
    w.k
      ..ride = trips
      ..price = trips
      ..todos = todos
      ..records = records
      ..acts = acts;
    w.hub
      ..stt = stt
      ..ride = from == null ? FakeRide(w.now) : from.w.hub.ride
      ..flights = [FakeFlight('飞猪', const [])]
      ..calendar = FakeCalendar();
    if (from == null) {
      w.agenda.events.value = someEvents();
      todos.all.addAll(someTodos());
    } else {
      // App 重启：盘上的、别的模块自己存着的都还在，内存里的全没了。
      w.store.files.addAll(from.w.store.files);
      w.agenda.events.value = from.w.agenda.events.value;
      todos.all.addAll(from.todos.all);
      records
        ..live = from.records.live
        ..saved.addAll(from.records.saved);
      w.cards.cards.addAll(from.w.cards.cards);
      w.cards.owners.addAll(from.w.cards.owners);
      w.hub
        ..chat = from.w.hub.chat
        ..tts = from.w.hub.tts;
      w.k.prefs.value = from.w.k.prefs.value;
      w.bus.settings.value = from.w.bus.settings.value;
    }
    before?.call(this);
    m = VoiceModule(w.k);
    w.k.talk = m;
    w.k.modules.add(m);
    m.start();
    t.flushMicrotasks();
  }

  final FakeAsync t;
  final FakeWorld w;
  final Trips trips;
  late final Todos todos;
  final records = Records();
  final acts = Acts();
  final stt = FakeStt(['']);
  late final VoiceModule m;
  int _n = 0;

  DateTime get now => w.now();
  List<TalkEntry> get list => m.entries.value;
  TalkEntry get top => list.first;

  void up() {
    w.bus.up();
    t.elapse(const Duration(milliseconds: 50));
  }

  void down() {
    w.bus.down();
    t.flushMicrotasks();
  }

  /// App 被系统杀掉，过了 [after] 又打开：同一份存盘，别的都是新的。
  Rig restart({Duration after = Duration.zero, bool connect = true, void Function(Rig r)? before}) {
    check();
    m.stop();
    t.elapse(after);
    final r = Rig(t, from: this, before: before);
    if (connect) r.up();
    return r;
  }

  /* ---------- 背夹上的手 ---------- */

  /// 按住 AI 键。返回这句话的编号。
  String hold({
    String? req,
    EVoiceKind kind = EVoiceKind.ask,
    String? page,
    String? cardId,
    String? eventId,
    String? todoId,
    String? actId,
    String? callId,
    String? recId,
    int? recMs,
    int? at,
  }) {
    final id = req ?? 'rq-${++_n}';
    final ok = run(
      () => w.bus.push(
        PushAiBegin(
          reqId: id,
          stream: _stream(id),
          kind: kind,
          page: page,
          cardId: cardId,
          eventId: eventId,
          todoId: todoId,
          actId: actId,
          callId: callId,
          recId: recId,
          recMs: recMs,
          at: at ?? toSec(now),
        ),
      ),
    );
    if (!ok) throw StateError('ai_begin 没回确认');
    return id;
  }

  final _streams = <String, int>{};
  int _stream(String id) => _streams[id] ??= _streams.length + 1;

  /// 声音送完了。一包 60 毫秒。
  void voice(String id, {int packets = 30}) {
    w.bus.speak(_stream(id), packets: packets);
    t.flushMicrotasks();
  }

  void letGo(String id, {int ms = 1800, bool cancelled = false}) {
    w.bus.push(PushAiEnd(reqId: id, ms: ms, cancelled: cancelled));
    t.flushMicrotasks();
  }

  /// 按住说一句、松手，等到有结果。返回背夹最后收到的那条回话。
  AiPutReq say(
    String words, {
    EVoiceKind kind = EVoiceKind.ask,
    String? page,
    String? cardId,
    String? eventId,
    String? todoId,
    String? actId,
    String? callId,
    String? recId,
    int? recMs,
    int? at,
    Duration wait = const Duration(seconds: 4),
  }) {
    final id = hold(
      kind: kind,
      page: page,
      cardId: cardId,
      eventId: eventId,
      todoId: todoId,
      actId: actId,
      callId: callId,
      recId: recId,
      recMs: recMs,
      at: at,
    );
    hears(words);
    voice(id);
    letGo(id);
    t.elapse(wait);
    return puts(id).last;
  }

  /// 识别服务下一次听成什么。放异常就是出错。
  void hears(Object words) => stt.answers
    ..clear()
    ..add(words);

  /// 在背夹上按「撤销」。
  List<AiPutReq> undoOnClip(String id) {
    final had = puts(id).length;
    w.bus.push(PushAiUndo(reqId: id));
    t.elapse(const Duration(milliseconds: 200));
    return puts(id).skip(had).toList();
  }

  /// 背夹收到的、这句话的全部回话。
  List<AiPutReq> puts([String? id]) =>
      w.bus.sent<AiPutReq>().where((r) => id == null || r.reqId == id).toList();

  /// 背夹主页上的对话现在是什么样：照 talk_put 一条条盖上去。
  Map<String, TalkLine> get board => {
    for (final r in w.bus.sent<TalkPutReq>())
      for (final l in r.items) l.id: l,
  };

  Iterable<({String step, bool ok, ELayer? layer, int? a, int? b, int? c, String? s})> traces(String step) =>
      w.trace.steps.where((s) => s.step == step);

  /* ---------- 手机上的手 ---------- */

  /// 在手机上打字问一句，等到有结果。
  TalkEntry type(String words, {Duration wait = const Duration(seconds: 3)}) {
    final id = run(() => m.ask(words));
    t.elapse(wait);
    return list.firstWhere((e) => e.id == id);
  }

  TalkEntry entry(String id) => list.firstWhere((e) => e.id == id);

  /* ---------- 大模型 ---------- */

  late FakeChat chat = w.hub.chat as FakeChat;

  /// 大模型固定调用这几个工具。
  void calls(List<(String, Map<String, dynamic>)> tools) => thinks(
    (_) => ChatReply('', toolCalls: [for (final (i, c) in tools.indexed) ToolCall('c$i', c.$1, c.$2)]),
  );

  void thinks(ChatReply Function(ChatRequest r) f) => w.hub.chat = chat = FakeChat(f);

  /* ---------- 等 ---------- */

  /// 等一件事办完，把结果拿出来；出错原样抛。
  V run<V>(Future<V> Function() f) {
    V? v;
    Object? err;
    var done = false;
    () async {
      try {
        v = await f();
      } on Object catch (e) {
        err = e;
      }
      done = true;
    }();
    t.flushMicrotasks();
    for (var i = 0; i < 2000 && !done; i++) {
      t.elapse(const Duration(milliseconds: 5));
    }
    if (!done) throw StateError('没办完');
    if (err != null) throw err!;
    return v as V;
  }

  BrainError fail(Future<Object?> Function() f) {
    try {
      run(f);
    } on BrainError catch (e) {
      _clean([e.text]);
      return e;
    }
    throw StateError('应该报错，却成功了');
  }

  /* ---------- 存盘 ---------- */

  List<Map<String, dynamic>> get disk {
    final b = w.store.files['talk.json'];
    if (b == null) return const [];
    return ((jsonDecode(utf8.decode(b)) as Map<String, dynamic>)['items'] as List)
        .cast<Map<String, dynamic>>();
  }

  Map<String, dynamic> row(String id) => disk.firstWhere((r) => r['id'] == id);

  /* ---------- 每个场景跑完都过一遍 ---------- */

  /// 发给背夹的都在协议长度以内，给人看的没有不该出现的词，埋点里只有编号和原因名。
  void check() {
    for (final p in puts()) {
      _fits({p.say: 360, p.kicker: 48, p.head: 96, p.body: 360, p.err: 48});
      expect(p.btns?.length ?? 0, lessThanOrEqualTo(Lim.actsMax));
      _clean([p.kicker, p.head, p.body]);
      _buttons([...?p.btns, ?p.link]);
      if (p.phase == EAiPhase.fail) {
        expect(p.body ?? p.btns, isNotNull, reason: '没办成要说下一步怎么办：${p.head}');
      }
    }
    for (final q in w.bus.sent<TalkPutReq>()) {
      expect(q.items.length, inInclusiveRange(1, 8));
      for (final l in q.items) {
        _fits({l.id: Lim.idMax, l.text: 360, l.head: 96});
        _buttons([?l.link]);
        if (l.who != ETalkWho.me) _clean([l.text, l.head]);
      }
    }
    for (final e in list) {
      _clean([e.kicker, e.head, e.body, for (final b in e.buttons) b.label]);
    }
    _clean([w.k.banner.value?.title, w.k.banner.value?.text]);
    for (final t in w.trace.steps) {
      expect(t.s ?? '', matches(RegExp(r'^[0-9A-Za-z_.-]{0,40}$')), reason: '${t.step} 的 s 只能是编号或原因名');
    }
  }
}

void _fits(Map<String?, int> all) => all.forEach((s, max) {
  if (s != null) expect(utf8.encode(s).length, inInclusiveRange(1, max), reason: s);
});

void _buttons(List<ClipButton> all) {
  for (final b in all) {
    _fits({b.label: 24, b.arg: 64});
    _clean([b.label]);
  }
}

/// 换词表里的旧说法（docs/08 §12）、没法保证真的发生了的事、程序里的词。
final _banned = RegExp('小光|工牌|约车|代接|首屏|首页|圆键|长条键|飞书|已入会|已付款|null|Exception|Error|Instance of');

void _clean(Iterable<String?> shown) {
  for (final s in shown.nonNulls) {
    expect(_banned.firstMatch(s)?[0], isNull, reason: s);
  }
}

/// 装好、连上背夹，在假时间里跑一段。
void rig(void Function(Rig r) body, {void Function(Rig r)? before, bool connect = true}) => fakeAsync((t) {
  final r = Rig(t, before: before);
  if (connect) r.up();
  body(r);
  r.check();
});

ServiceException svcErr(
  ServiceErr kind,
  String text, {
  ServiceId who = ServiceId.llm,
  bool maybeDone = false,
}) => ServiceException(who, kind, text, maybeDone: maybeDone);

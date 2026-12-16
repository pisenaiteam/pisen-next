/// 待办测试共用：装好真待办模块的假世界，加一台照 docs/02 第 11 节行事的假背夹。
library;

import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/todo/todo.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

int sec(DateTime t) => toSec(t);

/// 背夹上的待办：有一份副本、一个版本号、一个发件箱。收到一半的整份不换上；自己改过还没送出去的不被盖掉。
class ClipModel {
  Map<String, Todo> have = {};
  int rev = 0;
  final outbox = <PushTodoOp>[];
  Map<String, Todo>? _stage;
  int _n = 0;

  /// 整份收到一半时，有哪几条自己的改动刚被手机确认：这一轮里的那份可能还没带上它。
  final _fresh = <String>{};
  Set<String> get _dirty => {for (final o in outbox) o.todo.id, ..._fresh};

  void acked(PushTodoOp op) {
    outbox.remove(op);
    if (_stage != null) _fresh.add(op.todo.id);
  }

  TodoSyncRsp sync(TodoSyncReq r) {
    if (r.full && r.first) {
      _stage = {};
      _fresh.clear();
    }
    final dirty = _dirty;
    if (r.full) {
      for (final t in r.items) {
        _stage![t.id] = t;
      }
      if (!r.more) {
        have = {
          for (final e in _stage!.entries)
            if (!dirty.contains(e.key)) e.key: e.value,
          for (final e in have.entries)
            if (dirty.contains(e.key)) e.key: e.value,
        };
        _stage = null;
      }
    } else {
      for (final id in r.del ?? const <String>[]) {
        if (!dirty.contains(id)) have.remove(id);
      }
      for (final t in r.items) {
        if (!dirty.contains(t.id)) have[t.id] = t;
      }
    }
    if (!r.more) {
      rev = r.rev;
      _fresh.clear();
    }
    return TodoSyncRsp(rev: rev, n: have.length);
  }

  TodoPullRsp pull(TodoPullReq r) {
    final all = have.values.toList()..sort((a, b) => a.id.compareTo(b.id));
    final from = r.cursor == null ? 0 : all.indexWhere((t) => t.id.compareTo(r.cursor!) > 0);
    final page = from < 0 ? <Todo>[] : all.skip(from).take(r.limit).toList();
    final more = page.isNotEmpty && page.last.id != all.last.id;
    return TodoPullRsp(items: page, next: more ? page.last.id : null);
  }

  /// 用户在背夹上改了一条，进发件箱。
  PushTodoOp edit(Todo t, String what) {
    t.state == ETodoState.deleted ? have.remove(t.id) : have[t.id] = t;
    final op = PushTodoOp(opId: 'op-${++_n}', todo: t, what: what);
    outbox.add(op);
    return op;
  }

  PushState state() => fakeState(revs: ClipRevs(cal: 0, todo: rev, set: 0, badge: 0, call: 0));
}

class Rig {
  Rig(this.t, {DateTime? at, ClipModel? clip, Rig? from, Prefs? prefs})
    : w = FakeWorld(at: at ?? from?.w.now(), real: {'todos'}),
      clip = clip ?? from?.clip ?? ClipModel() {
    if (from != null) {
      w.store.files.addAll(from.w.store.files);
      w.hub.todos = from.w.hub.todos;
    }
    w.k.prefs.value = prefs ?? from?.w.k.prefs.value ?? const Prefs();
    m = TodoModule(w.k);
    w.k.todos = m;
    w.k.modules.add(m);
    w.bus.on_<TodoSyncReq>(this.clip.sync);
    w.bus.on_<TodoPullReq>(this.clip.pull);
    m.start();
    t.flushMicrotasks();
  }

  final FakeAsync t;
  final FakeWorld w;
  final ClipModel clip;
  late final TodoModule m;

  TodoApi get api => m.api;
  DateTime get now => w.now();

  /// App 被系统关掉又打开：同一份存盘，别的都是新的。
  Rig restart() {
    m.stop();
    t.flushMicrotasks();
    return Rig(t, from: this);
  }

  /// 背夹连上，跑完对账。
  void up() {
    w.bus.up(clip.state());
    t.elapse(const Duration(seconds: 2));
  }

  void down() {
    w.bus.down();
    t.flushMicrotasks();
  }

  /// 背夹把发件箱里的挨个推过来，收到应答的才拿掉。
  void flush({bool loseAck = false}) {
    for (final op in [...clip.outbox]) {
      if (run(() => w.bus.push(op)) && !loseAck) clip.acked(op);
    }
    t.elapse(const Duration(seconds: 2));
  }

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
    for (var i = 0; i < 400 && !done; i++) {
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
      return e;
    }
    throw StateError('应该报错，却成功了');
  }

  String add(
    String title, {
    DateTime? due,
    bool allDay = false,
    DateTime? remindAt,
    String note = '',
    bool important = false,
    ERepeat repeat = ERepeat.none,
  }) => run(
    () => api.add(
      TodoDraft(
        title,
        due: due,
        allDay: allDay,
        remindAt: remindAt,
        note: note,
        important: important,
        repeat: repeat,
      ),
    ),
  );

  TodoItem item(String id) => api.items.value.firstWhere((i) => i.todo.id == id);
  List<String> get titles => [for (final i in api.items.value) i.todo.title];

  List<TodoSyncReq> get syncs => w.bus.sent<TodoSyncReq>().toList();
  Iterable<({String step, bool ok, ELayer? layer, int? a, int? b, int? c, String? s})> traces(String step) =>
      w.trace.steps.where((s) => s.step == step);

  /// 存盘里的原样。
  Map<String, dynamic> get disk =>
      jsonDecode(utf8.decode(w.store.files['todo.json']!)) as Map<String, dynamic>;
  Map<String, dynamic> row(String id) =>
      (disk['rows'] as List).cast<Map<String, dynamic>>().firstWhere((r) => (r['t'] as Map)['id'] == id);
}

/// 钉钉那边的待办，比公用的假件多会几样：记下每次新建带了什么、没等到回话、查的时候报错。
class Ding implements RemoteTodoService {
  final items = <String, RemoteTodo>{};
  final made = <({String title, DateTime? due, int priority})>[];
  final ticks = <(String, bool)>[];
  int lists = 0, _n = 0;

  /// 每种操作下一次（们）抛什么；空了就正常。
  final failCreate = <ServiceException>[], failTick = <ServiceException>[], failList = <ServiceException>[];

  /// 建成了，但回话丢了。
  bool loseReply = false;

  /// 清单里额外塞多少条别的。
  int others = 0;

  @override
  Future<String> create(String title, {DateTime? due, int priority = 20}) async {
    await Future<void>.delayed(const Duration(milliseconds: 100));
    if (failCreate.isNotEmpty) throw failCreate.removeAt(0);
    made.add((title: title, due: due, priority: priority));
    final id = 'rt${++_n}';
    items[id] = RemoteTodo(id, title, due: due);
    if (loseReply) {
      loseReply = false;
      throw const ServiceException(ServiceId.dingtalk, ServiceErr.timeout, '钉钉没回话', maybeDone: true);
    }
    return id;
  }

  @override
  Future<void> setDone(String id, bool done) async {
    if (failTick.isNotEmpty) throw failTick.removeAt(0);
    ticks.add((id, done));
    tick(id, done);
  }

  /// 有人在钉钉里勾了。
  void tick(String id, bool done) {
    final t = items[id]!;
    items[id] = RemoteTodo(id, t.title, due: t.due, done: done);
  }

  @override
  Future<List<RemoteTodo>> list({bool includeDone = false}) async {
    lists++;
    if (failList.isNotEmpty) throw failList.removeAt(0);
    return [
      for (final t in items.values)
        if (includeDone || !t.done) t,
      for (var i = 0; i < others; i++) RemoteTodo('x$i', '别的 $i'),
    ];
  }
}

ServiceException svcErr(ServiceErr e, [String text = '钉钉没办成']) =>
    ServiceException(ServiceId.dingtalk, e, text);

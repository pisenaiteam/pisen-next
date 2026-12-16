/// 演示的待办：十几条，勾、改、推迟、删都真的变；10 秒内能撤销。
/// 改哪些字段、推迟到几点、下一次是哪天、出处去哪一页，直接用待办模块的纯函数（todo/fields.dart、
/// todo/merge.dart），和真的一样。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import '../todo/fields.dart';
import '../todo/merge.dart' show nextTodo;
import 'agenda.dart';
import 'records_data.dart';
import 'world.dart';

/// 刚刚到点的那一条，「今天」里有它的卡。
const String kDueTodo = 'td-mia';

/// 撤销留多久（api.dart 写的 10 秒）。
const Duration _kUndo = Duration(seconds: 10);

/// 「最近删除」留几天（api.dart）。
const Duration _kKeepDeleted = Duration(days: 30);

/// 连着时，一条改动多久到背夹（events.json 的 todo 链：约 500 毫秒）。
const int _kToClipMs = 500;

/// 写进钉钉要走网络，比到背夹慢，也好看清「正在写」是什么样。
const int _kToDingMs = 1200;

/// [from] 是加的时候说的来源；空的按 [Todo.src] 推。
typedef _Row = ({Todo t, String from, bool onClip});

/// 钉钉上那一份是什么样。
typedef _There = ({String title, int? due, bool done});

final class DemoTodos implements TodoApi {
  DemoTodos(this.w) {
    if (w.seeded) {
      for (final r in _seed()) {
        _all[r.t.id] = r;
        // 这一条当时没写进钉钉，别的都写过了。
        if (r.t.id != _kNotInDing) _atDing[r.t.id] = _there(r.t);
      }
      _syncedAt = w.clip.connected ? w.now() : w.now().subtract(kLastSeen);
    }
    publish();
  }

  static const String _kNotInDing = 'td-old1';

  final DemoWorld w;
  final _all = <String, _Row>{};
  final _atDing = <String, _There>{};
  DateTime? _syncedAt;
  Timer? _toClip;
  Timer? _toDing;

  /// 撤销要还原的：编号 → 改之前的样子，null 是那时候还没有这一条。
  Map<String, _Row?>? _undo;
  Timer? _undoOff;

  @override
  final Cell<List<TodoItem>> items = Cell(const []);
  @override
  final Cell<List<TodoItem>> deleted = Cell(const []);
  @override
  final Cell<TodoSync> sync = Cell(const TodoSync());

  List<_Row> _seed() {
    final p = w.plan;
    final now = p.now;
    final rec = w.records.talkedId;
    var n = 0;
    _Row one(
      String id,
      String title, {
      DateTime? due,
      bool allDay = false,
      DateTime? done,
      DateTime? gone,
      String note = '',
      bool important = false,
      ERepeat repeat = ERepeat.none,
      ESrcType src = ESrcType.manual,
      String? ref,
      String from = '',
    }) {
      var t = newTodo(
        TodoDraft(title, note: note, due: due, allDay: allDay, important: important, repeat: repeat),
        (done ?? now).subtract(Duration(hours: 20 + 3 * n++)),
        id: id,
        src: TodoSrc(type: src, ref: ref),
      );
      if (done != null) t = withState(t, ETodoState.done, toSec(done));
      if (gone != null) t = withState(t, ETodoState.deleted, toSec(gone));
      return (t: t, from: from, onClip: true);
    }

    return [
      one('td-overdue', '整理样机问题清单', due: p.at(-1, 18), note: '张工列了 7 条，合并成一页'),
      one(
        kDueTodo,
        '给 Mia 回结构件排期',
        due: p.due,
        note: '供应商说外壳要顺延到${p.tripDay}，问能不能接受',
        src: ESrcType.dingtalk,
      ),
      one('td-bom', '确认物料清单', due: p.soon(16), note: '李娜在等这份清单', important: true, src: ESrcType.voice),
      one('td-fast', '答复结构件要不要加急', due: p.soon(18), note: '加急要多 8%', src: ESrcType.dingtalk),
      one(
        'td-contract',
        '把合同和样机装进包里，去上海要带',
        due: DateTime(p.trip.year, p.trip.month, p.trip.day - 1, 21),
        important: true,
        src: ESrcType.calendar,
        ref: 'cal:$kTripId',
      ),
      one(
        'mt-${rec.substring(1)}-3',
        '方案发给李娜',
        due: DateTime(p.trip.year, p.trip.month, p.trip.day, 15),
        src: ESrcType.minutes,
        ref: 'meeting:$rec',
        from: kTalkedTitle,
      ),
      one('td-plant', '给绿植浇水', due: p.at(2, 10), repeat: ERepeat.weekly),
      one('td-quote', '续签云帆包装的报价', due: p.at(4, 12), note: '有效期到月底'),
      one('td-expense', '交这个月的报销', due: p.at(6, 0), allDay: true),
      one('td-gift', '给妈妈挑生日礼物'),
      one('td-long', '把三家外壳供应商的报价、打样周期、最小起订量和上次抽检的不良率整理成一张表，发到项目群里让大家先看一遍', note: '字很长的待办，看看会不会挤在一起'),
      one('td-photo', '把样机照片发给李娜', due: p.ago(11), done: p.ago(11, 12), src: ESrcType.voice),
      one('td-moq', '回复供应商起订量', due: p.at(-1, 12), done: p.at(-1, 11, 40)),
      one(_kNotInDing, '打印报名表', gone: p.ago(10, 45)),
      one('td-old2', '问一下会议室的投屏器', done: p.at(-3, 15), gone: p.at(-2, 9, 20), src: ESrcType.voice),
      one('td-plan', '更新项目排期表', due: p.at(-2, 18), done: p.at(-2, 17, 5), src: ESrcType.dingtalk),
    ];
  }

  /* ---------------- 钉钉那边 ---------------- */

  static _There _there(Todo t) => (title: t.title, due: t.due, done: t.doneAt != null);

  bool get _dingOn => w.prefs.value.value.todoWriter == TodoWriter.dingtalk;

  /// 列表上怎么写，说法和真的一样（todo/ding_sync.dart）。null = 和钉钉没关系。
  (Level, String)? _remote(Todo t) {
    final there = _atDing[t.id], done = t.state == ETodoState.done, gone = t.state == ETodoState.deleted;
    if (there != null) {
      if (gone) return (Level.plain, '钉钉里那条还在，要去钉钉里删');
      if (!_dingOn) return (Level.plain, '已写进钉钉，之后不再跟着变');
      if (there.done == done) {
        return there.title == t.title && there.due == t.due
            ? (Level.ok, '已写进钉钉')
            : (Level.plain, '已写进钉钉，后来改的没跟过去');
      }
    } else if (!_dingOn || done || gone) {
      return null;
    }
    if (!w.connect.filled(ServiceId.dingtalk)) return (Level.plain, '还没连钉钉，先留在手机里');
    if (!w.online) {
      return (
        Level.warn,
        there == null
            ? '还没写进钉钉'
            : done
            ? '钉钉那边还没勾上'
            : '钉钉那边还没改回来',
      );
    }
    if (!w.connect.ok(ServiceId.dingtalk)) return (Level.warn, '钉钉授权过期了，去「连接与授权」重新连上');
    return (Level.busy, there == null ? '正在写进钉钉' : '正在告诉钉钉');
  }

  /// 没写过去的写过去，勾了的那边也勾上。改过标题和时间的，钉钉没有地方改，真的也是这样。
  void _tellDing() => _toDing ??= w.after(ms(_kToDingMs), () {
    _toDing = null;
    for (final r in _all.values) {
      final t = r.t, there = _atDing[t.id];
      if (_remote(t)?.$1 != Level.busy) continue;
      _atDing[t.id] = there == null
          ? _there(t)
          : (title: there.title, due: there.due, done: t.state == ETodoState.done);
    }
    publish();
  });

  /* ---------------- 显示 ---------------- */

  TodoItem _item(_Row r) {
    final ding = _remote(r.t);
    return TodoItem(
      r.t,
      from: fromText(r.t.src, r.from),
      fromRoute: fromRoute(r.t.src),
      onClip: r.onClip,
      remote: ding == null ? null : TodoWriter.dingtalk,
      remoteLevel: ding?.$1 ?? Level.plain,
      remoteText: ding?.$2 ?? '',
    );
  }

  Iterable<_Row> _in(ETodoState s) => _all.values.where((r) => r.t.state == s);

  void publish() {
    final open = _in(ETodoState.open).toList()
      ..sort((a, b) {
        final c = whenOf(a.t).compareTo(whenOf(b.t));
        return c != 0 ? c : a.t.createdAt.compareTo(b.t.createdAt);
      });
    final done = _in(ETodoState.done).toList()..sort((a, b) => (b.t.doneAt ?? 0).compareTo(a.t.doneAt ?? 0));
    final since = toSec(w.now().subtract(_kKeepDeleted));
    final gone = _in(ETodoState.deleted).where((r) => r.t.updatedAt >= since).toList()
      ..sort((a, b) => b.t.updatedAt.compareTo(a.t.updatedAt));
    items.value = [...open.map(_item), ...done.map(_item)];
    deleted.value = [...gone.map(_item)];
    // 没有背夹时不说「还有几条没到背夹」，没有地方可到。
    final waiting = w.clip.bound ? _all.values.where((r) => !r.onClip).length : 0;
    if (sync.value.waiting != waiting || sync.value.at != _syncedAt) {
      sync.value = TodoSync(waiting: waiting, at: _syncedAt);
    }
    if (items.value.any((x) => x.remoteLevel == Level.busy)) _tellDing();
  }

  /* ---------------- 改 ---------------- */

  _Row _get(String id) {
    final r = _all[id];
    if (r == null || r.t.state == ETodoState.deleted) {
      throw const BrainError('这条待办已经不在了。', code: 'gone');
    }
    return r;
  }

  void _save(Todo t, {String? from}) {
    _all[t.id] = (t: t, from: from ?? _all[t.id]?.from ?? '', onClip: false);
    publish();
    flush();
    w.today.follow(t);
  }

  /// 攒着的改动送到背夹。没连着就先留着，连上时再来一次。
  void flush() {
    if (!w.clip.connected) return;
    _toClip ??= w.after(ms(_kToClipMs), () {
      _toClip = null;
      if (!w.clip.connected) return;
      _all.updateAll((_, r) => (t: r.t, from: r.from, onClip: true));
      _syncedAt = w.now();
      publish();
    });
  }

  void _keepUndo(Map<String, _Row?> before) {
    _undo = before;
    w.cancel(_undoOff);
    _undoOff = w.after(_kUndo, () => _undo = null);
  }

  void _checkRoom() {
    if (_in(ETodoState.open).length < Lim.todosMax) return;
    throw const BrainError('没做完的待办已经有 ${Lim.todosMax} 条，放不下了。先做完或删掉几条，再加新的。', code: 'full');
  }

  @override
  Future<String> add(TodoDraft d) async {
    checkDraft(d, w.now());
    return addFrom(d);
  }

  var _n = 0;

  /// [id] 空 = 手机上新建的。同一件事加两次只算一次。
  String addFrom(TodoDraft d, {String? id, TodoSrc? src, String from = ''}) {
    checkTitle(d.title);
    final t = newTodo(d, w.now(), id: id ?? 'td-new${++_n}', src: src);
    final old =
        _all[t.id] ??
        _all.values
            .where((r) => src?.ref != null && r.t.src?.ref == src!.ref && r.t.title == t.title)
            .firstOrNull;
    if (old != null && old.t.state != ETodoState.deleted) return old.t.id;
    _checkRoom();
    _save(t, from: from);
    return t.id;
  }

  @override
  Future<void> edit(String id, TodoDraft d) async {
    final t = _get(id).t;
    checkDraft(d, w.now(), old: t);
    _save(editTodo(t, d, w.now()));
    // 又改过了，刚才那一步就算定了，不然撤销会把新改的也冲掉。
    if (_undo?.containsKey(id) ?? false) _undo = null;
  }

  @override
  Future<void> setDone(String id, bool done) async {
    final r = _get(id);
    if ((r.t.state == ETodoState.done) == done) return;
    // 刚勾上又点掉，就是撤销：顺手建的下一次也要一起收回。
    if (!done && (_undo?.containsKey(id) ?? false)) {
      await undo();
      return;
    }
    final at = w.now();
    if (!done) return _save(withState(r.t, ETodoState.open, toSec(at)));
    final next = nextTodo(r.t, toSec(at), at.timeZoneOffset.inMinutes);
    _keepUndo({id: r, if (next != null) next.id: _all[next.id]});
    _save(withState(r.t, ETodoState.done, toSec(at)));
    if (next != null) _save(next, from: r.from);
  }

  @override
  Future<void> later(String id, TodoLater how) async {
    final r = _get(id);
    if (r.t.state != ETodoState.open) throw const BrainError('这条已经做完了，不用推迟。', code: 'done');
    _keepUndo({id: r});
    _save(snoozed(r.t, toSec(laterAt(how, w.now())), toSec(w.now())));
  }

  @override
  Future<void> remove(String id) async {
    final r = _all[id];
    if (r == null || r.t.state == ETodoState.deleted) return;
    _keepUndo({id: r});
    _save(withState(r.t, ETodoState.deleted, toSec(w.now())));
  }

  @override
  Future<bool> undo() async {
    final before = _undo;
    if (before == null) return false;
    _undo = null;
    w.cancel(_undoOff);
    before.forEach((id, r) {
      if (r == null) {
        _all.remove(id);
        _atDing.remove(id);
      } else {
        _save(r.t, from: r.from);
      }
    });
    publish();
    return true;
  }

  @override
  Future<void> restore(String id) async {
    final t = _all[id]?.t;
    if (t == null || t.state != ETodoState.deleted) {
      throw const BrainError('这条已经不在「最近删除」里了。', code: 'gone');
    }
    final done = t.doneAt != null;
    if (!done) _checkRoom();
    _save(withState(t, done ? ETodoState.done : ETodoState.open, toSec(w.now())));
  }

  /// 说话问待办时用：「还有 6 条没做，最近的是 16:00 确认物料清单」。
  String brief() {
    final open = [
      for (final t in items.value)
        if (t.todo.state == ETodoState.open) t.todo,
    ];
    if (open.isEmpty) return '都做完了。';
    final next = open.where((t) => (fromSecOrNull(t.due)?.isAfter(w.now()) ?? false)).firstOrNull;
    final head = '还有 ${open.length} 条没做';
    if (next == null) return '$head。';
    final due = fromSec(next.due!);
    return '$head，最近的是${fmtWhen(due, w.now(), allDay: next.allDay ?? false)}：${next.title}。';
  }

  void wipe() {
    _all.clear();
    _atDing.clear();
    _undo = null;
    _syncedAt = null;
    publish();
  }
}

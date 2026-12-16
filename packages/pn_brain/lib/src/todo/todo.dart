/// 待办主库（docs/08 第 8 节、docs/02 第 11 节）。主库在手机，背夹有一份副本，两边都能改。
///
/// merge.dart 合并规则；book.dart 存盘的样子；clip_sync.dart 送到背夹；ding_sync.dart 另存到钉钉；bell.dart 到点提醒。
/// 这里是入口：界面、别的模块、背夹三边来的改动，都先存盘再往下走。
library;

import 'dart:async';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show ServiceId;

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import '../voice/when.dart';
import 'bell.dart';
import 'book.dart';
import 'clip_sync.dart';
import 'db.dart';
import 'ding_sync.dart';
import 'fields.dart';
import 'merge.dart';

/// 撤销留多久（api.dart 的 TodoApi.undo）。
const Duration _kUndo = Duration(seconds: 10);

const Duration _kHour = Duration(hours: 1);

/// 来源那几个字最长多少字节，和日程标题一样。
const int _kFromBytes = 120;

const BrainError _gone = BrainError('这条待办已经不在了。', code: 'gone');
const BrainError _full = BrainError('没做完的待办已经有 ${Lim.todosMax} 条，放不下了。先做完或删掉几条，再加新的。', code: 'full');

/// 能撤的那一步。只在内存里：App 重启后 10 秒早过了。
final class _Undo {
  const _Undo(this.id, this.before, this.group, {this.next});
  final String id;
  final Todo before;
  final TodoGroup group;

  /// 做完重复待办时顺手建的下一次，撤销要一起收回。
  final String? next;
}

/// 给界面用的是 [api]：[TodoApi] 和 [TodoPort] 的 add、later 同名却不同样，一个类装不下两份。
class TodoModule extends BrainModule implements TodoPort, CardOwner {
  TodoModule(super.k) {
    _build();
  }

  late final TodoApi api = _Api(this);

  final _items = Cell<List<TodoItem>>(const []);
  final _deleted = Cell<List<TodoItem>>(const []);
  final _sync = Cell(const TodoSync());

  late TodoDb _db;
  late ClipSync _clip;
  late DingSync _ding;
  late Bell _bell;
  final _subs = <StreamSubscription<Object?>>[];

  _Undo? _undo;
  Timer? _undoOff;

  void _build({bool blank = false}) {
    _db = TodoDb(k, blank: blank)..onChange = _changed;
    _clip = ClipSync(k, _db);
    _ding = DingSync(k, _db, held: (id) => _undo?.id == id || _undo?.next == id);
    _bell = Bell(k, _db, act: _onToday);
  }

  @override
  Future<void> start() async {
    k.clip.on<PushTodoOp>(_onOp);
    k.clip.onReady(50, (revs) => _clip.onReady(revs));
    k.cards.own(ECardKind.todo, this);
    _subs.addAll([
      k.clip.ready.changes.listen((on) {
        if (!on) _clip.onLost();
        _bell.poke();
      }),
      k.prefs.changes.listen((_) {
        _publish();
        _ding.wake();
      }),
      k.hub.changes.listen((id) {
        if (id != ServiceId.dingtalk) return;
        _publish();
        _ding.wake();
      }),
      k.host.opener.foregroundChanges.listen((front) {
        if (!front) return;
        _read();
        _ding.wake();
        _bell.poke();
      }),
    ]);
    await _read();
    _changed();
  }

  /// 读不出来（手机重启后还没解锁过）就等用户打开 App 再读。这中间谁来存都会先读，读不到就存不了。
  Future<void> _read() => _db.load().onError<BrainError>((_, _) {});

  @override
  Future<void> stop() async {
    _halt();
    final subs = [..._subs];
    _subs.clear();
    for (final s in subs) {
      await s.cancel();
    }
  }

  void _halt({bool clear = false}) {
    _forget();
    _clip.onLost();
    _ding.stop();
    _bell.stop(clear: clear);
  }

  @override
  Future<void> unbound() async {
    _clip.onLost();
    await _db.write((b) => b.forgetClip());
  }

  @override
  Future<void> wipe() async {
    _halt(clear: true);
    await _db.close();
    // 手里还没办完的都拿着旧的那一套，写不进新的里面来。
    _build(blank: true);
    _changed();
  }

  void _changed() {
    _publish();
    _clip.poke();
    _ding.poke();
    _bell.poke();
  }

  void _publish() {
    final b = _db.book, now = toSec(k.now()), want = b.wanted(now);
    // 从没连过背夹、已经解绑的，没有「还没到背夹」这回事。
    final bound = b.seen > 0;
    TodoItem item(TodoRow r) {
      final ding = _ding.say(r);
      return TodoItem(
        r.t,
        from: fromText(r.t.src, r.from),
        fromRoute: fromRoute(r.t.src),
        onClip: !bound || r.settled(want.contains(r.t.id)),
        remote: ding == null ? null : TodoWriter.dingtalk,
        remoteLevel: ding?.$1 ?? Level.plain,
        remoteText: ding?.$2 ?? '',
      );
    }

    final open = <TodoRow>[], done = <TodoRow>[], gone = <TodoRow>[];
    var waiting = 0;
    for (final r in b.rows.values) {
      if (bound && !r.settled(want.contains(r.t.id))) waiting++;
      if (r.open) {
        open.add(r);
      } else if (!r.hidden && !r.stale(now)) {
        (r.gone ? gone : done).add(r);
      }
    }
    _items.value = [...(open..sort(TodoBook.byWhen)).map(item), ...(done..sort(TodoBook.byDone)).map(item)];
    _deleted.value = [...(gone..sort((x, y) => TodoGroup.state.of(y.t) - TodoGroup.state.of(x.t))).map(item)];
    final at = fromSecOrNull(b.synced);
    if (_sync.value.waiting != waiting || _sync.value.at != at) {
      _sync.value = TodoSync(waiting: waiting, at: at);
    }
  }

  /* ---------------- 手机上的改动 ---------------- */

  @override
  List<Todo> get all => [for (final i in _items.value) i.todo];

  @override
  Todo? byId(String id) {
    final r = _db.book.rows[id];
    return r == null || r.gone ? null : r.t;
  }

  static TodoRow _live(TodoBook b, String id) {
    final r = b.rows[id];
    return r == null || r.gone ? throw _gone : r;
  }

  @override
  Future<Todo> add(TodoDraft d, {String? id, TodoSrc? src, ClipAction? action, String from = ''}) async {
    if (id != null && !todoIdOk(id)) throw ArgumentError.value(id, 'id', '编号不合规矩');
    checkTitle(d.title);
    final at = k.now(), label = cut(from, _kFromBytes);
    final made = newTodo(d, at, id: id ?? newId('td'), src: src, action: action);
    late Todo out;
    await _db.write((b) {
      final old = b.rows[made.id] ?? _twin(b, made);
      if (old != null && !old.gone) {
        out = old.t;
        return old.from.isEmpty && label.isNotEmpty ? b.put([old.withFrom(label)]) : null;
      }
      if (b.openCount >= Lim.todosMax) throw _full;
      // 删掉以后又加回来的：用新写的内容，钉钉里那条还连着就接着用。
      out = old == null ? made : newer(made, old.t, toSec(at));
      return b.put([
        TodoRow(
          out,
          base: old?.base,
          unsure: old?.unsure ?? false,
          from: label,
          ding: old?.ding?.id == null ? _ding.fresh : old!.ding,
        ),
      ]);
    });
    return out;
  }

  /// 同一场会、同一通电话里的同一件事只建一条（调研 03 第 2.9 节）。时间不同的算两件：「八点喝水」「十二点喝水」。
  static TodoRow? _twin(TodoBook b, Todo t) {
    final ref = t.src?.ref ?? '';
    if (ref.isEmpty) return null;
    return b.rows.values
        .where((r) => !r.gone && r.t.src?.ref == ref && r.t.title == t.title && r.t.due == t.due)
        .firstOrNull;
  }

  @override
  Future<void> edit(String id, TodoDraft d) async {
    final at = k.now();
    await _db.write((b) {
      final r = _live(b, id);
      checkDraft(d, at, old: r.t);
      final t = editTodo(r.t, d, at);
      return identical(t, r.t) ? null : b.put([r.withTodo(t)]);
    });
    // 又改过了，刚才那一步就算定了，不然撤销会把新改的也冲掉。
    if (_undo?.id == id) _forget();
  }

  @override
  Future<void> setDone(String id, bool done) async {
    // 刚勾上又点掉，就是撤销：顺手建的下一次也要一起收回。
    if (!done && _undo?.id == id && _undo!.group == TodoGroup.state) {
      await undo();
      return;
    }
    final at = k.now();
    _Undo? u;
    await _db.write((b) {
      final r = _live(b, id);
      if (done ? r.done : r.open) return null;
      final f = finish(b, r, done, at, ding: _ding.fresh);
      if (done) u = _Undo(id, r.t, TodoGroup.state, next: f.next);
      return f.book;
    });
    _remember(u);
  }

  @override
  Future<void> later(String id, DateTime at) async {
    final now = k.now();
    _Undo? u;
    await _db.write((b) {
      final r = _live(b, id);
      if (!r.open) throw const BrainError('这条已经做完了，不用推迟。', code: 'done');
      if (!at.isAfter(now)) throw const BrainError('这个时间已经过了，换一个晚一点的。', code: 'past_time');
      u = _Undo(id, r.t, TodoGroup.time);
      return b.put([r.withTodo(snoozed(r.t, toSec(at), toSec(now)))]);
    });
    _remember(u);
  }

  @override
  Future<void> remove(String id) async {
    final now = toSec(k.now());
    _Undo? u;
    await _db.write((b) {
      final r = b.rows[id];
      if (r == null || r.gone) return null;
      u = _Undo(id, r.t, TodoGroup.state);
      return b.put([r.withTodo(withState(r.t, ETodoState.deleted, now))]);
    });
    _remember(u);
  }

  Future<void> restore(String id) async {
    final now = toSec(k.now());
    await _db.write((b) {
      final r = b.rows[id];
      if (r == null || !r.gone || r.hidden || r.stale(now)) {
        throw const BrainError('这条已经不在「最近删除」里了。', code: 'gone');
      }
      final done = r.t.doneAt != null;
      if (!done && b.openCount >= Lim.todosMax) throw _full;
      final t = withState(r.t, done ? ETodoState.done : ETodoState.open, now);
      // 删着的时候过了点的，不要一找回来就响。
      final rang = (ringAt(t) ?? now) < now;
      return b.put([r.withTodo(rang ? t.copyWith(remindedAt: now) : t)]);
    });
  }

  void _remember(_Undo? u) {
    if (u == null) return;
    _undo = u;
    _undoOff?.cancel();
    _undoOff = Timer(_kUndo, () {
      _undo = null;
      _ding.poke();
    });
  }

  void _forget() {
    _undoOff?.cancel();
    _undo = null;
    _ding.poke();
  }

  Future<bool> undo() async {
    final u = _undo;
    if (u == null) return false;
    _forget();
    final now = toSec(k.now());
    await _db.write((b) {
      final r = b.rows[u.id], next = b.rows[u.next];
      if (r == null) return null;
      final n = b.put([r.withTodo(putBack(r.t, u.before, u.group, now))]);
      if (next == null) return n;
      // 下一次还没去过背夹的直接拿掉；去过的要让它也删。用户没删过它，不进「最近删除」。
      return next.base == null && !next.unsure
          ? n.drop(next.t.id)
          : n.put([next.withTodo(withState(next.t, ETodoState.deleted, now)).withHidden(true)]);
    });
    return true;
  }

  /* ---------------- 背夹上的改动 ---------------- */

  Future<void> _onOp(PushTodoOp p) async {
    final c = tidyTodo(p.todo);
    if (c == null) {
      // 编号或标题是坏的，重发多少遍都一样：收下丢掉，别让它堵着后面的。
      k.trace(TraceName.todoRecv, ok: false, layer: ELayer.firmware, s: ClipErr.badField);
      return;
    }
    await _db.load();
    _clip.heard(c.id);
    if (_db.book.ops.contains(p.opId)) {
      await _db.write((b) {
        final r = heardAgain(b.rows[c.id], c, toSec(k.now()));
        return r == null ? null : b.put([r]);
      });
      return;
    }
    k.trace(TraceName.todoRecv, s: c.id);
    var both = 0;
    try {
      await _db.write((b) {
        if (b.ops.contains(p.opId)) return null;
        final at = k.now(), now = toSec(at), old = b.rows[c.id];
        final m = takeIn(old, c, now);
        both = m.both;
        final row = old == null ? m.row.withDing(_ding.fresh) : m.row;
        // 背夹没对过时、待办又没写时间，它算不出下一次是哪天，由手机来建。能算的它自己会建。
        final blind = !clockOk(c.gState) && c.due == null && c.remindAt == null;
        final next = blind && row.done && old?.done != true ? nextRow(b, row, at, ding: _ding.fresh) : null;
        return b.did(p.opId).copyWith(seen: now).put([row, ?next]);
      });
    } on BrainError catch (e) {
      k.trace(TraceName.todoMerge, ok: false, layer: ELayer.app, s: e.code);
      rethrow;
    }
    k.trace(TraceName.todoMerge, a: both, s: c.id);
    if (_undo?.id == c.id) _forget();
    _clip.owe(c.id);
  }

  /* ---------------- 卡 ---------------- */

  Future<void> _onToday(String id, String key) =>
      key == 'done' ? setDone(id, true) : later(id, k.now().add(_kHour));

  /// 到点的卡是背夹自己生成的，只带着自己的编号，按编号倒着找。
  TodoRow? _ofCard(PushCard c) =>
      _db.book.rows.values.where((r) => !r.gone && (r.t.id == c.ref || remindId(r.t.id) == c.id)).firstOrNull;

  @override
  Future<void> onKey(PushCard c, PushCardAck a) async {
    final id = _ofCard(c)?.t.id;
    if (id == null) return;
    switch (a.key) {
      case ECardKey.yes:
        await setDone(id, true);
      case ECardKey.later:
        await later(id, k.now().add(_kHour));
      case ECardKey.no || ECardKey.expire || ECardKey.chip:
        // 卡收走就行，待办还在。
        break;
    }
  }

  @override
  Future<CardEdit> onEdit(PushCard c, {String? chip, String? words}) async {
    final r = _ofCard(c);
    if (r == null) return CardEdit(null, _gone.text);
    final now = k.now(), w = parseWhen(words ?? '', now), at = w?.at;
    if (w == null || at == null) {
      return CardEdit(null, w == null || w.note.isEmpty ? '没听懂改到什么时候。可以说「改到明天上午九点」。' : w.note);
    }
    final to = w.allDay ? DateTime(at.year, at.month, at.day, kMorning) : at, s = toSec(to);
    await later(r.t.id, to);
    final stay = c.expireAt - c.showAt;
    return CardEdit(
      c.copyWith(showAt: s, dueAt: s, expireAt: s + max(stay, _kHour.inSeconds)),
      '好，${fmtWhen(to, now)} 再提醒你。',
    );
  }
}

final class _Api implements TodoApi {
  _Api(this._m);
  final TodoModule _m;

  @override
  Live<List<TodoItem>> get items => _m._items;
  @override
  Live<List<TodoItem>> get deleted => _m._deleted;
  @override
  Live<TodoSync> get sync => _m._sync;

  @override
  Future<String> add(TodoDraft d) async {
    checkDraft(d, _m.k.now());
    return (await _m.add(d, src: const TodoSrc(type: ESrcType.manual))).id;
  }

  @override
  Future<void> edit(String id, TodoDraft d) => _m.edit(id, d);
  @override
  Future<void> setDone(String id, bool done) => _m.setDone(id, done);
  @override
  Future<void> later(String id, TodoLater w) => _m.later(id, laterAt(w, _m.k.now()));
  @override
  Future<void> remove(String id) => _m.remove(id);
  @override
  Future<void> restore(String id) => _m.restore(id);
  @override
  Future<bool> undo() => _m.undo();
}

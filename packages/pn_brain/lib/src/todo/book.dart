/// 待办主库存盘的样子，以及「背夹上该有哪些、对没对上」。
///
/// 整份是一个不变的值：改 = 算出新的一份 → 存盘 → 换上。存不下就什么都没变，不会有「界面上改了、盘上没改」。
library;

import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../ids.dart';
import 'fields.dart';
import 'merge.dart';

/// 做完的、删掉的留几天再清（调研 03 §2.4）。没做完的永远不清。
const int kKeepS = 30 * 86400;

/// 记住最近几个 op_id，背夹重发的不再算一遍（调研 03 §2.9）。
const int _kOpsKept = 64;

/// 另存到钉钉的那一份走到哪了。名字会存盘，不能改。
enum DingAt {
  /// 还没写出去。
  waiting,

  /// 发了「新建」，没等到回话。可能已经建成了：先去钉钉那边找，没有才再建。
  asking,

  /// 钉钉那边条数太多、找不全，说不准建成没有。不再自己动，免得建成两条。
  lost,

  /// 写进去了。
  linked,

  /// 写进去过，后来钉钉那边没有了。
  gone,
}

final class DingMark {
  const DingMark({
    this.state = DingAt.waiting,
    this.id,
    this.done = false,
    this.at = 0,
    this.tries = 0,
    this.next = 0,
    this.miss = 0,
    this.face = '',
  });

  factory DingMark.fromJson(Map<String, dynamic> j) {
    final id = j['id'] is String ? j['id'] as String : null;
    final s = DingAt.values.asNameMap()[j['state']] ?? DingAt.lost;
    return DingMark(
      // 没有编号就谈不上「写进去了」。
      state: id == null && (s == DingAt.linked || s == DingAt.gone) ? DingAt.lost : s,
      id: id,
      done: j['done'] == true,
      at: _int(j['at']),
      tries: _int(j['tries']),
      next: _int(j['next']),
      miss: _int(j['miss']),
      face: j['face'] is String ? j['face'] as String : '',
    );
  }

  final DingAt state;

  /// 钉钉给的编号，写进去以后才有。
  final String? id;

  /// 上次知道的：钉钉那边勾没勾。
  final bool done;

  /// 上次往钉钉写是什么时候，Unix 秒。
  final int at;

  /// 连着几次没写成，下次什么时候再试（Unix 秒，0 = 随时）。
  final int tries;
  final int next;

  /// 拉全了的清单里连着几次没找到它。
  final int miss;

  /// 写出去时标题和时间的指纹（ding_sync.dart 的 dingFace）。和现在的不一样 = 后来改过，钉钉那边还是老的。
  final String face;

  DingMark copyWith({DingAt? state, bool? done, int? at, int? tries, int? next, int? miss}) => DingMark(
    state: state ?? this.state,
    id: id,
    done: done ?? this.done,
    at: at ?? this.at,
    tries: tries ?? this.tries,
    next: next ?? this.next,
    miss: miss ?? this.miss,
    face: face,
  );

  Map<String, dynamic> toJson() => {
    'state': state.name,
    if (id != null) 'id': id,
    if (done) 'done': true,
    if (at != 0) 'at': at,
    if (tries != 0) 'tries': tries,
    if (next != 0) 'next': next,
    if (miss != 0) 'miss': miss,
    if (face.isNotEmpty) 'face': face,
  };
}

int _int(Object? v) => v is num ? v.toInt() : 0;

final class TodoRow {
  const TodoRow(this.t, {this.base, this.unsure = false, this.from = '', this.ding, this.hidden = false});

  final Todo t;

  /// 背夹手里的那一份。null = 背夹上没有。合并时它就是「两边上次一致时的样子」。
  final Todo? base;

  /// 说不准背夹手里是不是 [base]：发出去还没等到应答，或者它是照着更旧的一份改的。要再发一次。
  final bool unsure;

  /// 加的时候说的来源，「产品评审」。
  final String from;
  final DingMark? ding;

  /// 撤销「做完」时收回的下一次：背夹上要删，但用户没删过它，不进「最近删除」。
  final bool hidden;

  bool get open => t.state == ETodoState.open;
  bool get done => t.state == ETodoState.done;
  bool get gone => t.state == ETodoState.deleted;

  TodoRow withTodo(Todo t) => TodoRow(t, base: base, unsure: unsure, from: from, ding: ding, hidden: hidden);
  TodoRow withFrom(String from) =>
      TodoRow(t, base: base, unsure: unsure, from: from, ding: ding, hidden: hidden);
  TodoRow onClip(Todo? base, {bool unsure = false}) =>
      TodoRow(t, base: base, unsure: unsure, from: from, ding: ding, hidden: hidden);
  TodoRow withDing(DingMark? ding) =>
      TodoRow(t, base: base, unsure: unsure, from: from, ding: ding, hidden: hidden);
  TodoRow withHidden(bool hidden) =>
      TodoRow(t, base: base, unsure: unsure, from: from, ding: ding, hidden: hidden);

  /// 过了保留期，两边都可以清了。
  bool stale(int now) => !open && (t.gState ?? t.updatedAt) < now - kKeepS;

  /// 背夹上已经是该有的样子。[want] = 背夹上该不该有这一条。
  bool settled(bool want) {
    if (unsure) return false;
    final b = base;
    return want ? b != null && sameTodo(b, wireTodo(t)) : b == null;
  }

  Map<String, dynamic> toJson() {
    final b = base;
    // 对上了的只记一个「是」：三百条时文件小一半，每次存盘都省。
    final same = b != null && jsonEncode(b.toJson()) == jsonEncode(wireTodo(t).toJson());
    return {
      't': t.toJson(),
      if (b != null) 'b': same ? true : b.toJson(),
      if (unsure) 'u': true,
      if (from.isNotEmpty) 'from': from,
      if (ding != null) 'ding': ding!.toJson(),
      if (hidden) 'h': true,
    };
  }

  /// 读坏了的一条返回 null，别连累其余的。
  static TodoRow? tryParse(Object? j) {
    if (j is! Map<String, dynamic> || j['t'] is! Map<String, dynamic>) return null;
    final t = Todo.fromJson(j['t'] as Map<String, dynamic>);
    if (!todoIdOk(t.id) || t.title.isEmpty) return null;
    final b = j['b'], d = j['ding'];
    return TodoRow(
      t,
      base: b == true ? wireTodo(t) : (b is Map<String, dynamic> ? Todo.fromJson(b) : null),
      unsure: j['u'] == true,
      from: j['from'] is String ? j['from'] as String : '',
      ding: d is Map<String, dynamic> ? DingMark.fromJson(d) : null,
      hidden: j['h'] == true,
    );
  }
}

final class TodoBook {
  const TodoBook({
    this.rows = const {},
    this.ops = const [],
    this.rev = 0,
    this.acked = -1,
    this.full = false,
    this.seen = 0,
    this.synced = 0,
  });

  final Map<String, TodoRow> rows;

  /// 处理过的 op_id，旧的在前。
  final List<String> ops;

  /// 用过的最大版本号。
  final int rev;

  /// 背夹确认收下的是第几版。-1 = 没跟这台背夹对过。
  final int acked;

  /// 全量发到一半。背夹可能还是旧的，也可能已经换上了，下次从头再来。
  final bool full;

  /// 上次连着背夹是什么时候，Unix 秒。
  final int seen;

  /// 上次两边完全对上是什么时候。
  final int synced;

  TodoBook copyWith({
    Map<String, TodoRow>? rows,
    List<String>? ops,
    int? rev,
    int? acked,
    bool? full,
    int? seen,
    int? synced,
  }) => TodoBook(
    rows: rows ?? this.rows,
    ops: ops ?? this.ops,
    rev: rev ?? this.rev,
    acked: acked ?? this.acked,
    full: full ?? this.full,
    seen: seen ?? this.seen,
    synced: synced ?? this.synced,
  );

  TodoBook put(Iterable<TodoRow> changed) => copyWith(rows: {...rows, for (final r in changed) r.t.id: r});

  TodoBook drop(String id) => copyWith(rows: {...rows}..remove(id));

  /// 解绑了：背夹那边的一切都不算数，下次绑上（可能是另一台）从头来。
  TodoBook forgetClip() => TodoBook(rows: {for (final r in rows.values) r.t.id: r.onClip(null)}, rev: rev);

  TodoBook did(String opId) {
    final l = [...ops, opId];
    return copyWith(ops: l.length > _kOpsKept ? l.sublist(l.length - _kOpsKept) : l);
  }

  int get openCount => rows.values.where((r) => r.open).length;

  /// 没做完的在前，按时间；时间一样按加的先后。
  static int byWhen(TodoRow a, TodoRow b) {
    final c = whenOf(a.t).compareTo(whenOf(b.t));
    return c != 0 ? c : a.t.createdAt.compareTo(b.t.createdAt);
  }

  static int _doneAt(TodoRow r) => r.t.doneAt ?? r.t.gState ?? r.t.updatedAt;

  /// 后做完的在前。
  static int byDone(TodoRow a, TodoRow b) => _doneAt(b).compareTo(_doneAt(a));

  /// 背夹上该有哪些：没做完的先占位置，剩下的给最近做完的。背夹一共放 300 条（Lim.todosMax）。
  Set<String> wanted(int now) {
    final open = rows.values.where((r) => r.open).toList()..sort(byWhen);
    final done = rows.values.where((r) => !r.open && !r.gone && !r.stale(now)).toList()..sort(byDone);
    return {for (final r in open.followedBy(done).take(Lim.todosMax)) r.t.id};
  }

  /// 过了保留期、背夹那边也清掉了的，丢掉；收回的下一次不用等 30 天。没有可丢的返回 null。
  TodoBook? purged(int now) {
    final old = {
      for (final r in rows.values)
        if ((r.hidden || r.stale(now)) && r.settled(false)) r.t.id,
    };
    if (old.isEmpty) return null;
    return copyWith(
      rows: {
        for (final e in rows.entries)
          if (!old.contains(e.key)) e.key: e.value,
      },
    );
  }

  Map<String, dynamic> toJson() => {
    'v': 1,
    'rev': rev,
    'acked': acked,
    if (full) 'full': true,
    'seen': seen,
    'synced': synced,
    'ops': ops,
    'rows': [for (final r in rows.values) r.toJson()],
  };

  factory TodoBook.fromJson(Map<String, dynamic> j) {
    final rows = <String, TodoRow>{};
    if (j['rows'] case final List<dynamic> l) {
      for (final v in l) {
        final r = TodoRow.tryParse(v);
        if (r != null) rows[r.t.id] = r;
      }
    }
    return TodoBook(
      rows: rows,
      ops: j['ops'] is List ? (j['ops'] as List<dynamic>).whereType<String>().toList() : const [],
      rev: _int(j['rev']),
      acked: j['acked'] is num ? _int(j['acked']) : -1,
      full: j['full'] == true,
      seen: _int(j['seen']),
      synced: _int(j['synced']),
    );
  }
}

/// 手机的钟拨快过，盖下的时间戳会在「将来」。比现在多出这么多的不拿来判断新旧。
const int _kAheadS = 300;

/// 背夹推来一条以后，它手里是什么样。删掉的已经没有了。
Todo? _theirs(Todo clip, int now) => clip.state == ETodoState.deleted ? null : fillStamps(clip, now);

/// 把背夹那份 [clip] 并进主库里的这一行；[old] 是 null = 手机上没有这一条。
/// [known] = [TodoRow.base] 还可信。和背夹对不上号、从头对账时不可信，照「不知道以前什么样」合并。
({TodoRow row, int both}) takeIn(TodoRow? old, Todo clip, int now, {bool known = true}) {
  // 比手里记的还旧：它是在收到上一版之前改的。还拿上一版当「以前的样子」，就会用它的旧文字盖掉手机的新文字。
  final stale = TodoGroup.values.any((g) {
    final b = old?.base == null ? 0 : g.of(old!.base!);
    return clockOk(g.of(clip)) && g.of(clip) < b && b <= now + _kAheadS;
  });
  final base = known && !stale ? old?.base : null;
  // 记成补好时间戳的样子，不然下一次合并会以为手机也改过。它手里实际还没补，所以要再发一次。
  final theirs = _theirs(clip, now);
  final patched = theirs != null && !sameTodo(theirs, clip);
  return (
    row: TodoRow(
      fillStamps(mergeTodo(base: base, clip: clip, phone: old?.t)!, now),
      base: theirs,
      unsure: (old?.unsure ?? false) || stale || patched,
      from: old?.from ?? '',
      ding: old?.ding,
      hidden: old?.hidden ?? false,
    ),
    both: bothChanged(base: base, clip: clip, phone: old?.t),
  );
}

/// 背夹把处理过的 [clip] 又推了一遍：没收到上次的应答。这中间它把这一条当成「自己改过、还没送到」，
/// 手机发过去的会被它跳过，所以发过的要再发一次。返回 null = 这中间没发过什么，不用动。
TodoRow? heardAgain(TodoRow? old, Todo clip, int now) {
  final theirs = _theirs(clip, now), base = old?.base;
  if (old == null || (theirs == null ? base == null : base != null && sameTodo(base, theirs))) return null;
  return old.onClip(theirs, unsure: true);
}

/// 重复的待办做完了，下一次该有的那一行。不重复的、已经有了的（背夹先建过，编号是一样的）返回 null。
TodoRow? nextRow(TodoBook b, TodoRow r, DateTime at, {DingMark? ding}) {
  final now = toSec(at), n = nextTodo(r.t, now, at.timeZoneOffset.inMinutes);
  final old = n == null ? null : b.rows[n.id];
  if (n == null || (old != null && !old.hidden)) return null;
  return TodoRow(
    // 撤销时收回过的那条可以再用，时间戳要比收回的时候新，背夹才认。
    old == null ? n : newer(n, old.t, now),
    base: old?.base,
    unsure: old?.unsure ?? false,
    from: r.from,
    ding: ding,
  );
}

/// [t] 顶替同一个编号的 [old]：三组的时间戳都往后挪。
Todo newer(Todo t, Todo old, int now) =>
    t.copyWith(gText: bump(old.gText, now), gTime: bump(old.gTime, now), gState: bump(old.gState, now));

/// 勾上或取消勾。重复的待办勾上以后顺手建好下一次，[next] 是它的编号，没建是 null。
({TodoBook book, String? next}) finish(TodoBook b, TodoRow r, bool done, DateTime at, {DingMark? ding}) {
  final n = done ? nextRow(b, r, at, ding: ding) : null;
  final t = withState(r.t, done ? ETodoState.done : ETodoState.open, toSec(at));
  return (book: b.put([r.withTodo(t), ?n]), next: n?.t.id);
}

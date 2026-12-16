/// 另存到钉钉（docs/08 第 8 节）：手机先记下，再慢慢写出去，写不出去不影响本机；那边勾掉了，拉回来。
///
/// 钉钉只给了新建、勾选、查询三个口子：改标题、改时间、删除都带不过去，列表上如实写出来。
library;

import 'dart:async';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'db.dart';
import 'names.dart';

/// 没写成，隔多少秒再试：1、5、30 分钟（docs/08 第 7 节），之后每 30 分钟一次。
const List<int> _kRetryS = [60, 300, 1800];

/// 新建没等到回话，等多少秒再去找：钉钉那边可能还在办。待样机定。
const int _kAskWaitS = 60;

/// 多少秒去看一次那边勾没勾。官方没有推送；查得勤也占用户的额度。待样机定。
const int _kPullS = 900;

/// 回到 App 时想马上看到新的，但也别一分钟查好几次。
const int _kPullSoonS = 60;

/// 做完几天以内还去看，对方可能又取消勾。再久就不管了。
const int _kWatchDoneS = 3 * 86400;

/// 刚写过的，这么久以内查回来的可能还是旧的，不当成对方改的。
const int _kSettleS = 120;

/// 查一次最多回来几条（pn_services 的 DingTodos：10 页 × 50）。到了这个数，没找到不等于没有。
const int _kListMax = 500;

/// 清单拉全了却没有它，连着几次才算那边删了。
const int _kMissMax = 2;

/// 钉钉的优先级：20 普通、30 紧急。
const int _kPriNormal = 20;
const int _kPriHigh = 30;

/// 这些错不是哪一条的问题，别的也一样办不成：整个歇一会儿再来，不要一条一条去碰。
final Set<String> _kWhole = {
  for (final e in [
    ServiceErr.notConfigured,
    ServiceErr.offline,
    ServiceErr.timeout,
    ServiceErr.auth,
    ServiceErr.quota,
    ServiceErr.rateLimit,
    ServiceErr.denied,
    ServiceErr.toolMissing,
  ])
    e.name,
};

/// 写给钉钉的截止时间。只有日子的算到那天晚上。
DateTime? dingDue(Todo t) {
  final d = fromSecOrNull(t.due);
  return d == null || t.allDay != true ? d : DateTime(d.year, d.month, d.day, 23, 59);
}

/// 标题和截止时间的指纹：找建成没有、看后来改没改，都靠它。
String dingFace(String title, DateTime? due) => shortId('f', '$title\n${due == null ? 0 : toSec(due)}');

final class DingSync {
  /// [held]：刚在手机上点过、还能撤销的那一条。等撤销的时间过了再写，免得写出去又改回来。
  DingSync(this._k, this._db, {required bool Function(String id) held}) : _held = held;
  final Kernel _k;
  final TodoDb _db;
  final bool Function(String id) _held;

  Timer? _timer;
  bool _busy = false, _stopped = false;

  /// 整个服务都不行时，歇到什么时候；连着几次了。
  int _rest = 0, _fails = 0;

  /// 上次看完那边是什么时候。没存盘：重启后先看一次正好。
  int _pulled = 0;

  int get _now => toSec(_k.now());

  /// 到点没有。比最长的间隔还远，是手机的钟往回拨过，当作到了。
  bool _past(int at) => at <= _now || at > _now + _kRetryS.last;
  bool get _on => _k.prefs.value.todoWriter == TodoWriter.dingtalk;
  bool get _expired => _k.hub.stateOf(ServiceId.dingtalk).phase == ServicePhase.needAuth;

  /// 新加的待办要不要写出去。
  DingMark? get fresh => _on ? const DingMark() : null;

  void stop() {
    _stopped = true;
    _timer?.cancel();
  }

  /// 主库变了、授权变了、偏好变了：重新排下一件。
  void poke() {
    if (!_busy) _arm();
  }

  /// 重新授权了，或者回到 App：之前不行的现在可能行了。
  void wake() {
    _rest = 0;
    if (_now - _pulled > _kPullSoonS) _pulled = 0;
    poke();
  }

  void _arm() {
    _timer?.cancel();
    final at = _stopped || !_on || _expired || _k.hub.todos == null ? null : _dueAt();
    if (at == null) return;
    // 至少等一秒：几处一起改的，攒一下再写。
    final wait = (max(at, _rest) - _now).clamp(1, _kRetryS.last);
    _timer = Timer(Duration(seconds: wait), () => unawaited(_go()));
  }

  int? _dueAt() {
    final at = [
      for (final r in _db.book.rows.values)
        if (_owes(r)) r.ding!.next else if (_watched(r)) _pulled + _kPullS,
    ];
    return at.isEmpty ? null : at.reduce(min);
  }

  /// 这一行还有没有事要办。没写出去就做完、删掉了的，不用写了。
  bool _owes(TodoRow r) {
    final d = r.ding;
    if (d == null || _held(r.t.id)) return false;
    return switch (d.state) {
      DingAt.waiting => r.open,
      DingAt.asking => true,
      DingAt.linked => !r.gone && d.done != r.done,
      DingAt.lost || DingAt.gone => false,
    };
  }

  bool _watched(TodoRow r) =>
      r.ding?.state == DingAt.linked && !r.gone && (r.open || _now - (r.t.doneAt ?? 0) < _kWatchDoneS);

  Future<void> _go() async {
    if (_busy) return;
    _busy = true;
    try {
      for (var svc = _k.hub.todos; svc != null && !_stopped && _on && !_expired; svc = _k.hub.todos) {
        if (!await _step(svc)) break;
        _fails = 0;
      }
    } on BrainError {
      _rest = _now + _kRetryS[min(_fails++, _kRetryS.length - 1)];
    } finally {
      _busy = false;
      _arm();
    }
  }

  /// 办一件。没有要办的返回 false。整个服务都不行就抛错。
  Future<bool> _step(RemoteTodoService svc) async {
    final due = [
      for (final r in _db.book.rows.values)
        if (_owes(r) && _past(r.ding!.next)) r,
    ];
    final asked = [
      for (final r in due)
        if (r.ding!.state == DingAt.asking) r.t.id,
    ];
    if (asked.isNotEmpty) {
      await _look(svc, asked);
    } else if (due.isNotEmpty) {
      final r = due.first;
      await (r.ding!.state == DingAt.waiting ? _create(svc, r) : _tick(svc, r));
    } else if (_past(_pulled + _kPullS) && _db.book.rows.values.any(_watched)) {
      await _pull(svc);
    } else {
      return false;
    }
    return true;
  }

  Future<void> _create(RemoteTodoService svc, TodoRow r) async {
    final id = r.t.id, was = r.ding!, due = dingDue(r.t);
    // 先记下「问过了」再发：发到一半 App 被关掉，下次会先去找，不会建成两条。
    final asked = DingMark(
      state: DingAt.asking,
      at: _now,
      tries: was.tries,
      next: _now + _kAskWaitS,
      face: dingFace(r.t.title, due),
    );
    await _set(id, asked);
    final String remote;
    try {
      remote = await _k.svc(
        TraceName.todoCloud,
        () => svc.create(r.t.title, due: due, priority: r.t.pri == 1 ? _kPriHigh : _kPriNormal),
        s: id,
      );
    } on BrainError catch (e) {
      // 说不准建成没有的，就留在「问过了」。
      if (!e.maybeDone) await _set(id, _later(was));
      if (_kWhole.contains(e.code)) rethrow;
      return;
    }
    await _set(id, DingMark(state: DingAt.linked, id: remote, at: _now, face: asked.face));
  }

  /// 把这边勾没勾告诉钉钉。再发一遍也是同一个结果，没等到回话的直接重来。
  Future<void> _tick(RemoteTodoService svc, TodoRow r) async {
    final id = r.t.id, d = r.ding!;
    try {
      await _k.svc(TraceName.todoCloud, () => svc.setDone(d.id!, r.done), s: id);
    } on BrainError catch (e) {
      await _set(id, e.code == ServiceErr.notFound.name ? d.copyWith(state: DingAt.gone) : _later(d));
      if (_kWhole.contains(e.code)) rethrow;
      return;
    }
    await _set(id, d.copyWith(done: r.done, at: _now, tries: 0, next: 0));
  }

  /// 新建发出去没等到回话的：先去找，有就认下来，没有才再建。
  Future<void> _look(RemoteTodoService svc, List<String> ids) async {
    final all = await _list(svc);
    await _db.write((b) {
      final taken = {for (final r in b.rows.values) r.ding?.id};
      final up = <TodoRow>[];
      for (final id in ids) {
        final r = b.rows[id], d = r?.ding;
        if (r == null || d?.state != DingAt.asking) continue;
        final hit = all
            .where((x) => !taken.contains(x.id) && dingFace(x.title, x.due) == d!.face)
            .firstOrNull;
        if (hit != null) taken.add(hit.id);
        up.add(
          r.withDing(
            hit != null
                ? DingMark(state: DingAt.linked, id: hit.id, done: hit.done, at: d!.at, face: d.face)
                : DingMark(state: all.length < _kListMax ? DingAt.waiting : DingAt.lost, tries: d!.tries),
          ),
        );
      }
      return b.put(up);
    });
  }

  /// 看看那边勾没勾、还在不在。
  Future<void> _pull(RemoteTodoService svc) async {
    final t0 = _now;
    final all = await _list(svc);
    _pulled = _now;
    final byId = {for (final x in all) x.id: x};
    await _db.write((b) {
      var n = b;
      for (final r in b.rows.values) {
        final d = r.ding, x = byId[d?.id];
        // 自己刚写完的，查回来的可能是旧的，这次不算。
        if (d?.id == null || (t0 - d!.at).abs() < _kSettleS) continue;
        if (x == null) {
          if (d.state != DingAt.linked || all.length >= _kListMax) continue;
          final miss = d.miss + 1;
          n = n.put([r.withDing(d.copyWith(miss: miss, state: miss >= _kMissMax ? DingAt.gone : null))]);
          continue;
        }
        if (x.done == d.done && d.miss == 0 && d.state == DingAt.linked) continue;
        final up = r.withDing(d.copyWith(state: DingAt.linked, done: x.done, miss: 0, tries: 0, next: 0));
        // 两边勾得不一样、又是那边动的：照那边的来。
        n = x.done != d.done && x.done != r.done && !r.gone
            ? finish(n, up, x.done, _k.now(), ding: fresh).book
            : n.put([up]);
      }
      return identical(n, b) ? null : n;
    });
  }

  Future<List<RemoteTodo>> _list(RemoteTodoService svc) =>
      _k.svc(kTracePull, () => svc.list(includeDone: true), ok: (_) => null);

  DingMark _later(DingMark d) =>
      d.copyWith(tries: d.tries + 1, next: _now + _kRetryS[min(d.tries, _kRetryS.length - 1)]);

  Future<void> _set(String id, DingMark d) =>
      _db.write((b) => b.rows[id] == null ? null : b.put([b.rows[id]!.withDing(d)]));

  /// 列表上怎么写。null = 和钉钉没关系，什么都不写。
  (Level, String)? say(TodoRow r) {
    final d = r.ding;
    if (d == null) return null;
    final blocked = _k.hub.todos == null
        ? (Level.plain, '还没连钉钉，先留在手机里')
        : _expired
        ? (Level.warn, '钉钉授权过期了，去「连接与授权」重新连上')
        : null;
    return switch (d.state) {
      DingAt.linked when r.gone => (Level.plain, '钉钉里那条还在，要去钉钉里删'),
      DingAt.linked when !_on => (Level.plain, '已写进钉钉，之后不再跟着变'),
      DingAt.linked when d.done != r.done =>
        blocked ?? (d.tries == 0 ? (Level.busy, '正在告诉钉钉') : (Level.warn, r.done ? '钉钉那边还没勾上' : '钉钉那边还没改回来')),
      DingAt.linked when d.face != dingFace(r.t.title, dingDue(r.t)) => (Level.plain, '已写进钉钉，后来改的没跟过去'),
      DingAt.linked => (Level.ok, '已写进钉钉'),
      DingAt.gone => (Level.plain, '钉钉里已经没有这条了'),
      _ when !_on || !r.open => null,
      DingAt.lost => (Level.warn, '不确定写没写进钉钉，打开钉钉看一眼'),
      DingAt.waiting ||
      DingAt.asking => blocked ?? (d.tries == 0 ? (Level.busy, '正在写进钉钉') : (Level.warn, '还没写进钉钉')),
    };
  }
}

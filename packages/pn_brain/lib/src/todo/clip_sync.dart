/// 把主库送到背夹（docs/08 第 3、8 节）：差几条发几条；对不上就先把背夹那份读回来合并，再整份发一遍。
///
/// 每发一批都先存盘再发、背夹应了再存一次：发完没等到应答就断了，下次连上会再发，不会当成已经送到。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'db.dart';
import 'fields.dart';
import 'merge.dart';

/// 一批几条、几个删除编号（docs/02a 的 todo_sync、todo_pull）。
const int _kBatchItems = 8;
const int _kBatchDels = 40;

/// 一批最多多少字节。协议一条最多 8192，超了背夹整条拒收；留 512 给外面那层字段，和日程一样。
const int _kBatchBytes = Lim.ctlMax - 512;

/// 读背夹那份最多翻几页：300 条 ÷ 8 = 38 页，再多就是它的翻页出了错。
const int _kPages = 40;

/// 几处一起改，攒一下发一次。
const Duration _kGather = Duration(milliseconds: 500);

/// 连着却没发成，隔多久再发。断了线的不管，连上会从头来。和推送卡一样。
const List<Duration> _kRetry = [Duration(seconds: 5), Duration(seconds: 15), Duration(seconds: 60)];

/// 背夹嫌内容不对，再发一遍也没用的。
const Set<String> _kRefusals = {ClipErr.badJson, ClipErr.badField, ClipErr.tooBig};

/// 一次连接里最多认几条坏的。再多就不是哪条写坏了，是两边版本对不上，等下次连上再说。
const int _kRefusedMax = 5;

final class ClipSync {
  ClipSync(this._k, this._db);
  final Kernel _k;
  final TodoDb _db;

  /// 这次连上以后轮到过待办。没轮到就发，会抢在对账前面。
  bool _open = false;

  /// 背夹报来的版本号，还没对账。
  int? _theirs;

  Future<void>? _running;
  bool _again = false;
  Timer? _timer;
  int _fails = 0;

  /// 第几次连上。
  int _conn = 0;

  /// 背夹不收的：编号 → 当时的内容。改过才再发，别让一条坏的堵住其余的。
  final _refused = <String, Todo>{};

  /// 整批被退过，改成一条一批，好知道是哪条。
  bool _single = false;

  /// 背夹改过、结果还没送回去的。
  final _owed = <String>{};

  /// 排好手里这一批以后，背夹自己推来过的。它没送到的改动不会被手机发的盖掉，所以这几条它多半没收。
  final _heard = <String>{};

  int get _now => toSec(_k.now());

  Future<void> onReady(ClipRevs revs) {
    _conn++;
    _theirs = revs.todo;
    _open = true;
    _fails = 0;
    _single = false;
    _refused.clear();
    _again = true;
    return _go();
  }

  /// 断开了。欠着没送回去的留着，连上会补。
  void onLost() {
    _open = false;
    _timer?.cancel();
    _timer = null;
  }

  /// 主库变了。
  void poke() {
    if (!_open) return;
    // 正在发的那一轮可能刚看完有没有活，叫它再看一遍。
    if (_running != null) {
      _again = true;
    } else if (_timer == null && _work(_db.book) != null) {
      _later(_kGather);
    }
  }

  /// 背夹推来一条，第二遍也算。要在合并之前叫。
  void heard(String id) => _heard.add(id);

  /// 背夹改了一条，合并好了：结果要送回去。
  void owe(String id) {
    _owed.add(id);
    _paid();
  }

  void _later(Duration d) {
    _timer?.cancel();
    _timer = Timer(d, () {
      _timer = null;
      _go().ignore();
    });
  }

  Future<void> _go() => _running ??= _loop();

  Future<void> _loop() async {
    try {
      do {
        _again = false;
        final conn = _conn;
        try {
          await _once();
          _fails = 0;
        } on BrainError catch (e) {
          if (conn == _conn) {
            _failed(e);
            rethrow;
          }
          // 断过又连上了，按新的这一次从头来。
          _again = true;
        }
      } while (_again);
    } finally {
      // 和上面最后一次看 _again 之间没有空当，来晚的一定会另起一轮。
      _running = null;
    }
  }

  void _failed(BrainError e) {
    if (_owed.isNotEmpty) {
      final link =
          e.code == BrainError.noClip.code || e.code == ClipErr.timeout || e.code == ClipError.linkLost;
      _k.trace(TraceName.todoBack, ok: false, layer: link ? null : ELayer.firmware, s: e.code);
    }
    if (_open) _later(_kRetry[min(_fails++, _kRetry.length - 1)]);
  }

  Future<void> _once() async {
    await _db.load();
    final theirs = _theirs;
    if (theirs != null) {
      final b = _db.book;
      // 在「确认过的」和「发过的」之间：是我们发的，只是没等到应答。那几批里的都还标着「说不准」，补发就行。
      final ours = b.acked >= 0 && theirs >= b.acked && theirs <= b.rev;
      if (b.full || !ours) {
        // 背夹手里有东西，却不是我们认得的那一版（换过手机、重装过）：先读回来合并，别把它那边的丢了。
        if (!b.full && theirs > 0) await _pull();
        await _db.write((b) => b.copyWith(full: true, rev: max(b.rev, theirs)));
      }
      _theirs = null;
    }
    var sent = theirs != null;
    if (_db.book.full) await _sendAll();
    for (var w = _work(_db.book); w != null; w = _work(_db.book)) {
      await _sendSome(w);
      sent = true;
    }
    if (sent) {
      // 有背夹不收的，就不能说「都对上了」。
      await _db.write((b) => b.copyWith(seen: _now, synced: _refused.isEmpty ? _now : null));
    }
    _paid();
  }

  /// 背夹那份从头读一遍，并进主库。
  Future<void> _pull() => _long(() async {
    String? cursor;
    final been = <String>{};
    for (var i = 0; i < _kPages; i++) {
      final r = await _k.clip.call(TodoPullReq(cursor: cursor, limit: _kBatchItems));
      await _db.write((b) {
        final now = _now;
        return b.put([
          for (final t in r.items)
            if (tidyTodo(t) case final c?) takeIn(b.rows[c.id], c, now, known: false).row,
        ]);
      });
      final next = r.next ?? '';
      if (next.isEmpty || !been.add(next)) return;
      cursor = next;
    }
  });

  /// 整份发一遍。一批都不能少，背夹收到最后一批才换上新的，中途断了它还是旧的。
  Future<void> _sendAll() => _long(() async {
    for (var done = false; !done;) {
      _heard.clear();
      final b = await _db.write((b) => b.copyWith(rev: b.rev + 1));
      final items = {
        for (final id in b.wanted(_now))
          if (b.rows[id] case final r? when !_bad(r)) id: wireTodo(r.t),
      };
      final parts = _split(items.values);
      if (parts.isEmpty) parts.add(const []);
      done = true;
      for (var i = 0; done && i < parts.length; i++) {
        done = await _send(
          TodoSyncReq(rev: b.rev, full: true, first: i == 0, more: i < parts.length - 1, items: parts[i]),
        );
      }
      if (done) {
        await _db.write(
          (x) => x.copyWith(full: false, acked: b.rev).put([
            for (final r in x.rows.values) _landed(r, items[r.t.id]),
          ]),
        );
      }
    }
  });

  /// 接着要发的一批：编号 → 内容，null = 让背夹删掉。都对上了返回 null。
  /// 先删后加：背夹正好放满 300 条时，要先腾出地方。
  Map<String, Todo?>? _work(TodoBook b) {
    final want = b.wanted(_now);
    final del = [
      for (final r in b.rows.values)
        if (!want.contains(r.t.id) && !r.settled(false)) r.t.id,
    ];
    if (del.isNotEmpty) return {for (final id in del.take(_kBatchDels)) id: null};
    final put = [
      for (final r in b.rows.values)
        if (want.contains(r.t.id) && !r.settled(true) && !_bad(r)) wireTodo(r.t),
    ];
    return put.isEmpty ? null : {for (final t in _split(put).first) t.id: t};
  }

  Future<void> _sendSome(Map<String, Todo?> work) async {
    _heard.clear();
    final b = await _db.write(
      (b) => b.copyWith(rev: b.rev + 1).put([
        for (final id in work.keys)
          if (b.rows[id] case final r?) r.onClip(r.base, unsure: true),
      ]),
    );
    final del = [
      for (final e in work.entries)
        if (e.value == null) e.key,
    ];
    final ok = await _send(
      TodoSyncReq(
        rev: b.rev,
        full: false,
        first: true,
        more: false,
        items: work.values.nonNulls.toList(),
        del: del.isEmpty ? null : del,
      ),
    );
    if (!ok) return;
    await _db.write(
      (x) => x.copyWith(acked: b.rev).put([
        for (final e in work.entries)
          if (x.rows[e.key] case final r?) _landed(r, e.value),
      ]),
    );
  }

  /// 背夹收下了 [sent]，null = 它那边没有这一条了。
  TodoRow _landed(TodoRow r, Todo? sent) =>
      _heard.contains(r.t.id) ? r.onClip(r.base, unsure: true) : r.onClip(sent);

  /// 返回 false = 背夹嫌内容不对，已经记下是哪条（或者改成了一条一批），调用的人重新排一次再发。
  Future<bool> _send(TodoSyncReq r) async {
    try {
      await _k.clip.call(r);
      return true;
    } on BrainError catch (e) {
      if (r.items.isEmpty || !_kRefusals.contains(e.code) || _refused.length >= _kRefusedMax) rethrow;
      if (r.items.length > 1) {
        _single = true;
      } else {
        final t = r.items.single;
        _refused[t.id] = t;
        _owed.remove(t.id);
        _k.trace(TraceName.todoBack, ok: false, layer: ELayer.firmware, s: e.code);
      }
      return false;
    }
  }

  bool _bad(TodoRow r) {
    final t = _refused[r.t.id];
    return t != null && sameTodo(t, wireTodo(r.t));
  }

  List<List<Todo>> _split(Iterable<Todo> items) {
    final out = <List<Todo>>[];
    var size = 0;
    for (final t in items) {
      final w = utf8.encode(jsonEncode(t.toJson())).length + 1;
      if (out.isEmpty || out.last.length == (_single ? 1 : _kBatchItems) || size + w > _kBatchBytes) {
        out.add([]);
        size = 0;
      }
      out.last.add(t);
      size += w;
    }
    return out;
  }

  /// 背夹改过的，已经对上了就记一笔「送回去了」。合并完和它手里的一样、不用发的也算。
  void _paid() {
    if (_owed.isEmpty) return;
    final b = _db.book, want = b.wanted(_now);
    _owed.removeWhere((id) {
      final r = b.rows[id];
      if (r != null && !r.settled(want.contains(id))) return false;
      _k.trace(TraceName.todoBack, a: max(b.acked, 0), s: id);
      return true;
    });
  }

  /// 要来回好多趟的，别让系统半路把连接省掉。
  Future<void> _long(Future<void> Function() f) async {
    _k.clip.busy('todo', true);
    try {
      await f();
    } finally {
      _k.clip.busy('todo', false);
    }
  }
}

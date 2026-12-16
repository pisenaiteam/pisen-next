/// 埋点的环形存盘：手机打的和背夹发来的放在一条线上，留最近 2000 条。
///
/// 一个文件 250 条，只有最后一个会反复重写，其余写一次就不动。背夹那边「拿到第几条了」和埋点写在同一个文件里，
/// 断电时两样要么都是新的、要么都是旧的：旧的就再拿一遍，不会漏也不会重。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../store.dart';

/// 至少留这么多条（任务书）。
const int kTraceKeep = 2000;

/// 一个文件放多少条。重写一次约 25 KB。
const int kTraceChunk = 250;

const String _dir = 'trace';
final RegExp _fileName = RegExp(r'^trace/c(\d{6})\.json$');

/// 背夹的钟在这之前都算没对过时：产品 2026 年才有。
final int _saneMs = DateTime.utc(2026).millisecondsSinceEpoch;

/// 存下来的一条。
class TraceRow {
  const TraceRow(this.e, {this.q, this.est});
  factory TraceRow.fromJson(Map<String, dynamic> j) =>
      TraceRow(TraceEvt.fromJson(j), q: _intOrNull(j['q']), est: _intOrNull(j['est']));
  final TraceEvt e;

  /// 背夹记录的序号。手机自己打的是 null。
  final int? q;

  /// 背夹没对过时的（t = 0），按收到那一刻和它开机多久估的 Unix 毫秒。
  final int? est;

  Map<String, dynamic> toJson() => {...e.toJson(), if (q != null) 'q': q, if (est != null) 'est': est};
}

int? _intOrNull(Object? v) => v is num ? v.toInt() : null;

class _Chunk {
  _Chunk(this.no, [List<TraceRow>? rows]) : rows = rows ?? [];
  final int no;
  final List<TraceRow> rows;
  bool dirty = false;
  String get name => '$_dir/c${no.toString().padLeft(6, '0')}.json';
}

class TraceLog {
  TraceLog(this._store, this._now);
  final Store _store;
  final DateTime Function() _now;
  final List<_Chunk> _chunks = [_Chunk(0)];
  final List<String> _dead = [];
  bool _loaded = false;

  /// 清空过几次。清空那一刻正写到一半、正拿到一半的，剩下的就别写了，不然删完又冒出来。
  int get gen => _gen;
  int _gen = 0;

  /// 背夹的记录下一条从哪拿。
  int cursor = 0;

  /// 背夹的记录拿到了哪个时刻，Unix 毫秒。0 = 从没拿过。
  int fwSeen = 0;

  /// 背夹那边放不下、没来得及拿就冲掉的条数。
  int lost = 0;

  /// 云端替这个账号打的点拿到了哪个时刻，Unix 毫秒。0 = 从没拿过。
  int cloudSeen = 0;

  /// App 正在前台。非正常退出时它会留在 true，下次启动就知道是崩了。
  bool front = false;

  /// 上一次写盘是什么时候，Unix 毫秒。
  int savedAt = 0;

  /// 还没落盘的条数。
  int unsaved = 0;

  _Chunk get _open => _chunks.last;
  Iterable<TraceRow> get rows => _chunks.expand((c) => c.rows);
  int get length => _chunks.fold(0, (n, c) => n + c.rows.length);

  /// 读盘。之前已经打的点（别的模块先启动）接在后面。
  Future<void> load() async {
    final found = <int, String>{};
    for (final f in await _store.list(_dir)) {
      final m = _fileName.firstMatch(f.name);
      if (m != null) found[int.parse(m[1]!)] = f.name;
    }
    final old = <_Chunk>[];
    Map<String, dynamic>? head;
    for (final no in found.keys.toList()..sort()) {
      final j = await _store.json(found[no]!);
      final items = j?['items'];
      if (j == null || items is! List) continue;
      head = j;
      old.add(
        _Chunk(no, [
          for (final i in items)
            if (i is Map<String, dynamic>) TraceRow.fromJson(i),
        ]),
      );
    }
    final early = rows.toList();
    if (old.isNotEmpty) {
      _chunks
        ..clear()
        ..addAll(old);
      cursor = _intOrNull(head!['cursor']) ?? 0;
      fwSeen = _intOrNull(head['seen']) ?? 0;
      lost = _intOrNull(head['lost']) ?? 0;
      cloudSeen = _intOrNull(head['cloud']) ?? 0;
      savedAt = _intOrNull(head['saved']) ?? 0;
      front = head['front'] == true;
      unsaved = 0;
      early.forEach(_append);
    }
    _loaded = true;
  }

  void add(TraceEvt e) => _append(TraceRow(e));

  void _append(TraceRow r) {
    if (_open.rows.length >= kTraceChunk) {
      _chunks.add(_Chunk(_open.no + 1));
      while ((_chunks.length - 1) * kTraceChunk > kTraceKeep) {
        _dead.add(_chunks.removeAt(0).name);
      }
    }
    _open.rows.add(r);
    _open.dirty = true;
    unsaved++;
  }

  /// 收下背夹的一批。[from] 是第一条的序号，已经有的跳过；名字、数字不像样的也跳过。
  void addClip(int from, List<TraceEvt> items) {
    for (var i = 0; i < items.length; i++) {
      if (from + i < cursor) continue;
      final e = _clean(items[i]);
      if (e != null) _append(TraceRow(e, q: from + i));
    }
    if (from + items.length > cursor) cursor = from + items.length;
    _open.dirty = true;
  }

  static final RegExp _name = RegExp(r'^[a-z][a-z0-9_.]{0,31}$');

  TraceEvt? _clean(TraceEvt e) {
    if (!_name.hasMatch(e.n) || e.up < 0) return null;
    // 钟跑飞了的当没对过时，用开机时长换算。
    final bad = e.t < _saneMs || e.t > _now().add(const Duration(days: 1)).millisecondsSinceEpoch;
    // 背夹打的点按约定没有 s（docs/05 §7.0），带了也不收：分不清是编号还是内容。
    return TraceEvt(t: bad ? 0 : e.t, up: e.up, n: e.n, layer: e.layer, ok: e.ok, a: e.a, b: e.b, c: e.c);
  }

  /// 背夹这次开机的时刻是 [bootMs]、已经开了 [upMs]：给这次开机里没对过时的补一个估的时间。
  void anchor(int bootMs, int upMs) {
    var up = upMs + _upSlackMs;
    for (final c in _chunks.reversed) {
      for (var i = c.rows.length - 1; i >= 0; i--) {
        final r = c.rows[i];
        if (r.q == null) continue;
        if (r.e.up > up) return; // 更早的一次开机
        up = r.e.up;
        if (r.e.t == 0 && r.est == null) {
          c.rows[i] = TraceRow(r.e, q: r.q, est: bootMs + r.e.up);
          c.dirty = true;
        }
        if (r.e.n == TraceName.bootStart) return;
      }
    }
  }

  /// `state.up_s` 只精确到秒，而且发出来以后又过了一会儿。
  static const int _upSlackMs = 5000;

  /// 按收到的先后排，背夹没对过时的换算成真实时间。换不出来的 t 仍是 0。
  List<TraceEvt> timeline() {
    final all = rows.toList();
    final out = [for (final r in all) r.e];
    var seg = <int>[];
    var up = 0;
    void close() {
      // 同一次开机里有一条对过时的就拿它当准；没有才用估的。
      int? exact, guess;
      for (final i in seg) {
        final r = all[i];
        if (r.e.t > 0) exact ??= r.e.t - r.e.up;
        if (r.est != null) guess ??= r.est! - r.e.up;
      }
      final base = exact ?? guess;
      for (final i in seg) {
        if (out[i].t == 0 && base != null) out[i] = out[i].copyWith(t: base + out[i].up);
      }
      seg = [];
    }

    for (var i = 0; i < all.length; i++) {
      final r = all[i];
      if (r.q == null) continue;
      if (r.e.n == TraceName.bootStart || r.e.up < up) close();
      up = r.e.up;
      seg.add(i);
    }
    close();
    return out;
  }

  /// 新的在前。完全没有时间的挨着它前后的排。
  List<TraceEvt> recent(int limit) {
    final t = timeline();
    final key = <int>[];
    var last = 0;
    for (final e in t) {
      key.add(last = e.t > 0 ? e.t : last);
    }
    final idx = List.generate(t.length, (i) => i)
      ..sort((a, b) => key[a] != key[b] ? key[b].compareTo(key[a]) : b - a);
    return [for (final i in idx.take(limit)) t[i]];
  }

  /// 写盘，只写变过的文件。写不进去（手机满了）就留着，下次再写，不影响用。
  Future<void> flush() async {
    if (!_loaded) return;
    final gen = _gen;
    savedAt = _now().millisecondsSinceEpoch;
    _open.dirty = true;
    unsaved = 0;
    for (final c in _chunks.toList()) {
      if (gen != _gen) return;
      if (!c.dirty) continue;
      c.dirty = false;
      try {
        await _store.putJson(c.name, {
          'v': 1,
          'cursor': cursor,
          'seen': fwSeen,
          'lost': lost,
          'cloud': cloudSeen,
          'saved': savedAt,
          'front': front,
          'items': [for (final r in c.rows) r.toJson()],
        });
      } on Object {
        c.dirty = true;
        return;
      }
    }
    while (_dead.isNotEmpty) {
      await _store.remove(_dead.removeLast());
    }
  }

  /// 解绑：那台背夹的记录不再有意义，手机自己的留着。
  Future<void> dropClip() async {
    final mine = [
      for (final r in rows)
        if (r.q == null) r,
    ];
    _dead.addAll(_chunks.map((c) => c.name));
    final next = _open.no + 1;
    _chunks
      ..clear()
      ..add(_Chunk(next));
    mine.forEach(_append);
    cursor = fwSeen = lost = 0;
    await flush();
  }

  /// 用户清空了手机上的数据。文件由内核删，这里只丢内存里的。
  void clear() {
    _gen++;
    _chunks
      ..clear()
      ..add(_Chunk(0));
    _dead.clear();
    cursor = fwSeen = lost = cloudSeen = unsaved = savedAt = 0;
  }
}

/// 记录册：内存里的全部记录，和它们在手机上的文件。谁改了记录都从这里存盘、从这里通知界面。
library;

import 'dart:async';

import '../api.dart';
import '../kernel.dart';
import '../live.dart';
import '../store.dart';
import 'consts.dart';
import 'model.dart';

/// 删过的一条。只记编号、时间、谁删的，不记标题和内容（调研 03 §3.13）。
class Gone {
  Gone(this.at, {required this.byPhone, required this.due});
  final DateTime at;
  final bool byPhone;

  /// 背夹还不知道，连上以后要告诉它。
  bool due;

  Map<String, dynamic> toJson() => {
    'at': at.millisecondsSinceEpoch,
    'by': byPhone ? 'phone' : 'clip',
    // 在手机上删的两边都删；在背夹上删的，手机上的纪要留着。
    'where': byPhone ? 'both' : 'clip',
    if (due) 'due': true,
  };

  static Gone? of(Object? j) {
    if (j is! Map<String, dynamic> || j['at'] is! int) return null;
    return Gone(
      DateTime.fromMillisecondsSinceEpoch(j['at'] as int),
      byPhone: j['by'] == 'phone',
      due: j['due'] == true,
    );
  }
}

class Book {
  Book(this.k, this._rowOf);
  final Kernel k;
  final RecordRow Function(Rec r) _rowOf;

  final _recs = <String, Rec>{};
  final _gone = <String, Gone>{};

  /// 清单里有、内容这次没读出来的。接着留在清单里，下次打开再读：划掉的话就再也没人认它了。
  final _unread = <String>{};
  final _changed = StreamController<String>.broadcast();
  final rows = Cell<List<RecordRow>>(const []);

  /// 哪一条变了。
  Stream<String> get changed => _changed.stream;

  Rec? operator [](String id) => _recs[id];
  Iterable<Rec> get all => _recs.values;

  /// 按背夹用的编号找。
  Rec? byClip(String id) {
    final r = _recs[id];
    if (r != null) return r;
    for (final x in _recs.values) {
      if (x.twin == id) return x;
    }
    return null;
  }

  /// 新的在前。没有开始时间的按第一次见到它的时候排。
  List<Rec> get newest =>
      _recs.values.toList()..sort((a, b) => (b.start ?? b.seenAt).compareTo(a.start ?? a.seenAt));

  Future<void>? _loading;

  /// 读完存盘了。谁先来谁触发：推送、别的模块启动时来存的记录，都可能抢在读完之前；
  /// 那时候写清单，会把清单盖成只剩这一条。
  Future<void> get loaded => _loading ??= _load();

  Future<void> _load() async {
    final g = (await k.store.json(kGoneFile))?['ids'];
    if (g is Map<String, dynamic>) {
      for (final e in g.entries) {
        final v = Gone.of(e.value);
        if (v != null) _gone[e.key] = v;
      }
    }
    final ids = (await k.store.json(kIndexFile))?['ids'];
    // 清单坏了就看目录里有什么；平时不这么做，几百场录音上万个文件，翻一遍很慢。
    final names = ids is List ? ids.whereType<String>().toSet() : await _scan();
    names.removeWhere((id) => !recIdOk(id));
    // 上次删到一半：先把文件删完。
    final half = [
      for (final id in names)
        if (_gone[id]?.byPhone ?? false) id,
    ];
    names.removeAll(half);
    final list = names.toList();
    for (var i = 0; i < list.length; i += kLoadAtOnce) {
      await Future.wait([
        for (final id in list.skip(i).take(kLoadAtOnce))
          k.store.json(metaFile(id)).then((j) {
            j == null ? _unread.add(id) : _recs[id] = Rec.of(id, j);
          }),
      ]);
    }
    // 刚打开时各个模块都在读文件，挤得打不开的这时再来一次。
    for (final id in [..._unread]) {
      await reread(id);
    }
    if (half.isNotEmpty || ids is! List) {
      _ids++;
      try {
        for (final id in half) {
          await k.store.remove(recDir(id));
        }
        await _saveIndex();
      } on Object {
        // 手机满了：下次存记录时补写清单，没删完的下次打开再删。
      }
    }
    refresh();
  }

  /// 没读出来的再读一次。背夹、别的模块又提到它时要先叫这个：当成新的一条来存，会把原来的盖掉。
  Future<void> reread(String id) async {
    if (!_unread.contains(id)) return;
    final j = await k.store.json(metaFile(id));
    if (j == null) return;
    _unread.remove(id);
    _recs.putIfAbsent(id, () => Rec.of(id, j));
    touch(id);
  }

  Future<Set<String>> _scan() async => {
    for (final StoreItem f in await k.store.list('rec'))
      if (f.name.endsWith('/meta.json')) f.name.split('/')[1],
  };

  /// 写一个文件。写不进去多半是手机满了，换成能直接给用户看的话。
  Future<void> write(String name, Map<String, dynamic> v) async {
    try {
      await k.store.putJson(name, v);
    } on Object {
      throw const BrainError('手机存不下了，清出一些空间再试。', fix: Fix.retry, code: 'phone_store');
    }
  }

  /// 清单改过几次、存住的是第几次的。
  int _ids = 0, _idsSaved = 0;

  Future<void> _saveIndex() async {
    final n = _ids;
    await write(kIndexFile, {
      'ids': {..._recs.keys, ..._unread}.toList(),
    });
    if (n > _idsSaved) _idsSaved = n;
  }

  /// 先写清单再写内容：反过来的话，中间断电会留下一个没人认的目录。
  Future<void> add(Rec r) async {
    _recs[r.id] = r;
    _unread.remove(r.id);
    _ids++;
    await save(r);
  }

  /// 存盘并刷新界面。已经删掉的不再写，免得删完又冒出来。
  Future<void> save(Rec r) async {
    if (r.dead) return;
    touch(r.id);
    // 上次清单没写成的先补上：清单里没有的，重启以后就没人认它了。
    if (_idsSaved != _ids) await _saveIndex();
    await write(metaFile(r.id), r.toJson());
  }

  /// 事实没变，但显示要变（连上了、正在传、到点了）。
  void touch(String id) {
    refresh();
    _changed.add(id);
  }

  void refresh() => rows.value = [for (final r in newest) _rowOf(r)];

  /// 全部重新推一遍：连上断开、换了设置以后。
  void touchAll() {
    refresh();
    _recs.keys.toList().forEach(_changed.add);
  }

  /* ---------------- 删除 ---------------- */

  bool isGone(String id) => _gone.containsKey(id);
  bool isDue(String id) => _gone[id]?.due ?? false;

  /// 用户在手机上删的。
  bool deletedHere(String id) => _gone[id]?.byPhone ?? false;

  /// 还没告诉背夹，或者刚告诉：这时背夹还提到它，说的是删之前的事。
  bool justGone(String id) {
    final g = _gone[id];
    return g != null && g.byPhone && (g.due || k.now().difference(g.at).abs() < kGoneEcho);
  }

  List<String> get due => [
    for (final e in _gone.entries)
      if (e.value.due) e.key,
  ];

  Future<void> _saveGone() {
    final now = k.now();
    _gone.removeWhere((_, g) => !g.due && now.difference(g.at) > kGoneKeep);
    return write(kGoneFile, {'ids': _gone});
  }

  /// 先记一笔再删文件，中间断电了下次接着删。手机满得连这一笔都写不下时反过来：先删出地方，再记。
  static Future<void> noteThenDelete(Future<void> Function() note, Future<void> Function() delete) async {
    var noted = true;
    try {
      await note();
    } on BrainError {
      noted = false;
    }
    await delete();
    if (!noted) await note();
  }

  /// 在手机上删。背夹上还有的，记着要告诉它。
  Future<void> remove(Rec r) async {
    r.dead = true;
    _gone[r.id] = Gone(k.now(), byPhone: true, due: r.onClip && r.twin == null);
    if (r.twin case final t?) _gone[t] = Gone(k.now(), byPhone: true, due: r.onClip);
    await noteThenDelete(_saveGone, () => drop(r));
  }

  /// 只从手机上拿掉，不记成「用户删的」。
  Future<void> drop(Rec r) async {
    r.dead = true;
    _recs.remove(r.id);
    _ids++;
    refresh();
    _changed.add(r.id);
    await k.store.remove(recDir(r.id));
    await _saveIndex();
  }

  /// 在背夹上删的，留一笔。
  Future<void> noteClipGone(String id) {
    _gone.putIfAbsent(id, () => Gone(k.now(), byPhone: false, due: false));
    return _saveGone();
  }

  Future<void> told(String id) {
    _gone[id]?.due = false;
    return _saveGone();
  }

  /// 背夹换了一台或清空了，欠它的话不用说了。
  Future<void> forgetDue() {
    for (final g in _gone.values) {
      g.due = false;
    }
    return _saveGone();
  }

  /// 在背夹的「最近删除」里找回来了。
  Future<void> forgive(String id) {
    _gone.remove(id);
    return _saveGone();
  }

  /// 用户清空全部数据。文件由 prefs 统一删。
  void clear() {
    for (final r in _recs.values) {
      r.dead = true;
    }
    final ids = _recs.keys.toList();
    _recs.clear();
    _unread.clear();
    _gone.clear();
    rows.value = const [];
    ids.forEach(_changed.add);
  }
}

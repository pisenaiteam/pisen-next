/// 一份要存盘的数据：内存里一份、盘上一份，永远一样。待办、名片、偏好都用它。
library;

import 'package:pn_protocol/pn_protocol.dart' show ELayer, TraceName;

import '../api.dart' show AppBanner;
import '../kernel.dart';
import '../live.dart';
import '../store.dart';

/// 存的东西坏了，已经从空的开始：记一笔，告诉用户丢了什么、怎么补回来。不说的话，他只会看到东西凭空没了。
void tellBroken(Kernel k, String part, String title, String how, {String? route}) {
  k.trace(TraceName.appPart, ok: false, layer: ELayer.app, s: part);
  k.banner.value = AppBanner(title, '手机上存的那份坏了。$how', level: Level.warn, route: route);
}

class Kept<T> {
  /// [value] 是还没存过时的样子。[tidy]：每次存之前顺手收拾一下。
  /// [blank]：用户刚清空过，盘上那份马上要删，别再去读它。
  Kept(
    this._store,
    this._file,
    T value, {
    required T Function(Map<String, dynamic> j) read,
    required Map<String, dynamic> Function(T v) show,
    T Function(T v)? tidy,
    bool blank = false,
  }) : _v = value,
       _read = read,
       _show = show,
       _tidy = tidy,
       _loaded = blank;

  final Store _store;
  final String _file;
  final T Function(Map<String, dynamic> j) _read;
  final Map<String, dynamic> Function(T v) _show;
  final T Function(T v)? _tidy;

  T _v;
  T get value => _v;

  /// 换上新的一份以后叫一声。
  void Function() onChange = () {};

  /// 盘上那份坏了，读成空的，叫一声。坏的那份 [Store] 改了名留着；存过新的以后不再叫。
  void Function() onBroken = () {};

  Future<void> _tail = Future.value();
  bool _loaded, _closed = false;

  /// 一次一件，排着队来。
  Future<R> _inTurn<R>(Future<R> Function() f) {
    final run = _tail.then((_) => f());
    _tail = run.then((_) {}, onError: (_) {});
    return run;
  }

  /// 读盘。读过就不再读。
  Future<void> load() => _inTurn(_load);

  Future<void> _load() async {
    if (_loaded || _closed) return;
    final Map<String, dynamic>? j;
    final bool broken;
    try {
      j = await _store.json(_file);
      broken = j == null && await _store.bytes('$_file.bad') != null;
    } on Object {
      // 手机重启后还没解锁过时，文件在，却读不出来。当成没有的话，下一次存就把原来的全冲掉了。
      throw const BrainError('手机上存的内容暂时读不出来。解锁一次手机，再打开 App。', fix: Fix.retry, code: 'locked');
    }
    _loaded = true;
    if (broken) onBroken();
    if (j == null) return;
    _v = _read(j);
    onChange();
  }

  /// [f] 照现在的样子算出新的一份，返回 null = 不用改；可以抛 [BrainError] 表示办不了。
  /// 存好了才换上；存不下就抛 [BrainError]，什么都没变。
  Future<T> write(T? Function(T v) f) => _inTurn(() async {
    // 启动时读盘还没读完就来了一条新的：先等读完，不然存下去就只剩这一条。
    await _load();
    final raw = _closed ? null : f(_v);
    if (raw == null) return _v;
    final next = _tidy == null ? raw : _tidy(raw);
    try {
      await _store.putJson(_file, _show(next));
    } on Object {
      throw const BrainError('手机存不下了，这一步没保存。清理一点手机空间再试。', fix: Fix.retry, code: 'io');
    }
    if (_closed) return _v;
    _v = next;
    onChange();
    return next;
  });

  /// 清空手机数据时用：等手里这一次写完，之后谁再写都不算，免得删完又冒出来。
  Future<void> close() {
    _closed = true;
    return _tail;
  }
}

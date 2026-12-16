/// 有人看才更新的 [Live]：没人看的时候不重算、不去背夹取记录，不费电。
library;

import 'dart:async';

import '../live.dart';

final class WatchedLive<T> implements Live<T> {
  WatchedLive(this._make, {required this.onWatch, required DateTime Function() now}) : _now = now;
  final T Function() _make;
  final DateTime Function() _now;

  /// 第一个人开始看、最后一个人不看了，各叫一次。
  final void Function(bool on) onWatch;

  late final StreamController<T> _c = StreamController<T>.broadcast(
    onListen: () => onWatch(true),
    onCancel: () {
      _t?.cancel();
      _t = null;
      onWatch(false);
    },
  );
  T? _v;
  DateTime? _at;
  Timer? _t;

  /// 连着来的变化攒一下再算。
  static const Duration _settle = Duration(milliseconds: 300);

  /// 结果跟时间有关（等太久就算断），所以算好的只管这么久。
  static const Duration _fresh = Duration(seconds: 1);

  @override
  T get value {
    final at = _at, age = at == null ? null : _now().difference(at);
    if (age == null || age.isNegative || age > _fresh) _compute();
    return _v as T;
  }

  void _compute() {
    _v = _make();
    _at = _now();
  }

  /// 底下的数据变了。
  void touch() {
    _at = null;
    if (!_c.hasListener || _t != null) return;
    _t = Timer(_settle, () {
      _t = null;
      _compute();
      _c.add(_v as T);
    });
  }

  @override
  Stream<T> get changes => _c.stream;

  void dispose() => _t?.cancel();
}

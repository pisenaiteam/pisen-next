/// 没办成的先放一放，按 1、5、30 分钟退避（docs/08 第 7 节）。重新连上就清掉。
library;

import 'consts.dart';

class Rest {
  Rest(this._now);
  final DateTime Function() _now;
  final _till = <String, DateTime>{};
  final _n = <String, int>{};

  /// 还要放多久。时间被往回调了，算出来会很久，那就不等了。
  Duration left(String id) {
    final t = _till[id];
    if (t == null) return Duration.zero;
    final d = t.difference(_now());
    return d.isNegative || d > kBackoff.last ? Duration.zero : d;
  }

  bool has(String id) => left(id) > Duration.zero;

  void fail(String id) {
    final n = _n[id] = (_n[id] ?? 0) + 1;
    _till[id] = _now().add(kBackoff[n > kBackoff.length ? kBackoff.length - 1 : n - 1]);
  }

  /// 办成了。返回 true = 之前没成过。
  bool ok(String id) {
    _till.remove(id);
    return _n.remove(id) != null;
  }

  void clear() {
    _till.clear();
    _n.clear();
  }

  /// 最早到点的还要多久；没有是 null。
  Duration? get next {
    Duration? best;
    for (final id in _till.keys) {
      final d = left(id);
      if (d > Duration.zero && (best == null || d < best)) best = d;
    }
    return best;
  }
}

/// 横幅：授权过期、额度用完说一声，同一件事一天最多一次。
library;

import 'dart:async';

import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../kernel.dart';
import '../live.dart';
import 'advice.dart';

/// 横幅显示多久，和升级、办事两个模块一样。
const Duration kBannerStay = Duration(seconds: 8);

/// 用户刚动过这一项，他自己正看着结果，不用再弹。「测试」最慢的是百炼，三步都等到超时约 1 分半。
const Duration kJustTouched = Duration(minutes: 3);

/// 点横幅去的那一页。
String editPage(ServiceId id) => '/services/edit?id=${id.name}';

class Reminder {
  Reminder(this._k, this._save);
  final Kernel _k;

  /// [told] 变了，让外面存盘。
  final void Function() _save;

  /// 「哪一家:什么事:哪一块」→ 哪天说过。
  final told = <String, String>{};
  final _touched = <ServiceId, DateTime>{};

  /// 自己的横幅还没收，或者在等别人的横幅。
  Timer? _wait;
  AppBanner? _mine, _yielded;

  void touched(ServiceId id) => _touched[id] = _k.now();

  /// 有该说的就说一条。在后台不说，回到前台会再来看一遍。
  void check() {
    if (!_k.host.opener.foreground || (_wait?.isActive ?? false)) return;
    for (final id in serviceFields.keys) {
      final s = _k.hub.stateOf(id), what = _matter(id, s);
      if (what == null || told[what] == _today) continue;
      final at = _touched[id];
      final watching = at != null && _k.now().difference(at).abs() < kJustTouched;
      if (!watching && !_myTurn()) return;
      told[what] = _today;
      _save();
      if (watching) continue;
      final (:part, :why) = partOf(id, s.text);
      return show(
        AppBanner(
          '${serviceName(id)}${part.isEmpty ? '' : '的「$part」'}暂时用不了',
          '${sentence(why)}${lossOf(id, s)}',
          level: Level.warn,
          route: editPage(id),
        ),
      );
    }
  }

  /// 要用户去处理、不处理就一直用不了的两件事：授权（含 Key 不对）和额度。别的毛病多半自己会好。
  static String? _matter(ServiceId id, ServiceState s) {
    final kind = switch (s.phase) {
      ServicePhase.needAuth => ServiceErr.auth,
      ServicePhase.problem => explain(id, s.text).kind,
      _ => null,
    };
    if (kind != ServiceErr.auth && kind != ServiceErr.quota) return null;
    return '${id.name}:${kind!.name}:${partOf(id, s.text).part}';
  }

  /// 别人的横幅先让它显示完。有的不会自己收，等过一轮还是它就不等了。
  bool _myTurn() {
    final other = _k.banner.value;
    if (other == null || identical(other, _yielded)) return true;
    _yielded = other;
    _wait = Timer(kBannerStay, check);
    return false;
  }

  String get _today {
    final t = _k.now();
    return '${t.year}-${t.month}-${t.day}';
  }

  void show(AppBanner b) {
    _k.banner.value = _mine = b;
    _yielded = null;
    _wait?.cancel();
    _wait = Timer(kBannerStay, () {
      _takeDown();
      check();
    });
  }

  /// 只收自己的，别人换上去的不碰。
  void _takeDown() {
    if (_mine != null && identical(_k.banner.value, _mine)) _k.banner.value = null;
    _mine = null;
  }

  void clear() {
    close();
    told.clear();
    _touched.clear();
  }

  void close() {
    _wait?.cancel();
    _wait = null;
    _takeDown();
  }
}

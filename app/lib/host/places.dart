import 'package:pn_brain/pn_brain.dart' show HostPlaces;
import 'package:pn_services/pn_services.dart' show Place;

import 'native.dart';
import 'perms.dart';

class NativePlaces implements HostPlaces {
  NativePlaces(this._native, this._perms);
  final Native _native;
  final Perms _perms;

  /// 等定位最多这么久。打车、算路都在等它，宁可退回常用地点也不要让卡片晚到。
  static const Duration limit = Duration(seconds: 8);

  /// 最近一次定位的误差（米），诊断页用。
  double? accuracy;

  /// 不在这里弹授权框：背夹触发时用户可能没在看手机。授权由页面在用到时问。
  @override
  Future<Place?> here() async {
    if (await _perms.status(Perm.location) != PermState.granted) return null;
    try {
      final m = await _native.map('loc.here', {'ms': limit.inMilliseconds});
      final lat = m['lat'] as double?, lng = m['lng'] as double?;
      if (lat == null || lng == null) return null;
      accuracy = m['acc'] as double?;
      return Place('当前位置', lat, lng, crs: 'wgs84');
    } on HostError {
      return null;
    }
  }
}

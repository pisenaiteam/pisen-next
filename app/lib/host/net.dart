import 'package:pn_brain/pn_brain.dart' show HostNet;

import 'native.dart';

class NativeNet implements HostNet {
  NativeNet(this._native);
  final Native _native;

  /// 系统认为现在能上网。是「有网可用」，不保证对方服务器通。
  @override
  Future<bool> online() async {
    try {
      return await _native.call<bool>('net.online') ?? false;
    } on HostError {
      return false;
    }
  }

  /// 两个系统都把 Wi-Fi 名当位置信息：没给定位权限就拿不到；
  /// iPhone 还要开发者账号打开「Access Wi-Fi Information」能力。
  @override
  Future<String?> wifiName() async {
    try {
      final s = await _native.call<String>('net.wifi');
      return s == null || s.isEmpty ? null : s;
    } on HostError {
      return null;
    }
  }
}

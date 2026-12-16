import 'dart:async';

import 'native.dart';

/// App 会问到的系统权限。解释文字和「用到时先解释再问」的流程在 app/ask.dart。
enum Perm {
  bluetooth,
  notifications,

  /// 使用期间的定位。打车起点、Wi-Fi 名都靠它。
  location,
  calendar,

  /// 扫背夹上的码。
  camera,

  /// 安卓：来电状态和接、拒、挂（见 host/phone.dart）。苹果没有。
  phone,
}

enum PermState {
  granted,

  /// 还能弹系统的框。
  ask,

  /// 用户拒绝过，只能去系统设置里开。
  blocked,

  /// 这台设备没有这种能力。
  none,
}

class Perms {
  Perms(this._native);
  final Native _native;

  static PermState _parse(String? s) => PermState.values.asNameMap()[s] ?? PermState.none;

  Future<PermState> status(Perm p) async {
    try {
      return _parse(await _native.call<String>('perm.status', {'p': p.name}));
    } on HostError {
      return PermState.none;
    }
  }

  /// 弹系统的框。界面不要直接调它，走 app/ask.dart，先解释再弹。
  Future<PermState> request(Perm p) async =>
      _parse(await _native.call<String>('perm.request', {'p': p.name}));

  /// 打开系统里这个 App 的设置页。
  Future<void> openSettings(Perm p) => _native.call<void>('perm.settings', {'p': p.name});
}

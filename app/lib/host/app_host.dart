import 'dart:async';

import 'package:flutter/widgets.dart';
import 'package:pn_brain/pn_brain.dart' show Host, HostCloud, HostLinks, HostVersions;

import '../app/dev.dart';
import 'audio.dart';
import 'background.dart';
import 'ble/ble_links.dart';
import 'calendar.dart';
import 'native.dart';
import 'net.dart';
import 'notifier.dart';
import 'opener.dart';
import 'perms.dart';
import 'phone.dart';
import 'places.dart';
import 'serial.dart';
import 'sim_links.dart';
import 'vault.dart';

/// 这台手机（或 Mac）的真实能力。整个 App 只有一份，没有界面时（安卓开机自启、
/// iPhone 被蓝牙叫醒）也会建，所以这里不许碰 BuildContext。
class AppHost implements Host, HostVersions, HostCloud {
  AppHost._(this.env, this.native)
    : perms = Perms(native),
      vault = NativeVault(native),
      notifier = NativeNotifier(native),
      phone = NativePhone(native),
      net = NativeNet(native),
      background = Background(native),
      serial = NativeSerial(native),
      audio = NativeAudio(native, platform: env.platform) {
    places = NativePlaces(native, perms);
    calendar = NativeCalendar(native, perms);
    opener = NativeOpener(native, notifier);
    ble = BleLinks(native, perms, platform: env.platform);
    const sim = String.fromEnvironment('PN_SIM');
    links = sim.isEmpty ? ble : SimLinks(sim, vault);
    opener.foregroundChanges.listen((front) {
      // 用户可能刚去系统设置里改了授权。
      if (front) unawaited(refresh());
    });
  }

  static Future<AppHost> start() async {
    WidgetsFlutterBinding.ensureInitialized();
    final native = Native();
    final host = AppHost._(HostEnv(await native.map('env')), native);
    await host.refresh();
    return host;
  }

  final Native native;
  final HostEnv env;
  final Perms perms;
  final Background background;
  final NativeSerial serial;
  late final BleLinks ble;

  /// 授权、蓝牙开关可能变了，重新看一遍。问完权限后也要调。
  Future<void> refresh() => Future.wait([ble.refresh(), phone.refresh()]);

  @override
  String get dataDir => env.dataDir;
  @override
  String get phoneModel => env.model;
  @override
  String get platform => env.platform;
  @override
  String get appVersion => env.appVersion;
  @override
  String get osVersion => env.osVersion;
  @override
  String get cloudUrl => const String.fromEnvironment('PN_CLOUD');
  @override
  bool get devBuild => kDevBuild;
  @override
  final NativeVault vault;
  @override
  late final HostLinks links;
  @override
  late final NativePlaces places;
  @override
  late final NativeCalendar calendar;
  @override
  final NativeNotifier notifier;
  @override
  late final NativeOpener opener;
  @override
  final NativePhone phone;
  @override
  final NativeAudio audio;
  @override
  final NativeNet net;
  @override
  DateTime now() => DateTime.now();
}

/// 启动时从系统问到、之后不会变的。
class HostEnv {
  const HostEnv(this._m);
  final Map<String, Object?> _m;
  String _s(String k) => _m[k] as String? ?? '';

  /// 'ios' 'android' 'macos'
  String get platform => _s('platform');

  /// App 私有目录，不进备份。
  String get dataDir => _s('dataDir');
  String get model => _s('model');
  String get osVersion => _s('os');

  /// 「0.1.0 (1)」
  String get appVersion => _s('version');
  String get bundleId => _s('bundle');

  /// 这次启动是系统因为蓝牙事件叫醒的（iPhone）或开机自启的（安卓）。
  bool get wokenUp => _m['woken'] == true;
}

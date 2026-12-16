import 'dart:async';

import 'package:flutter/services.dart' show PlatformException;
import 'package:flutter_blue_plus/flutter_blue_plus.dart';
import 'package:pn_brain/pn_brain.dart' show ClipAdv, HostLinks, RadioState;
import 'package:pn_protocol/pn_protocol.dart' show ClipLink, LinkClosed;

import '../native.dart';
import '../perms.dart';
import 'adv.dart';
import 'ble_link.dart';

/// 扫描、连接、手机蓝牙的状态。
class BleLinks implements HostLinks {
  BleLinks(this._native, this._perms, {required this.platform});
  final Native _native;
  final Perms _perms;

  /// 同 Host.platform。
  final String platform;

  final _changes = StreamController<RadioState>.broadcast();
  final _live = <String, BleLink>{};
  Future<void>? _started;
  RadioState _radio = RadioState.unknown;

  @override
  RadioState get radio => _radio;

  @override
  Stream<RadioState> get radioChanges => _changes.stream;

  /// 启动时、回到前台时、问完权限后都调一次。
  ///
  /// 没授权之前不碰蓝牙插件：它一初始化，iPhone 就会弹「允许使用蓝牙」，
  /// 而我们要先向用户解释再弹（调研 02 §1.5）。
  Future<void> refresh() async {
    if (await _perms.status(Perm.bluetooth) != PermState.granted) {
      _set(RadioState.unauthorized);
      return;
    }
    await (_started ??= _start());
  }

  Future<void> _start() async {
    // 插件在调试级别会把收发的字节打到日志里，里面有内容和号码。
    await FlutterBluePlus.setLogLevel(LogLevel.none, color: false);
    // restoreState 必须是第一个生效的设置：App 被系统杀掉后，靠它在背夹回来时被叫醒。
    await FlutterBluePlus.setOptions(showPowerAlert: false, restoreState: true);
    FlutterBluePlus.adapterState.listen(
      (s) => _set(switch (s) {
        BluetoothAdapterState.on => RadioState.on,
        BluetoothAdapterState.unauthorized => RadioState.unauthorized,
        BluetoothAdapterState.unknown || BluetoothAdapterState.turningOn => RadioState.unknown,
        _ => RadioState.off,
      }),
    );
  }

  void _set(RadioState r) {
    if (r == _radio) return;
    _radio = r;
    _changes.add(r);
  }

  /// 连接、扫描之前先看一眼。安卓在没有界面时如果缺权限，插件会直接崩，所以必须挡在前面。
  Future<void> _ready() async {
    await refresh();
    if (_radio == RadioState.unknown) {
      // 刚初始化，等系统报第一次状态。
      await radioChanges
          .firstWhere((r) => r != RadioState.unknown)
          .timeout(const Duration(seconds: 3), onTimeout: () => _radio);
    }
    if (_radio == RadioState.unauthorized) throw const LinkClosed(BleWhy.unauthorized);
    if (_radio == RadioState.off) throw const LinkClosed(BleWhy.radioOff);
  }

  /// 只在前台用：iPhone 后台扫描会合并广播、变得很慢。同一时间只有一个扫描，新的会顶掉旧的。
  /// 没授权、蓝牙没开、安卓 10 和 11 没开定位服务时，给一个 [LinkClosed] 错误然后结束。
  @override
  Stream<ClipAdv> scan() {
    late final StreamController<ClipAdv> out;
    StreamSubscription<List<ScanResult>>? sub;
    var live = true;
    out = StreamController<ClipAdv>(
      onListen: () async {
        try {
          await _ready();
          if (!live) return;
          await FlutterBluePlus.startScan(
            withServices: [Guid(kBindService)],
            continuousUpdates: true,
            oneByOne: true,
          );
          sub = FlutterBluePlus.scanResults.listen((list) {
            for (final r in list) {
              final a = parseClipAdv(
                remoteId: r.device.remoteId.str,
                name: r.advertisementData.advName,
                services: r.advertisementData.serviceUuids.map((g) => g.str128),
                maker: r.advertisementData.manufacturerData,
                rssi: r.rssi,
              );
              if (a != null) out.add(a);
            }
          }, onError: out.addError);
          if (!live) await _stop(sub);
        } catch (e) {
          if (!live) return;
          final needGps = e is PlatformException && '${e.message}'.contains('Location services are required');
          out.addError(needGps ? const LinkClosed(BleWhy.locationOff) : e);
          unawaited(out.close());
        }
      },
      onCancel: () async {
        live = false;
        await _stop(sub);
      },
    );
    return out.stream;
  }

  Future<void> _stop(StreamSubscription<List<ScanResult>>? sub) async {
    if (sub == null) return;
    await sub.cancel();
    try {
      await FlutterBluePlus.stopScan();
    } catch (_) {
      // 蓝牙刚被关掉，扫描已经停了。
    }
  }

  /// [timeout] 超过 [BleLink.hangOver] 时交给系统一直等着（App 在后台也有效），重连用这一种。
  /// 同一台再连一次，会先关掉上一条（包括还在等的）。失败一律抛 [LinkClosed]，原因见 [BleWhy]。
  @override
  Future<ClipLink> connect(String remoteId, {Duration timeout = const Duration(seconds: 15)}) async {
    await _ready();
    await cancel(remoteId);
    final link = _live[remoteId] = BleLink(remoteId);
    try {
      await link.connect(timeout);
      return link;
    } catch (_) {
      if (identical(_live[remoteId], link)) _live.remove(remoteId);
      rethrow;
    }
  }

  /// 断开，或叫停还在等的连接（解绑、换背夹时用）。没连过的什么也不做：
  /// iPhone 把 App 叫醒时，系统可能已经替我们连着了，不能去拆。
  Future<void> cancel(String remoteId) async => _live.remove(remoteId)?.close();

  @override
  Future<bool?> isBonded(String remoteId) async {
    if (platform != 'android') return null;
    if (await _perms.status(Perm.bluetooth) != PermState.granted) return null;
    return await BluetoothDevice.fromId(remoteId).bondState.first == BluetoothBondState.bonded;
  }

  @override
  Future<void> openBluetoothSettings() => _native.call<void>('open.bluetooth');
}

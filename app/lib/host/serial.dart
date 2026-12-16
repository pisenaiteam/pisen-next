import 'dart:async';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart' show UsbLink;

import 'native.dart';

/// 产线用的 USB 串口，只有桌面版有：别的平台 [ports] 是空的，[open] 抛 `unsupported`。
class NativeSerial {
  NativeSerial(this._native);
  final Native _native;
  UsbLink? _link;

  /// 现在插着的，如 `/dev/cu.usbmodem1101`。一台背夹会出现两个：命令串口和日志串口，
  /// 系统不说哪个是哪个，挨个打开问 `dev_info`，答的那个就是。
  Future<List<String>> ports() async {
    try {
      return (await _native.call<List<Object?>>('usb.list') ?? const []).cast<String>();
    } on HostError catch (e) {
      if (e.code == 'unsupported') return const [];
      rethrow;
    }
  }

  /// 打开并包成线路，同一时间只开一个，再开会先关掉上一个。[path] 也可以是模拟器给的伪终端。
  /// 拔掉就是线路断开，插回来要重新打开。
  Future<UsbLink> open(String path) async {
    await _link?.close();
    final rx = StreamController<List<int>>();
    final sub = _native.on('usb').listen((e) {
      if (e['data'] case final Uint8List d) {
        rx.add(d);
      } else {
        unawaited(rx.close());
      }
    });
    try {
      await _native.call<void>('usb.open', {'path': path});
    } on HostError {
      await sub.cancel();
      rethrow;
    }
    return _link = UsbLink(
      rx.stream,
      (b) => _native.call<void>('usb.write', {'data': b}),
      onClose: () async {
        await sub.cancel();
        await _native.call<void>('usb.close');
      },
    );
  }
}

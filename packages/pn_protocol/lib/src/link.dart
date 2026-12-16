/// 线路抽象：一次读写就是一帧，跑在哪种线路上由实现决定。
/// 通道编号和外层格式见 docs/02-协议.md 第 1 节。
library;

import 'dart:typed_data';

/// 通道编号。
abstract final class Chan {
  static const int devInfo = 0x01,
      signedCmd = 0x02,
      bindReq = 0x03,
      bindEvt = 0x04,
      bindState = 0x05;
  static const int ctlRx = 0x10,
      ctlTx = 0x11,
      bulkRx = 0x12,
      bulkTx = 0x13,
      link = 0xF0;
}

enum LineKind { ble, tcp, lan, usb }

enum LinkPhase { connecting, up, down }

/// 线路状态。[encrypted] 为 true 才能用需要加密的通道。
class LinkState {
  const LinkState(
    this.phase, {
    this.encrypted = false,
    this.bonded = false,
    this.reason,
  });
  final LinkPhase phase;
  final bool encrypted;
  final bool bonded;

  /// 断开或失败的原因，只进日志。
  final String? reason;
}

class LinkFrame {
  const LinkFrame(this.chan, this.bytes);
  final int chan;
  final Uint8List bytes;
}

/// 一条连接。蓝牙实现在 App 里（BleLink），其余在本包。
abstract interface class ClipLink {
  LineKind get kind;

  /// 一帧最多多少字节（含 8 字节帧头）。连上后可能变大。
  int get maxFrame;

  LinkState get state;
  Stream<LinkState> get states;

  /// 背夹发来的帧。单订阅者之外的监听者用 asBroadcastStream。
  Stream<LinkFrame> get frames;

  /// 发一帧。[withResponse] 只对蓝牙有意义：控制类要应答，大数据不要。
  /// 返回时表示已经交给系统；线路断了抛 [LinkClosed]。
  Future<void> send(int chan, Uint8List frame, {bool withResponse = true});

  /// 读一次：只有 devInfo 和 bindState 能读。
  Future<Uint8List> read(int chan);

  /// 请求加密。iOS、安卓上会触发系统配对弹窗；模拟器里走 0xF0 的 pair 流程。
  /// [onNumber] 给出六位数时回调，由界面提示用户比对。返回 false = 用户拒绝或超时。
  Future<bool> secure({void Function(int code)? onNumber});

  Future<void> close();
}

class LinkClosed implements Exception {
  const LinkClosed([this.reason]);
  final String? reason;
  @override
  String toString() => 'LinkClosed(${reason ?? ''})';
}

/// 两头都在内存里的线路，给测试和假背夹用。走的也是 0xF0 和「空帧 = 读」，和 TcpLink 只差一个插座。
library;

import 'dart:async';
import 'dart:typed_data';

import '../link.dart';
import 'open_link.dart';

/// 背夹那一头：只认「通道 + 内容」。假背夹、假局域网服务都接在它上面。
abstract interface class ClipEnd {
  /// 手机发来的。单订阅。断开时结束。
  Stream<LinkFrame> get rx;

  /// 断了以后再发不报错，直接没了，和真线路一样。
  void tx(int chan, Uint8List bytes);
  int get maxFrame;

  /// 局域网那条连接继承蓝牙的会话，不走配对。
  bool get isLan;
  void close([String? reason]);
}

class MemoryLink extends OpenLink {
  MemoryLink._(this.maxFrame, {super.ltk, super.confirmNumber});

  /// 一对接好的线。[maxFrame] 默认按蓝牙 MTU 247 来。
  static (MemoryLink, ClipEnd) pair({
    int maxFrame = 244,
    String? ltk,
    Future<bool> Function(int code)? confirmNumber,
  }) {
    final a = MemoryLink._(maxFrame, ltk: ltk, confirmNumber: confirmNumber);
    return (a, a._end = _MemoryEnd(a));
  }

  late final _MemoryEnd _end;

  @override
  final int maxFrame;
  @override
  LineKind get kind => LineKind.tcp;

  @override
  Future<void> transmit(int chan, Uint8List bytes) async {
    if (_end._rx.isClosed) throw LinkClosed(state.reason ?? _end._why);
    _end._rx.add(LinkFrame(chan, Uint8List.fromList(bytes)));
  }

  @override
  Future<void> shut() async => _end._shut();
}

class _MemoryEnd implements ClipEnd {
  _MemoryEnd(this._link);
  final MemoryLink _link;
  final StreamController<LinkFrame> _rx = StreamController();
  String? _why;

  @override
  Stream<LinkFrame> get rx => _rx.stream;
  @override
  int get maxFrame => _link.maxFrame;
  @override
  bool get isLan => false;

  @override
  void tx(int chan, Uint8List bytes) {
    if (_rx.isClosed) return;
    final f = LinkFrame(chan, Uint8List.fromList(bytes));
    // 隔一拍再到，免得两头在同一个调用栈里互相叫
    scheduleMicrotask(() => _link.onRaw(f));
  }

  @override
  void close([String? reason]) {
    _why ??= reason ?? '对方断开';
    _shut();
    scheduleMicrotask(() => _link.onDown(_why));
  }

  void _shut() {
    if (!_rx.isClosed) unawaited(_rx.close());
  }
}

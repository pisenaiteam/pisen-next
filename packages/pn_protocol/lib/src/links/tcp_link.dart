/// 跑在一条 TCP 上的两种线路：连模拟器的 [TcpLink] 和局域网直连的 [LanLink]。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import '../lan_record.dart';
import '../link.dart';
import '../outer.dart';
import 'open_link.dart';

abstract class _SocketLink extends OpenLink {
  _SocketLink(this._socket, {super.ltk, super.confirmNumber, super.pairTimeout, super.readTimeout}) {
    // 控制消息都很小，攒着发会白等 40 毫秒以上
    _socket.setOption(SocketOption.tcpNoDelay, true);
    _sub = _socket.listen(
      (d) {
        try {
          _unwrap(d);
        } on FormatException catch (e) {
          onDown(e.message);
          _socket.destroy();
        }
      },
      onError: (Object e) => onDown('$e'),
      onDone: () {
        onDown('对方断开');
        _socket.destroy();
      },
    );
  }

  final Socket _socket;
  late final StreamSubscription<Uint8List> _sub;
  Future<void> _tail = Future.value();

  Uint8List _wrap(int chan, Uint8List frame);
  void _unwrap(Uint8List data);

  @override
  Future<void> transmit(int chan, Uint8List bytes) {
    final b = _wrap(chan, bytes);
    // 上一次 flush 没完时不能再写，排队
    final job = _tail.then((_) async {
      _socket.add(b);
      await _socket.flush();
    });
    _tail = job.then((_) {}, onError: (_) {});
    return job.onError((Object e, _) {
      onDown('$e');
      throw LinkClosed('$e');
    });
  }

  @override
  Future<void> shut() async {
    await _sub.cancel();
    _socket.destroy();
  }
}

/// 连模拟器。没有加密，只给开发和自动化测试用。
class TcpLink extends _SocketLink {
  TcpLink._(
    super.socket, {
    required this.maxFrame,
    super.ltk,
    super.confirmNumber,
    super.pairTimeout,
    super.readTimeout,
  });

  /// [maxFrame] 默认按蓝牙 MTU 247 来，这样切片、拼包在模拟器里就能测到。
  static Future<TcpLink> connect(
    String host,
    int port, {
    String? ltk,
    int maxFrame = 244,
    Future<bool> Function(int code)? confirmNumber,
    Duration timeout = const Duration(seconds: 5),
    Duration pairTimeout = OpenLink.defPairTimeout,
    Duration readTimeout = OpenLink.defReadTimeout,
  }) async {
    final s = await _connect(host, port, timeout);
    return TcpLink._(
      s,
      maxFrame: maxFrame,
      ltk: ltk,
      confirmNumber: confirmNumber,
      pairTimeout: pairTimeout,
      readTimeout: readTimeout,
    );
  }

  final TcpDecoder _dec = TcpDecoder();

  @override
  final int maxFrame;
  @override
  LineKind get kind => LineKind.tcp;
  @override
  Uint8List _wrap(int chan, Uint8List frame) => TcpCodec.encode(chan, frame);
  @override
  void _unwrap(Uint8List data) => _dec.add(data, onRaw);
}

/// 局域网直连，规则见 docs/02-协议.md 第 8 节。两把钥匙由 `ClipClient.openLan` 算好传进来。
class LanLink extends _SocketLink {
  LanLink._(super.socket, Uint8List kA2c, Uint8List kC2a) : _seal = LanSealer(kA2c), _open = LanOpener(kC2a);

  static Future<LanLink> connect(
    String host,
    int port, {
    required Uint8List kA2c,
    required Uint8List kC2a,
    Duration timeout = const Duration(seconds: 5),
  }) async {
    final l = LanLink._(await _connect(host, port, timeout), kA2c, kC2a);
    // 背夹靠这第一条认出对方有钥匙，解不开就关掉端口
    await l.transmit(Chan.link, utf8.encode(jsonEncode({'lc': 'lan'})));
    return l;
  }

  final LanSealer _seal;
  final LanOpener _open;

  @override
  LineKind get kind => LineKind.lan;

  /// 明文 = 1 字节通道 ‖ 帧。
  @override
  int get maxFrame => kLanPlainMax - 1;

  @override
  Future<Uint8List> read(int chan) => throw UnsupportedError('局域网这条连接只有数据通道');

  @override
  Uint8List _wrap(int chan, Uint8List frame) => _seal.seal(chan, frame);
  @override
  void _unwrap(Uint8List data) => _open.add(data, onRaw);
}

Future<Socket> _connect(String host, int port, Duration timeout) async {
  try {
    return await Socket.connect(host, port, timeout: timeout);
  } on SocketException catch (e) {
    throw LinkClosed(e.message);
  }
}

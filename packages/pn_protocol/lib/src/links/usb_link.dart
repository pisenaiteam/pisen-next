/// USB 命令串口：产线和救机用。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import '../link.dart';
import '../outer.dart';
import 'open_link.dart';

/// 串口由调用方打开：`rx` 是读到的字节，结束就算断开；`write` 写完再返回。
///
/// 这里不配对。[secure] 只是声明「这是产线会话」，之后不用 hello 就能用 `stage` 为 `usb`、`bound_or_usb` 的操作；
/// 背夹不回应这一句，锁定以后产线操作各自回 `denied`。
class UsbLink extends OpenLink {
  UsbLink(
    Stream<List<int>> rx,
    this._write, {
    Future<void> Function()? onClose,
    this.maxFrame = 1024,
    super.readTimeout,
  }) : _onClose = onClose {
    _sub = rx.listen(
      (d) {
        _codec.add(d).forEach(onRaw);
        // 杂字节凑出的假帧头会让后面的真帧一直等着，停一下就放弃它
        _idle?.cancel();
        _idle = Timer(const Duration(milliseconds: 100), () => _codec.idle().forEach(onRaw));
      },
      onError: (Object e) => onDown('$e'),
      onDone: () => onDown('串口断开'),
    );
  }

  final Future<void> Function(Uint8List b) _write;
  final Future<void> Function()? _onClose;
  final UsbCodec _codec = UsbCodec();
  late final StreamSubscription<List<int>> _sub;
  Timer? _idle;
  Future<void> _tail = Future.value();

  @override
  final int maxFrame;
  @override
  LineKind get kind => LineKind.usb;

  @override
  Future<bool> secure({void Function(int code)? onNumber}) async {
    if (state.encrypted) return true;
    await transmit(Chan.link, utf8.encode('{"lc":"usb"}'));
    onSecured();
    return true;
  }

  @override
  Future<void> transmit(int chan, Uint8List bytes) {
    final job = _tail.then((_) => _write(UsbCodec.encode(chan, bytes)));
    _tail = job.then((_) {}, onError: (_) {});
    return job.onError((Object e, _) {
      onDown('$e');
      throw LinkClosed('$e');
    });
  }

  @override
  Future<void> shut() async {
    _idle?.cancel();
    await _sub.cancel();
    await _onClose?.call();
  }
}

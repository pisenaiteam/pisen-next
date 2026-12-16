/// 没有「特征值」的线路要自己说明每帧属于哪个通道。格式见 docs/02-协议.md 第 1 节。
///   TCP：u8 通道 ‖ u16 长度 ‖ 帧
///   USB：0x7E ‖ u8 通道 ‖ u16 长度 ‖ 帧 ‖ u16 CRC16
library;

import 'dart:typed_data';

import 'bytes.dart';
import 'crc.dart';
import 'link.dart';

/// 一帧的上限，两端的缓冲都按它开。
const int kOuterMax = 4096;

bool _known(int chan) => (chan >= 0x01 && chan <= 0x05) || (chan >= 0x10 && chan <= 0x13) || chan == Chan.link;

Uint8List _wrap(int chan, List<int> frame) {
  if (!_known(chan)) throw ArgumentError.value(chan, 'chan', '没有这个通道');
  if (frame.length > kOuterMax) throw ArgumentError.value(frame.length, 'frame', '一帧超过 $kOuterMax 字节');
  return concat([
    [chan],
    u16le(frame.length),
    frame,
  ]);
}

/// 攒字节的缓冲。已经用掉的头部攒到一定量再搬，避免每取一帧就拷一次。
class _Buf {
  Uint8List _b = Uint8List(8192);
  int _r = 0, _w = 0;

  int get length => _w - _r;
  int operator [](int i) => _b[_r + i];
  Uint8List take(int from, int to) => _b.sublist(_r + from, _r + to);

  void add(List<int> d) {
    if (_w + d.length > _b.length) {
      final keep = length;
      final nb = keep + d.length > _b.length ? Uint8List((keep + d.length) * 2) : _b;
      nb.setRange(0, keep, _b, _r);
      _b = nb;
      _r = 0;
      _w = keep;
    }
    _b.setRange(_w, _w + d.length, d);
    _w += d.length;
  }

  void skip(int n) => _r += n;
}

abstract final class TcpCodec {
  static Uint8List encode(int chan, List<int> frame) => _wrap(chan, frame);
}

/// TCP 不丢字节，出现不认识的通道或超长只能是对端写错了，抛 [FormatException]，由线路断开。
class TcpDecoder {
  final _Buf _buf = _Buf();

  void add(List<int> data, void Function(LinkFrame f) onFrame) {
    _buf.add(data);
    while (_buf.length >= 3) {
      final chan = _buf[0], n = _buf[1] | _buf[2] << 8;
      if (!_known(chan) || n > kOuterMax) throw FormatException('外层不对：通道 $chan 长度 $n');
      if (_buf.length < 3 + n) return;
      final f = _buf.take(3, 3 + n);
      _buf.skip(3 + n);
      onFrame(LinkFrame(chan, f));
    }
  }
}

/// USB 命令串口的外层。[add] 可以从一帧的中间开始喂，会自己找到下一帧。
class UsbCodec {
  static const int _sync = 0x7E;

  static Uint8List encode(int chan, List<int> frame) {
    final body = _wrap(chan, frame);
    return concat([
      [_sync],
      body,
      u16le(crc16Usb(body)),
    ]);
  }

  final _Buf _buf = _Buf();

  /// 帧外面的杂字节，以及校验不对的。
  int skipped = 0;
  int badFrames = 0;

  List<LinkFrame> add(List<int> data) {
    _buf.add(data);
    return _scan();
  }

  /// 收了一半、100 ms 没有新字节时调：放弃最前面那个 0x7E，从后面重新找。
  /// 不这样做的话，杂字节凑出来的一个假长度会让后面的真命令一直等着。
  List<LinkFrame> idle() {
    final out = <LinkFrame>[];
    while (_buf.length > 0) {
      _drop();
      out.addAll(_scan());
    }
    return out;
  }

  void _drop() {
    badFrames++;
    skipped++;
    _buf.skip(1);
  }

  List<LinkFrame> _scan() {
    final out = <LinkFrame>[];
    while (true) {
      while (_buf.length > 0 && _buf[0] != _sync) {
        _buf.skip(1);
        skipped++;
      }
      if (_buf.length >= 2 && !_known(_buf[1])) {
        _drop();
        continue;
      }
      if (_buf.length < 4) return out;
      final n = _buf[2] | _buf[3] << 8;
      if (n > kOuterMax) {
        _drop();
        continue;
      }
      if (_buf.length < 6 + n) return out;
      final body = _buf.take(1, 4 + n);
      if (crc16Usb(body) != (_buf[4 + n] | _buf[5 + n] << 8)) {
        _drop();
        continue;
      }
      _buf.skip(6 + n);
      out.add(LinkFrame(body[0], Uint8List.sublistView(body, 3)));
    }
  }
}

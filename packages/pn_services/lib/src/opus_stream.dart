/// 流式的 Ogg Opus：边录边封、边收边拆，再加上不解码的重新打包。
/// 整段的封装和拆封用 pn_protocol 的 muxOggOpus / demuxOggOpus，这里只补它没有的。
library;

import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

/// 一包一页，录一点送一点。对方靠别的信号知道说完了，所以不写结尾标记。
class OggOpusWriter {
  var _seq = 2;
  var _granule = kOggPreSkip;

  /// 开头的两页（OpusHead、OpusTags），音频之前先送。
  Uint8List head() {
    // 借整段封装写出头两页，去掉它最后那一页（27 字节页头 + 1 段 + 1 字节正文）。
    final whole = muxOggOpus([Uint8List(1)]);
    return Uint8List.sublistView(whole, 0, whole.length - 29);
  }

  Uint8List page(Uint8List packet) {
    _granule += (48 * opusPacketMs(packet)).round();
    final segs = packet.length ~/ 255 + 1;
    final out = Uint8List(27 + segs + packet.length);
    final v = ByteData.sublistView(out)
      ..setUint64(6, _granule, Endian.little)
      ..setUint32(14, kOggSerial, Endian.little)
      ..setUint32(18, _seq++, Endian.little);
    out
      ..setAll(0, 'OggS'.codeUnits)
      ..[26] = segs
      ..fillRange(27, 26 + segs, 255)
      ..[26 + segs] = packet.length % 255
      ..setAll(27 + segs, packet);
    v.setUint32(22, oggCrc32(out), Endian.little);
    return out;
  }
}

/// 收到一块拆一块。页可以跨块，包可以跨页；坏页跳过，从下一个页头接着读；
/// 中途换一条新流（再来一遍 OpusHead）也接得上。
class OggOpusReader {
  var _buf = Uint8List(0);
  final _part = BytesBuilder();
  var _inPacket = false;

  /// 喂一块，拿到这一块凑齐的 Opus 包。
  List<Uint8List> add(List<int> chunk) {
    final d = Uint8List(_buf.length + chunk.length)
      ..setAll(0, _buf)
      ..setAll(_buf.length, chunk);
    final out = <Uint8List>[];
    var p = 0;
    while (true) {
      p = _sync(d, p);
      if (p + 27 > d.length) break;
      final body = p + 27 + d[p + 26];
      if (body > d.length) break;
      var end = body;
      for (var i = p + 27; i < body; i++) {
        end += d[i];
      }
      if (end > d.length) break;
      if (_crcOk(d, p, end)) {
        _page(d, p, body, out);
        p = end;
      } else {
        _drop();
        p += 4;
      }
    }
    _buf = Uint8List.fromList(Uint8List.sublistView(d, p));
    return out;
  }

  void _drop() {
    _part.clear();
    _inPacket = false;
  }

  void _page(Uint8List d, int p, int body, List<Uint8List> out) {
    final continued = d[p + 5] & 1 != 0;
    // 上一页的半个包在这页没有下文，或者这页接的是没见过的半个包，都不要。
    if (!continued) _drop();
    var skip = continued && !_inPacket;
    var o = body;
    for (var i = p + 27; i < body; i++) {
      final n = d[i];
      if (!skip) _part.add(Uint8List.sublistView(d, o, o + n));
      o += n;
      _inPacket = n == 255 && !skip;
      if (n == 255) continue;
      final packet = _part.takeBytes();
      if (!skip && packet.isNotEmpty && !_isHeader(packet)) out.add(packet);
      skip = false;
    }
  }

  static bool _isHeader(Uint8List p) =>
      p.length >= 8 &&
      const {'OpusHead', 'OpusTags'}.contains(String.fromCharCodes(Uint8List.sublistView(p, 0, 8)));

  /// 下一个页头的位置；没有就停在还可能是页头开头的地方。
  static int _sync(Uint8List d, int p) {
    const mark = [0x4F, 0x67, 0x67, 0x53];
    for (; p < d.length; p++) {
      var k = 0;
      while (k < 4 && p + k < d.length && d[p + k] == mark[k]) {
        k++;
      }
      if (k == 4 || p + k == d.length) return p;
    }
    return p;
  }

  static bool _crcOk(Uint8List d, int p, int end) {
    var c = oggCrc32(Uint8List.sublistView(d, p, p + 22));
    c = oggCrc32(const [0, 0, 0, 0], c);
    c = oggCrc32(Uint8List.sublistView(d, p + 26, end), c);
    return c == ByteData.sublistView(d, p + 22, p + 26).getUint32(0, Endian.little);
  }
}

/// 把短帧合成 [targetMs] 一包，不解码：RFC 6716 §3.2 允许一个包里装多帧，只要编码方式相同。
///
/// 拼不出整数倍的（40 ms 的帧、中途换了编码方式、最后一点尾巴）按实际长度给，不补静音。
class OpusRepacker {
  OpusRepacker({this.targetMs = 60});
  final double targetMs;

  /// 编码方式：首字节去掉低两位。
  var _cfg = -1;
  var _ms = 0.0;
  final _frames = <Uint8List>[];

  List<Uint8List> add(Uint8List packet) {
    final out = <Uint8List>[];
    if (packet.isEmpty) return out;
    final cfg = packet[0] & 0xFC;
    final each = opusPacketMs([cfg]);
    for (final f in opusFrames(packet)) {
      if (_frames.isNotEmpty && (cfg != _cfg || _ms + each > targetMs)) out.add(_take());
      _cfg = cfg;
      _frames.add(f);
      _ms += each;
      if (_ms >= targetMs) out.add(_take());
    }
    return out;
  }

  /// 剩下的尾巴。
  List<Uint8List> flush() => _frames.isEmpty ? const [] : [_take()];

  Uint8List _take() {
    final b = BytesBuilder();
    if (_frames.length == 1) {
      b.addByte(_cfg);
    } else {
      b
        ..addByte(_cfg | 3)
        ..addByte(0x80 | _frames.length);
      for (final f in _frames.take(_frames.length - 1)) {
        final n = f.length;
        if (n < 252) {
          b.addByte(n);
        } else {
          final low = 252 + (n & 3);
          b
            ..addByte(low)
            ..addByte((n - low) ~/ 4);
        }
      }
    }
    _frames.forEach(b.add);
    _frames.clear();
    _ms = 0;
    return b.takeBytes();
  }
}

/// 拆出一个 Opus 包里的各帧。包坏了给空列表。
List<Uint8List> opusFrames(Uint8List p) {
  var o = 1;
  Uint8List cut(int n) {
    if (n < 0 || o + n > p.length) throw const FormatException('Opus 包长度不对');
    o += n;
    return Uint8List.sublistView(p, o - n, o);
  }

  int length() {
    final a = cut(1)[0];
    return a < 252 ? a : a + 4 * cut(1)[0];
  }

  try {
    switch (p[0] & 3) {
      case 0:
        return [cut(p.length - 1)];
      case 1:
        if (p.length.isEven) return const [];
        final n = (p.length - 1) ~/ 2;
        return [cut(n), cut(n)];
      case 2:
        final n = length();
        return [cut(n), cut(p.length - o)];
      default:
        final h = cut(1)[0];
        final count = h & 63;
        if (count == 0) return const [];
        var pad = 0;
        if (h & 0x40 != 0) {
          int b;
          do {
            b = cut(1)[0];
            pad += b == 255 ? 254 : b;
          } while (b == 255);
        }
        if (h & 0x80 == 0) {
          final n = (p.length - o - pad) ~/ count;
          return [for (var i = 0; i < count; i++) cut(n)];
        }
        final lens = [for (var i = 1; i < count; i++) length()];
        return [for (final n in lens) cut(n), cut(p.length - pad - o)];
    }
  } on FormatException {
    return const [];
  }
}

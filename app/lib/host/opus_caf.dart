/// Ogg Opus 换成 CAF 外壳，音频数据一个字节不动。
///
/// 苹果的系统播放器能解 Opus，外壳要用 CAF。macOS 27 实测已经能直接放 Ogg，
/// 但最低支持的 iOS 17 没查到官方说支持，所以一律换壳，不按系统版本分两条路。
/// CAF 格式见 Apple Core Audio Format Specification 1.0（developer.apple.com/library/archive，
/// 「CAF File Format」一章）：整数大端；packet table 里的长度用 7 位一组的变长整数。
library;

import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart' show demuxOggOpus, opusPacketMs;

/// 输入不是 Ogg Opus 时抛 [FormatException]。
Uint8List oggOpusToCaf(Uint8List ogg) {
  final o = demuxOggOpus(ogg);
  final packets = [
    for (final p in o.packets)
      if (opusPacketMs(p) > 0) p,
  ];
  if (packets.isEmpty) throw const FormatException('这段录音是空的');

  // Opus 一律按 48 kHz 计数。每包一样长就写进 desc；不一样长写 0，再在包表里逐包写。
  final frames = [for (final p in packets) (opusPacketMs(p) * 48).round()];
  final fixed = frames.every((f) => f == frames.first);
  final total = frames.fold(0, (a, b) => a + b);

  final table = BytesBuilder();
  void varint(int v) {
    final b = <int>[v & 0x7F];
    for (v >>= 7; v > 0; v >>= 7) {
      b.insert(0, v & 0x7F | 0x80);
    }
    table.add(b);
  }

  for (final (i, p) in packets.indexed) {
    varint(p.length);
    if (!fixed) varint(frames[i]);
  }

  final out = BytesBuilder(copy: false);
  void chunk(String type, List<Uint8List> body) {
    final size = body.fold(0, (a, b) => a + b.length);
    out
      ..add(ascii.encode(type))
      ..add((ByteData(8)..setInt64(0, size)).buffer.asUint8List());
    body.forEach(out.add);
  }

  out
    ..add(ascii.encode('caff'))
    ..add(const [0, 1, 0, 0]);
  chunk('desc', [
    (ByteData(32)
          ..setFloat64(0, 48000)
          ..setUint32(8, 0x6F707573) // 'opus'
          ..setUint32(12, 0)
          ..setUint32(16, 0)
          ..setUint32(20, fixed ? frames.first : 0)
          ..setUint32(24, o.channels)
          ..setUint32(28, 0))
        .buffer
        .asUint8List(),
  ]);
  // 最后一页的 granule 比包的总长短，说明结尾有凑数的静音，播放时要掐掉。
  final played = o.granule > 0 && o.granule < total ? o.granule : total;
  chunk('pakt', [
    (ByteData(24)
          ..setInt64(0, packets.length)
          ..setInt64(8, played - o.preSkip)
          ..setInt32(16, o.preSkip)
          ..setInt32(20, total - played))
        .buffer
        .asUint8List(),
    table.takeBytes(),
  ]);
  chunk('data', [Uint8List(4), ...packets]);
  return out.takeBytes();
}

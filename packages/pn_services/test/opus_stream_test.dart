import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/src/opus_stream.dart';
import 'package:test/test.dart';

/// 造一个假包：[cfg] 是编码方式（0–31），里面的内容随便，拆装不看内容。
Uint8List pkt(int cfg, int size, int seed) {
  final r = Random(seed);
  return Uint8List.fromList([cfg << 3, for (var i = 0; i < size; i++) r.nextInt(256)]);
}

void main() {
  group('边录边封', () {
    test('拼起来是一份正常的 Ogg Opus', () {
      final packets = [for (var i = 0; i < 40; i++) pkt(11, i == 7 ? 600 : 100 + i, i)];
      final w = OggOpusWriter();
      final out = BytesBuilder()..add(w.head());
      for (final p in packets) {
        out.add(w.page(p));
      }
      final back = demuxOggOpus(out.takeBytes());
      expect(back.packets, packets);
      expect(back.inputRate, 16000);
      expect(back.duration.inMilliseconds, 40 * 60);
    });

    test('长度正好是 255 的倍数也能封', () {
      final p = pkt(11, 509, 1);
      final w = OggOpusWriter();
      expect(demuxOggOpus(Uint8List.fromList([...w.head(), ...w.page(p)])).packets.single, p);
    });
  });

  group('边收边拆', () {
    final packets = [for (var i = 0; i < 50; i++) pkt(11, 40 + i * 13, i)];
    final whole = muxOggOpus(packets);

    test('切成任意大小的块，拆出来都一样', () {
      for (final size in [1, 7, 100, 4096, whole.length]) {
        final r = OggOpusReader();
        final got = <Uint8List>[];
        for (var i = 0; i < whole.length; i += size) {
          got.addAll(r.add(Uint8List.sublistView(whole, i, min(i + size, whole.length))));
        }
        expect(got, packets, reason: '一块 $size 字节');
      }
    });

    test('一个包跨两页也能接上', () {
      // 手工把一个 300 字节的包拆到两页：第一页 255，第二页 45。
      final p = pkt(11, 299, 3);
      final got = OggOpusReader().add([
        ...OggOpusWriter().head(),
        ..._rawPage(0, 2, [255], p.sublist(0, 255)),
        ..._rawPage(1, 3, [45], p.sublist(255)),
      ]);
      expect(got.single, p);
    });

    test('跨页的包丢了前半截，后半截不要，后面的照常', () {
      final good = pkt(11, 20, 9);
      final got = OggOpusReader().add([
        ..._rawPage(1, 3, [45, 21], [...List.filled(45, 1), ...good]),
      ]);
      expect(got.single, good);
    });

    test('一页坏了只丢这一页', () {
      final w = OggOpusWriter();
      final a = w.head(), b = w.page(packets[0]), c = w.page(packets[1]), d = w.page(packets[2]);
      c[40] ^= 0xFF;
      expect(OggOpusReader().add([...a, ...b, ...c, ...d]), [packets[0], packets[2]]);
    });

    test('前面有杂字节、中途换一条新流，都接得上', () {
      final got = OggOpusReader().add([1, 2, 0x4F, 0x67, ...whole, ...whole]);
      expect(got, [...packets, ...packets]);
    });
  });

  group('重新打包', () {
    List<Uint8List> run(Iterable<Uint8List> src) {
      final r = OpusRepacker();
      return [for (final p in src) ...r.add(p), ...r.flush()];
    }

    test('20 ms 的三帧合成一个 60 ms 的包，帧内容不变', () {
      final src = [for (var i = 0; i < 9; i++) pkt(9, i == 4 ? 400 : 30 + i, i)];
      final out = run(src);
      expect(out.map(opusPacketMs), [60, 60, 60]);
      expect(out.expand(opusFrames), src.map((p) => p.sublist(1)));
      expect(out.every((p) => p[0] >> 3 == 9), isTrue);
    });

    test('已经是 60 ms 的原样给', () {
      final src = [pkt(11, 90, 1), pkt(11, 91, 2)];
      expect(run(src), src);
    });

    test('120 ms 的包拆成两个 60 ms', () {
      final a = pkt(11, 50, 1).sublist(1), b = pkt(11, 60, 2).sublist(1);
      final two = Uint8List.fromList([11 << 3 | 2, 50, ...a, ...b]);
      final out = run([two]);
      expect(out.map(opusPacketMs), [60, 60]);
      expect(out.expand(opusFrames), [a, b]);
    });

    test('最后不足 60 ms 的按实际长度给', () {
      expect(run([for (var i = 0; i < 4; i++) pkt(9, 10, i)]).map(opusPacketMs), [60, 20]);
    });

    test('中途换了编码方式，不混在一个包里', () {
      final out = run([pkt(9, 10, 1), pkt(23, 10, 2), pkt(23, 10, 3)]);
      expect(out.map((p) => p[0] >> 3), [9, 23]);
      expect(out.map(opusPacketMs), [20, 40]);
    });

    test('40 ms 的帧凑不出 60，一帧一包', () {
      expect(run([pkt(10, 10, 1), pkt(10, 10, 2)]).map(opusPacketMs), [40, 40]);
    });

    test('四种装法都拆得对', () {
      final f = [for (var i = 0; i < 3; i++) pkt(9, 5, i).sublist(1)];
      expect(opusFrames(Uint8List.fromList([9 << 3 | 1, ...f[0], ...f[1]])), [f[0], f[1]]);
      // 等长的三帧，带 3 字节填充
      expect(opusFrames(Uint8List.fromList([9 << 3 | 3, 0x43, 3, ...f[0], ...f[1], ...f[2], 0, 0, 0])), f);
      // 不等长的两帧，长度分别用一个字节和两个字节写
      final long = pkt(9, 300, 5).sublist(1);
      expect(opusFrames(Uint8List.fromList([9 << 3 | 3, 0x83, 5, 252, 12, ...f[0], ...long, 7])), [
        f[0],
        long,
        [7],
      ]);
    });

    test('坏包不炸，当没有', () {
      expect(opusFrames(Uint8List.fromList([9 << 3 | 1, 1])), isEmpty);
      expect(opusFrames(Uint8List.fromList([9 << 3 | 2, 200, 1])), isEmpty);
      expect(opusFrames(Uint8List.fromList([9 << 3 | 3])), isEmpty);
      expect(opusFrames(Uint8List.fromList([9 << 3 | 3, 0x80])), isEmpty);
    });
  });
}

Uint8List _rawPage(int type, int seq, List<int> lace, List<int> body) {
  final b = Uint8List(27 + lace.length + body.length)
    ..setAll(0, 'OggS'.codeUnits)
    ..[5] = type
    ..[26] = lace.length
    ..setAll(27, lace)
    ..setAll(27 + lace.length, body);
  final v = ByteData.sublistView(b)
    ..setUint32(14, kOggSerial, Endian.little)
    ..setUint32(18, seq, Endian.little);
  v.setUint32(22, oggCrc32(b), Endian.little);
  return b;
}

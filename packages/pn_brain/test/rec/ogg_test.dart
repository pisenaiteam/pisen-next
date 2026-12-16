import 'dart:typed_data';

import 'package:pn_brain/src/rec/ogg.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

/// 能认出来的包：60 毫秒的头 + 段号 + 序号，长短不一。
Uint8List pkt(int seg, int i) => Uint8List(3 + i % 300)
  ..[0] = 0x58
  ..[1] = seg
  ..[2] = i & 0xff;

List<Uint8List> packets(int seg, int n) => [for (var i = 0; i < n; i++) pkt(seg, i)];

void main() {
  test('接起来：包一个不少、顺序对、总时长对、能正常拆开', () {
    final a = packets(1, 1000), b = packets(2, 40);
    final j = OggJoin()
      ..add(muxOggOpus(a))
      ..add(muxOggOpus(b, serial: 7, packetsPerPage: 3));
    expect(j.ms, 1040 * 60);
    final o = demuxOggOpus(j.done());
    expect(o.complete, isTrue);
    expect(o.packets, [...a, ...b]);
    expect(o.duration, const Duration(milliseconds: 1040 * 60));
    expect(o.preSkip, kOggPreSkip);
  });

  test('每一页的校验、序号、开头结尾标志都对', () {
    final d =
        (OggJoin()
              ..add(muxOggOpus(packets(1, 50)))
              ..add(muxOggOpus(packets(2, 50))))
            .done();
    var p = 0, seq = 0, last = -1;
    while (p < d.length) {
      final n = d[p + 26];
      final size = 27 + n + d.sublist(p + 27, p + 27 + n).fold<int>(0, (a, v) => a + v);
      final page = Uint8List.fromList(d.sublist(p, p + size));
      final v = ByteData.sublistView(page);
      final crc = v.getUint32(22, Endian.little);
      v.setUint32(22, 0, Endian.little);
      expect(oggCrc32(page), crc);
      expect(v.getUint32(18, Endian.little), seq++);
      expect(v.getUint32(14, Endian.little), kOggSerial);
      expect(page[5] & 2 != 0, p == 0);
      expect(page[5] & 4 != 0, p + size == d.length);
      final g = v.getInt64(6, Endian.little);
      expect(g, greaterThanOrEqualTo(last));
      last = g;
      p += size;
    }
    expect(p, d.length);
  });

  test('中间缺一段：补静音，后面的时间不往前挪', () {
    final j = OggJoin()..add(muxOggOpus(packets(1, 10)), at: 0);
    expect(j.ms, 600);
    j.add(muxOggOpus(packets(3, 10)), at: 60000);
    expect(j.ms, 60600);
    final o = demuxOggOpus(j.done());
    expect(o.packets.length, 1010);
    expect(o.packets[10], [0x58]);
    expect(o.packets[1000], pkt(3, 0));
  });

  test('从一段的中间开始', () {
    final j = OggJoin()..add(muxOggOpus(packets(1, 100)), skip: 30);
    final o = demuxOggOpus(j.done());
    expect(o.packets.length, 70);
    expect(o.packets.first, pkt(1, 30));
    expect(j.ms, 4200);
  });

  test('不是声音的抛 FormatException，断电截断的用前面好的', () {
    expect(() => OggJoin().add(Uint8List(100)), throwsFormatException);
    final whole = muxOggOpus(packets(1, 160));
    final j = OggJoin()..add(Uint8List.sublistView(whole, 0, whole.length - 50));
    expect(demuxOggOpus(j.done()).packets.length, 144);
  });
}

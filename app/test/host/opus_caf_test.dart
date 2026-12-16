import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/host/opus_caf.dart';
import 'package:pn_protocol/pn_protocol.dart' show demuxOggOpus, opusPacketMs;

/// 照 CAF 规范另写的读法，不用被测代码里的任何东西。
Map<String, ByteData> _chunks(Uint8List caf) {
  final d = ByteData.sublistView(caf);
  expect(ascii.decode(caf.sublist(0, 4)), 'caff');
  expect(d.getUint16(4), 1);
  final out = <String, ByteData>{};
  for (var at = 8; at < caf.length;) {
    final size = d.getInt64(at + 4);
    out[ascii.decode(caf.sublist(at, at + 4))] = ByteData.sublistView(caf, at + 12, at + 12 + size);
    at += 12 + size;
  }
  return out;
}

List<int> _varints(ByteData d, int from) {
  final out = <int>[];
  var v = 0;
  for (var i = from; i < d.lengthInBytes; i++) {
    final b = d.getUint8(i);
    v = v << 7 | b & 0x7F;
    if (b & 0x80 == 0) {
      out.add(v);
      v = 0;
    }
  }
  return out;
}

void main() {
  final ogg = File('assets/probe/chime.ogg').readAsBytesSync();

  test('只换外壳：每一包的内容、数量、时长都和原来一样', () {
    final src = demuxOggOpus(ogg);
    final c = _chunks(oggOpusToCaf(ogg));
    expect(c.keys, ['desc', 'pakt', 'data']);

    final desc = c['desc']!;
    expect(desc.getFloat64(0), 48000);
    expect(desc.getUint32(8), 0x6F707573);
    expect(desc.getUint32(24), src.channels);

    final pakt = c['pakt']!;
    final count = pakt.getInt64(0),
        played = pakt.getInt64(8),
        lead = pakt.getInt32(16),
        tail = pakt.getInt32(20);
    expect(count, src.packets.length);
    final frames = src.packets.fold<double>(0, (a, p) => a + opusPacketMs(p) * 48).round();
    // 开头、正片、结尾三段加起来正好是全部。
    expect(lead + played + tail, frames);
    expect(lead, src.preSkip);

    final sizes = _varints(pakt, 24);
    expect(sizes, [for (final p in src.packets) p.length]);
    final data = c['data']!;
    var at = 4;
    for (final p in src.packets) {
      expect(Uint8List.sublistView(data, at, at + p.length), p);
      at += p.length;
    }
    expect(at, data.lengthInBytes);
  });

  test('不是 Ogg Opus：报错，不交给播放器去碰运气', () {
    expect(() => oggOpusToCaf(Uint8List.fromList(utf8.encode('RIFF....WAVE'))), throwsFormatException);
    expect(() => oggOpusToCaf(Uint8List(0)), throwsFormatException);
  });
}

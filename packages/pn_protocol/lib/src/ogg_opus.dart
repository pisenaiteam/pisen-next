/// Ogg Opus 的封装和拆封（RFC 3533、RFC 7845）。不解码，只搬包。
/// 封装的算法和默认参数沿用旧 App 的 ogg_opus.dart，逐字节一致（样本见 protocol/fixtures/ogg.json）。
library;

import 'dart:convert';
import 'dart:typed_data';

const int kOggSerial = 0x42435650;
const int kOggPreSkip = 312;
const String kOggVendor = 'backclip-voice-relay';

final List<int> _t = List<int>.generate(256, (i) {
  var r = i << 24;
  for (var k = 0; k < 8; k++) {
    r = (r & 0x80000000 != 0 ? r << 1 ^ 0x04C11DB7 : r << 1) & 0xFFFFFFFF;
  }
  return r;
});

/// Ogg 页的校验：多项式 0x04C11DB7，不反射，初值 0，不异或。和 crc32 不是一回事。
int oggCrc32(List<int> data, [int seed = 0]) {
  var c = seed;
  for (var i = 0; i < data.length; i++) {
    c = (c << 8 & 0xFFFFFFFF) ^ _t[(c >> 24 & 0xFF) ^ data[i]];
  }
  return c;
}

/// 一个 Opus 包有多长（毫秒）。包坏了返回 0。算法见 RFC 6716 第 3.1 节。
double opusPacketMs(List<int> p) {
  if (p.isEmpty) return 0;
  final cfg = p[0] >> 3;
  final frame = cfg < 12
      ? const [10.0, 20.0, 40.0, 60.0][cfg & 3]
      : cfg < 16
      ? const [10.0, 20.0][cfg & 1]
      : const [2.5, 5.0, 10.0, 20.0][cfg & 3];
  final n = switch (p[0] & 3) {
    0 => 1,
    1 || 2 => 2,
    _ => p.length > 1 ? p[1] & 63 : 0,
  };
  return frame * n;
}

Uint8List _page(int type, int granule, int serial, int seq, List<Uint8List> packets) {
  final lace = <int>[
    for (final p in packets) ...[...List.filled(p.length ~/ 255, 255), p.length % 255],
  ];
  if (lace.length > 255) throw ArgumentError('一页放不下这么多段');
  final page = Uint8List(27 + lace.length + packets.fold<int>(0, (a, p) => a + p.length));
  final v = ByteData.sublistView(page);
  page.setAll(0, 'OggS'.codeUnits);
  page[5] = type;
  v.setUint64(6, granule, Endian.little);
  v.setUint32(14, serial, Endian.little);
  v.setUint32(18, seq, Endian.little);
  page[26] = lace.length;
  page.setAll(27, lace);
  var o = 27 + lace.length;
  for (final p in packets) {
    page.setAll(o, p);
    o += p.length;
  }
  v.setUint32(22, oggCrc32(page), Endian.little);
  return page;
}

Uint8List _head(int channels, int inputRate) {
  final b = Uint8List(19)..setAll(0, 'OpusHead'.codeUnits);
  b[8] = 1;
  b[9] = channels;
  ByteData.sublistView(b)
    ..setUint16(10, kOggPreSkip, Endian.little)
    ..setUint32(12, inputRate, Endian.little);
  return b;
}

Uint8List _tags(String vendor) {
  final raw = utf8.encode(vendor);
  final b = Uint8List(16 + raw.length)..setAll(0, 'OpusTags'.codeUnits);
  ByteData.sublistView(b).setUint32(8, raw.length, Endian.little);
  b.setAll(12, raw);
  return b;
}

/// 裸 Opus 包 → Ogg Opus。granule 一律按 48 kHz 计，和输入采样率无关。空包丢掉，一个包都没有时抛 [ArgumentError]。
Uint8List muxOggOpus(
  Iterable<Uint8List> packets, {
  int frameMs = 60,
  int channels = 1,
  int inputRate = 16000,
  int serial = kOggSerial,
  int packetsPerPage = 16,
  String vendor = kOggVendor,
}) {
  final all = packets.where((p) => p.isNotEmpty).toList();
  if (all.isEmpty) throw ArgumentError('没有 Opus 包');
  final out = BytesBuilder(copy: false)
    ..add(_page(2, 0, serial, 0, [_head(channels, inputRate)]))
    ..add(_page(0, 0, serial, 1, [_tags(vendor)]));
  var seq = 2, granule = kOggPreSkip, segs = 0;
  var batch = <Uint8List>[];
  void flush(bool last) {
    out.add(_page(last ? 4 : 0, granule, serial, seq++, batch));
    batch = [];
    segs = 0;
  }

  for (final (i, p) in all.indexed) {
    final need = p.length ~/ 255 + 1;
    // 一页最多 255 段，包特别大时提前换页
    if (batch.isNotEmpty && segs + need > 255) flush(false);
    batch.add(p);
    segs += need;
    granule += 48 * frameMs;
    final last = i == all.length - 1;
    if (batch.length >= packetsPerPage || last) flush(last);
  }
  return out.takeBytes();
}

/// 拆出来的 Ogg Opus。
class OggOpus {
  OggOpus._(this.packets, this.channels, this.preSkip, this.inputRate, this.vendor, this.granule, this.complete);
  final List<Uint8List> packets;
  final int channels;
  final int preSkip;
  final int inputRate;
  final String vendor;

  /// 最后一个好页的 granule，48 kHz。
  final int granule;

  /// 有没有读到正常的结尾。断电留下的录音没有，前面的好页照样能用。
  final bool complete;

  Duration get duration => Duration(microseconds: granule <= preSkip ? 0 : (granule - preSkip) * 1000000 ~/ 48000);
}

/// Ogg Opus → 裸 Opus 包。只取第一条流。
/// 中途遇到坏页就停下，前面的都算数（[OggOpus.complete] 为 false）；连头都不对才抛 [FormatException]。
OggOpus demuxOggOpus(Uint8List d) {
  final packets = <Uint8List>[];
  final part = BytesBuilder();
  Uint8List? head, tags;
  var p = 0, granule = 0, complete = false;
  int? serial;
  while (p < d.length && !complete) {
    final page = _pageAt(d, p);
    if (page == null) break;
    p += page.size;
    serial ??= page.serial;
    if (page.serial != serial) continue;
    // 这页接着上一页没完的包，可上一页我们没有；或者反过来。半个包不能要
    if (page.continued != part.isNotEmpty) part.clear();
    var skip = page.continued && part.isEmpty;
    var o = page.body;
    for (final n in page.lace) {
      if (!skip) part.add(Uint8List.sublistView(d, o, o + n));
      o += n;
      if (n == 255) continue;
      if (skip) {
        skip = false;
        continue;
      }
      final pkt = part.takeBytes();
      if (head == null) {
        head = pkt;
        if (pkt.length < 19 || String.fromCharCodes(pkt, 0, 8) != 'OpusHead') throw const FormatException('不是 Ogg Opus');
      } else if (tags == null) {
        tags = pkt;
      } else if (pkt.isNotEmpty) {
        packets.add(pkt);
      }
    }
    if (page.granule >= 0) granule = page.granule;
    complete = page.last;
  }
  if (head == null) throw const FormatException('不是 Ogg Opus');
  final h = ByteData.sublistView(head);
  return OggOpus._(
    packets,
    head[9],
    h.getUint16(10, Endian.little),
    h.getUint32(12, Endian.little),
    _vendor(tags),
    granule,
    complete,
  );
}

String _vendor(Uint8List? t) {
  if (t == null || t.length < 12) return '';
  final n = ByteData.sublistView(t).getUint32(8, Endian.little);
  return utf8.decode(t.sublist(12, 12 + n > t.length ? t.length : 12 + n), allowMalformed: true);
}

class _Page {
  _Page(this.size, this.body, this.lace, this.serial, this.granule, this.continued, this.last);
  final int size, body, serial, granule;
  final Uint8List lace;
  final bool continued, last;
}

_Page? _pageAt(Uint8List d, int p) {
  if (p + 27 > d.length || d[p] != 0x4F || d[p + 1] != 0x67 || d[p + 2] != 0x67 || d[p + 3] != 0x53) return null;
  final nseg = d[p + 26], body = p + 27 + nseg;
  if (body > d.length) return null;
  final lace = Uint8List.sublistView(d, p + 27, body);
  final end = body + lace.fold<int>(0, (a, n) => a + n);
  if (end > d.length) return null;
  final v = ByteData.sublistView(d, p, end);
  var c = oggCrc32(Uint8List.sublistView(d, p, p + 22));
  c = oggCrc32(const [0, 0, 0, 0], c);
  c = oggCrc32(Uint8List.sublistView(d, p + 26, end), c);
  if (c != v.getUint32(22, Endian.little)) return null;
  return _Page(
    end - p,
    body,
    lace,
    v.getUint32(14, Endian.little),
    v.getInt64(6, Endian.little),
    d[p + 5] & 1 != 0,
    d[p + 5] & 4 != 0,
  );
}

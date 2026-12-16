/// 把一段一段的 Ogg Opus 接成一个：播放、导出、整场转写都用它。
///
/// 不解码，也不拆包：直接搬 Ogg 页，改页头里的时间、序号和校验。4 小时的录音 43 MB，
/// 拆成 24 万个包再封一遍，内存要翻一倍。缺的地方补静音，后面的时间才不会往前挪。
library;

import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

/// 一包静音：60 毫秒，只有一个头字节。解码器把它当成丢包，出来是安静的。
final Uint8List _quiet = Uint8List.fromList([0x58]);

/// 一毫秒 48 个样点。Ogg Opus 的时间一律按 48 kHz 记，和录音的采样率无关。
const int _perMs = 48;

class OggJoin {
  OggJoin() {
    // 借封装函数生成标准的两页头。
    for (final p in _pages(muxOggOpus([_quiet])).take(2)) {
      _write(p, 0, first: _seq == 0);
    }
  }

  final _out = BytesBuilder(copy: false);
  Uint8List? _held;
  int _seq = 0, _end = 0;

  /// 已经接了多长。
  int get ms => _end ~/ _perMs;

  /// 在整场的第 [at] 毫秒接上一段；前面空着的补静音。[skip] = 这一段开头有几个包不要。
  void add(Uint8List ogg, {int? at, int skip = 0}) {
    if (at != null) quiet(at - ms);
    var d = ogg;
    if (skip > 0) {
      final packets = demuxOggOpus(ogg).packets;
      if (skip >= packets.length) return;
      d = muxOggOpus(packets.skip(skip));
    }
    final pages = _pages(d);
    if (pages.length < 3) throw const FormatException('这一段里没有声音');
    final pre = ByteData.sublistView(pages.first).getUint16(27 + pages.first[26] + 10, Endian.little);
    final base = _end;
    for (final p in pages.skip(2)) {
      final g = ByteData.sublistView(p).getInt64(6, Endian.little);
      // -1 = 这一页里没有一个包说完，时间不动。
      if (g >= 0) _end = base + (g > pre ? g - pre : 0);
      _write(p, g < 0 ? -1 : _end + kOggPreSkip);
    }
  }

  /// 补静音。按 60 毫秒一包补，差不到一包的不补：误差不会累积，下一段按自己的起点重新算。
  void quiet(int ms) {
    final n = ms ~/ Lim.opusFrameMs;
    if (n > 0) add(muxOggOpus(List.filled(n, _quiet), packetsPerPage: 200));
  }

  void _write(Uint8List page, int granule, {bool first = false}) {
    _flush();
    final p = Uint8List.fromList(page);
    ByteData.sublistView(p)
      ..setInt64(6, granule, Endian.little)
      ..setUint32(14, kOggSerial, Endian.little)
      ..setUint32(18, _seq++, Endian.little);
    // 各段自己的「开头」「结尾」标志去掉，只留「接着上一页」。
    p[5] = (p[5] & 1) | (first ? 2 : 0);
    _held = p;
  }

  void _flush({bool last = false}) {
    final p = _held;
    if (p == null) return;
    if (last) p[5] |= 4;
    final v = ByteData.sublistView(p)..setUint32(22, 0, Endian.little);
    v.setUint32(22, oggCrc32(p), Endian.little);
    _out.add(p);
    _held = null;
  }

  Uint8List done() {
    _flush(last: true);
    return _out.takeBytes();
  }
}

/// 按页切开。遇到坏的就停，前面的照用；连两页头都没有抛 [FormatException]。
List<Uint8List> _pages(Uint8List d) {
  final out = <Uint8List>[];
  var p = 0;
  while (p + 27 <= d.length) {
    if (d[p] != 0x4F || d[p + 1] != 0x67 || d[p + 2] != 0x67 || d[p + 3] != 0x53) break;
    final n = d[p + 26];
    if (p + 27 + n > d.length) break;
    var size = 27 + n;
    for (var i = 0; i < n; i++) {
      size += d[p + 27 + i];
    }
    if (p + size > d.length) break;
    out.add(Uint8List.sublistView(d, p, p + size));
    p += size;
  }
  if (out.length < 2 || String.fromCharCodes(out.first, 28, 36) != 'OpusHead') {
    throw const FormatException('不是 Ogg Opus');
  }
  return out;
}

/// 字节小工具。协议里整数一律小端，十六进制一律小写。
library;

import 'dart:math';
import 'dart:typed_data';

String hexEncode(List<int> b) {
  const d = '0123456789abcdef';
  final out = Uint8List(b.length * 2);
  for (var i = 0; i < b.length; i++) {
    out[2 * i] = d.codeUnitAt(b[i] >> 4 & 15);
    out[2 * i + 1] = d.codeUnitAt(b[i] & 15);
  }
  return String.fromCharCodes(out);
}

int _nib(int c) => switch (c) {
  >= 0x30 && <= 0x39 => c - 0x30,
  >= 0x61 && <= 0x66 => c - 0x61 + 10,
  >= 0x41 && <= 0x46 => c - 0x41 + 10,
  _ => -1,
};

/// 不是合法十六进制、或者长度不等于 [length] 时返回 null。
Uint8List? hexTryDecode(Object? s, {int? length}) {
  if (s is! String || s.length.isOdd) return null;
  if (length != null && s.length != length * 2) return null;
  final out = Uint8List(s.length ~/ 2);
  for (var i = 0; i < out.length; i++) {
    final a = _nib(s.codeUnitAt(2 * i)), b = _nib(s.codeUnitAt(2 * i + 1));
    if (a < 0 || b < 0) return null;
    out[i] = a << 4 | b;
  }
  return out;
}

Uint8List hexDecode(String s, {int? length}) =>
    hexTryDecode(s, length: length) ?? (throw FormatException('不是${length ?? ''}字节的十六进制'));

Uint8List concat(Iterable<List<int>> parts) {
  final b = BytesBuilder(copy: false);
  parts.forEach(b.add);
  return b.takeBytes();
}

Uint8List u16le(int v) => Uint8List(2)..buffer.asByteData().setUint16(0, v, Endian.little);
Uint8List u32le(int v) => Uint8List(4)..buffer.asByteData().setUint32(0, v, Endian.little);

bool bytesEqual(List<int> a, List<int> b) {
  if (a.length != b.length) return false;
  var d = 0;
  // 比密钥算出来的证明时，不因为前几个字节不同就提前返回。
  for (var i = 0; i < a.length; i++) {
    d |= a[i] ^ b[i];
  }
  return d == 0;
}

final _secure = Random.secure();

Uint8List randomBytes(int n) {
  final b = Uint8List(n);
  for (var i = 0; i < n; i++) {
    b[i] = _secure.nextInt(256);
  }
  return b;
}

/// 三种 CRC 各管各的，别混用：
///   crc32      传文件、录音分段（和 zlib 一致）
///   crc16Usb   USB 命令串口外层（CCITT-FALSE）
///   oggCrc32   Ogg 页头（在 ogg_opus.dart）
library;

import 'dart:typed_data';

final Uint32List _t32 = () {
  final t = Uint32List(256);
  for (var i = 0; i < 256; i++) {
    var c = i;
    for (var k = 0; k < 8; k++) {
      c = c & 1 != 0 ? 0xEDB88320 ^ (c >> 1) : c >> 1;
    }
    t[i] = c;
  }
  return t;
}();

/// CRC-32/IEEE。接着算时把上一次的结果传给 [seed]，和 zlib.crc32(data, seed) 一样。
int crc32(List<int> data, [int seed = 0]) {
  var c = seed ^ 0xFFFFFFFF;
  for (var i = 0; i < data.length; i++) {
    c = _t32[(c ^ data[i]) & 0xFF] ^ (c >> 8);
  }
  return c ^ 0xFFFFFFFF;
}

/// 已知前一段和后一段各自的 CRC，求整段的。续传时用它核对整个文件，不用把前一段重读一遍。
/// 做法和 zlib 的 crc32_combine 相同：在前一段后面补 [lenB] 个 0 字节，相当于反复平方一个 32×32 的位矩阵。
int crc32Combine(int crcA, int crcB, int lenB) {
  if (lenB <= 0) return crcA;
  int times(Uint32List m, int v) {
    var s = 0;
    for (var i = 0; v != 0; i++, v >>= 1) {
      if (v & 1 != 0) s ^= m[i];
    }
    return s;
  }

  Uint32List square(Uint32List m) => Uint32List.fromList([for (final v in m) times(m, v)]);
  // 补一个 0 位的矩阵，平方三次得到「补一个 0 字节」
  var m = Uint32List(32)..[0] = 0xEDB88320;
  for (var i = 1; i < 32; i++) {
    m[i] = 1 << (i - 1);
  }
  m = square(square(square(m)));
  var a = crcA;
  for (var n = lenB; ; m = square(m)) {
    if (n & 1 != 0) a = times(m, a);
    n >>= 1;
    if (n == 0) return a ^ crcB;
  }
}

/// CRC-16/CCITT-FALSE：多项式 0x1021，初值 0xFFFF，不反射，不异或。"123456789" → 0x29B1。
int crc16Usb(List<int> data, [int seed = 0xFFFF]) {
  var c = seed;
  for (var i = 0; i < data.length; i++) {
    c ^= data[i] << 8;
    for (var k = 0; k < 8; k++) {
      c = c & 0x8000 != 0 ? (c << 1 ^ 0x1021) & 0xFFFF : c << 1;
    }
  }
  return c;
}

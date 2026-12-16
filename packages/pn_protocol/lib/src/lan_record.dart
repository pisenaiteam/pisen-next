/// 局域网直连的记录层：`u16 长度 ‖ 密文 ‖ 标签`，明文 = `u8 通道 ‖ 帧`。见 docs/02-协议.md 第 8 节。
library;

import 'dart:typed_data';

import 'package:cryptography/cryptography.dart' show SecretKeyData;

import 'bytes.dart';
import 'crypto.dart';
import 'link.dart';

/// 明文上限，含 1 字节通道。
const int kLanPlainMax = 16384;

class _Nonce {
  int _n = 0;

  /// 4 字节 0 ‖ u64 小端计数。每条加一，绝不回头：同一把钥匙下随机数重复等于把钥匙公开。
  Uint8List next() {
    final b = Uint8List(12);
    ByteData.sublistView(b).setUint64(4, _n++, Endian.little);
    return b;
  }
}

/// 一个方向的加密端。
class LanSealer {
  LanSealer(List<int> key) : _key = SecretKeyData(key);
  final SecretKeyData _key;
  final _Nonce _nonce = _Nonce();

  Uint8List seal(int chan, List<int> frame) {
    final plain = concat([
      [chan],
      frame,
    ]);
    if (plain.length > kLanPlainMax) throw ArgumentError.value(frame.length, 'frame', '一条记录放不下');
    final len = u16le(plain.length + 16);
    return concat([len, gcmSeal(_key, _nonce.next(), len, plain)]);
  }
}

/// 一个方向的解密端。字节流随便怎么切都行。
class LanOpener {
  LanOpener(List<int> key) : _key = SecretKeyData(key);
  final SecretKeyData _key;
  final _Nonce _nonce = _Nonce();
  final BytesBuilder _in = BytesBuilder(copy: false);

  /// 攒够这么多字节才动手，免得一条大记录分十几次到时反复拼接。
  int _need = 2;

  /// 长度不对、解不开抛 [FormatException]。记录一旦对不上就没法再同步，线路只能断开。
  void add(Uint8List data, void Function(LinkFrame f) onFrame) {
    _in.add(data);
    if (_in.length < _need) return;
    final b = _in.takeBytes();
    var p = 0;
    _need = 2;
    while (b.length - p >= 2) {
      final n = b[p] | b[p + 1] << 8;
      if (n < 17 || n > kLanPlainMax + 16) throw FormatException('记录长度不对：$n');
      if (b.length - p < 2 + n) {
        _need = 2 + n;
        break;
      }
      final plain = gcmOpen(
        _key,
        _nonce.next(),
        Uint8List.sublistView(b, p, p + 2),
        Uint8List.sublistView(b, p + 2, p + 2 + n),
      );
      if (plain == null) throw const FormatException('记录解不开');
      p += 2 + n;
      onFrame(LinkFrame(plain[0], Uint8List.sublistView(plain, 1)));
    }
    if (p < b.length) _in.add(Uint8List.sublistView(b, p));
  }
}

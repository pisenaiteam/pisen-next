/// 协议用到的密码学，全部是纯 Dart，iOS、安卓、macOS、服务端结果一样。
/// 密钥、点、签名都是定长大端字节：私钥 32，公钥 X‖Y 64，签名 r‖s 64。
library;

import 'dart:typed_data';

import 'package:cryptography/cryptography.dart' show SecretBox, SecretBoxAuthenticationError, SecretKeyData, Mac;
import 'package:cryptography/dart.dart' show DartAesGcm;
import 'package:pointycastle/export.dart' as pc;

import 'bytes.dart';

Uint8List sha256(List<int> data) => pc.SHA256Digest().process(_u8(data));

/// 大文件分段算 SHA-256。
class Sha256 {
  final pc.SHA256Digest _d = pc.SHA256Digest();
  void add(List<int> data) {
    final b = _u8(data);
    _d.update(b, 0, b.length);
  }

  Uint8List finish() {
    final out = Uint8List(32);
    _d.doFinal(out, 0);
    return out;
  }
}

/// 协议里写作 `H(k, m)`。
Uint8List hmacSha256(List<int> key, List<int> data) =>
    (pc.HMac(pc.SHA256Digest(), 64)..init(pc.KeyParameter(_u8(key)))).process(_u8(data));

Uint8List _u8(List<int> b) => b is Uint8List ? b : Uint8List.fromList(b);

BigInt _toInt(List<int> b) => b.fold(BigInt.zero, (a, v) => a << 8 | BigInt.from(v));

Uint8List _toBytes(BigInt v, int n) {
  final out = Uint8List(n);
  final mask = BigInt.from(255);
  for (var i = n - 1; i >= 0; i--) {
    out[i] = (v & mask).toInt();
    v >>= 8;
  }
  return out;
}

final pc.ECDomainParameters _p256 = pc.ECCurve_secp256r1();

/// P-256 密钥对。
class P256KeyPair {
  P256KeyPair._(this.privateKey, this.publicKey);

  /// 32 字节。长期保存只能放系统密钥库。
  final Uint8List privateKey;

  /// X‖Y，64 字节。
  final Uint8List publicKey;

  factory P256KeyPair.generate() {
    while (true) {
      final d = randomBytes(32);
      if (_validD(_toInt(d))) return P256KeyPair.fromPrivate(d);
    }
  }

  /// 不是合法私钥抛 [ArgumentError]。
  factory P256KeyPair.fromPrivate(Uint8List priv) {
    final d = _toInt(priv);
    if (priv.length != 32 || !_validD(d)) throw ArgumentError('不是合法的 P-256 私钥');
    final q = (_p256.G * d)!.getEncoded(false);
    return P256KeyPair._(priv, q.sublist(1));
  }

  static bool _validD(BigInt d) => d > BigInt.zero && d < _p256.n;

  /// 签 SHA-256(data)。随机数按 RFC 6979 由私钥和内容推出来，同样的输入永远得到同样的签名。
  Uint8List sign(List<int> data) {
    final s = pc.ECDSASigner(null, pc.HMac(pc.SHA256Digest(), 64))
      ..init(true, pc.PrivateKeyParameter(pc.ECPrivateKey(_toInt(privateKey), _p256)));
    final sig = s.generateSignature(sha256(data)) as pc.ECSignature;
    return concat([_toBytes(sig.r, 32), _toBytes(sig.s, 32)]);
  }
}

/// 验 SHA-256(data) 的签名。公钥或签名格式不对也返回 false，不抛异常。
bool p256Verify(List<int> publicKey, List<int> data, List<int> signature) {
  if (publicKey.length != 64 || signature.length != 64) return false;
  final r = _toInt(signature.sublist(0, 32)), s = _toInt(signature.sublist(32));
  if (r <= BigInt.zero || s <= BigInt.zero || r >= _p256.n || s >= _p256.n) return false;
  final x = _toInt(publicKey.sublist(0, 32)), y = _toInt(publicKey.sublist(32));
  if (!_onCurve(x, y)) return false;
  final q = _p256.curve.createPoint(x, y);
  final v = pc.ECDSASigner(null)..init(false, pc.PublicKeyParameter(pc.ECPublicKey(q, _p256)));
  return v.verifySignature(sha256(data), pc.ECSignature(r, s));
}

// pointycastle 收下任何坐标，不检查点在不在曲线上。公钥是对方给的，必须自己查。
final BigInt _prime = BigInt.parse('ffffffff00000001000000000000000000000000ffffffffffffffffffffffff', radix: 16);
bool _onCurve(BigInt x, BigInt y) {
  if (x >= _prime || y >= _prime) return false;
  final a = _p256.curve.a!.toBigInteger()!, b = _p256.curve.b!.toBigInteger()!;
  return (y * y - (x * x * x + a * x + b)) % _prime == BigInt.zero;
}

final _gcm = DartAesGcm(secretKeyLength: 32);

/// AES-256-GCM。返回 密文 ‖ 16 字节标签。
Uint8List gcmSeal(SecretKeyData key, Uint8List nonce, List<int> aad, List<int> plain) {
  final box = _gcm.encryptSync(plain, secretKeyData: key, nonce: nonce, aad: aad);
  return concat([box.cipherText, box.mac.bytes]);
}

/// 标签不对返回 null。
Uint8List? gcmOpen(SecretKeyData key, Uint8List nonce, List<int> aad, Uint8List sealed) {
  if (sealed.length < 16) return null;
  final n = sealed.length - 16;
  try {
    return _u8(
      _gcm.decryptSync(
        SecretBox(
          Uint8List.sublistView(sealed, 0, n),
          nonce: nonce,
          mac: Mac(Uint8List.sublistView(sealed, n)),
        ),
        secretKeyData: key,
        aad: aad,
      ),
    );
  } on SecretBoxAuthenticationError {
    return null;
  }
}

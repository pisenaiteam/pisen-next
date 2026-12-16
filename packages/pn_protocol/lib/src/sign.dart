/// 要签名的内容（typ 1–5）、背夹的证明、会话校验值、局域网钥匙。
/// 字节布局见 docs/02-协议.md 第 4、5.2、5.3、8 节；样本见 protocol/fixtures/sign.json、proof.json、session.json。
library;

import 'dart:convert';
import 'dart:typed_data';

import 'bytes.dart';
import 'crypto.dart';
import 'gen/messages.g.dart' show EEndedWhy, EOtaTarget, Lim;

abstract final class SignTyp {
  static const int token = 1, unbind = 2, swap = 3, rekey = 4, ota = 5;
}

/// 公钥编号。
abstract final class Kid {
  /// 云端的两把，方便轮换。
  static const int cloud1 = 1, cloud2 = 2;

  /// 升级包专用。
  static const int ota = 3;

  /// 手机自己当签发方，公钥在绑定时带来。
  static const int local = 255;
}

List<int> _ascii(String s, String name) {
  if (s.isEmpty || s.length > 255 || s.codeUnits.any((c) => c < 0x20 || c > 0x7E)) {
    throw ArgumentError.value(s, name, '只能是 1–255 个 ASCII 字符');
  }
  return s.codeUnits;
}

Uint8List _fix(List<int> b, int n, String name) {
  if (b.length != n) throw ArgumentError.value(b.length, name, '要 $n 字节');
  return b is Uint8List ? b : Uint8List.fromList(b);
}

List<int> _head(int typ, int kid, String deviceId) {
  final id = _ascii(deviceId, 'deviceId');
  return [...'PN1'.codeUnits, typ, kid, id.length, ...id];
}

/// 拼出来的字节就是要签的内容，也是通道上 `t` 字段的内容。
abstract final class SignBytes {
  static Uint8List token({
    required int kid,
    required String deviceId,
    required List<int> bindId,
    required List<int> accountTag,
    required List<int> chal,
    required int iat,
    int? exp,
    required String acctMask,
  }) {
    final mask = utf8.encode(acctMask);
    if (mask.length > 255) throw ArgumentError.value(acctMask, 'acctMask', '太长');
    return concat([
      _head(SignTyp.token, kid, deviceId),
      _fix(bindId, 16, 'bindId'),
      _fix(accountTag, 8, 'accountTag'),
      _fix(chal, 16, 'chal'),
      u32le(iat),
      u32le(exp ?? iat + Lim.bindTokenTtlS),
      [mask.length],
      mask,
    ]);
  }

  static Uint8List unbind({
    required int kid,
    required String deviceId,
    required List<int> bindId,
    required List<int> cmdId,
    required int iat,
  }) => concat([
    _head(SignTyp.unbind, kid, deviceId),
    _fix(bindId, 16, 'bindId'),
    _fix(cmdId, 16, 'cmdId'),
    u32le(iat),
  ]);

  /// 换手机（[SignTyp.swap]）或换会话密钥（[SignTyp.rekey]）。
  static Uint8List renew({
    required int typ,
    required int kid,
    required String deviceId,
    required List<int> bindId,
    required List<int> chal,
    required List<int> newBindId,
    required int iat,
  }) {
    if (typ != SignTyp.swap && typ != SignTyp.rekey) throw ArgumentError.value(typ, 'typ');
    return concat([
      _head(typ, kid, deviceId),
      _fix(bindId, 16, 'bindId'),
      _fix(chal, 16, 'chal'),
      _fix(newBindId, 16, 'newBindId'),
      u32le(iat),
    ]);
  }

  static Uint8List ota({
    int kid = Kid.ota,
    required EOtaTarget target,
    required String version,
    required int size,
    required List<int> sha256,
  }) {
    final v = _ascii(version, 'version');
    return concat([
      'PN1'.codeUnits,
      [SignTyp.ota, kid, target.index + 1, v.length],
      v,
      u32le(size),
      _fix(sha256, 32, 'sha256'),
    ]);
  }
}

/// 把签过名的字节拆开。背夹端（假背夹、云端核对）用。
class SignedContent {
  SignedContent._(this.typ, this.kid, this.raw);
  final int typ;
  final int kid;
  final Uint8List raw;

  String deviceId = '';
  Uint8List? bindId, accountTag, chal, newBindId, cmdId, fileSha256;
  int iat = 0, exp = 0;
  String acctMask = '';
  EOtaTarget? target;
  String version = '';
  int size = 0;

  /// 长度、头不对，或者后面还有多余字节，返回 null。
  static SignedContent? parse(Uint8List b) {
    if (b.length < 6 || b[0] != 0x50 || b[1] != 0x4E || b[2] != 0x31) return null;
    final c = SignedContent._(b[3], b[4], b);
    final r = _Reader(b, 5);
    switch (c.typ) {
      case SignTyp.token:
        c.deviceId = r.str();
        c.bindId = r.take(16);
        c.accountTag = r.take(8);
        c.chal = r.take(16);
        c.iat = r.u32();
        c.exp = r.u32();
        c.acctMask = r.str();
      case SignTyp.unbind:
        c.deviceId = r.str();
        c.bindId = r.take(16);
        c.cmdId = r.take(16);
        c.iat = r.u32();
      case SignTyp.swap || SignTyp.rekey:
        c.deviceId = r.str();
        c.bindId = r.take(16);
        c.chal = r.take(16);
        c.newBindId = r.take(16);
        c.iat = r.u32();
      case SignTyp.ota:
        final t = r.u8();
        if (t < 1 || t > EOtaTarget.values.length) return null;
        c.target = EOtaTarget.values[t - 1];
        c.version = r.str();
        c.size = r.u32();
        c.fileSha256 = r.take(32);
      default:
        return null;
    }
    return r.ok && r.at == b.length ? c : null;
  }
}

class _Reader {
  _Reader(this.b, this.at);
  final Uint8List b;
  int at;
  bool ok = true;

  Uint8List take(int n) {
    if (!ok || at + n > b.length) {
      ok = false;
      return Uint8List(n);
    }
    return Uint8List.sublistView(b, at, at += n);
  }

  int u8() => take(1)[0];
  int u32() => ByteData.sublistView(take(4)).getUint32(0, Endian.little);
  String str() => utf8.decode(take(u8()), allowMalformed: true);
}

/// 背夹用设备密钥算的证明，云端核对。手机自己当签发方时没有设备密钥，验不了。
abstract final class Proof {
  static Uint8List info(List<int> deviceKey, String deviceId, List<int> chal) =>
      _mac(deviceKey, 'info', [_ascii(deviceId, 'deviceId'), _fix(chal, 16, 'chal')]);

  static Uint8List bind(List<int> deviceKey, String deviceId, List<int> bindId) =>
      _mac(deviceKey, 'bind', [_ascii(deviceId, 'deviceId'), _fix(bindId, 16, 'bindId')]);

  static Uint8List unbind(List<int> deviceKey, String deviceId, List<int> bindId, List<int> cmdId) => _mac(
    deviceKey,
    'unbind',
    [_ascii(deviceId, 'deviceId'), _fix(bindId, 16, 'bindId'), _fix(cmdId, 16, 'cmdId')],
  );

  static Uint8List ended(List<int> deviceKey, String deviceId, List<int> bindId, EEndedWhy why, int ctr) =>
      _mac(deviceKey, 'ended', [
        _ascii(deviceId, 'deviceId'),
        _fix(bindId, 16, 'bindId'),
        [why.index],
        u32le(ctr),
      ]);

  static Uint8List cloud(List<int> deviceKey, String deviceId, List<int> nonce) =>
      _mac(deviceKey, 'cloud', [_ascii(deviceId, 'deviceId'), nonce]);
}

Uint8List _mac(List<int> key, String label, List<List<int>> parts) =>
    hmacSha256(key, concat([label.codeUnits, ...parts]));

/// 会话校验和局域网直连，钥匙都从绑定时的 bind_key 推出来。
abstract final class SessionMac {
  /// 手机证明自己。注意：先背夹的随机数，后手机的。
  static Uint8List app(List<int> bindKey, List<int> nApp, List<int> nClip, List<int> bindId) =>
      _mac(bindKey, 'app', [nClip, nApp, bindId]);

  /// 背夹证明自己。顺序反过来，免得把手机发的那份原样弹回来就能蒙混过关。
  static Uint8List clip(List<int> bindKey, List<int> nApp, List<int> nClip, List<int> bindId) =>
      _mac(bindKey, 'clip', [nApp, nClip, bindId]);

  static Uint8List lanA2c(List<int> bindKey, List<int> sid, List<int> nApp, List<int> nClip) =>
      _mac(bindKey, 'lan a2c', [sid, nApp, nClip]);

  static Uint8List lanC2a(List<int> bindKey, List<int> sid, List<int> nApp, List<int> nClip) =>
      _mac(bindKey, 'lan c2a', [sid, nApp, nClip]);
}

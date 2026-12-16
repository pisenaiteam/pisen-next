/// 不用绑定就能读到的 dev_info，和绑定后的 bind_state。格式见 docs/02-协议.md 第 5.1、5.3 节。
library;

import 'dart:convert';
import 'dart:typed_data';

import 'bytes.dart';
import 'gen/messages.g.dart' show EBindSt, EEndedWhy, EndedProof;

/// 不是 JSON 对象返回 null。半个汉字（C 那边截断时可能留下）换成替代符，不因为它整条不要。
Map<String, dynamic>? decodeObject(Uint8List b) {
  try {
    final j = jsonDecode(utf8.decode(b, allowMalformed: true));
    return j is Map<String, dynamic> ? j : null;
  } on FormatException {
    return null;
  }
}

Uint8List _hex(Map<String, dynamic> j, String k, int n) =>
    hexTryDecode(j[k], length: n) ?? (throw FormatException('dev_info 的 $k 不对'));

class DevInfo {
  const DevInfo({
    required this.deviceId,
    required this.model,
    required this.hw,
    required this.fw,
    required this.proto,
    required this.st,
    required this.chal,
    required this.auth,
    this.bindId,
    this.localIssuer = false,
    this.dev = false,
    this.ended,
  });

  /// 还没准备好（`"st":"wait"`）返回 null，过 200 ms 再读。读不懂抛 [FormatException]。
  static DevInfo? parse(Uint8List b) {
    final j = decodeObject(b) ?? (throw const FormatException('dev_info 不是 JSON 对象'));
    if (j['st'] == 'wait') return null;
    final id = j['id'];
    if (id is! String || id.isEmpty || id.length > 16) throw const FormatException('dev_info 的 id 不对');
    final e = j['ended'];
    return DevInfo(
      deviceId: id,
      model: '${j['model'] ?? ''}',
      hw: '${j['hw'] ?? ''}',
      fw: '${j['fw'] ?? ''}',
      proto: j['proto'] is int ? j['proto'] as int : 0,
      st: EBindSt.parse('${j['st']}'),
      chal: _hex(j, 'chal', 16),
      auth: _hex(j, 'auth', 32),
      bindId: hexTryDecode(j['bid'], length: 16),
      localIssuer: j['li'] == 1,
      dev: j['dev'] == 1,
      ended: e is Map<String, dynamic>
          ? EndedProof(
              why: EEndedWhy.parse('${e['why']}'),
              // 这里叫 bid，推送 reset_notify 里叫 bind_id，是同一个东西
              bindId: hexEncode(_hex(e, 'bid', 16)),
              ctr: e['ctr'] is int ? e['ctr'] as int : 0,
              mac: hexEncode(_hex(e, 'mac', 32)),
            )
          : null,
    );
  }

  final String deviceId, model, hw, fw;
  final int proto;
  final EBindSt st;

  /// 这条连接的挑战数，签绑定令牌、换手机命令时要带上。重新连接就换。
  final Uint8List chal;

  /// 真伪证明，只有云端验得了。
  final Uint8List auth;

  /// 已绑定或待提交时才有。
  final Uint8List? bindId;

  /// 允许手机自己当签发方。
  final bool localIssuer;

  /// 没写过设备密钥的开发板。
  final bool dev;

  /// 上一次绑定结束的证明，等着上报云端。
  final EndedProof? ended;
}

class BindState {
  BindState.fromJson(Map<String, dynamic> j)
    : st = EBindSt.parse('${j['st']}'),
      bindId = hexTryDecode(j['bid'], length: 16),
      acct = '${j['acct'] ?? ''}',
      phoneName = '${j['pn'] ?? ''}',
      ancs = j['ancs'] == 1 || j['ancs'] == true,
      bonds = j['bonds'] is int ? j['bonds'] as int : 0;

  final EBindSt st;
  final Uint8List? bindId;

  /// 屏上显示的账号，例 `138****6688`。
  final String acct;
  final String phoneName;

  /// iPhone 通知共享已经允许。
  final bool ancs;
  final int bonds;
}

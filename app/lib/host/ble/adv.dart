/// 背夹的广播，格式见 docs/02-协议.md 第 1.1 节。
library;

import 'package:pn_brain/pn_brain.dart' show ClipAdv;

/// 绑定服务，也是扫描时的过滤条件。
const String kBindService = '5b793fc4-279b-451e-9f84-a4291d745151';

/// 数据服务。
const String kDataService = 'f96b58dd-c6a0-46cf-9be8-b2db56bf9c65';

/// 公司号。0xFFFF 是开发期的测试号；正式号还没申请，申请到后加在这里，旧样机照样认。
const Set<int> kCompanyIds = {0xFFFF};

/// 不是背夹、或厂商数据不完整时返回 null。
ClipAdv? parseClipAdv({
  required String remoteId,
  required String name,
  required Iterable<String> services,
  required Map<int, List<int>> maker,
  required int rssi,
}) {
  if (!services.any((s) => s.toLowerCase() == kBindService)) return null;
  List<int>? d;
  for (final id in kCompanyIds) {
    d ??= maker[id];
  }
  // 协议版本 ‖ 状态位 ‖ 尾号 2 字节；后面的保留字节可以没有。
  if (d == null || d.length < 4) return null;
  final flags = d[1];
  String hex(int b) => b.toRadixString(16).padLeft(2, '0').toUpperCase();
  final tail = hex(d[2]) + hex(d[3]);
  return ClipAdv(
    remoteId: remoteId,
    // 名字在扫描应答里，可能比主广播晚到一拍。
    name: name.isEmpty ? 'PISEN $tail' : name,
    proto: d[0],
    pairing: flags & 1 != 0,
    bound: flags & 2 != 0,
    hasEnded: flags & 4 != 0,
    lowBatt: flags & 8 != 0,
    tail: tail,
    rssi: rssi,
  );
}

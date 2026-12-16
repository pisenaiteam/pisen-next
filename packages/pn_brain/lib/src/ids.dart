/// 编号、时间换算、按字节截字。各模块共用，别自己另写。
library;

import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

/// 新编号：前缀 + 16 位随机十六进制，如 'td-9f2c…'。前缀见 docs/07 第 16 节。
String newId(String prefix) => '$prefix-${hexEncode(randomBytes(8))}';

/// 外部编号（钉钉日程号之类）→ 背夹上用的短编号。同样的输入永远得到同样的结果。
String shortId(String prefix, String raw) => '$prefix-${hexEncode(sha256(utf8.encode(raw))).substring(0, 16)}';

/// 协议里的时间是 Unix 秒。
int toSec(DateTime t) => t.millisecondsSinceEpoch ~/ 1000;
DateTime fromSec(int s) => DateTime.fromMillisecondsSinceEpoch(s * 1000);

/// 0 和没有都当「没有」。
DateTime? fromSecOrNull(int? s) => s == null || s <= 0 ? null : fromSec(s);

/// 协议里 strN 限的是 UTF-8 字节数。截到不超过 [maxBytes] 的整字，换行和控制符变空格。
String cut(String s, int maxBytes) {
  final t = s.replaceAll(RegExp(r'[\x00-\x1f\x7f]+'), ' ').trim();
  var n = 0;
  final out = StringBuffer();
  for (final r in t.runes) {
    final w = r < 0x80 ? 1 : r < 0x800 ? 2 : r < 0x10000 ? 3 : 4;
    // 落单的代理项编不成 UTF-8，丢掉。
    if (r >= 0xD800 && r <= 0xDFFF) continue;
    if (n + w > maxBytes) break;
    n += w;
    out.writeCharCode(r);
  }
  return out.toString();
}

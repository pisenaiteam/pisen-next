/// 照 protocol/protocol.json 查发给背夹的每一条：必填、字节数、枚举、数组上限、编号格式。
/// 真背夹把超长的字截掉、超范围的整条不收（pn_proto_gen.c）；测试里两样都当错报出来，才不会漏。
///
/// 查出来的先记在 [protoErrors]，测试结束时一起报：在收消息的地方直接抛，会被业务当成「没送到」吞掉。
library;

import 'dart:convert';
import 'dart:io';

final protoErrors = <String>[];

final _spec = jsonDecode(File('../../protocol/protocol.json').readAsStringSync()) as Map<String, dynamic>;
final _types = _spec['types'] as Map<String, dynamic>;
final _enums = _spec['enums'] as Map<String, dynamic>;
final _ops = {
  for (final o in (_spec['ops'] as List<dynamic>).cast<Map<String, dynamic>>())
    o['op'] as String: o['req'] as List<dynamic>,
};
final _pushes = {
  for (final o in (_spec['pushes'] as List<dynamic>).cast<Map<String, dynamic>>())
    o['type'] as String: o['f'] as List<dynamic>,
};
final _id = RegExp(r'^[0-9A-Za-z_:-][0-9A-Za-z_:.-]{0,31}$');

/// 控制字符（换行除外），和把汉字切成两半留下的那个方块。
final _junk = RegExp('[\x00-\x09\x0b-\x1f\u{fffd}]', unicode: true);
final _many = RegExp(r'^(.+)\[(\d+)\]$');
final _str = RegExp(r'^str(\d+)$');
const _ranges = {
  'u8': (0, 0xff),
  'u16': (0, 0xffff),
  'u32': (0, 0xffffffff),
  'i32': (-0x80000000, 0x7fffffff),
  'i64': (-0x7fffffffffffffff, 0x7fffffffffffffff),
};

/// 一条请求。
void checkReq(String op, Map<String, dynamic> json) => _fields(_ops[op]!, {...json}..remove('op'), op);

/// 背夹推来的一条。替身发的也要合规矩，不然测的是一台不存在的背夹。
void checkPush(String type, Map<String, dynamic> json) =>
    _fields(_pushes[type]!, {...json}..remove('type'), type);

/// 一个对象，比如推送卡。
void checkType(String type, Map<String, dynamic> json) =>
    _fields((_types[type] as Map<String, dynamic>)['f'] as List<dynamic>, json, type);

void _fields(List<dynamic> spec, Map<String, dynamic> m, String at) {
  final known = <String>{};
  for (final s in spec.cast<String>()) {
    final t = s.split('|').first, i = t.indexOf(':');
    final opt = t[i - 1] == '?', name = t.substring(0, opt ? i - 1 : i), v = m[name];
    known.add(name);
    // 「没有这一单」可以不点名（pn_ride.c、pn_price.c 的 bad_field）。
    if (name == 'act_id' && v == '' && m['st'] == 'none') continue;
    if (v != null) {
      _value(t.substring(i + 1), v as Object, '$at.$name');
    } else if (!opt) {
      protoErrors.add('$at 少了必填的 $name');
    }
  }
  protoErrors.addAll([
    for (final k in m.keys)
      if (!known.contains(k)) '$at 里有协议没写的字段 $k',
  ]);
}

void _value(String type, Object v, String at) {
  final many = _many.firstMatch(type), str = _str.firstMatch(type), range = _ranges[type];
  if (many != null) {
    final l = v as List<dynamic>;
    if (l.length > int.parse(many[2]!)) protoErrors.add('$at 有 ${l.length} 个，最多 ${many[2]} 个');
    for (final (i, x) in l.indexed) {
      _value(many[1]!, x as Object, '$at[$i]');
    }
  } else if (str != null) {
    final n = utf8.encode(v as String).length;
    if (n > int.parse(str[1]!)) protoErrors.add('$at 有 $n 字节，最多 ${str[1]}：$v');
    if (_junk.hasMatch(v)) protoErrors.add('$at 里有乱字符：$v');
  } else if (range != null) {
    if (v is! int || v < range.$1 || v > range.$2) protoErrors.add('$at = $v，放不进 $type');
  } else if (type == 'id') {
    if (!_id.hasMatch(v as String)) protoErrors.add('$at 不是合法的编号：$v');
  } else if (type == 'bool') {
    if (v is! bool) protoErrors.add('$at 该是真假：$v');
  } else if (_enums[type] case final List<dynamic> names) {
    if (!names.contains(v)) protoErrors.add('$at = $v，不在 $type 里');
  } else if (_types.containsKey(type)) {
    checkType(type, v as Map<String, dynamic>);
  } else {
    protoErrors.add('$at 的类型 $type 没教过这里怎么查');
  }
}

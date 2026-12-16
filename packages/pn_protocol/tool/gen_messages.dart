/// messages.json：照 protocol.json 给每个操作、每种推送各造两条合法样例，再造一批字段错误的。
/// 全部由字段表推出来，协议加了操作，重新生成就有，不用手写。
library;

import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

class Field {
  Field(String spec) {
    final m = RegExp(r'^([a-z_0-9]+)(\?)?:([a-z_0-9]+)(?:\[(\d+)\])?(?:\||$)').firstMatch(spec)!;
    name = m[1]!;
    opt = m[2] != null;
    type = m[3] == 'id' ? 'str32' : m[3]!;
    count = int.parse(m[4] ?? '0');
  }
  late final String name, type;
  late final bool opt;

  /// 数组最多几个。0 = 不是数组。
  late final int count;

  /// strN、hexN 里的 N。
  int? sizeOf(String kind) => type.startsWith(kind) ? int.tryParse(type.substring(kind.length)) : null;
}

const _ranges = <String, (int, int)>{
  'u8': (0, 255),
  'u16': (0, 65535),
  'u32': (0, 4294967295),
  'i32': (-2147483648, 2147483647),
  'i64': (-9007199254740992, 9007199254740992),
};

class _Gen {
  _Gen(this.p);
  final Map<String, dynamic> p;
  Map<String, dynamic> get enums => p['enums'] as Map<String, dynamic>;
  Map<String, dynamic> get types => p['types'] as Map<String, dynamic>;

  List<Field> fields(dynamic l) => [for (final s in l as List<dynamic>) Field(s as String)];

  /// [full]：所有字段都带，字符串顶到上限，数组两个；否则只带必填的，数组为空。
  Map<String, dynamic> obj(List<Field> fs, bool full, [int salt = 0]) => {
    for (final (i, f) in fs.indexed)
      if (full || !f.opt)
        f.name: f.count == 0
            ? one(f, full, salt + i)
            : [for (var k = 0; k < (full ? (f.count < 2 ? f.count : 2) : 0); k++) one(f, full, salt + i + k)],
  };

  dynamic one(Field f, bool full, int salt) {
    if (f.sizeOf('str') case final int n) return full ? fill(n, salt) : _short(f.name, n);
    if (f.sizeOf('hex') case final int n) return hexEncode(sha512ish('${f.name} $salt', n));
    if (enums[f.type] case final List<dynamic> e) return full && e.length > 1 ? e[1 + salt % (e.length - 1)] : e[0];
    if (types[f.type] case final Map<String, dynamic> o) return obj(fields(o['f']), full, salt + 1);
    return switch (f.type) {
      'bool' => full,
      'f32' => full ? 1.5 : -0.25,
      'i32' => full ? -5 - salt : 0,
      'i64' => full ? (f.name.endsWith('_ms') ? 1797379200123 : 1797379200 + salt) : 0,
      _ => full ? _ranges[f.type]!.$2 : salt,
    };
  }

  static String _short(String name, int n) => name.length <= n ? name : name.substring(0, n);

  /// 正好 [n] 个 UTF-8 字节：汉字占满，不够的用字母补。
  static String fill(int n, int salt) {
    const han = '背夹协议样例开会打车待办名片录音';
    final b = StringBuffer();
    for (var i = 0; i < n ~/ 3; i++) {
      b.write(han[(i + salt) % han.length]);
    }
    b.write('a' * (n % 3));
    return b.toString();
  }

  static List<int> sha512ish(String label, int n) => [
    for (var i = 0; i * 32 < n; i++) ...sha256(utf8.encode('msg $label $i')),
  ].sublist(0, n);
}

/// 把 [full] 里某个字段换成错的。返回（错在哪，换上去的值），没法造错的返回空。
List<(String, dynamic)> _wrongs(_Gen g, Field f) {
  if (f.count > 0) {
    final inner = _wrongs(g, _single(f));
    return [
      ('不是数组', 1),
      if (inner.isNotEmpty) ('数组里有一个不对：${inner.first.$1}', [inner.first.$2]),
    ];
  }
  if (f.sizeOf('str') != null) return const [('不是文字', 12)];
  if (f.sizeOf('hex') case final int n) {
    final ok = 'ab' * n;
    return [('少一个字节', ok.substring(2)), ('有不是十六进制的字符', 'zz${ok.substring(2)}')];
  }
  if (g.enums.containsKey(f.type)) return const [('不是文字', 3)];
  if (g.types[f.type] case final Map<String, dynamic> o) {
    final fs = g.fields(o['f']);
    final must = fs.where((x) => !x.opt).firstOrNull;
    return [
      ('不是对象', 'x'),
      if (must != null) ('里面缺 ${must.name}，报外层的名字', g.obj(fs, true)..remove(must.name)),
    ];
  }
  if (f.type == 'bool') return const [('不是真假值', 1)];
  if (f.type == 'f32') return const [('不是数字', '1')];
  final (lo, hi) = _ranges[f.type]!;
  // i64 的上下限是 ±2^53，差 1 在双精度里分不出来，直接翻倍
  final step = f.type == 'i64' ? hi : 1;
  return [('比下限小', lo - step), ('比上限大', hi + step), ('不是数字', '1')];
}

Field _single(Field f) => Field('${f.name}:${f.type}');

Object genMessages(Map<String, dynamic> p) {
  final g = _Gen(p);
  final ops = p['ops'] as List<dynamic>, pushes = p['pushes'] as List<dynamic>;
  List<Field> rspOf(Map<String, dynamic> o) {
    if (o['rsp_as'] case final String from) {
      final push = pushes.cast<Map<String, dynamic>>().firstWhere((x) => x['type'] == from);
      return g.fields(push['f']);
    }
    return g.fields(o['rsp']);
  }

  Map<String, dynamic> check(Map<String, dynamic> m) {
    final n = utf8.encode(jsonEncode(m)).length;
    if (n > Lim.ctlMax) throw StateError('样例超过 ${Lim.ctlMax} 字节：${m['op'] ?? m['type']} $n');
    return m;
  }

  final bad = <Object>[];
  final seen = <String>{};
  for (final o in ops.cast<Map<String, dynamic>>()) {
    final op = o['op'] as String, fs = g.fields(o['req']);
    final full = {'op': op, ...g.obj(fs, true)};
    final must = fs.where((f) => !f.opt).firstOrNull;
    if (must != null) {
      bad.add({'op': op, 'field': must.name, 'why': '缺必填字段', 'req': {...full}..remove(must.name)});
    }
    for (final f in fs) {
      // 每种类型挑头一个遇到的字段各造一遍，不然几百条都是同一件事
      final kind = '${f.type.replaceAll(RegExp(r'^(str|hex)\d+$'), r'$1')}${f.count > 0 ? '[]' : ''}${f.opt ? '?' : ''}';
      if (!seen.add(kind)) continue;
      for (final (i, (why, v)) in _wrongs(g, f).indexed) {
        // 超过 5 个的对象数组，pn_q_xxx_dec 只给 cJSON 指针，里面的错要到逐个解时才看得出来
        final lazy = i == 1 && f.count > 5 && g.types.containsKey(f.type);
        bad.add({'op': op, 'field': f.name, 'why': why, if (lazy) 'lazy': true, 'req': {...full, f.name: v}});
      }
      if (!f.opt) bad.add({'op': op, 'field': f.name, 'why': '必填字段是 null', 'req': {...full, f.name: null}});
    }
  }

  return {
    'about':
        '由 protocol.json 推出来。ops、pushes：min 只带必填字段，full 带全部字段且文字顶到上限；两条都必须能解。'
        'bad：应回 bad_field:<field>；带 lazy 的，C 的 pn_q_xxx_dec 看不出来，要逐个解数组里的对象时才发现。lenient：看着不对但必须收下的。need_ack、keep 照 protocol.json。',
    'ops': [
      for (final o in ops.cast<Map<String, dynamic>>())
        {
          'op': o['op'],
          'stage': o['stage'] ?? 'session',
          'req_min': check({'op': o['op'], ...g.obj(g.fields(o['req']), false)}),
          'req_full': check({'op': o['op'], ...g.obj(g.fields(o['req']), true)}),
          'rsp_min': check(_rsp(g.obj(rspOf(o), false))),
          'rsp_full': check(_rsp(g.obj(rspOf(o), true))),
        },
    ],
    'pushes': [
      for (final o in pushes.cast<Map<String, dynamic>>())
        {
          'type': o['type'],
          'need_ack': o['ack'],
          'keep': o['keep'] ?? false,
          'min': check({'type': o['type'], ...g.obj(g.fields(o['f']), false)}),
          'full': check({'type': o['type'], ...g.obj(g.fields(o['f']), true)}),
        },
    ],
    'bad': bad,
    'lenient': [
      {
        'why': '不认识的字段要忽略',
        'req': {'op': 'card_del', 'id': 'c1', 'future': {'x': 1}},
      },
      {
        'why': '不认识的枚举值按第一个处理',
        'req': {'op': 'rec_list', 'kind': 'hologram', 'limit': 5},
        'becomes': {'kind': 'meeting'},
      },
      {
        'why': '可选字段是 null 等于没有',
        'req': {'op': 'card_del', 'id': 'c1', 'why': null},
      },
      {
        'why': '文字超长：固件按 UTF-8 边界截断，不报错，不留半个汉字',
        'req': {'op': 'rec_rename', 'id': 'r1', 'title': '录' * 41},
        'becomes': {'title': '录' * 40},
      },
      {
        'why': '数组超长：固件只取前面的，不报错。App 这边必须自己先拆批',
        'req': {'op': 'fs_restore', 'ids': [for (var i = 0; i < 21; i++) 'id$i']},
        'becomes': {'ids': [for (var i = 0; i < 20; i++) 'id$i']},
      },
    ],
  };
}

Map<String, dynamic> _rsp(Map<String, dynamic> data) => {'ok': true, if (data.isNotEmpty) 'data': data};

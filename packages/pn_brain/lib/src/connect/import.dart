/// 读「一次导入」的配置文件（pisen-next.provision/1，格式见调研 02 §5.5）：
/// 文件不对就说清楚哪里不对，对的收拾干净，等用户看过再存。
///
/// 文件是别人发来的，里面的字一律当数据：名字截短了再显示，值只送到它自己那一栏。
library;

import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import 'catalog.dart';
import 'paste.dart';

/// 正常的不到 2 KB，再大多半选错了文件。服务包也是这个数。
const int kFileMax = 64 * 1024;

/// 认不出来的名字最多列几处，再多就只说个数。
const int kStrangeMax = 6;

/// 名字、名片上的字显示出来最多多长（UTF-8 字节）。
const int kShowMax = 60;

const Map<String, String> kBadgeFields = {
  'name': '姓名',
  'org': '公司',
  'title': '职位',
  'phone': '电话',
  'email': '邮箱',
};
const Map<String, String> kPlaceFields = {'home_city': '常驻城市', 'office': '公司', 'home': '家'};

/// 一份文件里要改的东西，已经收拾干净。
class ImportPlan {
  final services = <ServiceId, Map<String, String>>{};
  final badge = <String, String>{}, places = <String, String>{};

  /// 没动的：文件里没填，或者和现在的一样。给用户看的话。
  final skipped = <String>[];
  final problems = <String>[];

  /// 交给服务包的那一份：只有各项服务，值都是收拾过的。
  Uint8List encode() => utf8.encode(
    jsonEncode({
      'schema': provisionSchema,
      for (final MapEntry(key: id, value: v) in services.entries)
        id.name: id == ServiceId.dingtalk
            ? {
                'urls': {
                  for (final e in v.entries) e.key.substring(0, e.key.length - '_url'.length): e.value,
                },
              }
            : v,
    }),
  );
}

BrainError _bad(String text) => BrainError(text, code: 'bad_file');

/// [set] 见 [tidyAll]。文件不能用时抛 [BrainError]，一个字都不会存。
ImportPlan readPlan(Uint8List bytes, Map<ServiceId, Map<String, String>> set) {
  final root = _root(bytes), plan = ImportPlan(), strange = <String>[];
  for (final MapEntry(:key, value: body) in root.entries) {
    if (key == 'schema') continue;
    final id = serviceFields.keys.where((s) => s.name == key).firstOrNull;
    final what = id != null ? kServices[id]!.name : const {'badge': '名片', 'places': '常用地点'}[key];
    if (what == null) {
      strange.add('「${cut(key, kShowMax)}」');
      continue;
    }
    // 钉钉的几个地址单独放在一层里。
    final inner = id == ServiceId.dingtalk && body is Map<String, dynamic> ? body['urls'] ?? const {} : body;
    if (inner is! Map<String, dynamic>) {
      plan.problems.add('「$what」的写法不对，跳过了。');
      continue;
    }
    final known = id != null ? serviceFields[id]!.keys : (key == 'badge' ? kBadgeFields : kPlaceFields).keys;
    final given = <String, String>{};
    for (final e in inner.entries) {
      final field = id == ServiceId.dingtalk ? '${e.key}_url' : e.key, v = e.value;
      if (!known.contains(field) || v is Map || v is List) {
        strange.add('「$what」里的「${cut(e.key, kShowMax)}」');
      } else if (v != null && '$v'.trim().isNotEmpty) {
        given[field] = '$v'.trim();
      }
    }
    if (id == null) {
      (key == 'badge' ? plan.badge : plan.places).addAll(given);
    } else {
      _service(plan, id, given, set);
    }
  }
  if (strange.isNotEmpty) {
    final more = strange.length - kStrangeMax;
    plan.problems.add(
      '${strange.take(kStrangeMax).join('、')}${more > 0 ? '等 ${strange.length} 处' : ''}没认出来，跳过了。',
    );
  }
  return plan;
}

void _service(
  ImportPlan plan,
  ServiceId id,
  Map<String, String> given,
  Map<ServiceId, Map<String, String>> set,
) {
  final name = kServices[id]!.name, shown = set[id] ?? const {};
  // 模板里这个开关写着 false。只有它一项时是没动过，不能拿来把用户打开的开关关掉。
  final untouched = id == ServiceId.didi && given.length == 1 && given['allow_order'] == 'false';
  if (given.isEmpty || untouched) {
    plan.skipped.add('$name：文件里没填');
    return;
  }
  final (:values, :slips) = tidyAll(id, given, set: set);
  for (final s in slips) {
    final doubt = s.sure ? '' : '拿不准，所以没拦，导入前核对一下。';
    plan.problems.add('$name「${_field(id, s.field, shown).label}」：${s.text}$doubt');
  }
  // 有一项肯定不对，这一家就整个不动：只存一半，出了问题更难查。钉钉五个地址各管各的，只丢不对的那个。
  final wrong = slips.where((s) => s.sure).map((s) => s.field).toSet();
  if (wrong.isNotEmpty && id != ServiceId.dingtalk) return;
  values.removeWhere((k, _) => wrong.contains(k));
  if (values.keys.any((k) => !_same(id, k, values[k]!, shown))) {
    plan.services[id] = values;
  } else if (wrong.isEmpty) {
    plan.skipped.add('$name：和现在的一样');
  }
}

CredField _field(ServiceId id, String key, Map<String, String> set) =>
    fieldsOf(id, set).firstWhere((f) => f.key == key);

/// 密钥只能比露出来的那几位；一位都没露的比不了，当成要改。
bool _same(ServiceId id, String key, String value, Map<String, String> shown) {
  final look = serviceFields[id]![key]! ? masked(value) : value;
  return shown[key] == look && !look.endsWith(kMask);
}

/// 会改哪几项，顺序和「连接与授权」那一页一样。密钥只露后 4 位，别的照实写出来让用户核对。
List<String> planLines(ImportPlan plan, Map<ServiceId, Map<String, String>> set) => [
  for (final id in serviceFields.keys)
    if (plan.services[id] case final values?)
      '${kServices[id]!.name}：${[for (final MapEntry(:key, :value) in values.entries)
        if (!_same(id, key, value, set[id] ?? const {})) '${_field(id, key, values).label} ${_show(id, key, value)}'].join('、')}',
  if (plan.badge.isNotEmpty) '名片：${_texts(plan.badge, kBadgeFields)}',
  if (plan.places.isNotEmpty) '常用地点：${_texts(plan.places, kPlaceFields)}',
];

String _show(ServiceId id, String key, String value) {
  if (serviceFields[id]![key]!) return masked(value);
  if (key == 'allow_order') return value == 'true' ? '开' : '关';
  return cut(_field(id, key, {key: value}).choices[value] ?? value, kShowMax);
}

String _texts(Map<String, String> given, Map<String, String> labels) => [
  for (final MapEntry(:key, value: label) in labels.entries)
    if (given[key] case final v?) '$label ${cut(v, kShowMax)}',
].join('、');

Map<String, dynamic> _root(Uint8List bytes) {
  if (bytes.isEmpty) throw _bad('这个文件是空的，重新选一个。');
  if (bytes.length > kFileMax) {
    throw _bad('这个文件有 ${fmtKb(bytes.length ~/ 1024)}，配置文件一般不到 2 KB。看看是不是选错了。');
  }
  final String text;
  try {
    text = utf8.decode(bytes);
  } on FormatException {
    throw _bad('这个文件的文字编码不对。用记事本打开，另存成 UTF-8 再导入。');
  }
  const ask = '要选开头写着 "schema": "$provisionSchema" 的那个 json 文件。';
  final Object? root;
  try {
    root = jsonDecode(text);
  } on FormatException catch (e) {
    if (!text.trimLeft().startsWith('{')) throw _bad('这不是 PISEN Next 的配置文件。$ask');
    // 只说第几行，不把原文带出来：那一行里可能就是 Key。
    final line = '\n'.allMatches(text.substring(0, (e.offset ?? 0).clamp(0, text.length))).length + 1;
    throw _bad('这个文件第 $line 行附近写错了，多半是少了引号或逗号。改好再导入。');
  }
  final schema = root is Map<String, dynamic> ? root['schema'] : null;
  if (root is Map<String, dynamic> && schema == provisionSchema) return root;
  final [kind, version] = provisionSchema.split('/');
  final newer = schema is String && schema.startsWith('$kind/')
      ? int.tryParse(schema.substring(kind.length + 1))
      : null;
  if (newer != null && newer > int.parse(version)) {
    throw _bad('这份配置是给新版 App 用的。先升级 App，再导入。');
  }
  throw _bad('这不是 PISEN Next 的配置文件。$ask');
}

/* ================= 名片和常用地点 ================= */

/// 文件里只有地址，没有坐标，要上网搜一下。
Future<Map<String, Place>> findPlaces(Map<String, String> v, PrefsApi api, List<String> problems) async {
  final found = <String, Place>{};
  for (final key in const ['office', 'home']) {
    final words = v[key], label = kPlaceFields[key];
    if (words == null) continue;
    try {
      final at = (await api.searchPlace(words)).firstOrNull;
      at == null ? problems.add('「$label」的地址没找到，到「常用地点」里选一下。') : found[key] = at;
    } on BrainError catch (e) {
      problems.add('「$label」的地址现在搜不了，到「常用地点」里选一下。${e.text}');
    }
  }
  return found;
}

/// 搜到的是哪里写给用户看，不对好改。
Future<void> savePlaces(
  String? city,
  Map<String, Place> found,
  PrefsApi api,
  List<String> applied,
  List<String> problems,
) async {
  if (city == null && found.isEmpty) return;
  try {
    await api.save(api.value.value.copyWith(homeCity: city, office: found['office'], home: found['home']));
    final got = {'home_city': ?city, for (final MapEntry(:key, :value) in found.entries) key: value.name};
    applied.add('常用地点：${_texts(got, kPlaceFields)}。不对的到「常用地点」里改');
  } on BrainError catch (e) {
    problems.add('常用地点：${e.text}');
  }
}

/// 文件里写了的换上，没写的照旧。
Future<void> saveBadge(
  Map<String, String> v,
  BadgeApi api,
  List<String> applied,
  List<String> problems,
) async {
  final b = api.mine.value;
  try {
    await api.save(
      MyBadge(
        name: v['name'] ?? b.name,
        org: v['org'] ?? b.org,
        title: v['title'] ?? b.title,
        phone: v['phone'] ?? b.phone,
        email: v['email'] ?? b.email,
        note: b.note,
        showPhone: b.showPhone,
        showEmail: b.showEmail,
        until: b.until,
        on: b.on,
      ),
    );
    applied.add('名片');
  } on BrainError catch (e) {
    problems.add('名片：${e.text}');
  }
}

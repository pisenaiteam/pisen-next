/// 收拾从网页、聊天、配置文件里复制来的一串：多余的去掉，贴错地方的认出来。
///
/// 这里只管「一看就知道」的；写法对不对由服务包检查，能不能用由「测试」按钮真的去试。
library;

import 'package:pn_services/pn_services.dart';

import 'catalog.dart';

/* ================= 收拾干净 ================= */

/// 看不见的字符：零宽空格、方向控制、软连字符、字节序标记。从网页和微信里复制最容易带上。
final _hidden = RegExp('[\u00ad\u200b-\u200f\u2028-\u202e\u2060-\u2064\ufeff]');
final _space = RegExp(r'\s+');

/// 引号、括号、逗号这些只可能是连带复制进来的。
const _marks = r'''"'`“”‘’「」『』《》<>(){}\[\],;，；。、''';

/// 前面的变量名：DASHSCOPE_API_KEY=、"apiKey":、Authorization: Bearer、「密钥：」。
/// 名字里要有 key、token 这些字才算，免得把 Key 本身的一截当成名字切掉。
final _head = RegExp(
  '^(?:[$_marks:=]+'
  r'|[^\x00-\x7f]+'
  r'|[\w.\-]*(?:key|token|authorization)["'
  "'”’]*[:=]"
  r'|Bearer(?=[\x21-\x7e]{8}))',
  caseSensitive: false,
);
final _tail = RegExp('[$_marks]+\$');

/// 网址到引号、括号、空白、中文为止。
final _url = RegExp(r'''https?://[^\s"'`<>(){}\[\]\\|^\u0080-\uffff]+''', caseSensitive: false);
final _host = RegExp(r'^[a-z0-9][a-z0-9\-]*(\.[a-z0-9\-]+)+(:\d+)?(/\S*)?$', caseSensitive: false);

/// 全角的字母、数字、冒号、斜杠换成半角：中文输入法下手打地址常常是「https：//」。
String _plain(String s) => String.fromCharCodes([
  for (final r in s.replaceAll(_hidden, '').runes)
    if (r >= 0xFF01 && r <= 0xFF5E) r - 0xFEE0 else if (r == 0x3000) 0x20 else r,
]);

String _strip(String s, {bool names = false}) {
  for (var was = ''; was != s;) {
    was = s;
    if (names) s = s.replaceFirst(_head, '');
    s = s.replaceFirst(_tail, '');
    if (!names) s = s.replaceFirst(RegExp('^[$_marks]+'), '');
  }
  return s;
}

/// Key：去掉空格、换行、引号、变量名、「Bearer 」。贴的是带 key= 的整个地址就把 Key 取出来。
String tidyKey(ServiceId id, String raw) {
  final s = _plain(raw).replaceAll(_space, '');
  final link = tidyUrl(raw);
  if (whoseUrl(link) == id) {
    final key = Uri.tryParse(link)?.queryParameters['key'];
    if (key != null && key.isNotEmpty) return key;
  }
  // 别家的地址原样留着，好说清楚贴错了。
  return _url.matchAsPrefix(_strip(s)) == null ? _strip(s, names: true) : link;
}

/// 地址：从一段文字或一段配置里把网址挑出来。没写 https:// 的补上。
String tidyUrl(String raw) {
  final s = _plain(raw)
      .replaceAll(_space, '')
      // 从 JSON、网页源码里复制出来的写法。
      .replaceAll(r'\/', '/')
      .replaceAll(r'\u0026', '&')
      .replaceAll('&amp;', '&');
  final hit = _url.firstMatch(s)?[0];
  if (hit != null) return hit.replaceFirst(RegExp(r'[.,;:!?]+$'), '');
  final bare = _strip(s);
  return _host.hasMatch(bare) ? 'https://$bare' : bare;
}

/// 接口的根地址。很多人贴的是整个接口地址，后面那截由我们自己拼，留着就拼了两遍。
String tidyBase(String raw) =>
    tidyUrl(raw).replaceFirst(RegExp('(/chat/completions|/completions|/models|$relayHealthPath|/)+\$'), '');

/// 模型名、业务空间 ID 这类短文字。
String tidyText(String raw) => _strip(_plain(raw).replaceAll(_space, ''));

/* ================= 一次填的几项 ================= */

/// 密钥在界面上的样子：「····9f2c」。
const String kMask = '····';

/// 密钥的后 4 位。太短的不给，给 4 位就露了大半；和服务包同一个规矩。
String? last4(String key) => key.length < 12 ? null : key.substring(key.length - 4);

/// 密钥存进去以后在界面上是什么样，和服务包的 configOf 一样。本身是地址的，看得到是哪台机器：
/// 别人给的配置文件里写的是谁的服务器，要让用户看见。
String masked(String v) {
  final u = Uri.tryParse(v);
  if (u == null || u.host.isEmpty || !u.scheme.startsWith('http')) return '$kMask${last4(v) ?? ''}';
  final rest = u.hasQuery ? '${u.path}?${u.query}' : u.path;
  return rest.length > 1 ? '${u.origin}/$kMask${last4(rest) ?? ''}' : u.origin;
}

/// 一栏最多收多长。最长的是整段粘贴的 MCP 配置，不到 1 KB；再长多半是把整页都复制来了。
const int kPasteMax = 4096;

/// 填得不对的一项。
class Slip {
  const Slip(this.field, this.text, {this.sure = true});
  final String field;

  /// 怎么回事、下一步做什么。
  final String text;

  /// 肯定用不了，不收。false = 只是看着不像，用户说没错就照存：
  /// 各家随时会换 Key 的样子，不能因为我们不认识，就让人存不进去。
  final bool sure;
}

/// 把用户填的一组收拾好。[set] 是每一行现在填着的样子，密钥只有后 4 位。
///
/// 空着的、原样没动的不在结果里。
({Map<String, String> values, List<Slip> slips}) tidyAll(
  ServiceId id,
  Map<String, String> given, {
  Map<ServiceId, Map<String, String>> set = const {},
}) {
  final values = <String, String>{}, slips = <Slip>[], shown = set[id] ?? const {};
  for (final field in serviceFields[id]!.keys) {
    final raw = given[field]?.trim() ?? '';
    if (raw.isEmpty || raw == shown[field]) continue;
    if (raw.contains(kMask)) {
      slips.add(Slip(field, '只改后面几位不行，把整串重新贴一遍。'));
    } else if (raw.length > kPasteMax) {
      slips.add(Slip(field, '这一段太长了，只复制要填的那一串再贴。'));
    } else {
      final v = switch (field) {
        'base_url' => tidyBase(raw),
        'preset' || 'depth' || 'allow_order' => raw,
        _ when id == ServiceId.dingtalk => tidyUrl(raw),
        _ => serviceFields[id]![field]! ? tidyKey(id, raw) : tidyText(raw),
      };
      if (v.isNotEmpty) values[field] = v;
    }
  }
  // 选的是哪一家。配置文件里可以只写地址，服务包照着地址猜，这里跟它用同一个办法。
  final base = values['base_url'];
  final vendor =
      vendorOf(values['preset']) ??
      (base != null && id == ServiceId.llm ? ChatVendor.guess(base) : vendorOf(shown['preset']));
  for (final MapEntry(key: field, value: v) in values.entries) {
    if (_misplaced(id, field, given[field]!, v, vendor, set) case final slip?) slips.add(slip);
  }
  return (values: values, slips: slips);
}

/* ================= 贴错了地方 ================= */

enum _Who {
  bailian('百炼', ServiceId.bailian, ChatVendor.bailian),
  deepseek('DeepSeek', ServiceId.llm, ChatVendor.deepseek),
  openai('OpenAI', ServiceId.llm, ChatVendor.openai),
  kimi('Kimi', ServiceId.llm, ChatVendor.kimi),
  dingtalk('钉钉', ServiceId.dingtalk),
  amap('高德', ServiceId.amap),
  didi('滴滴', ServiceId.didi),
  tuniu('途牛', ServiceId.tuniu),
  claude('Claude'),
  google('谷歌'),
  aliyun('阿里云');

  const _Who(this.label, [this.row, this.vendor]);
  final String label;

  /// 该贴到哪一行；null = 这个 App 用不上。
  final ServiceId? row;
  final ChatVendor? vendor;

  /// 夹在中文里的写法，英文名两边空一格。
  String get mid => RegExp('^[A-Za-z]').hasMatch(label) ? ' $label ' : label;
}

/// 认得准的样子。出处：gitleaks 的规则表（github.com/gitleaks/gitleaks 的 config/gitleaks.toml）。
///
/// DeepSeek 和百炼的 Key 都是 sk- 加一串小写字母和数字，光看样子分不出来。能认的只有：
/// 一起复制来的名字（[_names]）、和别的行里是同一把。都认不出来的，测试没过时再提醒（advice.dart）。
final _looks = <(RegExp, _Who)>[
  (RegExp('^sk-ant-'), _Who.claude),
  (RegExp('^sk-(proj|svcacct|admin)-|T3BlbkFJ'), _Who.openai),
  (RegExp(r'^AIza[\w-]{35}$'), _Who.google),
  (RegExp(r'^LTAI[A-Za-z0-9]{12,}$'), _Who.aliyun),
];

/// 一起复制来的变量名里写着谁。OPENAI 不算：很多人拿它当「兼容 OpenAI 的 Key」的通用名字。
final _names = <(RegExp, _Who)>[
  (RegExp('deepseek', caseSensitive: false), _Who.deepseek),
  (RegExp('moonshot|kimi', caseSensitive: false), _Who.kimi),
  (RegExp('dashscope|bailian|百炼', caseSensitive: false), _Who.bailian),
  (RegExp('anthropic|claude', caseSensitive: false), _Who.claude),
  (RegExp('amap|gaode|高德', caseSensitive: false), _Who.amap),
  (RegExp('didi|滴滴', caseSensitive: false), _Who.didi),
  (RegExp('tuniu|途牛', caseSensitive: false), _Who.tuniu),
];

/// 高德的 Key 见过的都是 32 位十六进制。官方没写，所以只拿来提醒。
final _hex32 = RegExp(r'^[0-9a-f]{32}$');

/// 一看就是 Key，不该出现在地址、模型名、业务空间 ID 里。
/// 那几栏在界面上原样显示，业务空间 ID 还要拼进网址，Key 填进去等于亮给人看。
final _keyish = RegExp(r'^(sk-|AIza|LTAI)|T3BlbkFJ');

/// 这个地址是哪个服务的。不认识、不是地址都给 null。
ServiceId? whoseUrl(String url) {
  final host = Uri.tryParse(url)?.host ?? '';
  bool at(String d) => host == d || host.endsWith('.$d');
  if (at('dingtalk.com')) return ServiceId.dingtalk;
  if (at('didichuxing.com')) return ServiceId.didi;
  if (at('amap.com')) return ServiceId.amap;
  if (at('tuniu.com') || at('tuniu.cn')) return ServiceId.tuniu;
  return null;
}

/// 这一行用的是谁家的 Key。自己填地址的、中转服务，用谁家的都有可能，给 null。
_Who? _whoOf(ServiceId id, ChatVendor? vendor) => _Who.values
    .where((w) => id == ServiceId.llm ? vendor != null && w.vendor == vendor : w.row == id)
    .firstOrNull;

Slip? _misplaced(
  ServiceId id,
  String field,
  String raw,
  String value,
  ChatVendor? vendor,
  Map<ServiceId, Map<String, String>> set,
) {
  Slip sure(String text) => Slip(field, text);
  Slip maybe(String text) => Slip(field, text, sure: false);

  // 钉钉只认它自己的网址，服务包会检查。
  if (id == ServiceId.dingtalk || const {'preset', 'depth', 'allow_order'}.contains(field)) return null;
  if (field == 'base_url' || !serviceFields[id]![field]!) {
    if (_keyish.hasMatch(value)) return sure('这一栏不是填 Key 的。把 Key 贴到它自己那一栏，这里重新填。');
    final u = field == 'base_url' ? Uri.tryParse(value) : null;
    // 后面还要接着拼路径，带着问号拼出来是错的。
    final extra = u != null && (u.hasQuery || u.userInfo.isNotEmpty);
    return extra ? sure('地址里不要带问号后面那一段，Key 填到 Key 那一栏。') : null;
  }

  final mine = _whoOf(id, vendor);
  if (Uri.tryParse(value) case final u? when u.isScheme('http') || u.isScheme('https')) {
    final other = _Who.values.where((w) => w.row != null && w.row == whoseUrl(value)).firstOrNull;
    return sure(other == null || other == mine ? '这是一个网址，不是 Key。重新复制一次。' : _wrong(id, other, '地址', mine));
  }
  if (mine == null) return null;

  _Who? find(List<(RegExp, _Who)> table, String s) => table.where((t) => t.$1.hasMatch(s)).firstOrNull?.$2;
  final looks = find(_looks, value);
  if (looks != null && looks != mine) {
    return sure(_wrong(id, looks, looks == _Who.aliyun ? ' AccessKey' : ' Key', mine));
  }
  if (mine == _Who.bailian && value.startsWith('sk-sp-')) {
    // 官方《Coding Plan 常见问题》：这种 Key 只能配专用地址，在别处一律报 401。
    return sure('这是百炼 Coding Plan 的专用 Key，只能在编程工具里用。去百炼控制台的「API Key」里新建一把普通的。');
  }

  final at = raw.indexOf(value.substring(0, value.length.clamp(0, 8)));
  final named = at < 1 ? null : find(_names, raw.substring(0, at));
  if (named != null && named != mine) return maybe(_wrong(id, named, ' Key', mine));
  for (final MapEntry(key: row, value: other) in set.entries) {
    final who = _whoOf(row, vendorOf(other['preset'])), key = other['api_key'] ?? other['key'];
    // 对话模型也选了百炼的，本来就可以和百炼那一行用同一把。
    if (row == id || who == null || who == mine || last4(value) == null || key != masked(value)) continue;
    final where = '「${kServices[row]!.name}」${row == ServiceId.llm ? '（${who.label}）' : ''}';
    return maybe('这把 Key 和$where里的那把是同一把。两家的 Key 不会一样，看看是哪边贴错了。');
  }
  if (mine == _Who.bailian && !value.startsWith('sk-')) {
    return maybe(
      _hex32.hasMatch(value)
          ? '百炼的 Key 是 sk- 开头的，这一串像是高德的。高德的贴到「${kServices[ServiceId.amap]!.name}」那一行。'
          : '百炼的 Key 是 sk- 开头的，这一串不是。去百炼控制台的「API Key」里重新复制。',
    );
  }
  if (mine == _Who.amap && value.startsWith('sk-')) {
    return maybe('sk- 开头的是大模型的 Key，不像高德的。百炼的贴到「${kServices[ServiceId.bailian]!.name}」那一行。');
  }
  return null;
}

/// 这是 DeepSeek 的 Key，不是百炼的。贴到「对话模型换一家」那一行，「用哪一家」选 DeepSeek。
/// [what] 是英文的话前面带一个空格。
String _wrong(ServiceId id, _Who got, String what, _Who? want) {
  final head = '这是${got.mid}的$what，不是${want?.mid ?? '这一栏要'}的。';
  if (got.row == null) return '$head重新复制一次。';
  final pick = '「用哪一家」${got.row == id ? '换成' : '选'}${got.mid.trimRight()}';
  if (got.row == id) return '$head要用它，把$pick。';
  return '$head贴到「${kServices[got.row]!.name}」那一行${got.row == ServiceId.llm ? '，$pick' : ''}。';
}

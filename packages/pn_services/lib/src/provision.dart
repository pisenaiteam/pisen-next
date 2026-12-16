/// 每个服务要存哪几项、怎么检查、怎么一次导入。
/// 导入格式 `pisen-next.provision/1` 见调研 02 §5.5。
library;

import 'dart:convert';

import 'api.dart';
import 'chat.dart';
import 'dingtalk.dart';
import 'net.dart';

/// 键 → 是不是密钥。密钥在界面上只给后 4 位，导出时留空。
/// 有两种地址也算密钥，谁拿到都能用：钉钉粘贴的带着 key，中转的带着一段猜不到的路径。
const serviceFields = <ServiceId, Map<String, bool>>{
  ServiceId.bailian: {'api_key': true, 'workspace_id': false},
  // preset 是 ChatVendor 的名字，depth 是 ChatDepth 的名字。
  ServiceId.llm: {'preset': false, 'api_key': true, 'base_url': false, 'model': false, 'depth': false},
  ServiceId.dingtalk: {
    'calendar_url': true,
    'todo_url': true,
    'conference_url': true,
    'minutes_url': true,
    'contact_url': true,
  },
  ServiceId.amap: {'key': true},
  ServiceId.didi: {'key': true, 'allow_order': false},
  ServiceId.tuniu: {'api_key': true},
  ServiceId.relay: {'base_url': true, 'fliggy_key': true, 'tongcheng_key': true},
};

ServiceException _bad(ServiceId id, String text, String key) =>
    ServiceException(id, ServiceErr.badRequest, text, code: 'field:$key');

/// 检查一项，返回要存的值。不对就抛带说法的异常，code 是「field:哪一项」。
String checkField(ServiceId id, String key, String value) {
  if (id == ServiceId.dingtalk) {
    try {
      return '${checkDingUrl(value)}';
    } on ServiceException catch (e) {
      throw _bad(id, e.userText, key);
    }
  }
  if (key == 'base_url') {
    final u = Uri.tryParse(value);
    if (u != null && u.host.isNotEmpty && (u.scheme == 'https' || u.scheme == 'http' && _lan(u.host))) {
      return value;
    }
    throw _bad(id, '地址要以 https:// 开头，再看一下有没有复制错', key);
  }
  if (serviceFields[id]![key]!) {
    // 带着中文、空格的 Key 放进请求头会直接报错，而且一定是复制错了。
    if (RegExp(r'^[\x21-\x7e]+$').hasMatch(value)) return value;
    throw _bad(id, 'Key 里有空格或中文，重新复制一次', key);
  }
  switch (key) {
    case 'workspace_id':
      // 它要拼进网址里。
      if (RegExp(r'^[A-Za-z0-9-]+$').hasMatch(value)) return value;
      throw _bad(id, '业务空间 ID 只有字母和数字，重新复制一次', key);
    case 'preset' when !ChatVendor.values.asNameMap().containsKey(value):
    case 'depth' when !ChatDepth.values.asNameMap().containsKey(value):
    case 'allow_order' when value != 'true' && value != 'false':
      throw _bad(id, '这个选项不认识', key);
  }
  return value;
}

/// 家里或公司内网自己架的服务，常常没有证书。
bool _lan(String host) =>
    host == 'localhost' ||
    host.endsWith('.local') ||
    RegExp(r'^(127|10|192\.168|172\.(1[6-9]|2\d|3[01]))\.').hasMatch(host);

/// 几项合在一起够不够用。[bailian]：百炼的 Key 填过没有，对话模型选百炼时可以借它的。
void checkWhole(ServiceId id, Map<String, String> set, {required bool bailian}) {
  if (set.isEmpty) return;
  void need(String key, String text) => set.containsKey(key) ? null : throw _bad(id, text, key);
  switch (id) {
    case ServiceId.bailian:
      need('api_key', '还没填百炼的 Key');
    case ServiceId.amap || ServiceId.didi:
      need('key', '还没填${serviceName(id)}的 Key');
    case ServiceId.relay:
      need('base_url', '还没填中转服务的地址');
    case ServiceId.llm:
      need('preset', '先选对话模型是哪一家');
      switch (ChatVendor.values.byName(set['preset']!)) {
        case ChatVendor.custom:
          need('base_url', '选了自定义，还要填地址');
          need('model', '选了自定义，还要填模型名');
        case ChatVendor.bailian:
          if (!bailian) need('api_key', '先填上百炼的 Key');
        case final v:
          need('api_key', '还没填 ${v.label} 的 Key');
      }
    case _:
  }
}

const provisionSchema = 'pisen-next.provision/1';

/// 一份配置文件里写了什么。没写、写成空字符串的都不在里面。
class Provision {
  const Provision(this.services, this.badge, this.places, this.problems);
  final Map<ServiceId, Map<String, String>> services;

  /// 名片和常用地点不归这个包管，原样交给业务。
  final Map<String, String> badge;
  final Map<String, String> places;

  /// 认不出来的部分，给用户看。
  final List<String> problems;

  /// 文件不对抛 [FormatException]，message 可以直接给用户看。
  static Provision parse(List<int> bytes) {
    const wrong = FormatException('这不是 PISEN Next 的配置文件，要选 $provisionSchema 格式的 json');
    // 正常的不到 2 KB，再大多半选错了文件。
    if (bytes.length > 64 * 1024) throw wrong;
    final root = tryJsonMap(utf8.decode(bytes, allowMalformed: true));
    if (root == null || root['schema'] != provisionSchema) throw wrong;

    final services = <ServiceId, Map<String, String>>{}, problems = <String>[];
    Map<String, String> texts(Object? v) => {
      if (v is Map<String, dynamic>)
        for (final e in v.entries)
          if (e.value is String || e.value is num || e.value is bool)
            if ('${e.value}'.trim().isNotEmpty) e.key: '${e.value}'.trim(),
    };
    for (final e in root.entries) {
      if (const {'schema', 'badge', 'places'}.contains(e.key)) continue;
      final id = serviceFields.keys.where((s) => s.name == e.key).firstOrNull;
      final body = e.value;
      if (id == null || body is! Map<String, dynamic>) {
        problems.add('「${e.key}」没认出来，跳过了');
        continue;
      }
      final got = id == ServiceId.dingtalk
          ? {for (final u in texts(body['urls']).entries) '${u.key}_url': u.value}
          : texts(body);
      got.removeWhere((k, v) => !serviceFields[id]!.containsKey(k));
      // 文件格式里没有「哪一家」，只能看地址猜。
      if (id == ServiceId.llm && got['base_url'] != null) {
        got.putIfAbsent('preset', () => ChatVendor.guess(got['base_url']!).name);
      }
      // 模板里这个开关写着 false。只有它一项时是没动过，不能拿来把用户打开的开关关掉。
      if (id == ServiceId.didi && got.length == 1 && got['allow_order'] == 'false') got.clear();
      services[id] = got;
    }
    return Provision(services, texts(root['badge']), texts(root['places']), problems);
  }

  /// 同一个格式写出去。密钥都留空，原样导回来不会改动任何东西。
  static Map<String, dynamic> export(Map<ServiceId, Map<String, String>> services) {
    String open(ServiceId id, String key) => serviceFields[id]![key]! ? '' : services[id]?[key] ?? '';
    return {
      'schema': provisionSchema,
      for (final id in serviceFields.keys)
        id.name: switch (id) {
          ServiceId.dingtalk => {
            'urls': {for (final p in DingPart.values) p.name: ''},
          },
          ServiceId.didi => {'key': '', 'allow_order': open(id, 'allow_order') == 'true'},
          _ => {for (final k in serviceFields[id]!.keys) k: open(id, k)},
        },
      'badge': {'name': '', 'org': '', 'title': '', 'phone': '', 'email': ''},
      'places': {'home_city': '', 'office': '', 'home': ''},
    };
  }
}

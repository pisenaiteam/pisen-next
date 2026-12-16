/// 「测试」按钮每一家试什么（调研 02 §5.3）。
/// 只调只读接口：不下单、不写数据，途牛连查询都不做，省次数。
library;

import 'amap.dart';
import 'api.dart';
import 'chat.dart';
import 'didi.dart';
import 'dingtalk.dart';
import 'mcp.dart';
import 'net.dart';
import 'test_audio.dart';
import 'tuniu.dart';

/// 一步。[run] 返回给用户看的一句话。[after] 那一步没过，这一步就不用试了。
typedef Check = ({String name, Future<String> Function() run, String? after});

Check check(String name, Future<String> Function() run, {String? after}) =>
    (name: name, run: run, after: after);

const _look = '看开放了哪些能力', _talk = '对话';

/// 快慢两档都试：可能只开通了一个模型。
Check chatCheck(OpenAiChat chat) => check(_talk, () async {
  final models = <String>{};
  for (final tier in ModelTier.values) {
    if (!models.add(chat.config.modelOf(tier))) continue;
    await chat.complete(
      ChatRequest(
        const [ChatMessage(ChatRole.user, '只回一个字：好')],
        tier: tier,
        maxTokens: 16,
        timeout: const Duration(seconds: 15),
      ),
    );
  }
  return '能回话，用的是 ${models.join('、')}';
});

/// 说话办事全靠模型会用工具。自己架的、中转来的不一定会，光能回话看不出来。
Check toolCheck(OpenAiChat chat) => check('听懂要办的事', () async {
  try {
    final r = await chat.complete(
      const ChatRequest(
        [ChatMessage(ChatRole.user, '明天上午九点提醒我交报告。用工具记下来。')],
        tools: [
          ToolSpec('add_todo', '记一条待办', {
            'type': 'object',
            'properties': {
              'title': {'type': 'string'},
            },
            'required': ['title'],
          }),
        ],
        forceTool: 'add_todo',
        maxTokens: 100,
        timeout: Duration(seconds: 15),
      ),
    );
    if (r.toolCalls.any((t) => t.name == 'add_todo')) return '能照着去办';
  } on ServiceException catch (e) {
    // 刚才还能回话，带上工具就不收，也是不会用工具。
    if (e.kind != ServiceErr.badRequest) rethrow;
  }
  throw ServiceException(
    chat.gate.id,
    ServiceErr.unsupported,
    '这个模型能聊天，但不会照着去办事，换一个模型',
    code: 'no_tool_call',
    next: 'configure',
  );
}, after: _talk);

Check hearCheck(SpeechToText stt) => check('听写', () async {
  final r = await stt.recognize(testAudio());
  // 不要求一字不差，听出「天气」就说明整条路是通的。
  if (r.text.contains('天气')) return '听出来是「${r.text}」';
  throw ServiceException(
    ServiceId.bailian,
    ServiceErr.upstream,
    r.text.isEmpty ? '内置的那句话没听出来，过一会儿再试' : '内置的是「$testPhrase」，听成了「${r.text}」',
    code: 'misheard',
  );
});

/// 连上的每一块看工具齐不齐；日历再读一次今天的日程，通讯录再看一眼是谁的账号。没连的不列。
List<Check> dingtalkChecks(DingTalk d, DateTime now) => [
  for (final MapEntry(key: part, value: line) in d.lines.entries) ...[
    check(part.label, () async {
      await _allTools(line.gate, line.client, part.tools.keys);
      return '能用';
    }),
    if (part == DingPart.calendar)
      check('今天的日程', () async {
        await d.ping(now);
        return '读到了';
      }, after: part.label),
    if (part == DingPart.contact) check('谁的账号', () async => (await d.whoAmI()).name, after: part.label),
  ],
];

/// 高德官方文档里的示例地址，和它给的坐标。
const _knownAddress = '北京市朝阳区阜通东大街6号';
const _knownPlace = Place('', 39.989410, 116.480881);

Check amapCheck(Amap a) => check('查一个固定地址', () async {
  if (metersBetween(await a.locate(_knownAddress), _knownPlace) <= 2000) return '位置对得上';
  throw const ServiceException(ServiceId.amap, ServiceErr.upstream, '高德回的位置不对，过一会儿再试', code: 'far_off');
});

List<Check> didiChecks(Didi d) => [
  check(_look, () async {
    final t = await _allTools(d.gate, d.client, const ['maps_textsearch', 'taxi_estimate']);
    return t['taxi_create_order'] == null ? '能估价；没有开放直接叫车' : '能估价，也能直接叫车';
  }),
  check('查一个固定地点', () async {
    if ((await d.search('北京西站', city: '北京市')).isNotEmpty) return '查到了';
    throw const ServiceException(ServiceId.didi, ServiceErr.upstream, '滴滴没查到北京西站，过一会儿再试', code: 'no_place');
  }, after: _look),
];

Check tuniuCheck(Tuniu t) => check(_look, () async {
  await _allTools(t.gate, t.client, const [tuniuSearchTool]);
  return '能查机票；没有真的去查，省一次额度';
});

Future<McpTools> _allTools(ServiceGate gate, McpClient client, Iterable<String> names) =>
    gate.query(() async {
      final t = await client.tools(fresh: true);
      for (final n in names) {
        await client.need(n);
      }
      return t;
    }, count: false);

/// 对话模型：OpenAI 兼容接口，预设 DeepSeek、百炼、OpenAI、Kimi，也能填自己的地址。
///
/// 各家「思考」参数写法不同，规则沿用旧 App 的 chat_reasoning.dart（Apache-2.0），
/// 并按 2026-12 的官方页更新：
/// - 百炼 https://help.aliyun.com/zh/model-studio/deep-thinking
/// - DeepSeek https://api-docs.deepseek.com/zh-cn/guides/thinking_mode
/// - Kimi https://platform.kimi.com/docs/guide/model-parameters
/// - OpenAI https://developers.openai.com/api/docs/guides/reasoning 和各模型自己那一页
library;

import 'dart:async';
import 'dart:convert';
import 'dart:math';

import 'api.dart';
import 'errors.dart';
import 'net.dart';

/// 对话模型是哪一家。让用户选，不靠地址猜：很多人用的是中转，域名里看不出来。
enum ChatVendor {
  bailian('百炼', 'https://dashscope.aliyuncs.com/compatible-mode/v1', 'qwen3.8-flash', 'qwen3.7-plus'),
  deepseek('DeepSeek', 'https://api.deepseek.com', 'deepseek-flash', 'deepseek-v4-pro'),
  openai('OpenAI', 'https://api.openai.com/v1', 'gpt-6-luna', 'gpt-6.2-sol'),
  kimi('Kimi', 'https://api.moonshot.cn/v1', 'kimi-k2.6', 'kimi-k2.6'),
  custom('自定义', '', '', '');

  const ChatVendor(this.label, this.baseUrl, this.fast, this.smart);
  final String label;
  final String baseUrl;

  /// 默认的快模型和聪明模型。用户填了模型名就两样都用他填的。
  final String fast;
  final String smart;

  /// 只在导入的文件没写是哪一家时用。
  static ChatVendor guess(String baseUrl) {
    final host = Uri.tryParse(baseUrl)?.host ?? '';
    if (host.contains('aliyuncs')) return bailian;
    if (host.contains('deepseek')) return deepseek;
    if (host.contains('openai.com')) return openai;
    if (host.contains('moonshot') || host.contains('kimi')) return kimi;
    return baseUrl.isEmpty ? bailian : custom;
  }
}

/// 思考深度。只对 [ModelTier.smart] 起作用：快的那一档要的就是快，一律不思考。
enum ChatDepth { off, low, medium, high, max }

class ChatConfig {
  const ChatConfig({
    required this.vendor,
    required this.key,
    this.baseUrl = '',
    this.model = '',
    this.depth = ChatDepth.off,
  });
  final ChatVendor vendor;
  final String key;

  /// 空的用这一家的默认地址。
  final String baseUrl;
  final String model;
  final ChatDepth depth;

  String modelOf(ModelTier t) =>
      model.isNotEmpty ? model : (t == ModelTier.fast ? vendor.fast : vendor.smart);

  Uri get url {
    final b = baseUrl.isEmpty ? vendor.baseUrl : baseUrl;
    return Uri.parse('${b.replaceAll(RegExp(r'/+$'), '')}/chat/completions');
  }
}

class OpenAiChat implements ChatModel {
  OpenAiChat(this.gate, this.config);
  final ServiceGate gate;
  final ChatConfig config;

  /// 报过「不认某个可选参数」的模型。之后直接发最朴素的请求，不用每次先撞一次墙。
  final _plain = <String>{};

  ServiceId get _id => gate.id;
  String get _who => config.vendor == ChatVendor.custom ? serviceName(ServiceId.llm) : config.vendor.label;

  /// [ChatRequest.timeout] 是连自动重试一共等多久：说话办事时人在等着，不能翻倍。
  @override
  Future<ChatReply> complete(ChatRequest r, {CancelToken? cancel}) {
    final all = _timeout(r), sw = Stopwatch()..start();
    return gate.query(() => _complete(r, all - sw.elapsed, cancel), cancel: cancel, within: all);
  }

  Future<ChatReply> _complete(ChatRequest r, Duration left, CancelToken? cancel) async {
    final sw = Stopwatch()..start();
    final res = await _open(r, false, left, cancel);
    final text = utf8.decode(await _collect(res.body, left - sw.elapsed), allowMalformed: true);
    final j = tryJsonMap(text) ?? (throw _format('not_json'));
    final choices = j['choices'];
    if (choices is! List || choices.isEmpty) throw _format('no_choices');
    final c = choices.first as Map<String, dynamic>;
    final m = c['message'] as Map<String, dynamic>;
    final why = c['finish_reason'];
    if (why == 'content_filter') throw chatError(_id, 0, 'content_filter', who: _who, model: '');
    var content = withoutThinking(m['content'] as String? ?? '');
    final calls = [
      for (final t in (m['tool_calls'] as List? ?? const []).cast<Map<String, dynamic>>()) _toolCall(t),
    ];
    final cut = why == 'length';
    if (!cut) {
      // DeepSeek 官方写明 JSON 模式偶尔会回空；别家偶尔把 JSON 包在代码块里。
      if (content.isEmpty && calls.isEmpty) throw _format('empty');
      if (r.json && calls.isEmpty) content = _jsonIn(content) ?? (throw _format('bad_json'));
    }
    final u = j['usage'];
    int count(String k) => u is Map && u[k] is int ? u[k] as int : 0;
    return ChatReply(
      content,
      toolCalls: calls,
      model: j['model'] as String? ?? _model(r),
      inTokens: count('prompt_tokens'),
      outTokens: count('completion_tokens'),
      truncated: cut,
    );
  }

  @override
  Stream<String> stream(ChatRequest r, {CancelToken? cancel}) => gate.stream(
    () => produce(_id, cancel, (emit, stop) async {
      final all = _timeout(r), sw = Stopwatch()..start();
      final wait = gate.retryDelay ?? const Duration(milliseconds: 800);
      var spoke = false;
      for (var again = false; ; again = true) {
        try {
          await _stream(r, all - sw.elapsed, stop, (s) {
            spoke = true;
            emit(s);
          });
          return;
        } on ServiceException catch (e) {
          // 已经出了字再重来，前面的话会说两遍。
          if (spoke || again || !e.retriable || stop.cancelled || sw.elapsed + wait >= all) rethrow;
          await Future<void>.delayed(wait);
        }
      }
    }),
  );

  /// [left] 管到对方开始回话为止。
  Future<void> _stream(ChatRequest r, Duration left, CancelToken stop, void Function(String) emit) async {
    final res = await _open(r, true, left, stop);
    if (!res.isSse) throw _format('not_sse');
    final think = ThinkingFilter();
    String? why;
    await for (final e in parseSse(res.body)) {
      if (e.data.trim() == '[DONE]') {
        why ??= 'stop';
        break;
      }
      final j = tryJsonMap(e.data) ?? (throw _format('not_json'));
      if (j['error'] is Map) throw _error(0, e.data, _model(r));
      final choices = j['choices'];
      if (choices is! List || choices.isEmpty) continue;
      final c = choices.first as Map<String, dynamic>;
      final d = c['delta'];
      final s = d is Map && d['content'] is String ? think.add(d['content'] as String) : '';
      if (s.isNotEmpty) emit(s);
      if (c['finish_reason'] is String) why = c['finish_reason'] as String;
    }
    if (why == 'content_filter') throw chatError(_id, 0, 'content_filter', who: _who, model: '');
    // 没说结束就没了，是断在半路，不能当成说完了。
    if (why == null) throw netFailure(_id, 'net:eof', sent: true);
    final tail = think.close();
    if (tail.isNotEmpty) emit(tail);
  }

  /* ---------------- 请求 ---------------- */

  /// OpenAI 的这个接口只在「不思考」时收工具，这几个模型关不掉思考，要带工具就换成快的那个。
  /// 出处是 gpt-6-luna、gpt-6.1-terra 两页和推理指南；6.2、6.3 没单独写，按同一条规矩办。
  static final _noTools = RegExp(r'^gpt-6.*-(astra|sol|terra)');

  String _model(ChatRequest r) {
    final m = config.modelOf(r.tier);
    final swap = r.tools.isNotEmpty && config.vendor == ChatVendor.openai && _noTools.hasMatch(m);
    return swap ? config.vendor.fast : m;
  }

  /// 发出去，拿到 2xx 才返回。对方说不认某个可选参数时，去掉可选参数再发一次。
  Future<NetStream> _open(ChatRequest r, bool stream, Duration left, CancelToken? cancel) async {
    final model = _model(r), sw = Stopwatch()..start();
    for (var plain = _plain.contains(model); ; plain = true) {
      final res = await gate.net.open(
        _id,
        stream ? 'chat/stream' : 'chat',
        'POST',
        config.url,
        headers: {
          // 自己架的模型可以没有 key。
          if (config.key.isNotEmpty) 'authorization': 'Bearer ${config.key}',
          'content-type': 'application/json',
          'accept': stream ? 'text/event-stream' : 'application/json',
        },
        body: utf8.encode(jsonEncode(bodyOf(r, stream: stream, plain: plain))),
        timeout: left - sw.elapsed,
        idle: const Duration(seconds: 30),
        cancel: cancel,
      );
      if (res.ok) return res;
      final text = utf8.decode(await _collect(res.body, left - sw.elapsed), allowMalformed: true);
      if (!plain && (res.status == 400 || res.status == 422) && _optional.hasMatch(text)) {
        _plain.add(model);
        gate.net.log('${_id.name} chat 换成最简请求');
        continue;
      }
      throw _error(res.status, text, model);
    }
  }

  static final _optional = RegExp(
    'reasoning_effort|enable_thinking|thinking|max_completion_tokens|response_format|json_object|temperature|'
    r'tool_choice|unsupported (?:parameter|value)|not support|unrecognized',
    caseSensitive: false,
  );

  /// 请求正文。[plain] = 只留谁都认的几项。
  Map<String, dynamic> bodyOf(ChatRequest r, {bool stream = false, bool plain = false}) {
    final model = _model(r);
    final depth = _depth(r);
    final extra = plain ? const <String, dynamic>{} : _thinking(model, depth);
    // 思考的字也算在输出上限里，不多留一点，正文会被截断。最简请求管不了它想不想，也留。
    final forcedToThink = !const {null, 'none'}.contains(extra['reasoning_effort']);
    final thinks = plain || depth != ChatDepth.off || forcedToThink;
    final room = r.maxTokens + (thinks ? max(2000, _budget[depth.index]) : 0);
    final newer = _kimi3(model) || config.vendor == ChatVendor.kimi || _openAiReasoning(model);
    final forced = r.forceTool == null ? null : r.tools.where((t) => t.name == r.forceTool).firstOrNull;
    return {
      'model': model,
      'messages': _messages(r),
      if (stream) 'stream': true,
      // Kimi 和 OpenAI 的推理模型改用新名字，别家还只认旧的。
      newer && !plain ? 'max_completion_tokens' : 'max_tokens': room,
      // 这两家的这些模型温度是固定的，传了报 400。
      if (r.temperature != null && !newer && !plain) 'temperature': r.temperature,
      if (r.json && !plain) 'response_format': {'type': 'json_object'},
      ...extra,
      if (r.tools.isNotEmpty) ...{
        'tools': [
          for (final t in forced == null ? r.tools : [forced])
            {
              'type': 'function',
              'function': {'name': t.name, 'description': t.description, 'parameters': t.parameters},
            },
        ],
        // Kimi 不收「必须用某个工具」，只给它这一个工具，多半也会用。
        if (forced != null && !plain && config.vendor != ChatVendor.kimi)
          'tool_choice': {
            'type': 'function',
            'function': {'name': forced.name},
          },
      },
    };
  }

  ChatDepth _depth(ChatRequest r) {
    // DeepSeek 带着工具思考时，后面每一轮都要把思考原文传回去，我们不留这段，所以带工具就不思考。
    // 百炼的 JSON 模式要求不思考。
    final off =
        r.tier == ModelTier.fast || r.tools.isNotEmpty || (r.json && config.vendor == ChatVendor.bailian);
    return off ? ChatDepth.off : config.depth;
  }

  static const _budget = [0, 2000, 4000, 8000, 16000];
  static bool _kimi3(String model) => model.startsWith('kimi-k3');
  static bool _openAiReasoning(String model) => RegExp(r'^(gpt-[56]|o[1-9])').hasMatch(model);

  /// 关不掉思考的，传 none 会报 400。
  static final _alwaysThinks = RegExp(r'^o[1-9]|^gpt-6.*-(astra|sol)');

  Map<String, dynamic> _thinking(String model, ChatDepth d) {
    final on = d != ChatDepth.off;
    switch (config.vendor) {
      case ChatVendor.bailian:
        // 默认是开的，不写就会先想几秒再开口。
        return {'enable_thinking': on, if (on) 'thinking_budget': _budget[d.index]};
      case ChatVendor.deepseek:
        if (!on) {
          return {
            'thinking': {'type': 'disabled'},
          };
        }
        final effort = switch (d) {
          ChatDepth.low => 'low',
          ChatDepth.max => 'max',
          _ => 'high',
        };
        return {
          'thinking': {'type': 'enabled'},
          'reasoning_effort': effort,
        };
      case ChatVendor.kimi:
        // k3 一直思考，只能调深浅，默认是最深。
        if (_kimi3(model)) {
          return {
            'reasoning_effort': switch (d) {
              ChatDepth.off || ChatDepth.low => 'low',
              ChatDepth.max => 'max',
              _ => 'high',
            },
          };
        }
        return {
          'thinking': {'type': on ? 'enabled' : 'disabled'},
        };
      case ChatVendor.openai || ChatVendor.custom:
        if (!_openAiReasoning(model)) return const {};
        return {
          'reasoning_effort': switch (d) {
            ChatDepth.off when !_alwaysThinks.hasMatch(model) => 'none',
            ChatDepth.off || ChatDepth.low => 'low',
            ChatDepth.medium => 'medium',
            ChatDepth.high => 'high',
            ChatDepth.max => model.startsWith('gpt-6') ? 'max' : 'xhigh',
          },
        };
    }
  }

  Duration _timeout(ChatRequest r) {
    final deep = Duration(seconds: const [0, 90, 120, 180, 300][_depth(r).index]);
    return r.timeout > deep ? r.timeout : deep;
  }

  static List<Map<String, dynamic>> _messages(ChatRequest r) {
    final out = [
      for (final m in r.messages)
        {
          'role': m.role.name,
          'content': m.text,
          'tool_call_id': ?m.toolCallId,
          if (m.toolCalls.isNotEmpty)
            'tool_calls': [
              for (final t in m.toolCalls)
                {
                  'id': t.id,
                  'type': 'function',
                  'function': {'name': t.name, 'arguments': jsonEncode(t.arguments)},
                },
            ],
        },
    ];
    // 几家都要求：要 JSON 时，话里必须出现 json 这个词，不然报 400。
    if (r.json && !r.messages.any((m) => m.text.toLowerCase().contains('json'))) {
      out.insert(0, {'role': 'system', 'content': '只回一个 JSON 对象，不要别的文字。'});
    }
    return out;
  }

  /* ---------------- 应答 ---------------- */

  Future<List<int>> _collect(Stream<List<int>> body, Duration left) async {
    final out = <int>[];
    try {
      await firstOf<List<int>, Object>(body, (b) {
        out.addAll(b);
        return null;
      }, left);
    } on TimeoutException {
      throw netFailure(_id, 'net:timeout', sent: true);
    }
    return out;
  }

  ToolCall _toolCall(Map<String, dynamic> t) {
    final f = t['function'] as Map<String, dynamic>;
    final args = f['arguments'];
    final a = args is String ? tryJsonMap(args.isEmpty ? '{}' : args) : args;
    if (a is! Map<String, dynamic>) throw _format('bad_arguments');
    return ToolCall(t['id'] as String? ?? '', f['name'] as String, a);
  }

  ServiceException _format(String code) => ServiceException(
    _id,
    ServiceErr.upstream,
    '模型没按格式回答，过一会儿再试',
    code: code,
    retriable: true,
    next: 'retry',
  );

  ServiceException _error(int status, String text, String model) {
    final e = tryJsonMap(text)?['error'];
    final code = e is Map ? '${e['code'] ?? ''} ${e['type'] ?? ''}'.trim() : '';
    if (config.vendor == ChatVendor.bailian) {
      return bailianError(status, code.split(' ').first, model: model, id: _id);
    }
    return chatError(_id, status, code, who: _who, model: model);
  }

  static String? _jsonIn(String s) {
    final a = s.indexOf('{'), b = s.lastIndexOf('}');
    if (a < 0 || b < a) return null;
    final body = s.substring(a, b + 1);
    return tryJsonMap(body) == null ? null : body;
  }
}

/// 有的模型把思考写在正文开头的 `<think>` 里，去掉。
String withoutThinking(String s) {
  final f = ThinkingFilter();
  return (f.add(s) + f.close()).trim();
}

/// 同上，一段一段来的时候用。标签可能被切成两半，拿不准的先扣住。
class ThinkingFilter {
  static const _open = '<think>', _close = '</think>';
  var _held = '';
  var _inside = false;
  var _passed = false;

  String add(String s) {
    if (_passed) return s;
    _held += s;
    if (!_inside) {
      final t = _held.trimLeft();
      if (t.startsWith(_open)) {
        _inside = true;
        _held = t.substring(_open.length);
      } else if (_open.startsWith(t)) {
        return '';
      } else {
        return _release(_held);
      }
    }
    final end = _held.indexOf(_close);
    if (end >= 0) return _release(_held.substring(end + _close.length).trimLeft());
    // 只留可能是半个结束标签的尾巴，思考再长也不占内存。
    _held = _held.substring(max(0, _held.length - _close.length + 1));
    return '';
  }

  String _release(String s) {
    _passed = true;
    _held = '';
    return s;
  }

  /// 完了。扣着的如果不是思考，还给人家。
  String close() => _inside || _passed ? '' : _release(_held);
}

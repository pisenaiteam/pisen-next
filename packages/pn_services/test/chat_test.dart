import 'dart:async';

import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/chat.dart';
import 'package:pn_services/src/net.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

const path = 'POST /v1/chat/completions';

Map<String, dynamic> reply(String? text, {String finish = 'stop', List<Object?>? tools}) => {
  'model': '真用的模型',
  'choices': [
    {
      'finish_reason': finish,
      'message': {'role': 'assistant', 'content': text, 'tool_calls': ?tools},
    },
  ],
  'usage': {'prompt_tokens': 12, 'completion_tokens': 3},
};

Map<String, dynamic> delta(String? text, {String? finish}) => {
  'choices': [
    {
      'finish_reason': finish,
      'delta': {'content': ?text},
    },
  ],
};

const hi = [ChatMessage(ChatRole.system, '你是助手'), ChatMessage(ChatRole.user, '你好')];

void main() {
  late FakeServer s;
  late Logs logs;
  late List<ServiceException?> results;

  setUp(() async {
    s = await FakeServer.start();
    logs = Logs(['sk-hidden-key', '你好', '对方原文']);
    results = [];
  });

  OpenAiChat chat(
    ChatVendor v, {
    String model = '',
    ChatDepth depth = ChatDepth.off,
    ServiceId id = ServiceId.llm,
  }) => OpenAiChat(
    ServiceGate(id, logs.net(), onResult: results.add, retryDelay: Duration.zero),
    ChatConfig(vendor: v, key: 'sk-hidden-key', baseUrl: '${s.url('/v1/')}', model: model, depth: depth),
  );

  test('默认地址和模型，用户填了就用用户的', () {
    expect(
      '${const ChatConfig(vendor: ChatVendor.deepseek, key: '').url}',
      'https://api.deepseek.com/chat/completions',
    );
    const own = ChatConfig(vendor: ChatVendor.custom, key: '', baseUrl: 'https://x.cn/v1//', model: 'm');
    expect('${own.url}', 'https://x.cn/v1/chat/completions');
    expect((own.modelOf(ModelTier.fast), own.modelOf(ModelTier.smart)), ('m', 'm'));
    expect(ChatVendor.guess('https://api.deepseek.com'), ChatVendor.deepseek);
    expect(
      ChatVendor.guess('https://ws-1.cn-beijing.maas.aliyuncs.com/compatible-mode/v1'),
      ChatVendor.bailian,
    );
    expect(ChatVendor.guess('https://api.moonshot.cn/v1'), ChatVendor.kimi);
    expect(ChatVendor.guess('https://proxy.example.com/v1'), ChatVendor.custom);
  });

  test('一问一答：请求、用量、实际用的模型', () async {
    s.on(path, (c, r) => r.json(reply('你好，有什么要办的？')));
    final r = await chat(ChatVendor.deepseek).complete(const ChatRequest(hi, temperature: 0.2));
    expect((r.text, r.model, r.inTokens, r.outTokens, r.truncated), ('你好，有什么要办的？', '真用的模型', 12, 3, false));
    final c = s.calls.single;
    expect(c.headers['authorization'], 'Bearer sk-hidden-key');
    expect(c.json, {
      'model': 'deepseek-flash',
      'messages': [
        {'role': 'system', 'content': '你是助手'},
        {'role': 'user', 'content': '你好'},
      ],
      'max_tokens': 800,
      'temperature': 0.2,
      'thinking': {'type': 'disabled'},
    });
  });

  group('思考深度，各家写法', () {
    Map<String, dynamic> body(
      ChatVendor v, {
      String model = '',
      ChatDepth d = ChatDepth.off,
      ModelTier tier = ModelTier.smart,
    }) =>
        chat(v, model: model, depth: d).bodyOf(ChatRequest(hi, tier: tier, temperature: 0.3))
          ..remove('messages');

    test('百炼', () {
      expect(body(ChatVendor.bailian, tier: ModelTier.fast, d: ChatDepth.max), {
        'model': 'qwen3.8-flash',
        'max_tokens': 800,
        'temperature': 0.3,
        'enable_thinking': false,
      });
      expect(body(ChatVendor.bailian, d: ChatDepth.medium), {
        'model': 'qwen3.7-plus',
        'max_tokens': 4800,
        'temperature': 0.3,
        'enable_thinking': true,
        'thinking_budget': 4000,
      });
    });

    test('DeepSeek', () {
      Map<String, dynamic> think(ChatDepth d) => body(ChatVendor.deepseek, d: d);
      expect(think(ChatDepth.off)['thinking'], {'type': 'disabled'});
      expect(think(ChatDepth.off)['model'], 'deepseek-v4-pro');
      expect(think(ChatDepth.off).containsKey('reasoning_effort'), isFalse);
      expect(
        [for (final d in ChatDepth.values.skip(1)) think(d)['reasoning_effort']],
        ['low', 'high', 'high', 'max'],
      );
      expect(think(ChatDepth.max)['max_tokens'], 16800);
    });

    test('Kimi：温度不传，上限换名字；k3 只能调深浅', () {
      expect(body(ChatVendor.kimi), {
        'model': 'kimi-k2.6',
        'max_completion_tokens': 800,
        'thinking': {'type': 'disabled'},
      });
      expect(body(ChatVendor.kimi, model: 'kimi-k3'), {
        'model': 'kimi-k3',
        'max_completion_tokens': 2800,
        'reasoning_effort': 'low',
      });
    });

    test('OpenAI：能关思考的关掉，关不掉的用最浅；普通模型不传', () {
      expect(body(ChatVendor.openai, tier: ModelTier.fast, d: ChatDepth.max), {
        'model': 'gpt-6-luna',
        'max_completion_tokens': 800,
        'reasoning_effort': 'none',
      });
      expect(body(ChatVendor.openai, d: ChatDepth.max), {
        'model': 'gpt-6.2-sol',
        'max_completion_tokens': 16800,
        'reasoning_effort': 'max',
      });
      for (final (model, d, effort) in [
        ('gpt-6.2-sol', ChatDepth.off, 'low'),
        ('gpt-6.3-astra', ChatDepth.off, 'low'),
        ('gpt-6.1-terra', ChatDepth.off, 'none'),
        ('gpt-5.4', ChatDepth.off, 'none'),
        ('gpt-5.4', ChatDepth.max, 'xhigh'),
        ('o4-mini', ChatDepth.off, 'low'),
        ('o4-mini', ChatDepth.medium, 'medium'),
      ]) {
        final b = body(ChatVendor.openai, model: model, d: d);
        expect((b['model'], b['reasoning_effort']), (model, effort), reason: model);
        // 思考的字也算在上限里，要思考就多留。
        expect(b['max_completion_tokens'], effort == 'none' ? 800 : greaterThan(2000), reason: model);
      }
      expect(body(ChatVendor.openai, model: 'gpt-4o-mini', d: ChatDepth.high), {
        'model': 'gpt-4o-mini',
        'max_tokens': 8800,
        'temperature': 0.3,
      });
    });

    test('OpenAI 这几个模型带不了工具，换成快的那个；自定义地址不替用户换', () {
      Map<String, dynamic> b(ChatVendor v, String model) =>
          chat(v, model: model, depth: ChatDepth.high).bodyOf(
            const ChatRequest(
              hi,
              tier: ModelTier.smart,
              tools: [
                ToolSpec('book', '订', {'type': 'object'}),
              ],
            ),
          );
      for (final m in ['', 'gpt-6.1-sol', 'gpt-6.3-astra', 'gpt-6.1-terra']) {
        final j = b(ChatVendor.openai, m);
        expect((j['model'], j['reasoning_effort']), ('gpt-6-luna', 'none'), reason: m);
      }
      expect(b(ChatVendor.openai, 'gpt-5.4')['model'], 'gpt-5.4');
      expect(b(ChatVendor.custom, 'gpt-6.1-terra')['model'], 'gpt-6.1-terra');
    });

    test('带工具时不思考；百炼要 JSON 时不思考', () {
      const t = [
        ToolSpec('book', '订', {'type': 'object'}),
      ];
      final b = chat(
        ChatVendor.deepseek,
        depth: ChatDepth.high,
      ).bodyOf(const ChatRequest(hi, tier: ModelTier.smart, tools: t));
      expect(b['thinking'], {'type': 'disabled'});
      final j = chat(
        ChatVendor.bailian,
        depth: ChatDepth.high,
      ).bodyOf(const ChatRequest(hi, tier: ModelTier.smart, json: true));
      expect(j['enable_thinking'], false);
    });
  });

  group('JSON', () {
    const ask = ChatRequest(hi, json: true);

    test('话里没有 json 字样就补一句；代码块和思考都剥掉', () async {
      s.on(path, (c, r) => r.json(reply('<think>想{一}想</think>\n```json\n{"a": {"b": 1}}\n```')));
      expect((await chat(ChatVendor.bailian).complete(ask)).text, '{"a": {"b": 1}}');
      final j = s.calls.single.json;
      expect(j['response_format'], {'type': 'json_object'});
      expect((j['messages'] as List).length, 3);
      final b = chat(
        ChatVendor.bailian,
      ).bodyOf(const ChatRequest([ChatMessage(ChatRole.user, '按 JSON 回')], json: true));
      expect((b['messages'] as List).length, 1);
    });

    test('回空的、不是 JSON：再试一次，还不行就说清楚', () async {
      var n = 0;
      s.on(path, (c, r) => r.json(reply(n++ == 0 ? '' : '{"ok":1}')));
      expect((await chat(ChatVendor.deepseek).complete(ask)).text, '{"ok":1}');
      n = 0;
      s.on(path, (c, r) {
        n++;
        r.json(reply('好的'));
      });
      await expectLater(
        chat(ChatVendor.deepseek).complete(ask),
        fails(ServiceErr.upstream, '模型没按格式回答，过一会儿再试', 'bad_json'),
      );
      expect(n, 2);
    });

    test('太长被截断：照给，标明截断，不重试', () async {
      s.on(path, (c, r) => r.json(reply('{"a": "没写', finish: 'length')));
      final r = await chat(ChatVendor.deepseek).complete(ask);
      expect((r.text, r.truncated), ('{"a": "没写', true));
      expect(s.calls.length, 1);
    });
  });

  group('工具', () {
    const tools = [
      ToolSpec('book', '订会议', {'type': 'object'}),
      ToolSpec('ride', '叫车', {'type': 'object'}),
    ];

    test('指定用哪个；参数解析出来；历史里的调用写得对', () async {
      s.on(
        path,
        (c, r) => r.json(
          reply(
            null,
            finish: 'tool_calls',
            tools: [
              {
                'id': 'c1',
                'type': 'function',
                'function': {'name': 'book', 'arguments': '{"at":"15:00"}'},
              },
            ],
          ),
        ),
      );
      final r = await chat(ChatVendor.deepseek).complete(
        const ChatRequest(
          [
            ChatMessage(ChatRole.user, '订会'),
            ChatMessage(
              ChatRole.assistant,
              '',
              toolCalls: [
                ToolCall('c0', 'book', {'x': 1}),
              ],
            ),
            ChatMessage(ChatRole.tool, '{"ok":true}', toolCallId: 'c0'),
          ],
          tools: tools,
          forceTool: 'book',
        ),
      );
      final t = r.toolCalls.single;
      expect((t.id, t.name, t.arguments['at']), ('c1', 'book', '15:00'));
      final j = s.calls.single.json;
      expect((j['tools'] as List).length, 1);
      expect(j['tool_choice'], {
        'type': 'function',
        'function': {'name': 'book'},
      });
      final m = (j['messages'] as List).cast<Map<String, dynamic>>();
      expect((m[1]['tool_calls'] as List).single, {
        'id': 'c0',
        'type': 'function',
        'function': {'name': 'book', 'arguments': '{"x":1}'},
      });
      expect(m[2]['tool_call_id'], 'c0');
    });

    test('Kimi 不收「必须用」，只给那一个工具', () {
      final b = chat(ChatVendor.kimi).bodyOf(const ChatRequest(hi, tools: tools, forceTool: 'ride'));
      expect(b.containsKey('tool_choice'), isFalse);
      expect((b['tools'] as List).length, 1);
    });

    test('参数不是 JSON：再试一次', () async {
      var n = 0;
      s.on(path, (c, r) {
        n++;
        r.json(
          reply(
            null,
            tools: [
              {
                'id': 'c1',
                'function': {'name': 'book', 'arguments': '{坏的'},
              },
            ],
          ),
        );
      });
      await expectLater(
        chat(ChatVendor.deepseek).complete(const ChatRequest(hi, tools: tools)),
        fails(ServiceErr.upstream, anything, 'bad_arguments'),
      );
      expect(n, 2);
    });
  });

  test('对方不认可选参数：去掉再发一次，以后这个模型直接发最简的', () async {
    s.on(path, (c, r) {
      if (c.json.containsKey('thinking')) {
        r.json({
          'error': {'message': 'Unsupported parameter: thinking', 'code': 'invalid_request_error'},
        }, 400);
      } else {
        r.json(reply('好'));
      }
    });
    final c = chat(ChatVendor.deepseek);
    const ask = ChatRequest(hi, temperature: 0.1, json: false);
    expect((await c.complete(ask)).text, '好');
    expect(s.calls.length, 2);
    expect(s.calls.last.json.keys, ['model', 'messages', 'max_tokens']);
    await c.complete(ask);
    expect(s.calls.length, 3);
  });

  test('别的 400 不重发', () async {
    s.on(
      path,
      (c, r) => r.json({
        'error': {'message': '对方原文', 'code': 'context_length_exceeded'},
      }, 400),
    );
    await expectLater(
      chat(ChatVendor.openai).complete(const ChatRequest(hi)),
      fails(ServiceErr.badRequest, '内容太长，模型放不下'),
    );
    expect(s.calls.length, 1);
  });

  group('出错', () {
    test('每一条：说法、种类、要不要重试', () async {
      const cases = [
        (
          ChatVendor.deepseek,
          401,
          {'code': 'invalid_request_error'},
          ServiceErr.auth,
          'DeepSeek 的 Key 不对',
          1,
        ),
        (ChatVendor.deepseek, 402, {'code': 'x'}, ServiceErr.quota, 'DeepSeek 账号没余额了，充值后恢复', 1),
        (ChatVendor.deepseek, 429, {'code': 'rate_limit'}, ServiceErr.rateLimit, '太忙了，正在重试', 2),
        (ChatVendor.deepseek, 503, {'code': ''}, ServiceErr.upstream, 'DeepSeek 没回应，过一会儿再试', 2),
        (
          ChatVendor.kimi,
          429,
          {'type': 'exceeded_current_quota_error'},
          ServiceErr.quota,
          'Kimi 账号没余额了，充值后恢复',
          1,
        ),
        (ChatVendor.kimi, 429, {'type': 'engine_overloaded_error'}, ServiceErr.rateLimit, '太忙了，正在重试', 2),
        (
          ChatVendor.kimi,
          403,
          {'type': 'permission_denied_error'},
          ServiceErr.denied,
          '这把 Key 不能用 kimi-k2.6',
          1,
        ),
        (ChatVendor.openai, 429, {'code': 'insufficient_quota'}, ServiceErr.quota, 'OpenAI 账号没余额了，充值后恢复', 1),
        (
          ChatVendor.openai,
          404,
          {'code': 'model_not_found'},
          ServiceErr.notFound,
          'OpenAI 没有 gpt-6-luna 这个模型，检查模型名',
          1,
        ),
        (ChatVendor.bailian, 401, {'code': 'invalid_api_key'}, ServiceErr.auth, '百炼的 Key 不对', 1),
        (
          ChatVendor.bailian,
          400,
          {'code': 'Arrearage', 'type': 'Arrearage'},
          ServiceErr.quota,
          '百炼账号欠费了，充值后恢复',
          1,
        ),
        (
          ChatVendor.bailian,
          403,
          {'code': 'access_denied'},
          ServiceErr.denied,
          '这把 Key 没开通 qwen3.8-flash 模型',
          1,
        ),
        (
          ChatVendor.bailian,
          404,
          {'code': 'model_not_found'},
          ServiceErr.denied,
          '这把 Key 没开通 qwen3.8-flash 模型',
          1,
        ),
        (ChatVendor.bailian, 429, {'code': 'limit_requests'}, ServiceErr.rateLimit, '太忙了，正在重试', 2),
      ];
      for (final (v, status, error, kind, text, times) in cases) {
        s.calls.clear();
        s.on(
          path,
          (c, r) => r.json({
            'error': {...error, 'message': '对方原文'},
          }, status),
        );
        await expectLater(chat(v).complete(const ChatRequest(hi)), fails(kind, text), reason: '$v $status');
        expect(s.calls.length, times, reason: '$v $status');
      }
    });

    test('用百炼那把 key 时，出错算在百炼头上', () async {
      s.on(
        path,
        (c, r) => r.json({
          'error': {'code': 'Arrearage'},
        }, 400),
      );
      try {
        await chat(ChatVendor.bailian, id: ServiceId.bailian).complete(const ChatRequest(hi));
        fail('应该失败');
      } on ServiceException catch (e) {
        expect(e.service, ServiceId.bailian);
      }
    });

    test('没过安全检查、超时、取消', () async {
      s.on(path, (c, r) => r.json(reply('', finish: 'content_filter')));
      await expectLater(
        chat(ChatVendor.openai).complete(const ChatRequest(hi)),
        fails(ServiceErr.badRequest, '这段内容没通过 OpenAI 的安全检查'),
      );
      s.calls.clear();
      s.on(path, (c, r) => Future<void>.delayed(const Duration(seconds: 5)));
      await expectLater(
        chat(ChatVendor.openai).complete(const ChatRequest(hi, timeout: Duration(milliseconds: 100))),
        fails(ServiceErr.timeout, '对话模型没回应，过一会儿再试'),
      );
      expect(s.calls.length, 1, reason: '时间已经用光，不再试');
      final t = CancelToken();
      Timer(const Duration(milliseconds: 80), t.cancel);
      await expectLater(
        chat(ChatVendor.openai).complete(const ChatRequest(hi), cancel: t),
        fails(ServiceErr.cancelled),
      );
    });
  });

  test('说好等多久就等多久，自动重试也算在里面', () async {
    // 每次 0.6 秒后说没回应。一共只等 1.1 秒：第二次等不到回话就该停。
    s.on(path, (c, r) async {
      await Future<void>.delayed(const Duration(milliseconds: 600));
      r.json({'error': <String, dynamic>{}}, 503);
    });
    const ask = ChatRequest(hi, timeout: Duration(milliseconds: 1100));
    await expectLater(chat(ChatVendor.deepseek).complete(ask), fails(ServiceErr.timeout));
    expect(s.calls.length, 2);
    await expectLater(chat(ChatVendor.deepseek).stream(ask).drain<void>(), fails(ServiceErr.timeout));
    expect(s.calls.length, 4);
    // 「去掉可选参数再发一次」用的也是剩下的时间。
    s.on(path, (c, r) async {
      await Future<void>.delayed(const Duration(milliseconds: 600));
      c.json.containsKey('thinking')
          ? r.json({
              'error': {'message': 'Unsupported parameter: thinking'},
            }, 400)
          : r.json(reply('晚了'));
    });
    await expectLater(chat(ChatVendor.deepseek).complete(ask), fails(ServiceErr.timeout));
    expect(s.calls.length, 6);
    // 剩下的时间不够重试前等的那一会儿，当场就说，不白等。
    s.on(path, (c, r) => r.json({'error': <String, dynamic>{}}, 503));
    final patient = OpenAiChat(
      ServiceGate(ServiceId.llm, logs.net(), retryDelay: const Duration(seconds: 8)),
      ChatConfig(vendor: ChatVendor.deepseek, key: 'sk-hidden-key', baseUrl: '${s.url('/v1/')}'),
    );
    const brief = ChatRequest(hi, timeout: Duration(seconds: 5));
    final sw = Stopwatch()..start();
    await expectLater(patient.complete(brief), fails(ServiceErr.upstream));
    await expectLater(patient.stream(brief).drain<void>(), fails(ServiceErr.upstream));
    expect(sw.elapsed, lessThan(const Duration(seconds: 5)));
  });

  group('逐段出字', () {
    test('思考不出来，正文一段一段给，最后一段不丢', () async {
      s.on(
        path,
        (c, r) => r.sse([
          delta(null),
          {
            'choices': [
              {
                'delta': {'reasoning_content': '我想想'},
              },
            ],
          },
          delta('<thi'),
          delta('nk>想'),
          delta('完了</th'),
          delta('ink>你'),
          delta('好'),
          delta(null, finish: 'stop'),
          {'choices': <Object>[], 'usage': <String, dynamic>{}},
          '[DONE]',
        ]),
      );
      expect(await chat(ChatVendor.custom, model: 'm').stream(const ChatRequest(hi)).toList(), ['你', '好']);
      expect(s.calls.single.json['stream'], true);
      expect(results, [null]);
    });

    test('还没出字就忙：重试一次；出了字再断：报断了，不重来', () async {
      var n = 0;
      s.on(
        path,
        (c, r) =>
            n++ == 0 ? r.json({'error': <String, dynamic>{}}, 503) : r.sse([delta('好', finish: 'stop')]),
      );
      expect(await chat(ChatVendor.deepseek).stream(const ChatRequest(hi)).join(), '好');
      n = 0;
      s.on(path, (c, r) {
        n++;
        r.sse([delta('说到一半')]);
      });
      final got = <String>[];
      await expectLater(
        chat(ChatVendor.deepseek).stream(const ChatRequest(hi)).forEach(got.add),
        fails(ServiceErr.upstream, '对话模型没回应，过一会儿再试', 'net:eof'),
      );
      expect((got.join(), n), ('说到一半', 1));
    });

    test('听的人走了，对方那边的连接也断', () async {
      final gone = Completer<void>();
      s.on(path, (c, r) async {
        r.headers.set('content-type', 'text/event-stream; charset=utf-8');
        try {
          for (var i = 0; i < 100; i++) {
            r.write('data: {"choices":[{"delta":{"content":"字"}}]}\n\n');
            await r.flush();
            await Future<void>.delayed(const Duration(milliseconds: 30));
          }
        } finally {
          gone.complete();
        }
      });
      expect(await chat(ChatVendor.deepseek).stream(const ChatRequest(hi)).first, '字');
      final sw = Stopwatch()..start();
      await gone.future;
      expect(sw.elapsedMilliseconds, lessThan(2000));
    });
  });

  test('思考过滤：标签怎么切都对，不是思考的原样还', () {
    String run(List<String> parts) {
      final f = ThinkingFilter();
      return parts.map(f.add).join() + f.close();
    }

    expect(run(['<', 'think', '>a</think', '>\n\n答', '案']), '答案');
    expect(run(['<b>粗</b>']), '<b>粗</b>');
    expect(run(['<th']), '<th');
    expect(run(['先答<think>不剥']), '先答<think>不剥');
    expect(run(['<think>没想完']), '');
  });
}

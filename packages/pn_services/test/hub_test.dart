import 'dart:async';
import 'dart:convert';

import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/test_audio.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

const chatRoute = 'POST /compatible-mode/v1/chat/completions';
const asrRoute = 'POST /api/v1/services/aigc/multimodal-generation/generation';

const bailianKey = 'sk-bailian-hidden-9f2c';
const amapKey = 'amapkeyhidden0000a71e';
const didiKey = 'didikeyhidden000003bd';

void main() {
  late FakeServer s;
  late MemVault vault;
  late Logs logs;
  late DateTime now;
  late List<Uri> went;
  late List<Uri> pages;

  /// 用户在授权页上怎么做。
  late Future<Uri?> Function(Uri page) inBrowser;

  setUp(() async {
    s = await FakeServer.start();
    vault = MemVault();
    logs = Logs(['hidden', '李雷', '林先生']);
    now = DateTime.utc(2026, 12, 16, 1); // 北京时间上午 9 点
    went = [];
    pages = [];
    inBrowser = (p) async => null;
  });

  Future<DefaultServiceHub> open() async {
    final hub = await DefaultServiceHub.open(
      vault,
      openAuth: (p) {
        pages.add(p);
        return inBrowser(p);
      },
      log: logs.lines.add,
      now: () => now,
      // 各家的官方地址全换到本机假服务器上。
      route: (u) {
        went.add(u);
        if (u.host == '127.0.0.1') return u;
        return u.replace(
          scheme: u.scheme.startsWith('ws') ? 'ws' : 'http',
          host: '127.0.0.1',
          port: s.base.port,
        );
      },
      retryDelay: Duration.zero,
    );
    addTearDown(hub.close);
    return hub;
  }

  (ServicePhase, String) state(DefaultServiceHub hub, ServiceId id) =>
      (hub.stateOf(id).phase, hub.stateOf(id).text);

  Future<List<(String, bool, String)>> run(DefaultServiceHub hub, ServiceId id) =>
      hub.test(id).map((t) => (t.name, t.ok, t.detail)).toList();

  const hello = ChatRequest([ChatMessage(ChatRole.user, '李雷你好')]);

  /* ---------------- 假的各家 ---------------- */

  /// [acts] = 给了工具就会用。
  void chatSays(String text, {bool acts = true}) => s.on(chatRoute, (c, r) {
    final tool = (c.json['tools'] as List? ?? const []).cast<Map<String, dynamic>>().firstOrNull;
    r.json({
      'model': c.json['model'],
      'choices': [
        {
          'message': {
            'role': 'assistant',
            'content': text,
            if (acts && tool != null)
              'tool_calls': [
                {
                  'id': 'c1',
                  'type': 'function',
                  'function': {'name': (tool['function'] as Map)['name'], 'arguments': '{}'},
                },
              ],
          },
          'finish_reason': 'stop',
        },
      ],
    });
  });

  void chatFails(int status, String code) => s.on(chatRoute, (c, r) {
    r.json({
      'error': {'code': code, 'message': '原文里有 $bailianKey'},
    }, status);
  });

  void hears(String text) => s.on(asrRoute, (c, r) {
    r.sse([
      {
        'output': {
          'text': text,
          'sentence': {
            'sentence_id': 1,
            'begin_time': 0,
            'end_time': 1400,
            'text': text,
            'sentence_end': true,
          },
        },
      },
    ], space: false);
  });

  void amapSays(Object? answer) => s.on('GET /v3/geocode/geo', (c, r) => r.json(answer));
  const amapGood = {
    'status': '1',
    'infocode': '10000',
    'geocodes': [
      {'location': '116.480881,39.989410'},
    ],
  };
  void amapDrive(Object? answer) => s.on('GET /v3/direction/driving', (c, r) => r.json(answer));
  Map<String, String> amapBad(String code) => {'status': '0', 'infocode': code, 'info': 'X'};
  const amapRoute = {
    'status': '1',
    'infocode': '10000',
    'route': {
      'paths': [
        {'distance': '12000', 'duration': '1800'},
      ],
    },
  };

  FakeMcp didi({bool order = true}) => FakeMcp(s, path: '/mcp-servers')
    ..key = didiKey
    ..tools.addAll({
      'maps_textsearch': (a) => [
        {'display_name': '北京西站', 'location': '116.322,39.895', 'address': '莲花池东路'},
      ],
      'maps_direction_driving': (a) => {'distance': 15000, 'duration': 2400},
      'taxi_estimate': (a) => {'traceId': 't', 'items': <Object>[]},
      if (order) 'taxi_create_order': (a) => fail('测试里不许下单'),
    });

  const here = Place('公司', 22.54, 113.95), there = Place('宝安机场', 22.63, 113.81);

  /// 钉钉一块。[path] 授权方式是 /oauth/server/…，粘贴的是 /server/…。
  FakeMcp ding(DingPart p, {bool pasted = false}) {
    final m = FakeMcp(s, path: pasted ? '/server/${p.name}' : '/oauth/server/${p.name}');
    if (pasted) m.key = 'ding-hidden-${p.name}';
    for (final t in p.tools.keys) {
      m.tools[t] = (a) => {'success': true, 'result': <String, dynamic>{}};
    }
    if (p == DingPart.contact) {
      m.tools['get_current_user_profile'] = (a) => {
        'success': true,
        'result': [
          {
            'orgEmployeeModel': {
              'userId': 'u1',
              'openDingTalkId': 'o1',
              'orgUserName': '林先生',
              'orgName': '品胜',
            },
          },
        ],
      };
    }
    return m;
  }

  String dingUrl(DingPart p) => 'https://mcp-gw.dingtalk.com/server/${p.name}?key=ding-hidden-${p.name}';

  /* ================= 没配置 ================= */

  test('什么都没填：服务都是空的，状态是「没配置」，测试说先去填，一个请求都不发', () async {
    final hub = await open();
    expect([
      hub.stt,
      hub.longStt,
      hub.chat,
      hub.tts,
      hub.calendar,
      hub.meeting,
      hub.todos,
      hub.minutes,
    ], everyElement(isNull));
    expect([hub.map, hub.ride], everyElement(isNull));
    expect(hub.flights, isEmpty);
    for (final id in ServiceId.values) {
      expect(state(hub, id), (ServicePhase.off, '没配置'));
      expect(hub.configOf(id), isEmpty);
      expect(await run(hub, id), [('看填了没有', false, '还没填，先填上再测')]);
    }
    expect(s.calls, isEmpty);
    expect(vault.data, isEmpty);
  });

  /* ================= 填写 ================= */

  group('填写', () {
    test('填了百炼：四项都有；用过以后状态、次数、上次成功都对，重启还在', () async {
      chatSays('好');
      final hub = await open();
      final changed = <ServiceId>[];
      hub.changes.listen(changed.add);
      await hub.configure(ServiceId.bailian, {'api_key': '  $bailianKey\n', 'workspace_id': ''});
      expect([hub.stt, hub.longStt, hub.chat, hub.tts], everyElement(isNotNull));
      expect(state(hub, ServiceId.bailian), (ServicePhase.ok, '填好了，还没测试过'));
      expect(hub.stateOf(ServiceId.bailian).tail, '9f2c');
      expect(hub.configOf(ServiceId.bailian), {'api_key': '····9f2c'});
      expect(state(hub, ServiceId.llm), (ServicePhase.off, '没单独设置，用百炼的'));

      await pumpEventQueue();
      changed.clear();
      await hub.chat!.complete(hello);
      await pumpEventQueue();
      expect(changed, [ServiceId.bailian], reason: '从「还没测试过」变成「可用」');
      expect(s.calls.last.headers['authorization'], 'Bearer $bailianKey');
      void good(DefaultServiceHub hub) {
        final st = hub.stateOf(ServiceId.bailian);
        expect(
          (st.phase, st.text, st.tail, st.usedToday, st.limitToday),
          (ServicePhase.ok, '可用', '9f2c', 1, null),
        );
        expect(st.lastOk!.isAtSameMomentAs(now), isTrue);
      }

      good(hub);
      good(await open());
    });

    test('密钥只看得到后 4 位；把看到的原样交回来当没改，不会拿它把真的盖掉', () async {
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey, 'workspace_id': 'ws-1'});
      await hub.configure(ServiceId.relay, {'base_url': 'https://relay.example.com/r/path-hidden-7e21'});
      await hub.configure(ServiceId.dingtalk, {'calendar_url': dingUrl(DingPart.calendar)});
      await hub.configure(ServiceId.llm, {'preset': 'kimi', 'api_key': 'sk-kimi-hidden-2222'});
      const ids = [ServiceId.bailian, ServiceId.relay, ServiceId.dingtalk, ServiceId.llm];
      expect(
        [for (final id in ids) hub.configOf(id)],
        [
          {'api_key': '····9f2c', 'workspace_id': 'ws-1'},
          {'base_url': 'https://relay.example.com/····7e21'},
          {'calendar_url': 'https://mcp-gw.dingtalk.com/····ndar'},
          {'preset': 'kimi', 'api_key': '····2222'},
        ],
      );
      await pumpEventQueue();
      final before = {...vault.data}, seen = <ServiceId>[];
      hub.changes.listen(seen.add);
      for (final id in ids) {
        await hub.configure(id, hub.configOf(id));
      }
      await pumpEventQueue();
      expect(vault.data, before);
      expect(seen, isEmpty);
      // 换了一家，看到的那 4 位是上一家的，也不能用。
      await expectLater(
        hub.configure(ServiceId.llm, {'preset': 'deepseek', 'api_key': '····2222'}),
        fails(ServiceErr.badRequest, '还没填 DeepSeek 的 Key', 'field:api_key'),
      );
    });

    test('填错了：说清楚哪一项、怎么错，什么都不改', () async {
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      final before = {...vault.data};
      Future<void> bad(ServiceId id, Map<String, String> v, String text, String field) =>
          expectLater(hub.configure(id, v), fails(ServiceErr.badRequest, text, 'field:$field'));

      await bad(ServiceId.bailian, {'api_key': 'sk-中文'}, 'Key 里有空格或中文，重新复制一次', 'api_key');
      await bad(ServiceId.bailian, {'api_key': 'sk-a b'}, 'Key 里有空格或中文，重新复制一次', 'api_key');
      await bad(ServiceId.bailian, {'workspace_id': 'a.evil.com/'}, '业务空间 ID 只有字母和数字，重新复制一次', 'workspace_id');
      await bad(ServiceId.didi, {'allow_order': 'true'}, '还没填滴滴的 Key', 'key');
      await bad(ServiceId.didi, {'key': didiKey, 'allow_order': '开'}, '这个选项不认识', 'allow_order');
      await bad(ServiceId.relay, {'fliggy_key': 'fliggy-hidden'}, '还没填中转服务的地址', 'base_url');
      for (final url in [
        'relay.example.com',
        'http://relay.example.com',
        'ftp://relay.example.com',
        'https://',
      ]) {
        await bad(ServiceId.relay, {'base_url': url}, '地址要以 https:// 开头，再看一下有没有复制错', 'base_url');
      }
      await bad(
        ServiceId.dingtalk,
        {'calendar_url': 'https://mcp-gw.dingtalk.com/server/x'},
        '地址没复制完整，要带上问号后面那一段',
        'calendar_url',
      );
      await bad(
        ServiceId.dingtalk,
        {'todo_url': 'https://evil.example.com/server/x?key=1'},
        '这不是钉钉给的地址，去钉钉重新复制一次',
        'todo_url',
      );
      await bad(ServiceId.llm, {'api_key': 'sk-x-hidden'}, '先选对话模型是哪一家', 'preset');
      await bad(ServiceId.llm, {'preset': '别家'}, '这个选项不认识', 'preset');
      await bad(ServiceId.llm, {'preset': 'deepseek'}, '还没填 DeepSeek 的 Key', 'api_key');
      await bad(ServiceId.llm, {'preset': 'custom'}, '选了自定义，还要填地址', 'base_url');
      await bad(
        ServiceId.llm,
        {'preset': 'custom', 'base_url': 'http://192.168.1.8:11434/v1'},
        '选了自定义，还要填模型名',
        'model',
      );
      await bad(ServiceId.llm, {'preset': 'bailian', 'depth': '很深'}, '这个选项不认识', 'depth');
      expect(vault.data, before);
      expect(state(hub, ServiceId.llm).$1, ServicePhase.off);

      await expectLater(hub.configure(ServiceId.cloud, {}), fails(ServiceErr.unsupported, '这一项不在这里设置'));
    });

    test('空的不改；不认识的键不存；没变化就不重建；要去掉哪一项得明说', () async {
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey, 'workspace_id': 'ws-1'});
      final stt = hub.stt;
      await hub.configure(ServiceId.bailian, {'api_key': '', 'workspace_id': ' ', 'nickname': 'x'});
      await hub.configure(ServiceId.bailian, {'workspace_id': 'ws-1'});
      expect(hub.stt, same(stt));
      expect(hub.configOf(ServiceId.bailian), {'api_key': '····9f2c', 'workspace_id': 'ws-1'});
      await hub.configure(ServiceId.bailian, {}, clear: {'workspace_id'});
      expect(hub.stt, isNot(same(stt)));
      expect(hub.configOf(ServiceId.bailian), {'api_key': '····9f2c'});
      // 必填的去不掉，要整个断开。
      await expectLater(
        hub.configure(ServiceId.bailian, {}, clear: {'api_key', 'workspace_id'}),
        completes,
        reason: '全去掉等于没填',
      );
      expect(state(hub, ServiceId.bailian).$1, ServicePhase.off);
    });

    test('填了业务空间 ID：对话、识别都走新地址', () async {
      chatSays('好');
      hears('好');
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey, 'workspace_id': 'ws-1'});
      await hub.chat!.complete(hello);
      await hub.stt!.recognize(testAudio());
      expect(went.map((u) => u.host).toSet(), {'ws-1.cn-beijing.maas.aliyuncs.com'});
      expect(went.map((u) => u.path), [
        '/compatible-mode/v1/chat/completions',
        '/api/v1/services/aigc/multimodal-generation/generation',
      ]);
    });

    test('存不下来：照实说，原来的还在用，再按一次能存上', () async {
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      vault.locked = true;
      await expectLater(
        hub.configure(ServiceId.bailian, {'api_key': 'sk-other-hidden-0000'}),
        fails(ServiceErr.unknown, '没存下来，再试一次'),
      );
      expect(hub.stateOf(ServiceId.bailian).tail, '9f2c');
      vault.locked = false;
      await hub.configure(ServiceId.bailian, {'api_key': 'sk-other-hidden-0000'});
      expect((await open()).stateOf(ServiceId.bailian).tail, '0000');
    });

    test('保险箱读不出来：直接报错，不能当成没填过', () async {
      vault.locked = true;
      await expectLater(open(), throwsStateError);
    });

    test('存的内容坏了：那一项当没有，别的照常', () async {
      vault.data
        ..['pn.svc.bailian'] = '{坏的'
        ..['pn.svc.amap'] = jsonEncode({'key': amapKey, 'odd': 1})
        ..['pn.svc.amap.run'] = jsonEncode({
          'day': 3,
          'bad': {'': 1},
          'tools': 4,
          'relay': [],
          'me': 'x',
        })
        ..['pn.svc.tuniu.auth'] = jsonEncode({
          'grants': {'flight': 1},
          'uses': {'flight': 'flight'},
        });
      final hub = await open();
      expect(state(hub, ServiceId.bailian).$1, ServicePhase.off);
      expect(state(hub, ServiceId.tuniu).$1, ServicePhase.off);
      expect(state(hub, ServiceId.amap), (ServicePhase.ok, '填好了，还没测试过'));
    });

    test('一秒钟记很多次，也只排一份等着写，最后那份一定写进去', () async {
      chatSays('好');
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      await pumpEventQueue();
      vault.writes.clear();
      vault.slow = const Duration(milliseconds: 30);
      await Future.wait([for (var i = 0; i < 20; i++) hub.chat!.complete(hello)]);
      await Future<void>.delayed(const Duration(milliseconds: 150));
      expect(vault.writes.length, lessThan(8));
      expect((await open()).stateOf(ServiceId.bailian).usedToday, 20);
    });
  });

  /* ================= 对话模型 ================= */

  group('对话模型', () {
    late String base;
    setUp(() {
      base = '${s.base}/own/v1';
      s.on('POST /own/v1/chat/completions', (c, r) {
        r.json({
          'choices': [
            {
              'message': {'content': '自己的'},
              'finish_reason': 'stop',
            },
          ],
        });
      });
      chatSays('百炼的');
    });

    test('单独填了就用它；没填用百炼的；自己架的可以没有 Key', () async {
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      expect((await hub.chat!.complete(hello)).text, '百炼的');
      await hub.configure(ServiceId.llm, {'preset': 'custom', 'base_url': base, 'model': 'my-model'});
      expect((await hub.chat!.complete(hello)).text, '自己的');
      expect(s.calls.last.headers.containsKey('authorization'), isFalse);
      expect(s.calls.last.json['model'], 'my-model');
      expect(state(hub, ServiceId.llm), (ServicePhase.ok, '可用'));
      expect(hub.stateOf(ServiceId.llm).tail, isNull);
      expect(hub.stateOf(ServiceId.bailian).usedToday, 1);
      await hub.disconnect(ServiceId.llm);
      expect((await hub.chat!.complete(hello)).text, '百炼的');
    });

    test('换一家：上一家的地址、模型、Key 都不带过去', () async {
      final hub = await open();
      await hub.configure(ServiceId.llm, {
        'preset': 'custom',
        'base_url': base,
        'model': 'my-model',
        'api_key': 'sk-own-hidden-1111',
      });
      await expectLater(
        hub.configure(ServiceId.llm, {'preset': 'kimi'}),
        fails(ServiceErr.badRequest, '还没填 Kimi 的 Key'),
      );
      await hub.configure(ServiceId.llm, {'preset': 'kimi', 'api_key': 'sk-kimi-hidden-2222'});
      expect(hub.configOf(ServiceId.llm), {'preset': 'kimi', 'api_key': '····2222'});
      // 同一家只改模型，别的留着。
      await hub.configure(ServiceId.llm, {'preset': 'kimi', 'model': 'kimi-k3'});
      expect(hub.configOf(ServiceId.llm), {'preset': 'kimi', 'api_key': '····2222', 'model': 'kimi-k3'});
    });

    test('选百炼、不填 Key：借百炼那把；百炼换了 Key 跟着换；百炼断开了就用不了', () async {
      final hub = await open();
      await expectLater(
        hub.configure(ServiceId.llm, {'preset': 'bailian'}),
        fails(ServiceErr.badRequest, '先填上百炼的 Key'),
      );
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey, 'workspace_id': 'ws-1'});
      await hub.configure(ServiceId.llm, {'preset': 'bailian', 'model': 'qwen-x', 'depth': 'high'});
      await hub.chat!.complete(const ChatRequest([ChatMessage(ChatRole.user, 'x')], tier: ModelTier.smart));
      expect(s.calls.last.json, containsPair('model', 'qwen-x'));
      expect(s.calls.last.json, containsPair('enable_thinking', true));
      expect(went.last.host, 'ws-1.cn-beijing.maas.aliyuncs.com');
      expect(hub.stateOf(ServiceId.llm).tail, '9f2c');

      chatFails(401, 'InvalidApiKey');
      await expectLater(hub.chat!.complete(hello), fails(ServiceErr.auth, '百炼的 Key 不对'));
      expect(state(hub, ServiceId.llm), (ServicePhase.problem, '百炼的 Key 不对'));
      await hub.configure(ServiceId.bailian, {'api_key': 'sk-new-hidden-3333'});
      expect(state(hub, ServiceId.llm), (ServicePhase.ok, '填好了，还没测试过'));
      chatSays('好');
      await hub.chat!.complete(hello);
      expect(s.calls.last.headers['authorization'], 'Bearer sk-new-hidden-3333');

      await hub.disconnect(ServiceId.bailian);
      expect(hub.chat, isNull);
      expect(state(hub, ServiceId.llm), (ServicePhase.problem, '先填上百炼的 Key'));
      expect(await run(hub, ServiceId.llm), [('对话', false, '先填上百炼的 Key')]);
    });

    test('模型名写错了要算「有问题」', () async {
      s.on('POST /own/v1/chat/completions', (c, r) {
        r.json({
          'error': {'code': 'model_not_found'},
        }, 404);
      });
      final hub = await open();
      await hub.configure(ServiceId.llm, {'preset': 'custom', 'base_url': base, 'model': 'typo'});
      await expectLater(hub.chat!.complete(hello), fails(ServiceErr.notFound));
      expect(state(hub, ServiceId.llm), (ServicePhase.problem, '对话模型没有 typo 这个模型，检查模型名'));
      s.on('POST /own/v1/chat/completions', (c, r) {
        r.json({
          'choices': [
            {
              'message': {'content': '好'},
              'finish_reason': 'stop',
            },
          ],
        });
      });
      await hub.configure(ServiceId.llm, {'model': 'right'});
      expect(state(hub, ServiceId.llm), (ServicePhase.ok, '填好了，还没测试过'));
    });
  });

  /* ================= 状态 ================= */

  group('状态', () {
    test('Key 不对算「有问题」，重启还在；重新填了就好；旧连接晚到的结果不作数', () async {
      final late = Completer<void>(), arrived = Completer<void>();
      s.on(chatRoute, (c, r) async {
        if (c.headers['authorization'] == 'Bearer $bailianKey' && c.text.contains('慢')) {
          arrived.complete();
          await late.future;
        }
        r.json({
          'error': {'code': 'InvalidApiKey'},
        }, 401);
      });
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      await expectLater(hub.chat!.complete(hello), fails(ServiceErr.auth));
      expect(state(hub, ServiceId.bailian), (ServicePhase.problem, '百炼的 Key 不对'));
      await pumpEventQueue();
      expect(state(await open(), ServiceId.bailian), (ServicePhase.problem, '百炼的 Key 不对'));

      final slow = hub.chat!.complete(const ChatRequest([ChatMessage(ChatRole.user, '慢')]));
      unawaited(expectLater(slow, fails(ServiceErr.auth)));
      await arrived.future;
      await hub.configure(ServiceId.bailian, {'api_key': 'sk-right-hidden-5555'});
      late.complete();
      await slow.then((_) {}, onError: (_) {});
      expect(state(hub, ServiceId.bailian), (ServicePhase.ok, '填好了，还没测试过'));
    });

    test('状态没变就不吭声：用多少次、错多少次，都只在变的那一下说一次', () async {
      chatSays('好');
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      await hub.chat!.complete(hello);
      await pumpEventQueue();
      final seen = <ServicePhase>[];
      hub.changes.listen((id) => seen.add(hub.stateOf(id).phase));

      Future<void> ask(int n) async {
        for (var i = 0; i < n; i++) {
          try {
            await hub.chat!.complete(hello);
          } on ServiceException {
            // 看的是有没有往外说。
          }
        }
        await pumpEventQueue();
      }

      await ask(5);
      expect(seen, isEmpty);
      expect(hub.stateOf(ServiceId.bailian).usedToday, 6);
      chatFails(500, 'InternalError');
      await ask(3);
      expect(seen, isEmpty, reason: '对方一时出错不算变');
      chatFails(400, 'Arrearage');
      await ask(5);
      expect(seen, [ServicePhase.problem]);
      chatSays('好');
      await ask(5);
      expect(seen, [ServicePhase.problem, ServicePhase.ok]);

      // 重启以后，和上次关掉时一样的，也不算变。
      final again = await open();
      final later = <ServiceId>[];
      again.changes.listen(later.add);
      await again.chat!.complete(hello);
      await pumpEventQueue();
      expect(later, isEmpty);
      // 配置换了，看着一样也要说：换了 Key、换了地址，该重试的要重试。
      await again.configure(ServiceId.bailian, {'workspace_id': 'ws-1'});
      final fresh = state(again, ServiceId.bailian);
      await pumpEventQueue();
      later.clear();
      await again.configure(ServiceId.bailian, {'workspace_id': 'ws-2'});
      expect(state(again, ServiceId.bailian), fresh);
      await pumpEventQueue();
      expect(later, [ServiceId.bailian]);
    });

    test('免费额度按模型算，别的通了不等于它好了；重启以后还分得清', () async {
      hears('你好');
      chatFails(403, 'AllocationQuota.FreeTierOnly');
      var hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      await expectLater(hub.chat!.complete(hello), fails(ServiceErr.quota));
      await hub.stt!.recognize(testAudio());
      const used = (ServicePhase.problem, '百炼的免费额度用完了，去控制台开通付费');
      expect(state(hub, ServiceId.bailian), used);
      await pumpEventQueue();
      hub = await open();
      await hub.stt!.recognize(testAudio());
      expect(state(hub, ServiceId.bailian), used);

      chatFails(400, 'Arrearage');
      await expectLater(hub.chat!.complete(hello), fails(ServiceErr.quota));
      await pumpEventQueue();
      hub = await open();
      expect(state(hub, ServiceId.bailian), (ServicePhase.problem, '百炼账号欠费了，充值后恢复'));
      await hub.stt!.recognize(testAudio());
      expect(state(hub, ServiceId.bailian), (ServicePhase.ok, '可用'));
    });

    test('一个模型没开通，别的通了也要一直提醒；欠费的话，有一项通了就说明好了', () async {
      hears('你好');
      chatFails(403, 'Model.AccessDenied');
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      await expectLater(hub.chat!.complete(hello), fails(ServiceErr.denied));
      await hub.stt!.recognize(testAudio());
      expect(state(hub, ServiceId.bailian), (ServicePhase.problem, '这把 Key 没开通 qwen3.8-flash 模型'));
      chatFails(400, 'Arrearage');
      await expectLater(hub.chat!.complete(hello), fails(ServiceErr.quota));
      expect(state(hub, ServiceId.bailian), (ServicePhase.problem, '百炼账号欠费了，充值后恢复'));
      await hub.stt!.recognize(testAudio());
      expect(state(hub, ServiceId.bailian), (ServicePhase.ok, '可用'));
    });

    test('太忙、对方出错、内容没过检查：不算这个服务有问题', () async {
      chatSays('好');
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      await hub.chat!.complete(hello);
      for (final (status, code) in [
        (429, 'Throttling'),
        (500, 'InternalError'),
        (400, 'DataInspectionFailed'),
      ]) {
        chatFails(status, code);
        await expectLater(hub.chat!.complete(hello), throwsA(isA<ServiceException>()));
        expect(state(hub, ServiceId.bailian), (ServicePhase.ok, '可用'), reason: code);
      }
    });

    test('今天的次数用完了：第二天自己就好；北京时间过零点，次数从零算', () async {
      amapDrive(amapBad('10003'));
      now = DateTime.utc(2026, 12, 16, 15, 59); // 北京时间 23:59
      final hub = await open();
      await hub.configure(ServiceId.amap, {'key': amapKey});
      await expectLater(hub.map!.drive(here, there), fails(ServiceErr.quota));
      final st = hub.stateOf(ServiceId.amap);
      expect((st.phase, st.text, st.usedToday), (ServicePhase.problem, '今天的次数用完了，明天恢复', 1));
      now = now.add(const Duration(minutes: 2));
      for (final h in [hub, await open()]) {
        final st = h.stateOf(ServiceId.amap);
        expect((st.phase, st.usedToday), (ServicePhase.ok, 0));
      }
    });

    test('要去控制台处理的「用完了」，过了夜也还在', () async {
      amapDrive(amapBad('40000'));
      final hub = await open();
      await hub.configure(ServiceId.amap, {'key': amapKey});
      await expectLater(hub.map!.drive(here, there), fails(ServiceErr.quota));
      now = now.add(const Duration(days: 2));
      expect(state(hub, ServiceId.amap), (ServicePhase.problem, '高德的额度用完了，去控制台续上'));
    });
  });

  /* ================= 地图、打车、机票 ================= */

  group('地图', () {
    test('高德算不了就换滴滴；两家都不行说高德的；没有网不换', () async {
      final d = didi();
      amapDrive(amapRoute);
      final hub = await open();
      await hub.configure(ServiceId.didi, {'key': didiKey});
      expect((await hub.map!.drive(here, there)).meters, 15000, reason: '只有滴滴就用滴滴');
      await hub.configure(ServiceId.amap, {'key': amapKey});
      expect((await hub.map!.drive(here, there)).meters, 12000);
      for (final code in ['10001', '10003', '10009', '10020']) {
        amapDrive(amapBad(code));
        expect((await hub.map!.drive(here, there)).meters, 15000, reason: code);
      }
      // 地点本身有问题，换一家也是一样。
      d.used.clear();
      amapDrive(amapBad('20800'));
      await expectLater(hub.map!.drive(here, there), fails(ServiceErr.unsupported, '这个地点不在国内，算不了路'));
      expect(d.used, isEmpty);
      amapDrive(amapBad('10009'));
      d.tools['maps_direction_driving'] = (a) => const RpcErr(-32002, 'bad key');
      await expectLater(hub.map!.drive(here, there), fails(ServiceErr.auth, 'Key 的类型不对，要选「Web 服务」'));
    });

    test('搜地点、认地方只找高德；只有滴滴时，手机定位换不了就说清楚', () async {
      didi();
      s.on('GET /v5/place/text', (c, r) => r.json({'status': '1', 'infocode': '10000', 'pois': <Object>[]}));
      final hub = await open();
      await hub.configure(ServiceId.didi, {'key': didiKey});
      await expectLater(hub.map!.here(22.5, 113.9), fails(ServiceErr.unsupported));
      await hub.configure(ServiceId.amap, {'key': amapKey});
      expect(await hub.map!.search('宝安机场', city: '深圳'), isEmpty);
      expect(s.calls.last.uri.path, '/v5/place/text');
    });
  });

  group('滴滴的叫车开关', () {
    test('开关单独动，Key 和状态都留着；账号没开放叫车就打不开', () async {
      final d = didi();
      final hub = await open();
      await hub.configure(ServiceId.didi, {'key': didiKey});
      await hub.ride!.quote(here, there);
      expect(hub.ride!.canOrder, isFalse);
      await hub.configure(ServiceId.didi, {'allow_order': 'true'});
      expect(hub.ride!.canOrder, isTrue, reason: '工具表还在，不用再问一遍');
      expect(state(hub, ServiceId.didi), (ServicePhase.ok, '可用'));
      expect(d.listed, 1);
      await pumpEventQueue();
      expect((await open()).ride!.canOrder, isTrue, reason: '重启后也知道');

      d.tools.remove('taxi_create_order');
      await hub.configure(ServiceId.didi, {'allow_order': 'false'});
      await run(hub, ServiceId.didi);
      await expectLater(
        hub.configure(ServiceId.didi, {'allow_order': 'true'}),
        fails(ServiceErr.toolMissing, '这个滴滴账号没有开放「叫车」', 'field:allow_order'),
      );
      expect(hub.ride!.canOrder, isFalse);
    });
  });

  group('机票', () {
    test('途牛：次数重启也不丢，状态里带每天的上限', () async {
      FakeMcp(s, path: '/mcp/flight').tools['searchLowestPriceFlight'] = (a) => {
        'successCode': true,
        'data': <Object>[],
      };
      final hub = await open();
      await hub.configure(ServiceId.tuniu, {'api_key': 'tuniu-hidden-key-7777'});
      final t = hub.flights.single;
      expect((t.platform, t.leftToday), ('途牛', 50));
      await t.search('深圳', '上海', DateTime(2026, 12, 18));
      expect(s.calls.last.headers['apikey'], 'tuniu-hidden-key-7777');
      await pumpEventQueue();
      for (final h in [hub, await open()]) {
        final st = h.stateOf(ServiceId.tuniu);
        expect((st.usedToday, st.limitToday, st.tail, h.flights.single.leftToday), (1, 50, '7777', 49));
      }
      now = now.add(const Duration(days: 1));
      expect(hub.flights.single.leftToday, 50);
    });

    test('中转：两家各自能不能用；说没接上、要 Key 又没填的，以后不问它', () async {
      var health = {'fliggy': 'need_key', 'tongcheng': 'ok'};
      s
        ..on('GET /healthz', (c, r) => r.json({'flights': health}))
        ..on('POST /v1/flights/search', (c, r) {
          c.json['platform'] == 'fliggy'
              ? r.json({'error': RelayError.noKey.code}, RelayError.noKey.status)
              : r.json({'error': RelayError.unsupported.code}, RelayError.unsupported.status);
        });
      final hub = await open();
      await hub.configure(ServiceId.relay, {'base_url': '${s.base}'});
      expect(hub.flights.map((f) => f.platform), ['飞猪', '同程'], reason: '还没问过，先当都能用');
      for (final f in hub.flights) {
        await expectLater(f.search('深圳', '上海', DateTime(2026, 12, 18)), throwsA(isA<ServiceException>()));
      }
      expect(hub.flights, isEmpty);
      expect(state(hub, ServiceId.relay), (ServicePhase.ok, '填好了，还没测试过，飞猪还没填 Key，同程还没接上'));

      expect(await run(hub, ServiceId.relay), [('问中转服务在不在', true, '飞猪还没填 Key，同程能查')]);
      expect(hub.flights.map((f) => f.platform), ['同程']);
      await pumpEventQueue();
      expect((await open()).flights.map((f) => f.platform), ['同程'], reason: '重启也记得');
      await hub.configure(ServiceId.relay, {'fliggy_key': 'fliggy-hidden-51d0'});
      expect(await run(hub, ServiceId.relay), [('问中转服务在不在', true, '飞猪能查，同程能查')]);
      expect(hub.flights.length, 2);
      expect(state(hub, ServiceId.relay), (ServicePhase.ok, '可用'));
      expect(hub.stateOf(ServiceId.relay).tail, '51d0');

      health = {'fliggy': 'off', 'tongcheng': 'off'};
      expect(await run(hub, ServiceId.relay), [('问中转服务在不在', false, '飞猪还没接上，同程还没接上')]);
      expect(state(hub, ServiceId.relay), (ServicePhase.problem, '飞猪还没接上，同程还没接上'));
    });

    test('中转连不上', () async {
      final hub = await open();
      await hub.configure(ServiceId.relay, {'base_url': '${s.base}/wrong'});
      expect(await run(hub, ServiceId.relay), [('问中转服务在不在', false, '比价服务连不上，检查地址')]);
      expect(state(hub, ServiceId.relay), (ServicePhase.problem, '比价服务连不上，检查地址'));
    });
  });

  /* ================= 钉钉 ================= */

  group('钉钉', () {
    test('粘贴地址：粘了哪块就有哪块；失效的说是哪一块', () async {
      final cal = ding(DingPart.calendar, pasted: true);
      ding(DingPart.contact, pasted: true);
      final hub = await open();
      await hub.configure(ServiceId.dingtalk, {'calendar_url': dingUrl(DingPart.calendar)});
      expect([hub.calendar, hub.todos, hub.meeting, hub.minutes].map((x) => x != null), [
        true,
        false,
        false,
        false,
      ]);
      expect(await hub.calendar!.list(now, now), isEmpty);
      expect(state(hub, ServiceId.dingtalk), (ServicePhase.ok, '可用，待办、会议、听记、通讯录还没连'));
      cal.key = 'ding-hidden-new';
      await expectLater(hub.calendar!.list(now, now), fails(ServiceErr.auth, '这个地址被重置过，去钉钉重新复制一次'));
      expect(state(hub, ServiceId.dingtalk), (ServicePhase.problem, '「日历」这个地址被重置过，去钉钉重新复制一次'));
      // 别的块通了，不会把日历的毛病盖掉。
      await hub.configure(ServiceId.dingtalk, {'contact_url': dingUrl(DingPart.contact)});
      await expectLater(hub.calendar!.list(now, now), fails(ServiceErr.auth));
      expect(await run(hub, ServiceId.dingtalk), [
        ('日历', false, '这个地址被重置过，去钉钉重新复制一次'),
        ('通讯录', true, '能用'),
        ('谁的账号', true, '林先生'),
      ]);
      expect(state(hub, ServiceId.dingtalk).$1, ServicePhase.problem);
      expect(hub.stateOf(ServiceId.dingtalk).tail, '林先生');
      expect(hub.configOf(ServiceId.dingtalk)['calendar_url'], 'https://mcp-gw.dingtalk.com/····ndar');
    });

    late FakeOAuth oauth;
    late Map<DingPart, FakeMcp> parts;
    void withOAuth() {
      oauth = FakeOAuth(s);
      parts = {for (final p in DingPart.values) p: ding(p)};
      parts.values.forEach(oauth.protect);
      inBrowser = oauth.approve;
    }

    test('一键授权：一份授权五块都认，浏览器只开一次；重启还能用', () async {
      withOAuth();
      final hub = await open();
      await hub.connect(ServiceId.dingtalk);
      expect(pages.length, 1);
      expect(pages.single.queryParameters['redirect_uri'], 'pisennext://oauth');
      expect([hub.calendar, hub.todos, hub.meeting, hub.minutes], everyElement(isNotNull));
      await hub.calendar!.list(now, now);
      final st = hub.stateOf(ServiceId.dingtalk);
      expect((st.phase, st.text, st.tail), (ServicePhase.ok, '可用', '林先生'));

      await pumpEventQueue();
      final again = await open();
      await again.calendar!.list(now, now);
      expect(again.stateOf(ServiceId.dingtalk).tail, '林先生');
      expect(oauth.refreshes, isEmpty);
    });

    test('回跳地址能换：对方不收 pisennext:// 时用本机网址', () async {
      withOAuth();
      final hub = await open();
      await hub.connect(ServiceId.dingtalk, redirect: Uri.parse('http://127.0.0.1:8123/cb'));
      expect(pages.single.queryParameters['redirect_uri'], 'http://127.0.0.1:8123/cb');
      expect(hub.calendar, isNotNull);
    });

    test('每块都要单独授权：连着开五次，只注册一次', () async {
      withOAuth();
      oauth.onePerDoor = true;
      final hub = await open();
      await hub.connect(ServiceId.dingtalk);
      expect(pages.length, 5);
      expect(oauth.registered.length, 1);
      await hub.calendar!.list(now, now);
      await hub.todos!.list();
      expect(state(hub, ServiceId.dingtalk), (ServicePhase.ok, '可用'));
    });

    test('点到一半不点了：连上几块算几块；一块都没连上就当没点过', () async {
      withOAuth();
      oauth.onePerDoor = true;
      final hub = await open();
      await expectLater(() {
        inBrowser = (p) async => null;
        return hub.connect(ServiceId.dingtalk);
      }(), fails(ServiceErr.cancelled, '没有连上，要用时再连一次'));
      expect(state(hub, ServiceId.dingtalk), (ServicePhase.off, '没配置'));
      expect(vault.data, isEmpty);
      pages.clear();
      inBrowser = (p) async => pages.length <= 2 ? await oauth.approve(p) : null;
      await hub.connect(ServiceId.dingtalk);
      expect(hub.calendar, isNotNull);
      expect(hub.todos, isNotNull);
      expect(hub.minutes, isNull);
      expect(state(hub, ServiceId.dingtalk), (ServicePhase.ok, '可用，会议、听记、通讯录还没连'));
    });

    test('令牌过期自动换，换了就存；刷新令牌也作废了要重新授权，授权完就好', () async {
      withOAuth();
      final hub = await open();
      await hub.connect(ServiceId.dingtalk);
      now = now.add(const Duration(hours: 3));
      // 几块同时用，只刷新一次。
      await Future.wait([hub.calendar!.list(now, now), hub.todos!.list(), hub.calendar!.list(now, now)]);
      expect(oauth.refreshes.length, 1);
      await pumpEventQueue();
      await (await open()).calendar!.list(now, now);
      expect(oauth.refreshes.length, 1, reason: '重启后用的是新令牌');

      now = now.add(const Duration(hours: 3));
      oauth.failNext = (400, {'error': 'invalid_grant'});
      await expectLater(hub.calendar!.list(now, now), fails(ServiceErr.auth, '钉钉授权过期了，点一下重新连接'));
      expect(state(hub, ServiceId.dingtalk), (ServicePhase.needAuth, '钉钉授权过期了，点一下重新连接'));
      await pumpEventQueue();
      expect(state(await open(), ServiceId.dingtalk).$1, ServicePhase.needAuth);
      await hub.connect(ServiceId.dingtalk);
      await hub.calendar!.list(now, now);
      expect(state(hub, ServiceId.dingtalk), (ServicePhase.ok, '可用'));
    });

    test('最后一次怎么连的就用哪种', () async {
      withOAuth();
      final pasted = ding(DingPart.calendar, pasted: true);
      final hub = await open();
      await hub.configure(ServiceId.dingtalk, {'calendar_url': dingUrl(DingPart.calendar)});
      await hub.connect(ServiceId.dingtalk);
      await hub.calendar!.list(now, now);
      expect(pasted.used, isEmpty);
      expect(hub.configOf(ServiceId.dingtalk), isEmpty);
      await hub.configure(ServiceId.dingtalk, {'calendar_url': dingUrl(DingPart.calendar)});
      await hub.calendar!.list(now, now);
      expect(pasted.used.length, 1);
    });

    test('断开：令牌作废，本机一点不留，别的服务不受影响', () async {
      withOAuth();
      final hub = await open();
      await hub.configure(ServiceId.amap, {'key': amapKey});
      await hub.connect(ServiceId.dingtalk);
      await hub.calendar!.list(now, now);
      await hub.disconnect(ServiceId.dingtalk);
      expect(hub.calendar, isNull);
      expect(state(hub, ServiceId.dingtalk), (ServicePhase.off, '没配置'));
      expect(vault.data.keys.where((k) => k.contains('dingtalk')), isEmpty);
      expect(vault.data.keys, contains('pn.svc.amap'));
      while (oauth.revoked.isEmpty) {
        await Future<void>.delayed(const Duration(milliseconds: 5));
      }
      expect(oauth.revoked, ['rt-hidden-1']);
    });

    test('断开时还有请求在路上：回来以后不会把删掉的写回去', () async {
      final cal = ding(DingPart.calendar, pasted: true);
      final gate = Completer<void>(), arrived = Completer<void>();
      cal.tools['list_calendar_events'] = (a) async {
        arrived.complete();
        await gate.future;
        return {'success': true, 'result': <String, dynamic>{}};
      };
      final hub = await open();
      await hub.configure(ServiceId.dingtalk, {'calendar_url': dingUrl(DingPart.calendar)});
      final call = hub.calendar!.list(now, now);
      await arrived.future;
      await hub.disconnect(ServiceId.dingtalk);
      gate.complete();
      await call;
      await pumpEventQueue();
      expect(vault.data, isEmpty);
      expect(hub.stateOf(ServiceId.dingtalk).lastOk, isNull);
    });

    test('没有一键授权的、打不开浏览器的', () async {
      final hub = await open();
      await expectLater(hub.connect(ServiceId.amap), fails(ServiceErr.unsupported, '高德没有一键授权，要自己填 Key'));
      final noBrowser = await DefaultServiceHub.open(vault);
      addTearDown(noBrowser.close);
      await expectLater(
        noBrowser.connect(ServiceId.dingtalk),
        fails(ServiceErr.unsupported, '这里打不开授权页面，改用填写的办法'),
      );
    });
  });

  test('途牛一键授权：权限按官方要求的写；原来填的 Key 不再用', () async {
    final mcp = FakeMcp(s, path: '/hybrid/mcp/flight')
      ..tools['searchLowestPriceFlight'] = (a) => {'successCode': true, 'data': <Object>[]};
    final oauth = FakeOAuth(s, authMethods: const ['none'], wellKnown: 'openid-configuration')..protect(mcp);
    inBrowser = oauth.approve;
    final hub = await open();
    await hub.configure(ServiceId.tuniu, {'api_key': 'tuniu-hidden-key-7777'});
    await hub.connect(ServiceId.tuniu);
    expect(pages.single.queryParameters['scope'], 'capability:invoke offline_access');
    expect(hub.configOf(ServiceId.tuniu), isEmpty);
    final st = hub.stateOf(ServiceId.tuniu);
    expect((st.phase, st.text, st.usedToday, st.tail), (ServicePhase.ok, '可用', 0, null));
    await hub.flights.single.search('深圳', '上海', DateTime(2026, 12, 18));
    expect(mcp.used.length, 1);
  });

  /* ================= 测试按钮 ================= */

  group('「测试」按钮', () {
    test('百炼：对话、办事、听写一步一步来，快慢两个模型都试；对话不过听写照测', () async {
      chatSays('好');
      hears('今天天气很好。');
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      final seen = <ServicePhase>[];
      hub.changes.where((id) => id == ServiceId.bailian).listen((id) => seen.add(hub.stateOf(id).phase));
      expect(await run(hub, ServiceId.bailian), [
        ('对话', true, '能回话，用的是 qwen3.8-flash、qwen3.7-plus'),
        ('听懂要办的事', true, '能照着去办'),
        ('听写', true, '听出来是「今天天气很好。」'),
      ]);
      await pumpEventQueue();
      expect(seen, [ServicePhase.testing, ServicePhase.ok]);
      expect(s.to(chatRoute).map((c) => c.json['model']), ['qwen3.8-flash', 'qwen3.7-plus', 'qwen3.8-flash']);

      chatFails(403, 'AccessDenied.Unpurchased');
      expect(await run(hub, ServiceId.bailian), [
        ('对话', false, '这把 Key 没开通 qwen3.8-flash 模型'),
        ('听写', true, '听出来是「今天天气很好。」'),
      ]);
      expect(state(hub, ServiceId.bailian), (ServicePhase.problem, '这把 Key 没开通 qwen3.8-flash 模型'));

      chatSays('好');
      for (final (text, says) in [('', '内置的那句话没听出来，过一会儿再试'), ('金田', '内置的是「今天天气很好」，听成了「金田」')]) {
        hears(text);
        expect((await run(hub, ServiceId.bailian)).last, ('听写', false, says));
        expect(state(hub, ServiceId.bailian), (ServicePhase.problem, says));
      }
      // 没过是因为一时的事，下一次用成了就好。
      await hub.chat!.complete(hello);
      expect(state(hub, ServiceId.bailian), (ServicePhase.ok, '可用'));
    });

    test('模型只会聊天、不会用工具：回一句话的、带上工具就不收的，都说清楚', () async {
      hears('今天天气很好。');
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      const says = '这个模型能聊天，但不会照着去办事，换一个模型';
      chatSays('好的', acts: false);
      expect((await run(hub, ServiceId.bailian))[1], ('听懂要办的事', false, says));
      expect(state(hub, ServiceId.bailian), (ServicePhase.problem, says));
      chatSays('好的');
      final talk = s.handler(chatRoute);
      s.on(chatRoute, (c, r) {
        if (!c.json.containsKey('tools')) return talk(c, r);
        r.json({
          'error': {'message': 'this model does not support tools'},
        }, 400);
      });
      expect((await run(hub, ServiceId.bailian))[1], ('听懂要办的事', false, says));
    });

    test('以前记着的毛病，测试全过了就不算了', () async {
      s.rejectSocket = 403;
      chatSays('好');
      hears('今天天气很好。');
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      await expectLater(hub.tts!.speak('你好').toList(), fails(ServiceErr.denied));
      expect(state(hub, ServiceId.bailian), (ServicePhase.problem, '这把 Key 没开通 cosyvoice-v3-flash 模型'));
      await run(hub, ServiceId.bailian);
      expect(state(hub, ServiceId.bailian), (ServicePhase.ok, '可用'));
    });

    test('高德：位置差太远算没过', () async {
      amapSays(amapGood);
      final hub = await open();
      await hub.configure(ServiceId.amap, {'key': amapKey});
      expect(await run(hub, ServiceId.amap), [('查一个固定地址', true, '位置对得上')]);
      expect(s.calls.last.uri.queryParameters['address'], '北京市朝阳区阜通东大街6号');
      amapSays({
        'status': '1',
        'infocode': '10000',
        'geocodes': [
          {'location': '116.48,39.95'},
        ],
      });
      expect(await run(hub, ServiceId.amap), [('查一个固定地址', false, '高德回的位置不对，过一会儿再试')]);
      expect(state(hub, ServiceId.amap), (ServicePhase.problem, '高德回的位置不对，过一会儿再试'));
      await pumpEventQueue();
      expect(state(await open(), ServiceId.amap), (ServicePhase.ok, '可用'), reason: '一时没过的不带到下次开机');
      amapSays(amapBad('10009'));
      expect(await run(hub, ServiceId.amap), [('查一个固定地址', false, 'Key 的类型不对，要选「Web 服务」')]);
      expect(state(hub, ServiceId.amap), (ServicePhase.problem, 'Key 的类型不对，要选「Web 服务」'));
    });

    test('滴滴：绝不下单；说清能不能直接叫车；第一步没过就不往下', () async {
      final d = didi();
      final hub = await open();
      await hub.configure(ServiceId.didi, {'key': didiKey, 'allow_order': 'true'});
      expect(await run(hub, ServiceId.didi), [('看开放了哪些能力', true, '能估价，也能直接叫车'), ('查一个固定地点', true, '查到了')]);
      expect(d.used.single.$1, 'maps_textsearch');
      expect(d.used.single.$2, {'keywords': '北京西站', 'city': '北京市'});
      d.tools.remove('taxi_create_order');
      expect((await run(hub, ServiceId.didi)).first, ('看开放了哪些能力', true, '能估价；没有开放直接叫车'));
      d.tools['maps_textsearch'] = (a) => <Object>[];
      expect((await run(hub, ServiceId.didi)).last, ('查一个固定地点', false, '滴滴没查到北京西站，过一会儿再试'));
      d.key = 'didi-hidden-other';
      expect(await run(hub, ServiceId.didi), [('看开放了哪些能力', false, '滴滴的 Key 不对或已失效')]);
    });

    test('钉钉：连着的每一块都看，没连的不列；工具少了说缺哪项', () async {
      final cal = ding(DingPart.calendar, pasted: true), todo = ding(DingPart.todo, pasted: true);
      final hub = await open();
      await hub.configure(ServiceId.dingtalk, {
        'calendar_url': dingUrl(DingPart.calendar),
        'todo_url': dingUrl(DingPart.todo),
      });
      expect(await run(hub, ServiceId.dingtalk), [
        ('日历', true, '能用'),
        ('今天的日程', true, '读到了'),
        ('待办', true, '能用'),
      ]);
      expect(cal.used.single.$2['limit'], 1);
      expect(todo.used, isEmpty, reason: '不往待办里写东西');
      cal.tools.clear();
      todo.tools.remove('create_personal_todo');
      expect(await run(hub, ServiceId.dingtalk), [
        ('日历', false, '这个服务在钉钉里还没开通能力'),
        ('待办', false, '这个钉钉账号没有开放「建待办」'),
      ]);
      expect(state(hub, ServiceId.dingtalk), (ServicePhase.problem, '「日历」这个服务在钉钉里还没开通能力'));
    });

    test('途牛：只看工具在不在，一次查询都不做', () async {
      final t = FakeMcp(s, path: '/mcp/flight')..tools['searchLowestPriceFlight'] = (a) => fail('测试里不该真查');
      final hub = await open();
      await hub.configure(ServiceId.tuniu, {'api_key': 'tuniu-hidden-key-7777'});
      expect(await run(hub, ServiceId.tuniu), [('看开放了哪些能力', true, '能查机票；没有真的去查，省一次额度')]);
      expect(t.used, isEmpty);
      expect(hub.stateOf(ServiceId.tuniu).usedToday, 0);
    });

    test('中途不看了：停下来，状态恢复，不误报', () async {
      chatSays('好');
      hears('今天天气很好。');
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey});
      expect((await hub.test(ServiceId.bailian).first).ok, isTrue);
      await pumpEventQueue();
      expect(state(hub, ServiceId.bailian), (ServicePhase.ok, '可用'));
      expect(s.to(asrRoute), isEmpty);
    });
  });

  /* ================= 导入导出 ================= */

  group('导入导出', () {
    List<int> file(Map<String, dynamic> j) => utf8.encode(jsonEncode({'schema': provisionSchema, ...j}));

    test('调研 §5.5 的空模板：什么都不改，全部跳过', () async {
      final hub = await open();
      final template = {
        'bailian': {'api_key': '', 'workspace_id': ''},
        'llm': {'base_url': '', 'model': '', 'api_key': ''},
        'dingtalk': {
          'urls': {'calendar': '', 'todo': '', 'conference': '', 'minutes': '', 'contact': ''},
        },
        'amap': {'key': ''},
        'didi': {'key': '', 'allow_order': false},
        'tuniu': {'api_key': ''},
        'relay': {'base_url': '', 'fliggy_key': '', 'tongcheng_key': ''},
        'badge': {'name': '', 'org': '', 'title': '', 'phone': '', 'email': ''},
        'places': {'home_city': '', 'office': '', 'home': ''},
      };
      final r = await hub.importProvision(file(template));
      expect(r.applied, isEmpty);
      expect(r.skipped, serviceFields.keys);
      expect((r.problems.length, r.badge.length, r.places.length), (0, 0, 0));
      expect(vault.data, isEmpty);
    });

    test('一次导入：对的都生效，错的说清楚是哪一家哪一项，名片和地点原样交出去', () async {
      final hub = await open();
      // 有的编辑器会在开头加三个字节。
      final bytes = [
        0xEF, 0xBB, 0xBF, //
        ...file({
          'llm': {'base_url': 'https://api.deepseek.com', 'model': '', 'api_key': 'sk-ds-hidden-8888'},
          'bailian': {'api_key': bailianKey, 'workspace_id': ''},
          'dingtalk': {
            'urls': {
              'calendar': dingUrl(DingPart.calendar),
              'todo': 'https://mcp-gw.dingtalk.com/server/todo',
              'other': 'x',
            },
          },
          'amap': {'key': '带中文的'},
          'didi': {'key': didiKey, 'allow_order': true},
          'tuniu': {'api_key': ''},
          'cloud': {'x': 1},
          'weather': {'key': 'x'},
          'badge': {'name': '李雷', 'org': '', 'phone': 13800138000},
          'places': {'home_city': '深圳'},
        }),
      ];
      final r = await hub.importProvision(bytes);
      expect(r.applied, [ServiceId.bailian, ServiceId.llm, ServiceId.dingtalk, ServiceId.didi]);
      expect(r.skipped, [ServiceId.tuniu]);
      expect(r.problems, [
        '「cloud」没认出来，跳过了',
        '「weather」没认出来，跳过了',
        '钉钉「待办」：地址没复制完整，要带上问号后面那一段',
        '高德：Key 里有空格或中文，重新复制一次',
      ]);
      expect(r.badge, {'name': '李雷', 'phone': '13800138000'});
      expect(r.places, {'home_city': '深圳'});
      expect(hub.configOf(ServiceId.llm)['preset'], 'deepseek');
      expect(hub.configOf(ServiceId.didi)['allow_order'], 'true');
      expect(hub.calendar, isNotNull);
      expect(hub.todos, isNull);
    });

    test('对话模型借百炼的 Key：文件里谁在前都行', () async {
      final hub = await open();
      final r = await hub.importProvision(
        file({
          'llm': {'preset': 'bailian', 'model': 'qwen-x'},
          'bailian': {'api_key': bailianKey},
        }),
      );
      expect((r.applied.length, r.problems.length), (2, 0));
    });

    test('模板里的 allow_order: false 不会把打开的开关关掉', () async {
      final hub = await open();
      await hub.configure(ServiceId.didi, {'key': didiKey, 'allow_order': 'true'});
      final r = await hub.importProvision(
        file({
          'didi': {'key': '', 'allow_order': false},
        }),
      );
      expect(r.skipped, [ServiceId.didi]);
      expect(hub.configOf(ServiceId.didi)['allow_order'], 'true');
    });

    test('不是我们的文件', () async {
      final hub = await open();
      for (final bad in [
        utf8.encode('你好'),
        utf8.encode('[]'),
        utf8.encode('{"schema":"别的/1"}'),
        List.filled(70 * 1024, 0x20),
        [0xFF, 0xD8, 0xFF],
      ]) {
        await expectLater(
          hub.importProvision(bad),
          throwsA(
            isA<FormatException>().having((e) => e.message, 'message', contains('这不是 PISEN Next 的配置文件')),
          ),
        );
      }
    });

    test('导出：没有任何密钥；导回自己不改动；导到新手机会说还差哪把 Key', () async {
      final hub = await open();
      await hub.configure(ServiceId.bailian, {'api_key': bailianKey, 'workspace_id': 'ws-1'});
      await hub.configure(ServiceId.llm, {
        'preset': 'kimi',
        'api_key': 'sk-kimi-hidden-2222',
        'model': 'kimi-k3',
      });
      await hub.configure(ServiceId.dingtalk, {'calendar_url': dingUrl(DingPart.calendar)});
      await hub.configure(ServiceId.didi, {'key': didiKey, 'allow_order': 'true'});
      await hub.configure(ServiceId.relay, {
        // 云端把中转藏在一段随机路径后面，这个地址本身就是口令。
        'base_url': 'https://relay.example.com/r/path-hidden-7e21',
        'fliggy_key': 'fliggy-hidden-51d0',
      });
      expect(hub.configOf(ServiceId.relay), {
        'base_url': 'https://relay.example.com/····7e21',
        'fliggy_key': '····51d0',
      });
      final out = jsonEncode(hub.exportProvision());
      expect(out, isNot(contains('hidden')));
      expect(jsonDecode(out), containsPair('bailian', {'api_key': '', 'workspace_id': 'ws-1'}));

      final stt = hub.stt, before = {for (final id in ServiceId.values) id: hub.configOf(id)};
      final r = await hub.importProvision(utf8.encode(out));
      expect(r.problems, isEmpty);
      expect({for (final id in ServiceId.values) id: hub.configOf(id)}, before);
      expect(hub.stt, same(stt));

      vault = MemVault();
      final fresh = await (await open()).importProvision(utf8.encode(out));
      expect(fresh.applied, isEmpty);
      expect(fresh.skipped, [ServiceId.dingtalk, ServiceId.amap, ServiceId.tuniu, ServiceId.relay]);
      expect(fresh.problems, ['百炼：还没填百炼的 Key', '对话模型：还没填 Kimi 的 Key', '滴滴：还没填滴滴的 Key']);
    });
  });
}

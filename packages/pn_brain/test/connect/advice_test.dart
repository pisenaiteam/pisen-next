import 'dart:convert';
import 'dart:io';

import 'package:pn_brain/src/connect/advice.dart';
import 'package:pn_brain/src/connect/connect.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

/// 对方怎么回：状态码和 JSON。null = 手机没网。
typedef Reply = (int, Object? Function(Map<String, dynamic> asked));

Reply http(int status, [Object? body]) => (status, (_) => body ?? const <String, dynamic>{});
Reply llmErr(int status, String code) => http(status, {
  'error': {'code': code, 'message': '原文里带着 $kBailianKey'},
});
Reply amapErr(String code) => http(200, {'status': '0', 'infocode': code, 'info': 'X'});
Reply rpcErr(int code, String text) => (
  200,
  (q) => {
    'jsonrpc': '2.0',
    'id': q['id'],
    'error': {'code': code, 'message': text},
  },
);

/// 握得上手，可是一个工具都没开放。
final Reply noTools = (
  200,
  (q) => {
    'jsonrpc': '2.0',
    'id': q['id'],
    'result': q['method'] == 'initialize'
        ? {
            'protocolVersion': '2025-06-18',
            'capabilities': <String, dynamic>{},
            'serverInfo': {'name': 'x', 'version': '1'},
          }
        : {'tools': <Object>[]},
  },
);

/// 服务包的错只有一句话，没写是哪一类，我们靠认字。这里拿真的服务包跑，各家的错由本机的假服务器回，
/// 它改了说法、我们没跟上，这里就不过。
void main() {
  late HttpServer server;
  Reply? reply;

  setUp(() async {
    server = await HttpServer.bind(InternetAddress.loopbackIPv4, 0);
    server.listen((q) async {
      final body = await utf8.decodeStream(q);
      final (status, answer) = reply!;
      q.response
        ..statusCode = status
        ..headers.contentType = ContentType.json
        ..write(
          jsonEncode(answer(body.startsWith('{') ? jsonDecode(body) as Map<String, dynamic> : const {})),
        );
      await q.response.close();
    });
  });
  tearDown(() => server.close(force: true));

  /// 填好、点「测试」、等它跑完。
  Future<({FakeWorld w, DefaultServiceHub hub, List<TestStep> steps})> run(
    ServiceId id,
    Map<String, String> set,
    Reply? answer,
  ) async {
    reply = answer;
    final w = FakeWorld();
    final hub = await DefaultServiceHub.open(
      w.host.vault,
      now: w.now,
      retryDelay: Duration.zero,
      route: (u) => answer == null
          ? throw const SocketException('Failed host lookup')
          : u.replace(scheme: 'http', host: '127.0.0.1', port: server.port),
    );
    addTearDown(hub.close);
    final k = Kernel(host: w.host, hub: hub, store: w.store)
      ..trace = w.trace
      ..cloud = w.cloud;
    final m = ConnectModule(k);
    k.modules.add(m);
    await m.start();
    await m.save(id, set);
    final steps = await m.test(id).toList();
    await m.stop();
    return (w: w, hub: hub, steps: steps);
  }

  const bailian = {'api_key': kBailianKey};
  const deepseek = {'preset': 'deepseek', 'api_key': kDeepseekKey};
  const custom = {'preset': 'custom', 'base_url': 'https://llm.example.com/v1', 'model': 'my-model'};
  const amap = {'key': kAmapKey}, didi = {'key': kDidiKey}, tuniu = {'api_key': 'tuniufake0123456789'};
  const ding = {'calendar_url': kDingUrl};
  const relay = {'base_url': 'https://relay.example.com/abcdef'};

  for (final (what, id, set, answer, kind, text)
      in <(String, ServiceId, Map<String, String>, Reply?, ServiceErr, String)>[
        (
          '百炼：Key 不对',
          ServiceId.bailian,
          bailian,
          llmErr(401, 'invalid_api_key'),
          ServiceErr.auth,
          '百炼的 Key 不对。去百炼控制台的「API Key」里重新复制。DeepSeek 的 Key 和它长得一样，看看是不是贴混了。',
        ),
        ('百炼：欠费', ServiceId.bailian, bailian, llmErr(400, 'Arrearage'), ServiceErr.quota, '百炼账号欠费了，充值后恢复。'),
        (
          '百炼：免费额度用完',
          ServiceId.bailian,
          bailian,
          llmErr(403, 'AllocationQuota.FreeTierOnly'),
          ServiceErr.quota,
          '百炼的免费额度用完了，去控制台开通付费。',
        ),
        (
          '百炼：模型没开通',
          ServiceId.bailian,
          bailian,
          llmErr(403, 'Model.AccessDenied'),
          ServiceErr.denied,
          '这把 Key 没开通 ${ChatVendor.bailian.fast} 模型。去百炼控制台开通它，或者换一把 Key。',
        ),
        (
          '百炼：太忙',
          ServiceId.bailian,
          bailian,
          llmErr(429, 'Throttling'),
          ServiceErr.rateLimit,
          '太忙了。过一分钟再来一次。',
        ),
        ('百炼：那边坏了', ServiceId.bailian, bailian, http(503), ServiceErr.upstream, '百炼没回应，过一会儿再试。'),
        (
          'DeepSeek：Key 不对',
          ServiceId.llm,
          deepseek,
          llmErr(401, 'invalid_request_error'),
          ServiceErr.auth,
          'DeepSeek 的 Key 不对。去那一家的控制台重新复制。几家的 Key 长得一样，看看「用哪一家」选对没有。',
        ),
        ('DeepSeek：没余额', ServiceId.llm, deepseek, http(402), ServiceErr.quota, 'DeepSeek 账号没余额了，充值后恢复。'),
        (
          '自定义：模型名写错',
          ServiceId.llm,
          custom,
          llmErr(404, 'model_not_found'),
          ServiceErr.notFound,
          '对话模型没有 my-model 这个模型，检查模型名。',
        ),
        ('高德：Key 不对', ServiceId.amap, amap, amapErr('10001'), ServiceErr.auth, 'Key 不对。去高德控制台重新复制，贴进来再保存。'),
        (
          '高德：类型选错',
          ServiceId.amap,
          amap,
          amapErr('10009'),
          ServiceErr.auth,
          'Key 的类型不对，要选「Web 服务」。去高德控制台的「应用管理」里重新添加一把，服务平台选「Web 服务」。',
        ),
        ('高德：被删了', ServiceId.amap, amap, amapErr('10013'), ServiceErr.auth, '这把 Key 已经被删掉了，换一把。'),
        ('高德：今天用完', ServiceId.amap, amap, amapErr('10003'), ServiceErr.quota, '今天的次数用完了，明天恢复。'),
        ('高德：额度用完', ServiceId.amap, amap, amapErr('40000'), ServiceErr.quota, '高德的额度用完了，去控制台续上。'),
        ('高德：网络的次数超了', ServiceId.amap, amap, amapErr('10010'), ServiceErr.quota, '这个网络的访问次数超了，换个网络再试。'),
        ('高德：限 IP', ServiceId.amap, amap, amapErr('10005'), ServiceErr.denied, '这把 Key 限制了 IP，手机用不了，去掉白名单。'),
        ('高德：数字签名', ServiceId.amap, amap, amapErr('10007'), ServiceErr.denied, '这把 Key 开了数字签名，去控制台关掉。'),
        ('高德：封禁', ServiceId.amap, amap, amapErr('10026'), ServiceErr.denied, '高德账号被封禁了，去控制台看看。'),
        (
          '高德：没权限',
          ServiceId.amap,
          amap,
          amapErr('10012'),
          ServiceErr.denied,
          '这把 Key 没有这项服务的权限。去高德控制台开通它，或者换一把 Key。',
        ),
        ('高德：太频繁', ServiceId.amap, amap, amapErr('10021'), ServiceErr.rateLimit, '太频繁了。过一分钟再来一次。'),
        (
          '滴滴：Key 不对',
          ServiceId.didi,
          didi,
          rpcErr(-32002, 'bad key'),
          ServiceErr.auth,
          '滴滴的 Key 不对或已失效。去滴滴 MCP 控制台重新复制，贴进来再保存。',
        ),
        ('滴滴：太忙', ServiceId.didi, didi, rpcErr(-32001, 'busy'), ServiceErr.rateLimit, '滴滴太忙，稍后再试。'),
        ('滴滴：那边坏了', ServiceId.didi, didi, http(502), ServiceErr.upstream, '滴滴没回应，过一会儿再试。'),
        (
          '滴滴：没开放能力',
          ServiceId.didi,
          didi,
          noTools,
          ServiceErr.toolMissing,
          '这个滴滴账号没有开放「搜地点」。去滴滴 MCP 控制台开通它，或者换一把 Key。',
        ),
        (
          '途牛：Key 不对',
          ServiceId.tuniu,
          tuniu,
          http(401),
          ServiceErr.auth,
          '途牛的 Key 不对或已失效。去途牛开放平台重新复制，贴进来再保存。',
        ),
        ('途牛：今天用完', ServiceId.tuniu, tuniu, rpcErr(-1, '今日调用次数已达上限'), ServiceErr.quota, '途牛今天的查询次数用完了。'),
        ('途牛：太快', ServiceId.tuniu, tuniu, http(429), ServiceErr.rateLimit, '途牛一分钟只能查 5 次，过一分钟再试。'),
        ('钉钉：地址失效', ServiceId.dingtalk, ding, http(404), ServiceErr.auth, '这个地址被重置过，去钉钉重新复制一次。'),
        (
          '钉钉：没开通能力',
          ServiceId.dingtalk,
          ding,
          noTools,
          ServiceErr.toolMissing,
          '这个服务在钉钉里还没开通能力。去钉钉里点开这个服务，把能力加上，再测一次。',
        ),
        (
          '比价中转：没起来',
          ServiceId.relay,
          relay,
          http(404),
          ServiceErr.upstream,
          '比价服务连不上，检查地址。在手机浏览器里打开这个地址，后面加上 /healthz，打不开就是中转服务没起来。',
        ),
        (
          '比价中转：两家都没接好',
          ServiceId.relay,
          relay,
          http(200, {
            'flights': {'fliggy': 'off', 'tongcheng': 'need_key'},
          }),
          ServiceErr.unsupported,
          '飞猪还没接上，同程还没填 Key。到中转服务上把它们接好，或者在这里填上 Key。',
        ),
        for (final (id, set) in [
          (ServiceId.bailian, bailian),
          (ServiceId.amap, amap),
          (ServiceId.dingtalk, ding),
        ])
          ('${id.name}：手机没网', id, set, null, ServiceErr.offline, '手机连不上网。连上网再来一次。'),
      ]) {
    test(what, () async {
      final (:w, :hub, :steps) = await run(id, set, answer);
      expect(steps.firstWhere((s) => !s.ok).detail, text);
      expect(w.trace.steps.single.s, kind.name);
      // 「Key 不对」「用完了」会弹横幅，状态里的话也得认得出来。
      if (kind == ServiceErr.auth || kind == ServiceErr.quota) {
        final s = hub.stateOf(id);
        expect(s.phase, ServicePhase.problem);
        expect(explain(id, s.text).kind, kind, reason: s.text);
      }
      expect(steps.map((s) => s.detail).join(), isNot(contains(kBailianKey)), reason: '对方的原文不给用户看');
    });
  }

  test('填了业务空间 ID 的百炼：ID 填错也回「Key 不对」，听写那一步说两样都要看', () async {
    final (w: _, hub: _, :steps) = await run(ServiceId.bailian, const {
      ...bailian,
      'workspace_id': 'ws-123',
    }, llmErr(401, 'invalid_api_key'));
    expect(
      steps.singleWhere((s) => s.name == '听写').detail,
      '百炼的 Key 不对，业务空间 ID 也检查一下。Key 在哪个业务空间里建的，就填哪个的 ID。没分过业务空间的，先断开，再只填 Key。',
    );
  });

  test('钉钉只坏了一块：认得出是哪一块', () async {
    final (w: _, :hub, steps: _) = await run(ServiceId.dingtalk, const {'minutes_url': kDingUrl}, http(404));
    final s = hub.stateOf(ServiceId.dingtalk);
    expect(partOf(ServiceId.dingtalk, s.text), (part: '听记', why: '这个地址被重置过，去钉钉重新复制一次'));
    expect(lossOf(ServiceId.dingtalk, s), '恢复之前，钉钉的别的功能照常用。');
  });

  test('没人去改也会好的，不给瞎支招', () {
    expect(explain(ServiceId.bailian, '内置的那句话没听出来，过一会儿再试').text, '内置的那句话没听出来，过一会儿再试。');
    expect(
      explain(ServiceId.bailian, '内置的是「今天天气很好」，听成了「金天」').text,
      '内置的是「今天天气很好」，听成了「金天」。声音是通的，只是没听准。过一会儿再测一次。',
    );
    expect(explain(ServiceId.dingtalk, '「日历」钉钉授权过期了，点一下重新连接').kind, ServiceErr.auth);
    expect(explain(ServiceId.bailian, '业务空间 ID 只有字母和数字，重新复制一次').text, '业务空间 ID 只有字母和数字，重新复制一次。');
  });
}

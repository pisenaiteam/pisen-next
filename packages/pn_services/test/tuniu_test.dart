import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/mcp.dart';
import 'package:pn_services/src/net.dart';
import 'package:pn_services/src/oauth.dart';
import 'package:pn_services/src/tuniu.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

/// 官方文档里那条返回的样子，数字全是文字。
Map<String, dynamic> flight(String no, String price, {String type = '直飞', String tax = '50'}) => {
  'flightNumber': no,
  'airlineCompany': '深航',
  'departureTime': '2026-12-18 07:20',
  'arrivalTime': '2026-12-18 09:55',
  'departureAirport': '宝安',
  'arrivalAirport': '虹桥',
  'departureTerminal': 'T3',
  'basePrice': price,
  'totalTax': tax,
  'cabinClass': '经济舱',
  'remainingSeats': '9',
  'type': type,
};

void main() {
  late FakeServer s;
  late FakeMcp mcp;
  late Logs logs;
  late int used;
  late DateTime now;
  final day = DateTime(2026, 12, 18);

  Tuniu make([McpClient Function(Net)? client]) {
    final net = logs.net();
    return Tuniu(
      ServiceGate(ServiceId.tuniu, net, retryDelay: Duration.zero, now: () => now, onUse: () => used++),
      client?.call(net) ?? tuniuClient(net, key: 'tn-key-hidden', url: mcp.url),
      usedToday: () => used,
    );
  }

  setUp(() async {
    s = await FakeServer.start();
    logs = Logs(['tn-key-hidden', 'at-hidden', 'rt-hidden']);
    used = 0;
    now = DateTime(2026, 12, 16, 10);
    mcp = FakeMcp(s, path: '/mcp/flight')
      ..tools[tuniuSearchTool] = ((a) => {
        'successCode': true,
        'data': [flight('ZH9561', '710'), flight('CZ3595', '560.5'), flight('MU1', '300', type: '经停')],
      })
      ..tools['saveOrder'] = ((a) => '下单了');
  });

  test('查询：城市不带「市」，到手价含税，便宜的在前，时间按东八区', () async {
    final l = await make().search('深圳市', '上海', day);
    expect(mcp.used.single.$2, {
      'departureCityName': '深圳',
      'arrivalCityName': '上海',
      'departureDate': '2026-12-18',
    });
    expect(s.calls.last.headers['apikey'], 'tn-key-hidden');
    expect(
      [for (final f in l) '${f.no} ${f.price} ${f.direct}'],
      ['MU1 350 false', 'CZ3595 611 true', 'ZH9561 760 true'],
    );
    final f = l.last;
    expect(
      (f.platform, f.airline, f.depAirport, f.arrAirport, f.seats, f.link),
      ('途牛', '深航', '宝安', '虹桥', 9, null),
    );
    expect(
      (f.dep.toUtc(), f.arr.toUtc()),
      (DateTime.utc(2026, 12, 17, 23, 20), DateTime.utc(2026, 12, 18, 1, 55)),
    );
    expect(
      [for (final f in await make().search('深圳', '上海', day, directOnly: true)) f.no],
      ['CZ3595', 'ZH9561'],
    );
  });

  test('少字段的那一条丢掉；没有航班给空的', () async {
    mcp.tools[tuniuSearchTool] = (a) => {
      'successCode': true,
      'data': [
        {'flightNumber': 'X'},
        flight('ZH1', '不是数'),
        flight('ZH2', '100', tax: ''),
      ],
    };
    expect([for (final f in await make().search('深圳', '上海', day)) '${f.no} ${f.price}'], ['ZH2 100']);
    mcp.tools[tuniuSearchTool] = (a) => {'successCode': true};
    expect(await make().search('深圳', '上海', day), isEmpty);
  });

  test('下单的工具不在白名单里，碰不到', () async {
    final c = tuniuClient(logs.net(), key: 'tn-key-hidden', url: mcp.url);
    await expectLater(c.call('saveOrder', const {}), fails(ServiceErr.denied, anything, 'not_allowed'));
    expect(s.calls, isEmpty);
  });

  test('每天 50 次：用完就不发了；剩几次随时能看', () async {
    used = 49;
    final t = make();
    expect(t.leftToday, 1);
    await t.search('深圳', '上海', day);
    expect((used, t.leftToday), (50, 0));
    mcp.used.clear();
    await expectLater(t.search('深圳', '上海', day), fails(ServiceErr.quota, '途牛今天的查询次数用完了'));
    expect(mcp.used, isEmpty);
    expect(used, 50);
  });

  test('每分钟 5 次', () async {
    final t = make();
    for (var i = 0; i < 5; i++) {
      await t.search('深圳', '上海', day);
    }
    await expectLater(t.search('深圳', '上海', day), fails(ServiceErr.rateLimit, '途牛一分钟只能查 5 次，过一分钟再试'));
    expect(mcp.used.length, 5);
    now = now.add(const Duration(minutes: 1));
    expect(await t.search('深圳', '上海', day), isNotEmpty);
  });

  test('断一次自动再来，次数照实记两次', () async {
    var n = 0;
    final ok = mcp.tools[tuniuSearchTool]!;
    mcp.tools[tuniuSearchTool] = (a) => n++ == 0 ? const Cut() : ok(a);
    expect(await make().search('深圳', '上海', day), isNotEmpty);
    expect(used, 2);
  });

  test('出错：Key 不对、太频繁、当天用完、没说原因、工具没开放', () async {
    for (final (reply, kind, text) in <(Object, ServiceErr, String)>[
      (const HttpErr(401), ServiceErr.auth, '途牛的 Key 不对或已失效'),
      (const HttpErr(500, '{"msg":"验证服务异常"}'), ServiceErr.auth, '途牛的 Key 不对或已失效'),
      (const HttpErr(429), ServiceErr.rateLimit, '途牛一分钟只能查 5 次，过一分钟再试'),
      (const ToolErr('今日调用次数已达上限'), ServiceErr.quota, '途牛今天的查询次数用完了'),
      ({'successCode': false, 'msg': '今日调用次数已达上限'}, ServiceErr.quota, '途牛今天的查询次数用完了'),
      ({'successCode': false, 'msg': '机密'}, ServiceErr.upstream, '途牛没查到，过一会儿再试'),
      (const HttpErr(503), ServiceErr.upstream, '途牛没回应，过一会儿再试'),
    ]) {
      used = 0;
      mcp.tools[tuniuSearchTool] = (a) => reply;
      await expectLater(make().search('深圳', '上海', day), fails(kind, text), reason: '$reply');
    }
    mcp.tools.remove(tuniuSearchTool);
    used = 0;
    await expectLater(make().search('深圳', '上海', day), fails(ServiceErr.toolMissing, '这个途牛账号没有开放「查机票」'));
    expect(used, 0, reason: '工具没开放时不花次数');
  });

  test('网页授权：令牌过期自动换，换不了就请用户重连', () async {
    final auth = FakeOAuth(s, authMethods: ['none'], wellKnown: 'openid-configuration')..protect(mcp);
    final net = logs.net();
    final oauth = OAuth(ServiceId.tuniu, net);
    final grant = await oauth.authorize(
      resource: mcp.url,
      redirect: Uri.parse('pisennext://oauth'),
      open: auth.approve,
      scope: tuniuScope,
    );
    expect(auth.registered.single['scope'], tuniuScope);
    final t = make(
      (net) => tuniuClient(
        net,
        session: OAuthSession(oauth, grant, save: (g) async {}),
        url: mcp.url,
      ),
    );
    expect(await t.search('深圳', '上海', day), isNotEmpty);
    expect(s.calls.last.headers.keys, isNot(contains('apikey')));

    mcp.bearer = 'someone-else';
    expect(await t.search('深圳', '上海', day), isNotEmpty);
    expect(auth.refreshes.length, 1);

    // 授权失效不一定回 401，也可能夹在正常的返回里。
    final ok = mcp.tools[tuniuSearchTool]!;
    for (final reply in <Object>[
      {'successCode': false, 'msg': 'token 无效，认证失败'},
      const ToolErr('认证失败'),
    ]) {
      mcp.tools[tuniuSearchTool] = (a) => reply;
      await expectLater(
        t.search('深圳', '上海', day),
        fails(ServiceErr.auth, '途牛授权过期了，点一下重新连接'),
        reason: '$reply',
      );
    }
    mcp.tools[tuniuSearchTool] = ok;

    mcp.bearer = 'someone-else';
    auth.failNext = (400, {'error': 'invalid_grant'});
    await expectLater(t.search('深圳', '上海', day), fails(ServiceErr.auth, '途牛授权过期了，点一下重新连接'));
  });
}

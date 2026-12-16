import 'dart:convert';

import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/net.dart';
import 'package:pn_services/src/relay.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

void main() {
  late FakeServer s;
  late Logs logs;
  final day = DateTime(2026, 12, 18);
  const search = 'POST /r/abc/v1/flights/search', health = 'GET /r/abc/healthz';

  Relay relay([Uri? base]) =>
      Relay(ServiceGate(ServiceId.relay, logs.net(), retryDelay: Duration.zero), base ?? s.url('/r/abc/'));

  setUp(() async {
    s = await FakeServer.start();
    logs = Logs(['fz-key-hidden', '/r/abc']);
  });

  final offer = FlightOffer(
    platform: '飞猪',
    airline: '南航',
    no: 'CZ3595',
    dep: DateTime.utc(2026, 12, 17, 23, 20),
    arr: DateTime.utc(2026, 12, 18, 1, 45),
    depAirport: '宝安',
    arrAirport: '虹桥',
    price: 680,
    seats: 9,
    link: Uri.parse('https://a.feizhu.com/x?y=1'),
  );

  test('航班来回转一遍不走样；时间带东八区', () {
    final j = jsonDecode(jsonEncode(offerToJson(offer))) as Map<String, dynamic>;
    expect(j, {
      'airline': '南航',
      'no': 'CZ3595',
      'dep': '2026-12-18T07:20:00+08:00',
      'arr': '2026-12-18T09:45:00+08:00',
      'dep_airport': '宝安',
      'arr_airport': '虹桥',
      'price': 680,
      'direct': true,
      'seats': 9,
      'link': 'https://a.feizhu.com/x?y=1',
    });
    final o = offerFromJson(RelayPlatform.fliggy, j);
    expect((o.platform, o.no, o.price, o.seats, o.link), ('飞猪', 'CZ3595', 680, 9, offer.link));
    expect((o.dep.toUtc(), o.arr.toUtc()), (offer.dep, offer.arr));
    // 不是网页的链接不往手机上递。
    expect(offerFromJson(RelayPlatform.fliggy, {...j, 'link': 'javascript:alert(1)'}).link, isNull);
    expect(offerFromJson(RelayPlatform.fliggy, {...j}..remove('link')).link, isNull);
  });

  test('查询条件来回转；缺项抛错', () {
    final q = RelayQuery.fromJson(
      RelayQuery(RelayPlatform.tongcheng, '深圳', '上海', day, directOnly: true).toJson(),
    );
    expect((q.platform, q.from, q.to, q.day, q.directOnly), (RelayPlatform.tongcheng, '深圳', '上海', day, true));
    for (final bad in <Map<String, dynamic>>[
      {},
      {'platform': 'ctrip', 'from': '深圳', 'to': '上海', 'date': '2026-12-18'},
      {'platform': 'fliggy', 'from': '', 'to': '上海', 'date': '2026-12-18'},
      {'platform': 'fliggy', 'from': '深圳', 'to': '上海', 'date': '明天'},
    ]) {
      expect(() => RelayQuery.fromJson(bad), throwsFormatException, reason: '$bad');
    }
  });

  test('查询：地址带一段路径也行；key 放请求头，没填就不带', () async {
    s.on(
      search,
      (c, r) => r.json({
        'offers': [
          offerToJson(offer),
          {...offerToJson(offer), 'no': 'MU1', 'price': 399.5, 'direct': false},
        ],
        'left_today': 12,
      }),
    );
    final f = RelayFlights(relay(), RelayPlatform.fliggy, key: 'fz-key-hidden');
    expect((f.platform, f.leftToday), ('飞猪', null));
    final l = await f.search('深圳市', '上海', day);
    expect([for (final o in l) '${o.no} ${o.price}'], ['MU1 400', 'CZ3595 680']);
    expect(f.leftToday, 12);
    expect(s.calls.single.json, {
      'platform': 'fliggy',
      'from': '深圳',
      'to': '上海',
      'date': '2026-12-18',
      'direct': false,
    });
    expect(s.calls.single.headers['x-platform-key'], 'fz-key-hidden');

    final t = RelayFlights(relay(), RelayPlatform.tongcheng);
    expect(
      [for (final o in await t.search('深圳', '上海', day, directOnly: true)) '${o.platform} ${o.no}'],
      ['同程 CZ3595'],
    );
    expect(s.calls.last.headers.keys, isNot(contains('x-platform-key')));
  });

  test('服务回的每一种错', () async {
    final f = RelayFlights(relay(), RelayPlatform.fliggy, key: 'fz-key-hidden');
    const said = {
      RelayError.noKey: (ServiceErr.auth, '还没填飞猪的 Key'),
      RelayError.badKey: (ServiceErr.auth, '飞猪的 Key 不对'),
      RelayError.quota: (ServiceErr.quota, '飞猪今天的查询次数用完了'),
      RelayError.rateLimit: (ServiceErr.rateLimit, '飞猪太忙，稍后再试'),
      RelayError.noCity: (ServiceErr.badRequest, '飞猪没认出这个城市'),
      RelayError.unsupported: (ServiceErr.unsupported, '比价服务还没接上飞猪'),
      RelayError.upstream: (ServiceErr.upstream, '飞猪没回应，过一会儿再试'),
      RelayError.timeout: (ServiceErr.upstream, '飞猪没回应，过一会儿再试'),
    };
    expect(said.keys, RelayError.values);
    for (final e in said.entries) {
      s.on(search, (c, r) => r.json({'error': e.key.code}, e.key.status));
      await expectLater(f.search('深圳', '上海', day), fails(e.value.$1, e.value.$2), reason: e.key.code);
    }
    s.on(search, (c, r) => r.json({'error': '新的错'}, 418));
    await expectLater(f.search('深圳', '上海', day), fails(ServiceErr.upstream, '飞猪没回应，过一会儿再试'));
  });

  test('健康检查：两家各自能不能用', () async {
    s.on(
      health,
      (c, r) => r.json({
        'flights': {'fliggy': 'need_key', 'tongcheng': '没见过的'},
      }),
    );
    expect(await relay().health(), {
      RelayPlatform.fliggy: RelayStatus.needKey,
      RelayPlatform.tongcheng: RelayStatus.off,
    });
  });

  test('连不上、地址填错、连到别的网站，都说「检查地址」；对方出错和断线说「没回应」', () async {
    const down = '比价服务连不上，检查地址';
    await expectLater(
      relay(Uri.parse('http://127.0.0.1:1')).health(),
      fails(ServiceErr.upstream, down, 'net:refused'),
    );
    await expectLater(relay().health(), fails(ServiceErr.upstream, down, 'http:404'));
    s.on(health, (c, r) => r.write('<html>别的网站</html>'));
    await expectLater(relay().health(), fails(ServiceErr.upstream, down, 'not_relay'));
    s.on(health, (c, r) => r.statusCode = 502);
    await expectLater(relay().health(), fails(ServiceErr.upstream, '比价服务没回应，过一会儿再试', 'http:502'));
    s.on(health, (c, r) => cutOff(r));
    await expectLater(relay().health(), fails(ServiceErr.upstream, '比价服务没回应，过一会儿再试'));
  });
}

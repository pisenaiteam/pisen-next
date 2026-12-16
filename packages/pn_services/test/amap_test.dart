import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/amap.dart';
import 'package:pn_services/src/errors.dart';
import 'package:pn_services/src/net.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

void main() {
  late FakeServer s;
  late Amap map;
  late int used;
  late List<ServiceException?> results;

  const convert = 'GET /v3/assistant/coordinate/convert', drive = 'GET /v3/direction/driving';
  const regeo = 'GET /v3/geocode/regeo', text = 'GET /v5/place/text', around = 'GET /v5/place/around';
  const a = Place('公司', 22.5404, 113.9346), b = Place('浦发大厦', 22.543096, 114.057865);

  void ok(String route, Map<String, dynamic> body) =>
      s.on(route, (c, r) => r.json({'status': '1', 'info': 'OK', 'infocode': '10000', ...body}));
  void fail(String route, String code, String info) =>
      s.on(route, (c, r) => r.json({'status': '0', 'info': info, 'infocode': code}));

  setUp(() async {
    s = await FakeServer.start();
    used = 0;
    results = [];
    map = Amap(
      ServiceGate(
        ServiceId.amap,
        Logs(['amap-key-hidden']).net(),
        onUse: () => used++,
        onResult: results.add,
        retryDelay: Duration.zero,
      ),
      'amap-key-hidden',
      base: s.base,
    );
  });

  test('算路：经度在前、6 位小数、距离和时间是文字', () async {
    ok(drive, {
      'route': {
        'paths': [
          {'distance': '15230', 'duration': '1980', 'steps': <Object>[]},
          {'distance': '1', 'duration': '1'},
        ],
      },
    });
    final r = await map.drive(a, b);
    expect((r.meters, r.duration), (15230, const Duration(minutes: 33)));
    expect(s.calls.single.uri.queryParameters, {
      'origin': '113.934600,22.540400',
      'destination': '114.057865,22.543096',
      'strategy': '10',
      'extensions': 'base',
      'nosteps': '1',
      'key': 'amap-key-hidden',
    });
    expect(used, 1);
  });

  test('手机定位先换坐标再算路；换出来的小数超过 6 位也要截短', () async {
    ok(convert, {'locations': '113.939487585177,22.537754014757'});
    ok(drive, {
      'route': {
        'paths': [
          {'distance': '10', 'duration': '20'},
        ],
      },
    });
    await map.drive(const Place('这里', 22.54, 113.93, crs: 'wgs84'), b);
    expect(s.to(convert).single.uri.queryParameters, containsPair('coordsys', 'gps'));
    expect(s.to(drive).single.uri.queryParameters['origin'], '113.939488,22.537754');
    ok(convert, {'locations': <Object>[]});
    await expectLater(
      map.drive(const Place('这里', 22.54, 113.93, crs: 'wgs84'), b),
      fails(ServiceErr.upstream, '高德没换出坐标，过一会儿再试'),
    );
  });

  group('搜地点', () {
    final pois = {
      'pois': [
        {
          'id': 'B1',
          'name': '浦发大厦',
          'location': '114.057865,22.543096',
          'cityname': '深圳市',
          'adname': '福田区',
          'address': '福华三路 88 号',
        },
        {
          'id': 'B2',
          'name': '没地址的',
          'location': '114.1,22.5',
          'cityname': <Object>[],
          'adname': <Object>[],
          'address': <Object>[],
        },
        {'id': 'B3', 'name': '没坐标的', 'location': <Object>[]},
      ],
    };

    test('给了城市：只搜这个城市，一次请求就有坐标', () async {
      ok(text, pois);
      final l = await map.search(' 浦发大厦 ', city: '深圳市');
      expect(
        [for (final p in l) '${p.id} ${p.name} ${p.lat} ${p.lng} ${p.city} ${p.address} ${p.crs}'],
        ['B1 浦发大厦 22.543096 114.057865 深圳市 福田区福华三路 88 号 gcj02', 'B2 没地址的 22.5 114.1   gcj02'],
      );
      expect(s.calls.single.uri.queryParameters, {
        'keywords': '浦发大厦',
        'page_size': '10',
        'region': '深圳市',
        'city_limit': 'true',
        'key': 'amap-key-hidden',
      });
    });

    test('没给城市：按附近搜；都没有就全国搜；空的不发请求', () async {
      ok(around, {'pois': <Object>[]});
      ok(text, {'pois': <Object>[]});
      expect(await map.search('停车场', near: a), isEmpty);
      expect(s.to(around).single.uri.queryParameters, containsPair('location', '113.934600,22.540400'));
      expect(await map.search('停车场'), isEmpty);
      expect(s.to(text).single.uri.queryParameters.keys, isNot(contains('region')));
      expect(await map.search('  '), isEmpty);
      expect(s.calls.length, 2);
      await map.search('长' * 100, city: '深圳市');
      expect(s.calls.last.uri.queryParameters['keywords']!.length, 80);
    });
  });

  group('我在哪', () {
    setUp(() => ok(convert, {'locations': '116.480881,39.989410'}));
    Map<String, dynamic> code(Map<String, dynamic> part, {Map<String, dynamic> more = const {}}) => {
      'regeocode': {
        'formatted_address': '北京市朝阳区望京街道阜通东大街6号',
        'addressComponent': {'province': '北京市', 'city': <Object>[], ...part},
        ...more,
      },
    };

    test('名字挑最说得清的；直辖市从省名里拿', () async {
      ok(
        regeo,
        code(
          {
            'building': {'name': <Object>[], 'type': <Object>[]},
            'neighborhood': {'name': '方恒国际中心', 'type': 'x'},
            'streetNumber': {'street': '阜通东大街', 'number': '6号'},
          },
          more: {
            'aois': [
              {'name': '望京 SOHO', 'distance': '120'},
              {'name': '方恒国际', 'distance': '0'},
            ],
            'pois': [
              {'name': '某某咖啡'},
            ],
          },
        ),
      );
      final p = await map.here(39.988, 116.474);
      expect((p.name, p.city, p.lat, p.lng, p.crs), ('方恒国际', '北京市', 39.98941, 116.480881, 'gcj02'));
      expect(p.address, '北京市朝阳区望京街道阜通东大街6号');
      expect(used, 2);

      ok(
        regeo,
        code({
          'city': '深圳市',
          'neighborhood': {'name': '某小区'},
        }),
      );
      expect((await map.here(39.988, 116.474)).name, '某小区');
      expect((await map.here(39.988, 116.474)).city, '深圳市');
      ok(
        regeo,
        code({
          'streetNumber': {'street': '阜通东大街', 'number': '6号'},
        }),
      );
      expect((await map.here(39.988, 116.474)).name, '阜通东大街6号');
      ok(regeo, code(const {}));
      expect((await map.here(39.988, 116.474)).name, '北京市朝阳区望京街道阜通东大街6号');
    });
  });

  test('地址变坐标，没找到说清楚', () async {
    ok('GET /v3/geocode/geo', {
      'geocodes': [
        {'location': '116.480881,39.989410'},
      ],
    });
    final p = await map.locate('北京市朝阳区阜通东大街6号');
    expect(metersBetween(p, const Place('', 39.98941, 116.480881)), lessThan(1));
    expect(metersBetween(const Place('', 39, 116), const Place('', 40, 116)), closeTo(111195, 10));
    ok('GET /v3/geocode/geo', {'geocodes': <Object>[]});
    await expectLater(map.locate('x'), fails(ServiceErr.notFound, '高德没找到这个地址'));
  });

  group('出错', () {
    test('§5.4 的每一条', () async {
      const table = {
        ('10001', 'INVALID_USER_KEY'): (ServiceErr.auth, 'Key 不对'),
        ('10009', 'USERKEY_PLAT_NOMATCH'): (ServiceErr.auth, 'Key 的类型不对，要选「Web 服务」'),
        ('10003', 'DAILY_QUERY_OVER_LIMIT'): (ServiceErr.quota, '今天的次数用完了，明天恢复'),
        ('10044', 'USER_DAILY_QUERY_OVER_LIMIT'): (ServiceErr.quota, '今天的次数用完了，明天恢复'),
        ('10004', 'ACCESS_TOO_FREQUENT'): (ServiceErr.rateLimit, '太频繁了，稍后自动再试'),
        ('10020', 'CKQPS_HAS_EXCEEDED_THE_LIMIT'): (ServiceErr.rateLimit, '太频繁了，稍后自动再试'),
        ('10021', 'CUQPS_HAS_EXCEEDED_THE_LIMIT'): (ServiceErr.rateLimit, '太频繁了，稍后自动再试'),
        ('10005', 'INVALID_USER_IP'): (ServiceErr.denied, '这把 Key 限制了 IP，手机用不了，去掉白名单'),
        ('20800', 'OUT_OF_SERVICE'): (ServiceErr.unsupported, '这个地点不在国内，算不了路'),
      };
      for (final e in table.entries) {
        fail(drive, e.key.$1, e.key.$2);
        s.calls.clear();
        await expectLater(map.drive(a, b), fails(e.value.$1, e.value.$2, e.key.$1), reason: e.key.$1);
        // 只有「太频繁」会自己再试一次。
        expect(s.calls.length, e.value.$1 == ServiceErr.rateLimit ? 2 : 1, reason: e.key.$1);
      }
    });

    test('官方错误码表里的其余几条：每条都有话说，没有空文案', () {
      for (final e in amapCodes.entries) {
        final x = amapError(e.key);
        expect(x.code, e.key);
        expect(x.userText, isNotEmpty);
      }
      expect(amapError('Direction Driving failed: SOMETHING_NEW').userText, '高德没办成，过一会儿再试');
    });

    test('一条路都没有、状态码 500、不是 JSON、断在半路', () async {
      ok(drive, {
        'route': {'paths': <Object>[]},
      });
      await expectLater(map.drive(a, b), fails(ServiceErr.notFound, '这两个地方之间算不出路'));
      s.on(drive, (c, r) => r.statusCode = 502);
      await expectLater(map.drive(a, b), fails(ServiceErr.upstream, '高德没回应，过一会儿再试', 'http:502'));
      s.on(drive, (c, r) => r.write('<html>'));
      await expectLater(map.drive(a, b), fails(ServiceErr.upstream, '高德回的内容看不懂，过一会儿再试'));
      s.on(drive, (c, r) => cutOff(r, '{"status":"1"'));
      await expectLater(map.drive(a, b), fails(ServiceErr.upstream, '高德没回应，过一会儿再试'));
      expect(results.whereType<ServiceException>().length, results.length);
    });
  });
}

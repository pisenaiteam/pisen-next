import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/didi.dart';
import 'package:pn_services/src/errors.dart';
import 'package:pn_services/src/net.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

void main() {
  late FakeServer s;
  late FakeMcp mcp;
  late Logs logs;
  late int used;
  final now = DateTime(2026, 12, 16, 18);

  const from = Place('公司', 22.5404, 113.9346), to = Place('浦发大厦', 22.543096, 114.057865);
  final quote = RideQuote('T-1', '1', '快车', '约 ¥38', now);

  Didi make({bool allowOrder = true}) {
    final net = logs.net();
    return Didi(
      ServiceGate(ServiceId.didi, net, retryDelay: Duration.zero, now: () => now, onUse: () => used++),
      didiClient(net, 'didi-key-hidden', base: s.url('/mcp-servers')),
      allowOrder: allowOrder,
      recheck: Duration.zero,
    );
  }

  setUp(() async {
    s = await FakeServer.start();
    logs = Logs(['didi-key-hidden', '13812345678', '王师傅', '京A12345']);
    used = 0;
    mcp = FakeMcp(s, path: '/mcp-servers')
      ..key = 'didi-key-hidden'
      ..tools.addAll({
        for (final t in const [
          'maps_textsearch',
          'maps_regeocode',
          'maps_direction_driving',
          'taxi_estimate',
          'taxi_create_order',
          'taxi_query_order',
          'taxi_cancel_order',
          'taxi_generate_ride_app_link',
        ])
          t: (a) => <String, dynamic>{},
      });
  });

  group('地点', () {
    test('搜：城市写全；两份文档的两种回法都认；没坐标的丢掉', () async {
      mcp.tools['maps_textsearch'] = (a) => [
        {
          'display_name': '浦发大厦',
          'address': '福华三路 88 号',
          'address_all': '深圳市福田区福华三路 88 号浦发大厦',
          'city': '深圳市',
          'location': {'lng': 114.057865, 'lat': 22.543096},
        },
        {'display_name': '没坐标'},
      ];
      final d = make();
      final p = (await d.search('浦发大厦', city: '深圳', near: from)).single;
      expect(
        (p.name, p.lat, p.lng, p.address, p.city, p.crs),
        ('浦发大厦', 22.543096, 114.057865, '福华三路 88 号', '深圳市', 'gcj02'),
      );
      expect(mcp.used.single.$1, 'maps_textsearch');
      expect(mcp.used.single.$2, {'keywords': '浦发大厦', 'city': '深圳市', 'location': '113.934600,22.540400'});

      mcp.tools['maps_textsearch'] = (a) => const Structured({
        'data': [
          {'name': '浦发大厦', 'address': '', 'address_all': '福华三路', 'location': '114.057865,22.543096'},
        ],
      });
      final q = (await d.search('浦发大厦', city: '深圳市')).single;
      expect((q.name, q.lng, q.address, q.city), ('浦发大厦', 114.057865, '福华三路', '深圳市'));
      expect(await d.search(' ', city: '深圳市'), isEmpty);
      await expectLater(d.search('浦发大厦'), fails(ServiceErr.badRequest, '还不知道在哪个城市找，先填上所在城市'));
    });

    test('城市名补「市」', () {
      expect(['深圳', '深圳市', '大兴安岭地区', '延边朝鲜族自治州', ' '].map(fullCity), [
        '深圳市',
        '深圳市',
        '大兴安岭地区',
        '延边朝鲜族自治州',
        '',
      ]);
    });

    test('这是哪里：认得的名字就换上，认不出保留原名；没换过的手机定位不收', () async {
      final d = make();
      for (final (reply, want) in <(Object, String)>[
        ({'formatted_address': '科苑南路 2666 号'}, '科苑南路 2666 号'),
        (
          [
            {'display_name': '中国华润大厦'},
          ],
          '中国华润大厦',
        ),
        ('科苑南路旁边', '科苑南路旁边'),
        ({'x': 1}, '公司'),
      ]) {
        mcp.tools['maps_regeocode'] = (a) => reply;
        final p = await d.nameOf(from);
        expect((p.name, p.lat, p.lng), (want, from.lat, from.lng));
      }
      const gps = Place('这里', 22.54, 113.93, crs: 'wgs84');
      const why = '手机定位要靠高德换成国内坐标：填上高德的 Key，或者选一个常用地点当起点';
      mcp.used.clear();
      await expectLater(d.nameOf(gps), fails(ServiceErr.unsupported, why));
      await expectLater(d.quote(gps, to), fails(ServiceErr.unsupported, why));
      await expectLater(d.appLink(from, gps), fails(ServiceErr.unsupported, why));
      await expectLater(d.here(22.54, 113.93), fails(ServiceErr.unsupported, why));
      expect(mcp.used, isEmpty);
    });

    test('算路：三种写法都认；单位对不上宁可说看不懂', () async {
      final d = make();
      for (final reply in <Object>[
        {'distance': 15230, 'duration': 1980},
        {
          'route': {
            'paths': [
              {'distance': '15230', 'duration': '1980'},
            ],
          },
        },
        {
          'routes': [
            {'distance': 15230.4, 'duration': 1980},
          ],
        },
      ]) {
        mcp.tools['maps_direction_driving'] = (a) => reply;
        final r = await d.drive(from, to);
        expect((r.meters, r.duration), (15230, const Duration(minutes: 33)));
      }
      expect(mcp.used.first.$2, {'origin': '113.934600,22.540400', 'destination': '114.057865,22.543096'});
      for (final bad in <Object>[
        {'distance': 15230, 'duration': 33},
        {'distance': 15230, 'duration': 1980000},
        {'text': '大约半小时'},
      ]) {
        mcp.tools['maps_direction_driving'] = (a) => bad;
        await expectLater(d.drive(from, to), fails(ServiceErr.upstream, '滴滴回的内容看不懂，过一会儿再试'), reason: '$bad');
      }
    });
  });

  group('估价', () {
    test('坐标是文字；价格带上「约 ¥」', () async {
      mcp.tools['taxi_estimate'] = (a) => const Structured({
        'traceId': 'T-1',
        'items': [
          {'productName': '快车', 'productCategory': '1', 'priceText': '38.50'},
          {'productName': '专车', 'productCategory': 8, 'priceText': '98 元'},
          {'productName': '没有编号的'},
        ],
      });
      final d = make();
      expect(d.canOrder, isFalse, reason: '还没拉过工具表');
      final l = await d.quote(from, to);
      expect(
        [for (final q in l) '${q.traceId} ${q.category} ${q.name} ${q.priceText} ${q.at}'],
        ['T-1 1 快车 约 ¥38.5 $now', 'T-1 8 专车 98 元 $now'],
      );
      expect(mcp.used.single.$2, {
        'from_lng': '113.934600',
        'from_lat': '22.540400',
        'from_name': '公司',
        'to_lng': '114.057865',
        'to_lat': '22.543096',
        'to_name': '浦发大厦',
      });
      expect(d.canOrder, isTrue);
      expect(['38', '100.00', '0.5', '', '面议'].map(ridePrice), ['约 ¥38', '约 ¥100', '约 ¥0.5', '', '面议']);
    });

    test('账号没开通下单、或者开关没开：canOrder 都是 false', () async {
      mcp.tools['taxi_estimate'] = (a) => const Structured({'traceId': 'T', 'items': <Object>[]});
      final off = make(allowOrder: false);
      await off.quote(from, to);
      expect(off.canOrder, isFalse);
      mcp.tools.remove('taxi_create_order');
      final none = make();
      await none.quote(from, to);
      expect(none.canOrder, isFalse);
    });
  });

  group('叫车', () {
    test('开关没开：绝不发请求', () async {
      await expectLater(
        make(allowOrder: false).order(quote),
        fails(ServiceErr.denied, '还没打开「允许我确认后直接叫车」，去「连接与授权」的滴滴那一行打开'),
      );
      expect(s.calls, isEmpty);
    });

    test('正常；带不带手机号', () async {
      mcp.tools['taxi_create_order'] = (a) => const Structured({'orderId': 'D-9', 'status': '匹配中'});
      final d = make();
      final o = await d.order(quote, phone: '13812345678');
      expect((o.id, o.phase), ('D-9', RidePhase.matching));
      await d.order(quote);
      expect(
        [for (final u in mcp.used) u.$2],
        [
          {'product_category': '1', 'estimate_trace_id': 'T-1', 'caller_car_phone': '13812345678'},
          {'product_category': '1', 'estimate_trace_id': 'T-1'},
        ],
      );
    });

    test('没回音：只发一次，去查，查到了就按查到的给', () async {
      for (final lost in <Object>[
        const Cut(),
        const HttpErr(504),
        const RpcErr(-32050, 'x'),
        // 官方没列的错误码、工具自己报的没码的错，都说不准叫没叫成。
        const RpcErr(-32099, 'x'),
        const ToolErr('系统繁忙'),
        const Structured({'status': 'ok'}),
      ]) {
        mcp
          ..used.clear()
          ..tools['taxi_create_order'] = ((a) => lost)
          ..tools['taxi_query_order'] = ((a) => const Structured({'orderId': 'D-9', 'statusCode': 0}));
        final o = await make().order(quote);
        expect((o.id, o.phase), ('D-9', RidePhase.matching), reason: '$lost');
        expect([for (final u in mcp.used) u.$1], ['taxi_create_order', 'taxi_query_order'], reason: '$lost');
        expect(mcp.used.last.$2, isEmpty, reason: '不带单号才是查没完成的');
      }
    });

    test('没回音也查不到：再查一次，然后照实说不知道', () async {
      mcp
        ..tools['taxi_create_order'] = ((a) => const Cut())
        ..tools['taxi_query_order'] = ((a) => const RpcErr(-32011, 'no order'));
      await expectLater(make().order(quote), fails(ServiceErr.timeout, rideUnsure, anything, true));
      expect([for (final u in mcp.used) u.$1], ['taxi_create_order', 'taxi_query_order', 'taxi_query_order']);
      mcp.tools['taxi_query_order'] = (a) => const HttpErr(500);
      await expectLater(
        make().order(quote),
        fails(ServiceErr.timeout, '叫车结果没确认，去滴滴看看有没有这一单', anything, true),
      );
    });

    test('请求写得不对、工具没开放：肯定没叫，直说，不去查单', () async {
      for (final (no, kind, text) in <(Object, ServiceErr, String)>[
        (const RpcErr(-32602, 'bad'), ServiceErr.upstream, '滴滴没办成，过一会儿再试'),
        (const RpcErr(-32601, 'Method not found'), ServiceErr.toolMissing, '这个滴滴账号没有开放「叫车」'),
        (const ToolErr('Unknown tool: taxi_create_order'), ServiceErr.toolMissing, '这个滴滴账号没有开放「叫车」'),
      ]) {
        mcp
          ..used.clear()
          ..tools['taxi_create_order'] = ((a) => no);
        await expectLater(make().order(quote), fails(kind, text, anything, false), reason: '$no');
        expect([for (final u in mcp.used) u.$1], ['taxi_create_order'], reason: '$no');
      }
    });

    test('还没发出去就断了：肯定没叫，不说「可能叫了」，也不去查单', () async {
      for (final at in const ['initialize', 'notifications/initialized', 'tools/list']) {
        final one = FakeMcp(s, path: '/didi-$at')..tools['taxi_create_order'] = (a) => <String, dynamic>{};
        s.on('POST /mcp-servers', (c, r) => c.json['method'] == at ? cutOff(r) : one.answer(c, r));
        await expectLater(
          make().order(quote),
          fails(ServiceErr.upstream, '滴滴没回应，过一会儿再试', 'net:reset', false),
          reason: at,
        );
        expect(one.used, isEmpty, reason: at);
      }
      // 工具表早就有了，隔了一阵会话没了，重新握手时断。
      mcp.tools['taxi_query_order'] = (a) => const RpcErr(-32011, 'no order');
      var cut = false;
      s.on(
        'POST /mcp-servers',
        (c, r) => cut && c.json['method'] == 'initialize' ? cutOff(r) : mcp.answer(c, r),
      );
      final d = make();
      expect(await d.query(), isNull);
      mcp
        ..dropSessions()
        ..used.clear();
      cut = true;
      await expectLater(d.order(quote), fails(ServiceErr.upstream, anything, 'net:reset', false));
      expect(mcp.used, isEmpty);
    });

    test('对方明确说不行：原样报，不去查单', () async {
      for (final (code, kind, text) in const [
        (-32021, ServiceErr.expired, '估价过期了，重新估一次再确认'),
        (-32030, ServiceErr.unsupported, '这个时间叫不到这种车'),
        (-32031, ServiceErr.conflict, '你在滴滴还有没付的订单'),
        (-32060, ServiceErr.conflict, '滴滴付款没成功，去滴滴里看看'),
      ]) {
        // 错误码放在 error 里，或者混在工具的文字里。
        for (final how in [RpcErr(code, 'x'), ToolErr('下单失败（$code）')]) {
          mcp
            ..used.clear()
            ..tools['taxi_create_order'] = ((a) => how);
          await expectLater(make().order(quote), fails(kind, text, '$code', false));
          expect(mcp.used.length, 1);
        }
      }
    });

    test('账号没开通下单', () async {
      mcp.tools.remove('taxi_create_order');
      await expectLater(make().order(quote), fails(ServiceErr.toolMissing, '这个滴滴账号没有开放「叫车」'));
    });
  });

  group('查单', () {
    test('状态对应，司机和车', () async {
      final d = make();
      for (final (code, phase) in const [
        (0, RidePhase.matching),
        (1, RidePhase.accepted),
        (2, RidePhase.arrived),
        (4, RidePhase.onTrip),
        (5, RidePhase.finished),
        (6, RidePhase.cancelled),
        (99, RidePhase.cancelled),
      ]) {
        mcp.tools['taxi_query_order'] = (a) => Structured({'statusCode': code});
        expect((await d.query('D-9'))!.phase, phase);
      }
      mcp.tools['taxi_query_order'] = (a) => const Structured({
        'statusCode': '1',
        'driver': {'name': '王师傅', 'phone': '13812345678', 'carModel': '黑·奥迪·A6', 'carPlate': '京A12345'},
        'map': {'distanceKm': '1.2', 'eta': '4.2 分钟'},
      });
      final o = (await d.query('D-9'))!;
      expect(
        (o.id, o.driver, o.phone, o.car, o.plate, o.km, o.etaMin),
        ('D-9', '王师傅', '13812345678', '黑·奥迪·A6', '京A12345', 1.2, 5),
      );
      expect(mcp.used.last.$2, {'order_id': 'D-9'});
    });

    test('没有进行中的单子给 null；给了单号还看不懂才算出错', () async {
      final d = make();
      for (final none in <Object>[
        const RpcErr(-32011, 'x'),
        const ToolErr('-32011 订单不存在'),
        '当前没有进行中的订单',
        const Structured({}),
      ]) {
        mcp.tools['taxi_query_order'] = (a) => none;
        expect(await d.query(), isNull, reason: '$none');
      }
      mcp.tools['taxi_query_order'] = (a) => const RpcErr(-32011, 'x');
      expect(await d.query('D-1'), isNull);
      mcp.tools['taxi_query_order'] = (a) => '看不懂的话';
      await expectLater(d.query('D-1'), fails(ServiceErr.upstream, '滴滴回的内容看不懂，过一会儿再试'));
    });
  });

  group('取消', () {
    test('成功、本来就取消了、取消不了、没回音', () async {
      final d = make();
      mcp.tools['taxi_cancel_order'] = (a) => const Structured({'success': true});
      await d.cancel('D-9', reason: '行程有变');
      await d.cancel('D-9');
      expect(
        [for (final u in mcp.used) u.$2],
        [
          {'order_id': 'D-9', 'reason': '行程有变'},
          {'order_id': 'D-9'},
        ],
      );
      mcp.tools['taxi_cancel_order'] = (a) => const RpcErr(-32040, 'x');
      await d.cancel('D-9');
      for (final no in <Object>[
        const RpcErr(-32041, 'x'),
        const Structured({'success': false}),
      ]) {
        mcp.tools['taxi_cancel_order'] = (a) => no;
        await expectLater(d.cancel('D-9'), fails(ServiceErr.conflict, '现在不能取消了', '-32041'));
      }
      for (final lost in const <Object>[Cut(), RpcErr(-32099, 'x'), ToolErr('系统繁忙')]) {
        mcp
          ..used.clear()
          ..tools['taxi_cancel_order'] = ((a) => lost);
        await expectLater(
          d.cancel('D-9'),
          fails(ServiceErr.upstream, '取消没确认，去滴滴看看这一单还在不在', anything, true),
          reason: '$lost',
        );
        expect(mcp.used.length, 1, reason: '取消不自动重发');
      }
    });
  });

  group('打开滴滴的链接', () {
    test('哪个字段都行，从返回里找；拨号短信这类不认', () async {
      final d = make();
      for (final (reply, want) in <(Object, String)>[
        (const Structured({'appLink': 'https://v.didi.cn/p/abc?x=1'}), 'https://v.didi.cn/p/abc?x=1'),
        (
          const Structured({
            'a': 1,
            'links': {'ios': 'onetravel://dispatch?x=1'},
          }),
          'onetravel://dispatch?x=1',
        ),
        ('点这里叫车：[打开滴滴](https://v.didi.cn/p/abc)。', 'https://v.didi.cn/p/abc'),
      ]) {
        mcp.tools['taxi_generate_ride_app_link'] = (a) => reply;
        expect('${await d.appLink(from, to)}', want);
      }
      for (final bad in <Object>['javascript://x', 'tel://110', '没有链接']) {
        mcp.tools['taxi_generate_ride_app_link'] = (a) => bad;
        await expectLater(d.appLink(from, to), fails(ServiceErr.upstream), reason: '$bad');
      }
    });

    test('车型按对方写的类型传', () async {
      mcp.tools['taxi_generate_ride_app_link'] = (a) => 'https://v.didi.cn/p/abc';
      await make().appLink(from, to, category: '1');
      expect(mcp.used.last.$2['product_category'], '1');
      mcp.schemas['taxi_generate_ride_app_link'] = {
        'type': 'object',
        'properties': {
          'product_category': {'type': 'array'},
        },
      };
      await make().appLink(from, to, category: '1');
      expect(mcp.used.last.$2['product_category'], ['1']);
    });
  });

  group('出错', () {
    test('Key 不对、太忙、官方列的每个错误码', () async {
      mcp.key = 'changed';
      final net = logs.net();
      final d = Didi(
        ServiceGate(ServiceId.didi, net, retryDelay: Duration.zero),
        didiClient(net, 'didi-key-hidden', base: s.url('/mcp-servers')),
      );
      await expectLater(d.query('1'), fails(ServiceErr.auth, '滴滴的 Key 不对或已失效'));
      mcp.key = 'didi-key-hidden';
      mcp.tools['taxi_query_order'] = (a) => const HttpErr(429);
      await expectLater(make().query('1'), fails(ServiceErr.rateLimit, '滴滴太忙，稍后再试'));
      expect(mcp.used.length, 2, reason: '太忙会自动再试一次');
      for (final e in didiCodes.entries) {
        if (e.key == -32011) continue;
        mcp.tools['taxi_query_order'] = (a) => RpcErr(e.key, 'x');
        await expectLater(make().query('1'), fails(e.value.kind, e.value.text, '${e.key}'));
      }
      mcp.tools['taxi_query_order'] = (a) => const RpcErr(-32099, 'x');
      await expectLater(make().query('1'), fails(ServiceErr.upstream, '滴滴没办成，过一会儿再试'));
    });
  });
}

import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/net.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

void main() {
  group('日志抹密', () {
    test('地址、请求头、正文里的密钥和手机号都抹掉', () {
      const bad = [
        'https://mcp.amap.com/mcp?key=abcdef123456&x=1',
        'https://mcp-gw.dingtalk.com/server/xx?key=dingsecret99',
        'Authorization: Bearer tok.en-value_1',
        'authorization=Bearer tok.en-value_1',
        '{"access_token":"tok.en-value_1","refresh_token": "ref-value-2"}',
        'api_key=plain123456',
        'apiKey: plain123456',
        'key 是 sk-ws-H.abcdefg123',
        'code=authcode999&state=1',
        'client_secret=cs-123456',
        '打给 13812345678 了',
        '+8613812345678',
      ];
      for (final s in bad) {
        final r = redact(s);
        for (final leak in [
          'abcdef123456',
          'dingsecret99',
          'tok.en-value_1',
          'ref-value-2',
          'plain123456',
          'sk-ws',
          'authcode999',
          'cs-123456',
          '138123',
        ]) {
          expect(r, isNot(contains(leak)), reason: s);
        }
      }
    });

    test('普通文字不动', () {
      const ok = 'bailian tools/list 200 123ms trace 1234567890123456 monkey=3';
      expect(redact(ok), ok);
    });
  });

  group('一次请求', () {
    late FakeServer s;
    late Logs logs;
    late Net net;
    setUp(() async {
      s = await FakeServer.start();
      logs = Logs(['topsecret']);
      net = logs.net();
    });

    Future<NetReply> get(String path, {Duration timeout = const Duration(seconds: 5), CancelToken? cancel}) =>
        net.send(ServiceId.amap, '试一下', 'GET', s.url(path), timeout: timeout, cancel: cancel);

    test('正常：状态、头、正文，日志里只有服务名、动作、状态码、耗时', () async {
      s.on('GET /a', (c, r) => r.json({'ok': 1}));
      final r = await get('/a?key=topsecret');
      expect(r.ok, isTrue);
      expect(r.json, {'ok': 1});
      expect(logs.lines.single, matches(r'^amap 试一下 200 \d+ms$'));
    });

    test('没有网、域名解析不了：手机连不上网', () {
      // 开了代理的电脑上，任何域名都解析得出来，所以直接喂系统给的异常。
      const cases = {
        SocketException(
          'Failed host lookup: \'x?key=topsecret\'',
          osError: OSError('nodename nor servname', 8),
        ): 'net:dns',
        SocketException('Connection failed', osError: OSError('Network is unreachable', 51)):
            'net:unreachable',
        SocketException('Connection failed', osError: OSError('No route to host', 113)): 'net:unreachable',
      };
      cases.forEach((e, code) {
        expect(netCode(e), code);
        final x = netFailure(ServiceId.amap, code, sent: false);
        expect((x.kind, x.userText, x.retriable), (ServiceErr.offline, '手机连不上网', true));
      });
      expect(netCode(const SocketException('Connection timed out')), 'net:timeout');
      expect(netCode(const HandshakeException('证书不对')), 'net:tls');
    });

    test('对方没开门：没回应，而且肯定没办成', () async {
      final port = await ServerSocket.bind(InternetAddress.loopbackIPv4, 0).then((x) async {
        final p = x.port;
        await x.close();
        return p;
      });
      try {
        await net.send(ServiceId.didi, 'x', 'GET', Uri.parse('http://127.0.0.1:$port/'));
        fail('应该失败');
      } on NetException catch (e) {
        expect(e.kind, ServiceErr.upstream);
        expect(e.code, 'net:refused');
        expect(e.userText, '滴滴没回应，过一会儿再试');
        expect(e.unsure, isFalse);
      }
    });

    test('超时：等头、等正文都算在内，而且标明对方可能收到了', () async {
      s.on('GET /slow', (c, r) => Future<void>.delayed(const Duration(seconds: 5)));
      s.on('GET /half', (c, r) async {
        r.write('abc');
        await r.flush();
        await Future<void>.delayed(const Duration(seconds: 5));
      });
      for (final p in ['/slow', '/half']) {
        final sw = Stopwatch()..start();
        try {
          await get(p, timeout: const Duration(milliseconds: 200));
          fail('应该超时');
        } on NetException catch (e) {
          expect(e.kind, ServiceErr.timeout, reason: p);
          expect(e.userText, '高德没回应，过一会儿再试');
          expect(e.unsure, isTrue);
          expect(e.retriable, isTrue);
        }
        expect(sw.elapsedMilliseconds, lessThan(1500));
      }
    });

    test('传到一半断了', () async {
      s.on('GET /cut', (c, r) => cutOff(r, 'half'));
      await expectLater(get('/cut'), fails(ServiceErr.upstream, '高德没回应，过一会儿再试', 'net:reset'));
    });

    test('取消：等头时、等正文时、还没开始', () async {
      s.on('GET /slow', (c, r) => Future<void>.delayed(const Duration(seconds: 5)));
      s.on('GET /half', (c, r) async {
        r.write('abc');
        await r.flush();
        await Future<void>.delayed(const Duration(seconds: 5));
      });
      for (final p in ['/slow', '/half']) {
        final t = CancelToken();
        Timer(const Duration(milliseconds: 100), t.cancel);
        final sw = Stopwatch()..start();
        await expectLater(get(p, cancel: t), fails(ServiceErr.cancelled));
        expect(sw.elapsedMilliseconds, lessThan(1500), reason: p);
      }
      final done = CancelToken()..cancel();
      final before = s.calls.length;
      await expectLater(get('/slow', cancel: done), fails(ServiceErr.cancelled));
      expect(s.calls.length, before);
    });

    test('WebSocket 握手被拒，状态码拿得到', () async {
      s.rejectSocket = 401;
      await expectLater(
        net.webSocket(ServiceId.bailian, 'ws', s.base.replace(scheme: 'ws', path: '/ws')),
        fails(ServiceErr.upstream, anything, 'http:401'),
      );
    });
  });

  group('事件流', () {
    Future<List<(String, String)>> parse(List<int> bytes, [int size = 3]) => parseSse(
      Stream.fromIterable([
        for (var i = 0; i < bytes.length; i += size)
          bytes.sublist(i, i + size > bytes.length ? bytes.length : i + size),
      ]),
    ).map((e) => (e.event, e.data)).toList();

    test('冒号后有没有空格都认，多行合并，注释跳过，汉字被切断也不乱', () async {
      final got = await parse(
        utf8.encode(': 心跳\n\nevent: a\ndata: 你好\ndata:世界\nid: 1\n\ndata:{"x":1}\r\n\r\ndata: 没有空行收尾'),
      );
      expect(got, [('a', '你好\n世界'), ('', '{"x":1}'), ('', '没有空行收尾')]);
    });

    test('等到第一个就放掉连接', () async {
      var cancelled = false;
      final c = StreamController<int>(onCancel: () => cancelled = true);
      final f = firstOf(c.stream, (i) => i > 2 ? 'ok$i' : null, const Duration(seconds: 2));
      for (var i = 0; i < 5; i++) {
        c.add(i);
      }
      expect(await f, 'ok3');
      expect(cancelled, isTrue);
    });

    test('等不到：结束给空，超时抛出并放掉连接', () async {
      expect(await firstOf(const Stream<int>.empty(), (i) => 'x', const Duration(seconds: 1)), isNull);
      var cancelled = false;
      final c = StreamController<int>(onCancel: () => cancelled = true);
      await expectLater(
        firstOf(c.stream, (i) => 'x', const Duration(milliseconds: 50)),
        throwsA(isA<TimeoutException>()),
      );
      expect(cancelled, isTrue);
    });
  });

  group('调用外壳', () {
    late List<ServiceException?> results;
    late int uses;
    late ServiceGate gate;
    setUp(() {
      results = [];
      uses = 0;
      gate = ServiceGate(
        ServiceId.didi,
        Net(),
        onUse: () => uses++,
        onResult: results.add,
        retryDelay: Duration.zero,
      );
    });
    final slow = netFailure(ServiceId.didi, 'net:timeout', sent: true);

    test('查询：能重试的只重试一次', () async {
      var n = 0;
      expect(await gate.query(() async => n++ == 0 ? throw slow : 'ok'), 'ok');
      expect(uses, 2);
      expect(results.map((e) => e?.kind), [ServiceErr.timeout, null]);
      n = 0;
      await expectLater(
        gate.query<void>(() async {
          n++;
          throw slow;
        }),
        fails(ServiceErr.timeout),
      );
      expect(n, 2);
    });

    test('查询：不能重试的不重试，取消了也不重试', () async {
      var n = 0;
      Future<void> bad() async {
        n++;
        throw const ServiceException(ServiceId.didi, ServiceErr.auth, 'x');
      }

      await expectLater(gate.query(bad), fails(ServiceErr.auth));
      expect(n, 1);
      n = 0;
      final t = CancelToken();
      await expectLater(
        gate.query<void>(() async {
          n++;
          t.cancel();
          throw slow;
        }, cancel: t),
        fails(ServiceErr.timeout),
      );
      expect(n, 1);
    });

    test('写操作：不重试；发出去以后才出的错标「可能办了」，没发出去的不标', () async {
      var n = 0;
      await expectLater(
        gate.write<void>(() async {
          n++;
          throw slow;
        }, unsureText: '不知道办没办成'),
        fails(ServiceErr.timeout, '不知道办没办成', 'net:timeout', true),
      );
      expect(n, 1);
      await expectLater(
        gate.write<void>(() async => throw netFailure(ServiceId.didi, 'net:dns', sent: false)),
        fails(ServiceErr.offline, '手机连不上网', 'net:dns', false),
      );
    });

    test('一路往外给的：出错以后流还会正常结束，不能把出错当成又好了', () async {
      final seen = <Object>[];
      final done = Completer<void>();
      gate
          .stream(() => Stream.fromFuture(Future<String>.error(slow)))
          .listen(seen.add, onError: seen.add, onDone: done.complete);
      await done.future;
      expect(seen, [slow]);
      expect(results, [slow]);
      expect(await gate.stream(() => Stream.value('字')).toList(), ['字']);
      expect((results.last, uses), (null, 2));
    });

    test('对方改了格式：说看不懂，不把原文抛出来', () async {
      await expectLater(
        gate.query<void>(() async => throw const FormatException('用户的内容')),
        throwsA(
          isA<ServiceException>()
              .having((e) => e.userText, 'userText', '滴滴回的内容看不懂，过一会儿再试')
              .having((e) => '$e', '原文', isNot(contains('用户的内容'))),
        ),
      );
    });
  });
}

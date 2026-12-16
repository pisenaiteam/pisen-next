/// 真的 HttpWire，对着本机起的一个小服务器。要用真套接字，所以不在假时钟里跑，等的时间都调得很短。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:pn_brain/src/account/wire.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;
import 'package:test/test.dart';

Matcher fails(WireErr why, {Object? sent}) =>
    throwsA(isA<WireFail>().having((e) => e.why, 'why', why).having((e) => e.sent, 'sent', sent ?? anything));

void main() {
  late HttpServer server;
  late HttpWire wire;
  late Uri at;
  late Future<void> Function(HttpRequest r) reply;

  setUp(() async {
    server = await HttpServer.bind(InternetAddress.loopbackIPv4, 0);
    server.listen((r) => unawaited(reply(r).catchError((Object _) {})));
    wire = HttpWire();
    at = Uri.parse('http://127.0.0.1:${server.port}/api/x');
  });
  tearDown(() async {
    wire.close();
    await server.close(force: true);
  });

  test('方法、头、内容原样送到，应答原样收回来；不是 2xx 也照收', () async {
    late String got;
    reply = (r) async {
      got =
          '${r.method} ${r.uri} ${r.headers.value('authorization')} ${r.contentLength} ${await utf8.decodeStream(r)}';
      r.response
        ..statusCode = 409
        ..write('{"code":"x"}');
      await r.response.close();
    };
    final b = utf8.encode('{"名":1}');
    final r = await wire.send(
      'DELETE',
      at.replace(query: 'a=1'),
      headers: {'authorization': 'Bearer t'},
      body: b,
    );
    expect((r.status, utf8.decode(r.body)), (409, '{"code":"x"}'));
    expect(got, 'DELETE /api/x?a=1 Bearer t ${b.length} {"名":1}');
  });

  test('跳转不跟，只把地址带回来', () async {
    var n = 0;
    reply = (r) async {
      n++;
      r.response
        ..statusCode = 302
        ..headers.set('location', '/other');
      await r.response.close();
    };
    final r = await wire.send('GET', at);
    expect((r.status, r.location, n), (302, '/other', 1));
  });

  test('服务器没开：没发出去', () async {
    final dead = at;
    await server.close(force: true);
    await expectLater(wire.send('POST', dead, body: Uint8List(2)), fails(WireErr.broken, sent: false));
    server = await HttpServer.bind(InternetAddress.loopbackIPv4, 0);
  });

  test('系统的异常分得清：没网、没回应、加密没建起来、断了', () {
    SocketException os(int n) => SocketException('failed', osError: OSError('x', n));
    for (final (Object e, WireErr want) in [
      (const SocketException("Failed host lookup: 'a.test'"), WireErr.offline),
      (os(51), WireErr.offline),
      (os(101), WireErr.offline),
      (os(61), WireErr.broken),
      (os(111), WireErr.broken),
      (const SocketException('HTTP connection timed out after 0:00:10.000000'), WireErr.silent),
      (const HandshakeException('CERTIFICATE_VERIFY_FAILED'), WireErr.tls),
      (const HttpException('Connection closed before full header was received'), WireErr.broken),
      (StateError('x'), WireErr.broken),
    ]) {
      expect(wireErrOf(e), want, reason: '$e');
    }
  });

  test('一直不回：到时间就算没回应，请求算发出去了', () async {
    reply = (r) => Completer<void>().future;
    await expectLater(
      wire.send('GET', at, idle: const Duration(milliseconds: 150)),
      fails(WireErr.silent, sent: true),
    );
  });

  test('回到一半断了', () async {
    reply = (r) async {
      final s = await r.response.detachSocket(writeHeaders: false);
      s.write('HTTP/1.1 200 OK\r\ncontent-length: 1000\r\n\r\nabc');
      await s.flush();
      s.destroy();
    };
    await expectLater(wire.send('GET', at), fails(WireErr.broken, sent: true));
  });

  test('一片一片来：只要没停就不算超时，进度一路报', () async {
    reply = (r) async {
      r.response
        ..contentLength = 500
        ..bufferOutput = false;
      for (var i = 0; i < 5; i++) {
        r.response.add(Uint8List(100));
        await r.response.flush();
        await Future<void>.delayed(const Duration(milliseconds: 60));
      }
      await r.response.close();
    };
    final got = <(int, int)>[];
    final r = await wire.send(
      'GET',
      at,
      idle: const Duration(milliseconds: 200),
      onProgress: (n, all) => got.add((n, all)),
    );
    expect(r.body, hasLength(500));
    expect(got.last, (500, 500));
    expect(got.length, greaterThan(1));
  });

  test('说自己太大的不收；不说大小、越收越多的，到上限就停', () async {
    reply = (r) async {
      r.response.contentLength = 5000;
      r.response.add(Uint8List(5000));
      await r.response.close();
    };
    await expectLater(wire.send('GET', at, max: 4000), fails(WireErr.tooBig));
    // 从不说有多大、一直往外倒的：收够了就该断开，不许把用户的流量跑完
    final raw = await ServerSocket.bind(InternetAddress.loopbackIPv4, 0);
    final cut = Completer<int>();
    raw.listen((c) async {
      var sent = 0;
      c.listen((_) {}, onError: (Object _) {}, onDone: () => cut.isCompleted ? null : cut.complete(sent));
      try {
        c.write('HTTP/1.1 200 OK\r\n\r\n');
        while (sent < 200 << 20 && !cut.isCompleted) {
          c.add(Uint8List(64 << 10));
          await c.flush();
          sent += 64 << 10;
        }
      } on Object {
        if (!cut.isCompleted) cut.complete(sent);
      }
    });
    await expectLater(
      wire.send('GET', Uri.parse('http://127.0.0.1:${raw.port}/'), max: 1 << 20),
      fails(WireErr.tooBig, sent: true),
    );
    expect(await cut.future.timeout(const Duration(seconds: 5)), lessThan(100 << 20));
    await raw.close();
  });

  test('收到一半不要了，连接真的断开：没动静、用户取消、一看就太大，对方马上知道', () async {
    const half = 'HTTP/1.1 200 OK\r\ncontent-length: 900\r\n\r\nabc';
    for (final (WireErr why, int max, int? stopAt) in [
      (WireErr.silent, 1000, null),
      (WireErr.cancelled, 1000, 100),
      (WireErr.tooBig, 800, null),
    ]) {
      final raw = await ServerSocket.bind(InternetAddress.loopbackIPv4, 0);
      final dropped = Completer<void>();
      void gone() => dropped.isCompleted ? null : dropped.complete();
      // 问了才答，答一半就不动了
      raw.listen((c) => c.listen((_) => c.write(half), onError: (Object _) => gone(), onDone: gone));
      final stop = CancelToken();
      if (stopAt != null) Timer(Duration(milliseconds: stopAt), stop.cancel);
      await expectLater(
        wire.send(
          'GET',
          Uri.parse('http://127.0.0.1:${raw.port}/'),
          max: max,
          idle: const Duration(milliseconds: 250),
          cancel: stop,
        ),
        fails(why, sent: true),
      );
      await dropped.future.timeout(const Duration(seconds: 2), onTimeout: () => fail('${why.name}：连接还挂着'));
      await raw.close();
    }
  });

  test('取消：没发出去、发出去以后都能停', () async {
    final gone = CancelToken()..cancel();
    await expectLater(wire.send('GET', at, cancel: gone), fails(WireErr.cancelled, sent: false));
    reply = (r) => Completer<void>().future;
    final stop = CancelToken();
    Timer(const Duration(milliseconds: 50), stop.cancel);
    await expectLater(wire.send('GET', at, cancel: stop), fails(WireErr.cancelled, sent: true));
  });

  test('证书不对：是加密没建起来，不是没网', () async {
    final s = await ServerSocket.bind(InternetAddress.loopbackIPv4, 0);
    s.listen((c) {
      c
        ..write('HTTP/1.1 200 OK\r\n\r\n')
        ..close();
    });
    await expectLater(
      wire.send('GET', Uri.parse('https://127.0.0.1:${s.port}/')),
      fails(WireErr.tls, sent: false),
    );
    await s.close();
  });

  test('关掉以后还能再用：模块停了又起', () async {
    reply = (r) => r.response.close();
    expect((await wire.send('GET', at)).status, 200);
    wire.close();
    expect((await wire.send('GET', at)).status, 200);
  });

  test('出错时说的话里没有地址', () {
    expect('${const WireFail(WireErr.broken, sent: true)}', 'WireFail(broken sent)');
  });
}

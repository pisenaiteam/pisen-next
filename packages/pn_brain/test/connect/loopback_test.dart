import 'dart:io';

import 'package:pn_brain/src/connect/loopback.dart';
import 'package:test/test.dart';

import 'kit.dart';

void main() {
  late Loopback back;
  setUp(() async => back = await Loopback.open());
  tearDown(() => back.close());

  test('只听本机，路径猜不到', () async {
    expect(back.uri.host, '127.0.0.1');
    expect(back.uri.port, greaterThan(1023));
    expect(back.uri.path, matches(RegExp(r'^/[0-9a-f]{32}$')));
    final other = await Loopback.open();
    expect(other.uri.path, isNot(back.uri.path));
    await other.close();
  });

  test('收到授权码：302 跳去 App，参数原样带上', () async {
    const q = 'code=a%2Bb%2Fc%3D%3D&state=S-_~1&scope=x+y';
    final r = await knock(back.uri.replace(query: q));
    expect(r.status, HttpStatus.found);
    expect(r.location, 'pisennext://oauth?$q');
    final app = Uri.parse(r.location!);
    expect(app.queryParameters, {'code': 'a+b/c==', 'state': 'S-_~1', 'scope': 'x y'});
    expect(r.cache, 'no-store');
  });

  test('用户点了不同意，也原样带回去', () async {
    final r = await knock(back.uri.replace(query: 'error=access_denied&state=s'));
    expect(r.location, 'pisennext://oauth?error=access_denied&state=s');
  });

  test('浏览器不肯自己跳时，页面上有一个能点的；里面的字转了义', () async {
    final r = await knock(back.uri.replace(query: 'state="><script>alert(1)</script>&code=1'));
    expect(r.body, contains('点这里回到 PISEN Next'));
    expect(r.body, isNot(contains('<script>')));
    expect(r.location, isNot(contains('<')));
    // 「&」不转义，浏览器可能把后面几个字母认成别的符号。
    final page = await knock(back.uri.replace(query: 'code=1&state=s'));
    expect(page.body, contains('oauth?code=1&amp;state=s"'));
  });

  test('别的路径、别的方法：一概 404，不跳', () async {
    for (final r in [
      await knock(back.uri.replace(path: '/')),
      await knock(back.uri.replace(path: '/favicon.ico')),
      await knock(back.uri.replace(path: '${back.uri.path}/x', query: 'code=1')),
      await knock(back.uri.replace(query: 'code=1'), method: 'POST'),
    ]) {
      expect(r.status, HttpStatus.notFound);
      expect(r.location, isNull);
    }
  });

  test('关掉以后连不上', () async {
    await back.close();
    await expectLater(knock(back.uri), throwsA(isA<SocketException>()));
  });
}

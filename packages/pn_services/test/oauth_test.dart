import 'dart:async';

import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/mcp.dart';
import 'package:pn_services/src/net.dart';
import 'package:pn_services/src/oauth.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

final back = Uri.parse('pisennext://oauth');

void main() {
  late FakeServer s;
  late FakeOAuth server;
  late FakeMcp mcp;
  late Logs logs;
  late DateTime now;
  late OAuth oauth;

  Future<void> boot({
    List<String> authMethods = const ['client_secret_post'],
    String wellKnown = 'oauth-authorization-server',
  }) async {
    s = await FakeServer.start();
    server = FakeOAuth(s, authMethods: authMethods, wellKnown: wellKnown);
    mcp = FakeMcp(s, path: '/oauth/server/calendar')..tools['echo'] = ((a) => {'ok': 1});
    server.protect(mcp);
    logs = Logs(['csecret-hidden', 'the-code-hidden', 'at-hidden', 'rt-hidden']);
    now = DateTime(2026, 12, 16, 9);
    oauth = OAuth(ServiceId.dingtalk, logs.net(), now: () => now);
  }

  setUp(boot);

  Future<OAuthGrant> connect({OpenAuthPage? open, OAuthGrant? like, String? scope}) => oauth.authorize(
    resource: mcp.url,
    redirect: back,
    open: open ?? server.approve,
    like: like,
    scope: scope,
  );

  (McpClient, OAuthSession, List<OAuthGrant>) use(OAuthGrant g) {
    final saved = <OAuthGrant>[];
    final session = OAuthSession(oauth, g, save: (g) async => saved.add(g));
    final c = McpClient(
      ServiceId.dingtalk,
      logs.net(),
      mcp.url,
      allow: {'echo': '回声'},
      auth: session.headers,
    );
    return (c, session, saved);
  }

  test('整套流程：发现、注册、授权页、换令牌、调工具', () async {
    late Uri page;
    final g = await connect(
      open: (p) {
        page = p;
        return server.approve(p);
      },
    );
    expect(page.path, '/oauth/authorize');
    final q = page.queryParameters;
    expect(q['client_id'], 'cid-1');
    expect(q['scope'], 'user');
    expect(q['redirect_uri'], 'pisennext://oauth');
    expect(q['state']!.length, greaterThanOrEqualTo(40));
    expect(server.registered.single, {
      'client_name': 'PISEN Next',
      'redirect_uris': ['pisennext://oauth'],
      'grant_types': ['authorization_code', 'refresh_token'],
      'response_types': ['code'],
      'token_endpoint_auth_method': 'client_secret_post',
      'scope': 'user',
    });
    expect(g.expiresAt, now.add(const Duration(hours: 2)));
    final (c, _, _) = use(g);
    await c.call('echo', {});
  });

  test('途牛那种：说明放在 openid-configuration，不要密钥，权限由我们指定', () async {
    await boot(authMethods: const ['none'], wellKnown: 'openid-configuration');
    final g = await connect(scope: 'capability:invoke offline_access');
    expect(g.authMethod, 'none');
    expect(g.scope, 'capability:invoke offline_access');
    expect(s.to('POST /oauth/token').single.form.containsKey('client_secret'), isFalse);
  });

  test('密钥放在请求头里的那种', () async {
    await boot(authMethods: const ['client_secret_basic']);
    await connect();
    final t = s.to('POST /oauth/token').single;
    expect(t.headers['authorization'], startsWith('Basic '));
    expect(t.form.containsKey('client_secret'), isFalse);
  });

  test('一家的第二个地址：注册信息接着用，不再注册', () async {
    final a = await connect();
    final b = await connect(like: a);
    expect(server.registered.length, 1);
    expect(b.clientId, a.clientId);
  });

  test('存盘再读出来一样', () async {
    final g = await connect();
    expect(OAuthGrant.fromJson(g.toJson())!.toJson(), g.toJson());
    expect(OAuthGrant.fromJson('坏的'), isNull);
    expect(OAuthGrant.fromJson(<String, dynamic>{}), isNull);
  });

  group('用户没走完', () {
    test('回跳的 state 对不上', () async {
      await expectLater(
        connect(open: (p) async => Uri.parse('pisennext://oauth?code=x&state=别人的')),
        fails(ServiceErr.auth, anything, 'state'),
      );
      expect(s.to('POST /oauth/token'), isEmpty);
    });

    test('点了拒绝、关了浏览器、没带回授权码', () async {
      Future<Uri> reply(Uri p, Map<String, String> q) async =>
          back.replace(queryParameters: {...q, 'state': p.queryParameters['state']!});
      await expectLater(
        connect(open: (p) => reply(p, {'error': 'access_denied'})),
        fails(ServiceErr.denied, '你没有同意授权，要用时再连一次'),
      );
      await expectLater(connect(open: (p) => reply(p, {})), fails(ServiceErr.auth, '授权没有完成，重新连接一次'));
      await expectLater(connect(open: (p) async => null), fails(ServiceErr.cancelled, '没有连上，要用时再连一次'));
      await expectLater(
        connect(open: (p) async => throw StateError('$p')),
        fails(ServiceErr.unknown, '授权页面没打开，再试一次', 'browser:StateError'),
      );
    });
  });

  group('对方的授权服务有问题', () {
    test('不支持 S256、没有自动注册、地址不加密、找不到说明', () async {
      Map<String, dynamic> meta(Map<String, dynamic> more) => {
        'authorization_endpoint': '${s.url('/oauth/authorize')}',
        'token_endpoint': '${s.url('/oauth/token')}',
        ...more,
      };
      void as(Map<String, dynamic> m) =>
          s.on('GET /.well-known/oauth-authorization-server', (c, r) => r.json(m));
      as(
        meta({
          'code_challenge_methods_supported': ['plain'],
        }),
      );
      await expectLater(connect(), fails(ServiceErr.unsupported, anything, 'pkce'));
      as(meta({}));
      await expectLater(connect(), fails(ServiceErr.unsupported, anything, 'no_registration'));
      as(meta({'token_endpoint': 'http://example.com/token'}));
      await expectLater(connect(), fails(ServiceErr.unsupported, anything, 'not_https'));
      as({});
      await expectLater(connect(), fails(ServiceErr.upstream, anything, 'discovery'));
      as(meta({'registration_endpoint': '${s.url('/oauth/register')}'}));
      s.on('POST /oauth/register', (c, r) => r.json({'error': 'invalid_redirect_uri'}, 400));
      await expectLater(connect(), fails(ServiceErr.denied, anything, 'register:invalid_redirect_uri'));
    });
  });

  test('对方给的地址不成样子：当没给，找不到就直说', () async {
    const about = 'GET /.well-known/oauth-authorization-server';
    final known = s.handler(about), door = s.handler('POST ${mcp.path}');
    s.on(about, (c, r) {
      r.json({'authorization_endpoint': '${s.url('/oauth/authorize')}', 'token_endpoint': 'https://[bad'});
    });
    await expectLater(connect(), fails(ServiceErr.upstream, '钉钉的授权服务找不到，过一会儿再试', 'discovery'));
    s
      ..on(about, known)
      ..on('POST ${mcp.path}', (c, r) {
        if (c.headers.containsKey('authorization')) return door(c, r);
        r.statusCode = 401;
        r.headers.set('www-authenticate', 'Bearer resource_metadata="https://[bad"');
      });
    final (c, _, _) = use(await connect());
    await c.call('echo', {});
  });

  group('令牌过期', () {
    test('快到期先刷新，存好新的再用；刷新令牌换新的', () async {
      final (c, session, saved) = use(await connect());
      await c.call('echo', {});
      now = now.add(const Duration(hours: 2));
      await c.call('echo', {});
      expect(server.refreshes, ['rt-hidden-1']);
      expect(saved.single.refresh, 'rt-hidden-2');
      expect(session.grant.access, 'at-hidden-2');
    });

    test('对方提前作废了：收到 401 刷新一次再发', () async {
      final (c, _, saved) = use(await connect());
      await c.call('echo', {});
      mcp.bearer = '已经换了';
      await c.call('echo', {});
      expect(server.refreshes.length, 1);
      expect(saved.length, 1);
    });

    test('一堆请求同时发现过期，只刷新一次', () async {
      final (c, _, _) = use(await connect());
      await c.call('echo', {});
      server.delay = const Duration(milliseconds: 80);
      mcp.bearer = '已经换了';
      await Future.wait([
        for (var i = 0; i < 8; i++) c.call('echo', {'i': i}),
      ]);
      expect(server.refreshes.length, 1);
    });

    test('晚到的 401 拿的是旧令牌，不再多刷新一次', () async {
      final (_, session, _) = use(await connect());
      final old = await session.token();
      final fresh = await session.token(rejected: old);
      expect(fresh, isNot(old));
      expect(await session.token(rejected: old), fresh);
      expect(server.refreshes.length, 1);
    });

    test('刷新令牌也作废了：要重新连接，本机的令牌清掉，之后不再去试', () async {
      final (c, session, saved) = use(await connect());
      await c.call('echo', {});
      server.failNext = (400, {'error': 'invalid_grant'});
      mcp.bearer = '已经换了';
      await expectLater(c.call('echo', {}), fails(ServiceErr.auth, '钉钉授权过期了，点一下重新连接', 'invalid_grant'));
      expect(saved.single.access, isEmpty);
      final n = s.calls.length;
      await expectLater(session.token(), fails(ServiceErr.auth, '钉钉授权过期了，点一下重新连接'));
      expect(s.calls.length, n);
    });

    test('刷新时对方出错或没网：授权还在，下次再刷', () async {
      final (c, session, saved) = use(await connect());
      await c.call('echo', {});
      server.failNext = (503, {});
      mcp.bearer = '已经换了';
      await expectLater(c.call('echo', {}), fails(ServiceErr.upstream));
      expect(saved, isEmpty);
      expect(session.grant.refresh, isNotEmpty);
      await c.call('echo', {});
    });

    test('对方没给刷新令牌：到期就要重新连接', () async {
      final g = (await connect()).withTokens('at-hidden-1', '', now.add(const Duration(minutes: 5)));
      final (_, session, _) = use(g);
      expect(await session.token(), 'at-hidden-1');
      now = now.add(const Duration(minutes: 5));
      await expectLater(session.token(), fails(ServiceErr.auth, '钉钉授权过期了，点一下重新连接'));
    });
  });

  test('作废令牌的地址不加密：不用它，授权照常', () async {
    final known = s.handler('GET /.well-known/oauth-authorization-server');
    s.on('GET /.well-known/oauth-authorization-server', (c, r) {
      r.json({
        'authorization_endpoint': '${s.url('/oauth/authorize')}',
        'token_endpoint': '${s.url('/oauth/token')}',
        'registration_endpoint': '${s.url('/oauth/register')}',
        'revocation_endpoint': 'http://example.com/revoke',
        'token_endpoint_auth_methods_supported': ['client_secret_post'],
      });
    });
    expect((await connect()).revokeUrl, isNull);
    s.on('GET /.well-known/oauth-authorization-server', known);
    expect((await connect()).revokeUrl, s.url('/oauth/revoke'));
  });

  test('断开时让对方作废；对方不理也没事', () async {
    final g = await connect();
    await oauth.revoke(g);
    expect(server.revoked, ['rt-hidden-1']);
    s.on('POST /oauth/revoke', (c, r) => cutOff(r));
    await oauth.revoke(g);
    expect(netFailure(ServiceId.dingtalk, 'net:reset', sent: true).retriable, isTrue);
  });
}

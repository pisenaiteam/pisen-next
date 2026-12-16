/// OAuth 2.1 授权：自动发现、自动注册、PKCE、刷新、撤销。只做协议，
/// 打开浏览器和接回跳由调用方给函数。钉钉和途牛用它。
///
/// 依据：RFC 9728（资源说明）、RFC 8414（授权服务器说明）、RFC 7591（自动注册）、
/// RFC 7636（PKCE）、RFC 8707（resource 参数）、RFC 7009（撤销），以及 MCP 2025-11-25 的授权一节。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart' show randomBytes, sha256;

import 'api.dart';
import 'net.dart';

/// 打开 [page]，等用户在浏览器里点完，返回浏览器跳回来的完整地址。用户中途关掉返回 null。
typedef OpenAuthPage = Future<Uri?> Function(Uri page);

/// 一份授权：在哪换令牌、我们是谁、令牌。整份存进 SecretVault。
class OAuthGrant {
  const OAuthGrant({
    required this.resource,
    required this.tokenUrl,
    this.revokeUrl,
    required this.redirect,
    required this.clientId,
    this.clientSecret = '',
    this.authMethod = 'none',
    this.scope = '',
    this.access = '',
    this.refresh = '',
    this.expiresAt,
  });
  final String resource;
  final Uri tokenUrl;
  final Uri? revokeUrl;
  final Uri redirect;
  final String clientId;
  final String clientSecret;

  /// 'none' 'client_secret_post' 'client_secret_basic'
  final String authMethod;
  final String scope;
  final String access;
  final String refresh;
  final DateTime? expiresAt;

  OAuthGrant withTokens(String access, String refresh, DateTime? expiresAt) => OAuthGrant(
    resource: resource,
    tokenUrl: tokenUrl,
    revokeUrl: revokeUrl,
    redirect: redirect,
    clientId: clientId,
    clientSecret: clientSecret,
    authMethod: authMethod,
    scope: scope,
    access: access,
    refresh: refresh,
    expiresAt: expiresAt,
  );

  Map<String, dynamic> toJson() => {
    'resource': resource,
    'token_url': '$tokenUrl',
    if (revokeUrl != null) 'revoke_url': '$revokeUrl',
    'redirect': '$redirect',
    'client_id': clientId,
    'client_secret': clientSecret,
    'auth_method': authMethod,
    'scope': scope,
    'access': access,
    'refresh': refresh,
    if (expiresAt != null) 'expires_at': expiresAt!.millisecondsSinceEpoch,
  };

  static OAuthGrant? fromJson(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    String s(String k) => j[k] is String ? j[k] as String : '';
    if (s('token_url').isEmpty || s('client_id').isEmpty) return null;
    final at = j['expires_at'];
    return OAuthGrant(
      resource: s('resource'),
      tokenUrl: Uri.parse(s('token_url')),
      revokeUrl: s('revoke_url').isEmpty ? null : Uri.parse(s('revoke_url')),
      redirect: Uri.parse(s('redirect')),
      clientId: s('client_id'),
      clientSecret: s('client_secret'),
      authMethod: s('auth_method'),
      scope: s('scope'),
      access: s('access'),
      refresh: s('refresh'),
      expiresAt: at is int ? DateTime.fromMillisecondsSinceEpoch(at) : null,
    );
  }
}

/// 授权没了，要用户重新连接。
ServiceException reauth(ServiceId id, {String? code}) =>
    ServiceException(id, ServiceErr.auth, '${serviceName(id)}授权过期了，点一下重新连接', code: code, next: 'reauth');

class OAuth {
  OAuth(this.id, this.net, {this.clientName = 'PISEN Next', DateTime Function()? now})
    : _now = now ?? DateTime.now;

  final ServiceId id;
  final Net net;

  /// 授权页上给用户看的名字。
  final String clientName;
  final DateTime Function() _now;

  /// 走一遍授权。[like] 是同一家已有的授权，注册信息能用就不再注册一次。
  Future<OAuthGrant> authorize({
    required Uri resource,
    required Uri redirect,
    required OpenAuthPage open,
    String? scope,
    OAuthGrant? like,
  }) async {
    final server = await _discover(resource);
    final wanted = scope ?? server.scope;
    final reuse = like != null && like.tokenUrl == server.token && like.redirect == redirect;
    final client = reuse ? like : await _register(server, redirect, wanted);

    final state = _random(), verifier = _random();
    final page = server.authorize.replace(
      queryParameters: {
        ...server.authorize.queryParameters,
        'response_type': 'code',
        'client_id': client.clientId,
        'redirect_uri': '$redirect',
        if (wanted.isNotEmpty) 'scope': wanted,
        'state': state,
        'code_challenge': _b64(sha256(ascii.encode(verifier))),
        'code_challenge_method': 'S256',
        'resource': server.resource,
      },
    );
    final Uri? back;
    try {
      back = await open(page);
    } catch (e) {
      // 打开浏览器是手机的事，它抛什么都有可能，只记类型。
      throw ServiceException(
        id,
        ServiceErr.unknown,
        '授权页面没打开，再试一次',
        code: 'browser:${e.runtimeType}',
        next: 'retry',
      );
    }
    if (back == null) throw ServiceException(id, ServiceErr.cancelled, '没有连上，要用时再连一次', code: 'closed');
    final q = back.queryParameters;
    // 先对 state 再看别的：对不上说明这次回跳不是我们发起的。
    if (q['state'] != state) {
      throw ServiceException(id, ServiceErr.auth, '这次授权对不上，重新连接一次', code: 'state', next: 'reauth');
    }
    if (q['error'] == 'access_denied') {
      throw ServiceException(id, ServiceErr.denied, '你没有同意授权，要用时再连一次', code: 'access_denied', next: 'reauth');
    }
    final code = q['code'];
    if (code == null || code.isEmpty) {
      throw ServiceException(
        id,
        ServiceErr.auth,
        '授权没有完成，重新连接一次',
        code: q['error'] ?? 'no_code',
        next: 'reauth',
      );
    }
    final grant = OAuthGrant(
      resource: server.resource,
      tokenUrl: server.token,
      revokeUrl: server.revoke,
      redirect: redirect,
      clientId: client.clientId,
      clientSecret: client.clientSecret,
      authMethod: client.authMethod,
      scope: wanted,
    );
    return _tokens(grant, {
      'grant_type': 'authorization_code',
      'code': code,
      'redirect_uri': '$redirect',
      'code_verifier': verifier,
      'resource': server.resource,
    });
  }

  Future<OAuthGrant> refresh(OAuthGrant g) =>
      _tokens(g, {'grant_type': 'refresh_token', 'refresh_token': g.refresh, 'resource': g.resource});

  /// 断开时顺手让对方作废令牌。作废不了也照样在本机删掉。
  Future<void> revoke(OAuthGrant g) async {
    final url = g.revokeUrl, token = g.refresh.isNotEmpty ? g.refresh : g.access;
    if (url == null || token.isEmpty) return;
    try {
      await _form(url, g, {'token': token}, 'oauth/revoke');
    } on ServiceException {
      // 日志里已经有了。
    }
  }

  Future<OAuthGrant> _tokens(OAuthGrant g, Map<String, String> form) async {
    final r = await _form(g.tokenUrl, g, form, 'oauth/token');
    final j = r.json ?? const {};
    if (!r.ok) {
      if (r.status == 429 || r.status >= 500) throw netFailure(id, 'http:${r.status}', sent: true);
      // 刷新令牌作废、注册信息被清掉，都只能重新授权。
      throw reauth(id, code: j['error'] is String ? j['error'] as String : 'http:${r.status}');
    }
    final access = j['access_token'], refresh = j['refresh_token'];
    if (access is! String || access.isEmpty) throw reauth(id, code: 'no_token');
    final sec = int.tryParse('${j['expires_in']}');
    return g.withTokens(
      access,
      // 有的服务刷新时不给新的刷新令牌，旧的接着用。
      refresh is String && refresh.isNotEmpty ? refresh : g.refresh,
      sec == null ? null : _now().add(Duration(seconds: sec)),
    );
  }

  Future<NetReply> _form(Uri url, OAuthGrant g, Map<String, String> form, String what) {
    final basic = g.authMethod == 'client_secret_basic';
    final body = {
      ...form,
      if (!basic) 'client_id': g.clientId,
      if (g.authMethod == 'client_secret_post') 'client_secret': g.clientSecret,
    };
    return net.send(
      id,
      what,
      'POST',
      url,
      headers: {
        'content-type': 'application/x-www-form-urlencoded',
        'accept': 'application/json',
        if (basic)
          'authorization':
              'Basic ${base64.encode(utf8.encode('${Uri.encodeQueryComponent(g.clientId)}:${Uri.encodeQueryComponent(g.clientSecret)}'))}',
      },
      body: utf8.encode(Uri(queryParameters: body).query),
      timeout: const Duration(seconds: 15),
    );
  }

  /* ---------------- 发现和注册 ---------------- */

  Future<_Server> _discover(Uri resource) async {
    // 不带令牌敲一下门，对方会在 401 里说授权说明放在哪。
    final knock = await net.send(
      id,
      'oauth/knock',
      'POST',
      resource,
      headers: const {'content-type': 'application/json', 'accept': 'application/json, text/event-stream'},
      body: utf8.encode(
        jsonEncode({
          'jsonrpc': '2.0',
          'id': 1,
          'method': 'initialize',
          'params': {
            'protocolVersion': '2025-06-18',
            'capabilities': <String, dynamic>{},
            'clientInfo': {'name': 'pisen-next', 'version': '1.0'},
          },
        }),
      ),
    );
    final challenge = knock.headers['www-authenticate'] ?? '';
    String? param(String k) => RegExp('$k="([^"]*)"').firstMatch(challenge)?.group(1);

    final said = param('resource_metadata');
    final path = resource.path == '/' ? '' : resource.path;
    Map<String, dynamic>? meta;
    for (final u in [
      if (said != null) ?Uri.tryParse(said),
      _at(resource, '/.well-known/oauth-protected-resource$path'),
      _at(resource, '/.well-known/oauth-protected-resource'),
    ]) {
      meta = await _metadata(u);
      if (meta != null) break;
    }
    final servers = meta?['authorization_servers'];
    final named = servers is List && servers.isNotEmpty ? Uri.tryParse('${servers.first}') : null;
    final issuer = named ?? _at(resource, '');

    Map<String, dynamic>? as;
    final base = issuer.path == '/' ? '' : issuer.path;
    for (final p in {
      '/.well-known/oauth-authorization-server$base',
      '/.well-known/openid-configuration$base',
      '$base/.well-known/openid-configuration',
    }) {
      as = await _metadata(_at(issuer, p));
      if (as?['authorization_endpoint'] is String && as?['token_endpoint'] is String) break;
      as = null;
    }
    Uri? url(String k) {
      final v = as?[k];
      return v is String && v.isNotEmpty ? Uri.tryParse(v) : null;
    }

    final authorize = url('authorization_endpoint'), token = url('token_endpoint');
    if (as == null || authorize == null || token == null) {
      throw ServiceException(id, ServiceErr.upstream, '${serviceName(id)}的授权服务找不到，过一会儿再试', code: 'discovery');
    }

    // 对方写明了只收别的办法时不硬来；没写的照常走，PKCE 一定会带上。
    final pkce = as['code_challenge_methods_supported'];
    if (pkce is List && !pkce.contains('S256')) {
      throw ServiceException(id, ServiceErr.unsupported, '${serviceName(id)}的授权方式这个版本还不支持', code: 'pkce');
    }
    final scopes = meta?['scopes_supported'];
    final own = '${meta?['resource'] ?? ''}';
    final methods = as['token_endpoint_auth_methods_supported'], revoke = url('revocation_endpoint');
    return _Server(
      // 说明里写的资源名和地址不是一家的，就用我们自己要连的地址。
      resource: Uri.tryParse(own)?.host == resource.host ? own : '$resource',
      authorize: _safe(authorize),
      token: _safe(token),
      register: url('registration_endpoint'),
      // 不加密的就不去作废了，不为这个耽误授权。
      revoke: revoke != null && _encrypted(revoke) ? revoke : null,
      scope: param('scope') ?? (scopes is List ? scopes.join(' ') : ''),
      methods: methods is List ? methods.cast<Object?>() : const ['none'],
    );
  }

  Future<Map<String, dynamic>?> _metadata(Uri u) async {
    final r = await net.send(
      id,
      'oauth/metadata',
      'GET',
      _safe(u),
      headers: const {'accept': 'application/json'},
    );
    if (r.status >= 500) throw netFailure(id, 'http:${r.status}', sent: false);
    return r.ok ? r.json : null;
  }

  Future<OAuthGrant> _register(_Server s, Uri redirect, String scope) async {
    final url = s.register;
    if (url == null) {
      throw ServiceException(
        id,
        ServiceErr.unsupported,
        '${serviceName(id)}不收自动注册，连不上',
        code: 'no_registration',
      );
    }
    final method = const [
      'none',
      'client_secret_post',
      'client_secret_basic',
    ].firstWhere(s.methods.contains, orElse: () => 'client_secret_post');
    final r = await net.send(
      id,
      'oauth/register',
      'POST',
      _safe(url),
      headers: const {'content-type': 'application/json', 'accept': 'application/json'},
      body: utf8.encode(
        jsonEncode({
          'client_name': clientName,
          'redirect_uris': ['$redirect'],
          'grant_types': ['authorization_code', 'refresh_token'],
          'response_types': ['code'],
          'token_endpoint_auth_method': method,
          if (scope.isNotEmpty) 'scope': scope,
        }),
      ),
    );
    final j = r.json ?? const {};
    final clientId = j['client_id'], secret = j['client_secret'], got = j['token_endpoint_auth_method'];
    if (!r.ok || clientId is! String || clientId.isEmpty) {
      if (r.status >= 500 || r.status == 429) throw netFailure(id, 'http:${r.status}', sent: true);
      final why = j['error'] is String ? j['error'] as String : 'http:${r.status}';
      throw ServiceException(
        id,
        ServiceErr.denied,
        '${serviceName(id)}没有接受这个 App，连不上',
        code: 'register:$why',
      );
    }
    return OAuthGrant(
      resource: s.resource,
      tokenUrl: s.token,
      redirect: redirect,
      clientId: clientId,
      clientSecret: secret is String ? secret : '',
      authMethod: got is String ? got : method,
    );
  }

  static Uri _at(Uri u, String path) =>
      Uri(scheme: u.scheme, host: u.host, port: u.hasPort ? u.port : null, path: path);

  /// 本机地址放行，测试用。
  static bool _encrypted(Uri u) =>
      u.scheme == 'https' || const {'127.0.0.1', 'localhost', '::1'}.contains(u.host);

  /// 令牌只走加密连接。
  Uri _safe(Uri u) {
    if (_encrypted(u)) return u;
    throw ServiceException(id, ServiceErr.unsupported, '${serviceName(id)}的授权地址不安全，没有继续', code: 'not_https');
  }

  static String _random() => _b64(randomBytes(32));
  static String _b64(List<int> b) => base64Url.encode(b).replaceAll('=', '');
}

class _Server {
  _Server({
    required this.resource,
    required this.authorize,
    required this.token,
    this.register,
    this.revoke,
    required this.scope,
    required this.methods,
  });
  final String resource, scope;
  final Uri authorize, token;
  final Uri? register, revoke;
  final List<Object?> methods;
}

/// 拿着一份授权随时给出能用的令牌。几处同时发现过期时只刷新一次。
class OAuthSession {
  OAuthSession(this._oauth, this._grant, {required this.save});

  final OAuth _oauth;
  OAuthGrant _grant;

  /// 令牌换了就存。存好才用新的：很多服务刷新后旧的刷新令牌立刻作废，没存上就得重新授权。
  final Future<void> Function(OAuthGrant g) save;
  Future<String>? _refreshing;

  OAuthGrant get grant => _grant;

  /// [rejected] 是刚被对方拒掉的那个。手上的已经比它新，就直接给手上的。
  Future<String> token({String? rejected}) async {
    final at = _grant.expiresAt;
    final old = at != null && !_oauth._now().isBefore(at.subtract(const Duration(minutes: 1)));
    if (_grant.access.isNotEmpty && _grant.access != rejected && !old) return _grant.access;
    return _refreshing ??= _renew().whenComplete(() => _refreshing = null);
  }

  Future<String> _renew() async {
    if (_grant.refresh.isEmpty) throw reauth(_oauth.id, code: 'no_refresh_token');
    try {
      _grant = await _oauth.refresh(_grant);
    } on NetException {
      rethrow; // 网不好不等于授权没了
    } on ServiceException {
      _grant = _grant.withTokens('', '', null);
      await save(_grant);
      rethrow;
    }
    await save(_grant);
    return _grant.access;
  }

  /// 给 MCP 客户端用的请求头。
  Future<Map<String, String>> headers(Map<String, String>? rejected) async {
    final t = await token(rejected: rejected?['authorization']?.substring('Bearer '.length));
    return {'authorization': 'Bearer $t'};
  }
}

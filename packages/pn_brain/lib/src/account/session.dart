/// 登录，和带着登录去叫云端。
///
/// 令牌这样用：access 一小时，过期了服务器回 401，拿 refresh 换一对新的再来一次；refresh 用一次就换。
/// 几个请求同时过期时只换一次，大家等同一个结果：各换各的，后到的拿的就是用过的旧 refresh，会被当成被偷。
/// 到没到期只听服务器的，不看手机时间：手机时间会被用户改。
library;

import 'dart:async';
import 'dart:convert';

import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import 'book.dart';
import 'consts.dart';
import 'errors.dart';
import 'names.dart';
import 'server.dart';
import 'wire.dart';

class Session {
  Session(
    this._k,
    this._book,
    this._wire, {
    required Uri? Function() server,
    required void Function() changed,
    required void Function() kicked,
  }) : _server = server,
       _changed = changed,
       _onKicked = kicked;
  final Kernel _k;
  final Book _book;
  final Wire _wire;

  /// 现在用哪台服务器。null = 只用本机。
  final Uri? Function() _server;
  final void Function() _changed, _onKicked;

  /// 最近一次叫云端时手机没网。
  bool offline = false;

  /// 登录、退出、被踢各加一。路上的应答回来时对不上，就是给上一个人的，不能再用。
  int gen = 0;

  /// 现在能用的登录。换过服务器的话，旧的那份不算：令牌只许发回给发它的那台。
  Login? get login {
    final l = _book.login;
    return l != null && l.server == _server() ? l : null;
  }

  /* ---------------- 叫云端 ---------------- */

  /// [again]：这个接口办两次和办一次一样，连接断了可以当场再来一次。[key]：幂等键，不给就现生成一个。
  Future<Map<String, dynamic>> call(
    String method,
    String path, {
    Map<String, String> query = const {},
    Map<String, Object?>? body,
    String? key,
    bool again = false,
  }) async {
    final g = gen, ik = method == 'GET' ? null : key ?? newId('ik');
    for (var fresh = true; ; fresh = false) {
      final l = login;
      if (l == null || g != gen) throw const CloudFail(CloudFail.needLogin);
      try {
        return await _send(
          method,
          apiUri(l.server, path, query),
          token: l.access,
          body: body,
          key: ik,
          again: again,
        );
      } on CloudFail catch (e) {
        if (e.code != CloudFail.needLogin || !fresh) rethrow;
      }
      // 等应答的时候别的请求可能已经换过了，那就直接用新的
      if (!identical(_book.login, l)) continue;
      try {
        await (_turning ??= _turn(l).whenComplete(() => _turning = null));
      } on CloudFail catch (e) {
        // 这次要办的事服务器没收，说不准的只是换令牌那一步
        throw CloudFail(e.code, wait: e.wait);
      }
    }
  }

  Future<Map<String, dynamic>> _send(
    String method,
    Uri url, {
    String? token,
    Map<String, Object?>? body,
    String? key,
    bool again = false,
  }) async {
    for (var more = again; ; more = false) {
      try {
        final r = await _wire.send(
          method,
          url,
          headers: {
            'accept': 'application/json',
            if (body != null) 'content-type': 'application/json; charset=utf-8',
            if (token != null) 'authorization': 'Bearer $token',
            'idempotency-key': ?key,
          },
          body: body == null ? null : utf8.encode(jsonEncode(body)),
        );
        _heard(net: true);
        return readReply(r);
      } on WireFail catch (e) {
        final f = failOf(e, online: await _k.host.net.online());
        _heard(net: f.code != CloudFail.offline);
        if (!more || f.code != CloudFail.broken) throw f;
      }
    }
  }

  void _heard({required bool net}) {
    if (offline == !net) return;
    offline = !net;
    _changed();
  }

  Future<void>? _turning;

  Future<void> _turn(Login old) async {
    for (var more = true; ; more = false) {
      try {
        final j = await _send('POST', apiUri(old.server, '/v1/auth/refresh'), body: {'refresh': old.refresh});
        final n = Login.read(j, old.server);
        if (n == null || n.account != old.account) throw const CloudFail(CloudFail.odd);
        _k.trace(kTraceToken);
        // 等的时候用户可能退出了，别把他又登录回去
        if (identical(_book.login, old)) await _book.rotate(n);
        return;
      } on CloudFail catch (e) {
        _k.trace(kTraceToken, ok: false, s: e.code);
        if (e.code == CloudFail.needLogin) {
          if (identical(_book.login, old)) {
            await lose();
            _onKicked();
          }
          rethrow;
        }
        // 也许服务器换好了、只是回话丢了。旧的 60 秒内再拿来还认（接口.md 第 2 节），过了整次登录都作废，所以趁早再试
        if (!more || !e.unsure) rethrow;
      }
    }
  }

  /// 这次登录服务器已经不认了。手机里删不掉也不能再用：下次启动拿它去问，服务器会再说一次不认。
  Future<void> lose() async {
    gen++;
    try {
      await _book.dropLogin();
    } on Object {
      _book.login = null;
    }
  }

  /* ---------------- 登录、退出 ---------------- */

  Future<void> sendCode(Uri at, String phone) async {
    await _send(
      'POST',
      apiUri(at, '/v1/auth/sms'),
      body: {'phone': phone, 'scene': 'login'},
      key: newId('ik'),
    );
  }

  Future<Login> enter(Uri at, String phone, String code) async {
    final t0 = _k.now();
    int ms() => _k.now().difference(t0).inMilliseconds;
    try {
      final l = await _enter(at, phone, code);
      _k.trace(kTraceLogin, a: ms());
      return l;
    } on CloudFail catch (e) {
      _k.trace(kTraceLogin, ok: false, a: ms(), s: e.code);
      rethrow;
    }
  }

  Future<Login> _enter(Uri at, String phone, String code) async {
    final Object h = _k.host;
    final j = await _send(
      'POST',
      apiUri(at, '/v1/auth/login'),
      body: {
        'phone': phone,
        'code': code,
        'phone_id': await _book.phone(),
        'platform': const {'ios', 'android', 'macos'}.contains(_k.host.platform) ? _k.host.platform : 'other',
        'model': cut(plain(_k.host.phoneModel), kModelMax),
        if (h case final HostVersions v) 'app_ver': cut(plain(v.appVersion), kVerMax),
      },
      key: newId('ik'),
    );
    return Login.read(j, at) ?? (throw const CloudFail(CloudFail.odd, unsure: true));
  }

  /// 手机上的登录已经删了，跟服务器说一声。它没听到也不要紧：令牌已经没人有了。
  void bye(Login l) => unawaited(
    _wire
        .send(
          'POST',
          apiUri(l.server, '/v1/auth/logout'),
          headers: {'authorization': 'Bearer ${l.access}', 'content-type': 'application/json; charset=utf-8'},
          body: utf8.encode('{}'),
        )
        .then((_) {}, onError: (Object _) {}),
  );
}

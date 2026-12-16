/// 假云端：照 cloud/docs/接口.md 第 1–3 节和放开申请做，数据在内存里，App「重启」它不跟着重启。
/// 收到的请求不合文档就当场报错，免得我们和文档悄悄走岔了。规则取自 cloud/lib/src/{auth,bind,tickets}.dart。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_brain/src/account/consts.dart';
import 'package:pn_brain/src/account/wire.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;
import 'package:test/test.dart';

typedef Json = Map<String, dynamic>;

/// 收到的一个请求。
class Hit {
  Hit(this.method, this.url, this.path, this.headers, this.body);
  final String method, path;
  final Uri url;
  final Map<String, String> headers;
  final Json body;

  /// 'POST /v1/auth/login'
  String get what => '$method $path';
  String? get token => headers['authorization']?.replaceFirst('Bearer ', '');
  String? get key => headers['idempotency-key'];
  @override
  String toString() => what;
}

class _Refuse implements Exception {
  const _Refuse(this.status, this.code, {this.say = '服务器说不行'});
  final int status;
  final String code, say;
}

class SimSession {
  SimSession(this.account, this.phoneId, this.model, this.at);
  final String account, phoneId, model;
  final DateTime at;
}

class Bound {
  Bound(this.bid, this.account, this.phoneId, {this.state = 'BOUND'});
  String bid, account, phoneId, state;

  /// 听说过背夹真的绑好了。
  bool seen = false;
}

class CloudSim {
  CloudSim(this._now);
  final DateTime Function() _now;

  /// 带一段路径，顺便看拼地址时有没有丢。
  static final Uri at = Uri.parse('https://cloud.test/api');

  final P256KeyPair sign = P256KeyPair.generate();
  final List<Hit> log = [];
  Iterable<Hit> hits(String what) => log.where((h) => h.what == what);

  /// 一次来回要多久。
  Duration took = const Duration(milliseconds: 40);

  /// 'POST /v1/auth/login' → 依次怎么坏。[WireFail] 的 sent 是真，就先照办再装作没听到回话；
  /// [WireRsp] 直接回它；String 是回这个错误码。
  final Map<String, List<Object>> bad = {};
  void fail(String what, Object how, {int times = 1}) =>
      (bad[what] ??= []).addAll([for (var i = 0; i < times; i++) how]);

  static const WireFail lost = WireFail(WireErr.silent, sent: true);
  static const WireFail unsent = WireFail(WireErr.broken);

  /* ---------------- 账本 ---------------- */

  final Map<String, String> codes = {}, accounts = {}, masks = {};
  final Map<String, SimSession> sessions = {};
  final Map<String, ({String sid, DateTime exp})> access = {};
  final Map<String, ({String sid, DateTime? used})> refresh = {};
  final Map<String, FakeClip> devices = {};
  final Map<String, Bound> bindings = {};

  /// 签出去过的：绑定编号 → 哪台、哪个账号、由哪个换来、给哪部手机。
  final Map<String, ({String dev, String account, String? from, String phoneId})> issued = {};
  final Map<String, ({String dev, String bid, Json wire, bool acked})> unbinds = {};
  final Map<String, ({String account, String dev})> _checked = {};
  final Map<String, Json> tickets = {};

  /// 结束证明报过几次。
  int proofs = 0;
  int _n = 0;

  /// 出厂登记过的一台背夹，只认云端签的。
  FakeClip make(String id) => devices[id] = FakeClip(
    deviceId: id,
    localIssuer: false,
    kidKeys: {Kid.cloud1: sign.publicKey},
    now: _now,
  );

  /// 令牌全作废：在别处被踢下线。
  void kickAll() {
    sessions.clear();
    access.clear();
    refresh.clear();
  }

  /// access 到期了，refresh 还好用。
  void expireAccess() => access.clear();

  /* ---------------- 收请求 ---------------- */

  Future<WireRsp> handle(String method, Uri url, Map<String, String> headers, Uint8List? body) async {
    expect('$url', startsWith('$at/'), reason: '地址里的那段路径要留着');
    final path = url.path.substring(at.path.length);
    final Json j = body == null ? {} : jsonDecode(utf8.decode(body)) as Json;
    if (body != null) expect(headers['content-type'], startsWith('application/json'));
    final h = Hit(method, url, path, headers, j);
    log.add(h);
    await Future<void>.delayed(took);
    final how = bad[h.what];
    final f = how == null || how.isEmpty ? null : how.removeAt(0);
    if (f is WireFail && !f.sent) throw f;
    if (f is WireRsp) return f;
    WireRsp r;
    try {
      if (f is String) throw _Refuse(const {'need_login': 401, 'RATE_LIMIT': 429}[f] ?? 409, f);
      r = reply(200, _route(h));
    } on _Refuse catch (e) {
      r = reply(e.status, {'code': e.code, 'message': e.say});
    }
    if (f is WireFail) throw f;
    return r;
  }

  static WireRsp reply(int status, Object? body) =>
      WireRsp(status, body is String ? utf8.encode(body) : utf8.encode(jsonEncode(body)));

  Json _route(Hit h) {
    final b = h.body, dev = RegExp(r'^/v1/devices/([A-Z0-9-]+)/([a-z-]+)$').firstMatch(h.path);
    if (dev != null) return _device(h.what, dev[1]!, dev[2]!, b, _who(h));
    if (h.what.startsWith('GET /v1/release-tickets/')) {
      _who(h);
      return tickets[h.path.split('/').last] ?? (throw const _Refuse(404, 'not_found'));
    }
    switch (h.what) {
      case 'POST /v1/auth/sms':
        _str(b, 'phone', r'^1[3-9]\d{9}$');
        expect(b['scene'], 'login');
        codes[b['phone'] as String] = '246810';
        return {'retry_after': 60};
      case 'POST /v1/auth/login':
        final phone = _str(b, 'phone', r'^1[3-9]\d{9}$');
        _str(b, 'phone_id', r'^[A-Za-z0-9._:-]{1,64}$');
        expect(const ['ios', 'android', 'macos', 'other'], contains(b['platform']));
        expect(utf8.encode(b['model'] as String).length, lessThanOrEqualTo(64));
        expect(utf8.encode(b['app_ver'] as String).length, lessThanOrEqualTo(24));
        if (codes[phone] != b['code']) throw const _Refuse(403, 'bad_code', say: '验证码不对，或者已经过期');
        codes.remove(phone);
        final id = accounts[phone] ??= 'acct${++_n}';
        masks[id] = '${phone.substring(0, 3)}****${phone.substring(7)}';
        sessions.removeWhere((_, s) => s.account == id && s.phoneId == b['phone_id']);
        final sid = 'sess${++_n}';
        sessions[sid] = SimSession(id, b['phone_id'] as String, b['model'] as String, _now());
        return _issue(sid);
      case 'POST /v1/auth/refresh':
        final t = refresh[b['refresh']];
        if (t == null || !sessions.containsKey(t.sid)) throw const _Refuse(401, 'need_login');
        if (t.used != null && _now().difference(t.used!) > const Duration(minutes: 1)) {
          sessions.remove(t.sid);
          throw const _Refuse(401, 'need_login');
        }
        refresh[b['refresh'] as String] = (sid: t.sid, used: t.used ?? _now());
        return _issue(t.sid);
      case 'POST /v1/auth/logout':
        sessions.remove(_sid(h));
        return {};
      case 'DELETE /v1/me':
        final w = _who(h);
        if (_now().difference(w.at) > const Duration(minutes: 10)) throw const _Refuse(403, 'bad_code');
        if (bindings.values.any((x) => x.account == w.account && x.state == 'BOUND')) {
          throw const _Refuse(409, 'has_device');
        }
        bindings.removeWhere((_, x) => x.account == w.account && x.state == 'RECLAIM');
        accounts.removeWhere((_, id) => id == w.account);
        sessions.removeWhere((_, s) => s.account == w.account);
        return {};
      case 'GET /v1/me/devices':
        final w = _who(h);
        return {
          'devices': [
            for (final MapEntry(:key, value: x) in bindings.entries)
              if (x.account == w.account)
                {
                  'device_id': key,
                  'model': 'PN1',
                  'state': x.state,
                  'phone_id': x.phoneId,
                  'phone_name':
                      [
                        for (final s in sessions.values)
                          if (s.phoneId == x.phoneId) s.model,
                      ].firstOrNull ??
                      '',
                  'fw': '0.1.0',
                  'batt': 80,
                  'bound_at': _now().millisecondsSinceEpoch,
                  'last_seen': _now().millisecondsSinceEpoch,
                },
          ],
        };
      case 'POST /v1/release-tickets':
        _who(h);
        _str(b, 'device_id', r'^[A-Z0-9][A-Z0-9-]{3,15}$');
        if (b['note'] case final String s) {
          expect(utf8.encode(s).length, lessThanOrEqualTo(kNoteMax));
          expect(s, isNot(matches(RegExp(r'[\x00-\x1f\u202a-\u202e]'))));
        }
        final id = 'ticket${++_n}';
        tickets[id] = {'ticket_id': id, 'status': 'new', 'note': ''};
        return {'ticket_id': id, 'status': 'new'};
      case 'GET /v1/echo' || 'POST /v1/echo':
        _who(h);
        return {'query': h.url.queryParameters, 'body': b};
    }
    throw const _Refuse(404, 'not_found');
  }

  static String _str(Json b, String k, String like) {
    final v = b[k];
    if (v is! String || !RegExp(like).hasMatch(v)) fail_('$k 不合文档：$v');
    return v;
  }

  static Never fail_(String why) => throw TestFailure(why);

  String? _sid(Hit h) => access[h.token]?.sid;

  SimSession _who(Hit h) {
    final t = access[h.token], s = sessions[t?.sid];
    if (t == null || s == null || !_now().isBefore(t.exp)) throw const _Refuse(401, 'need_login');
    return s;
  }

  Json _issue(String sid) {
    final a = 'a_${hexEncode(randomBytes(8))}', r = 'r_${hexEncode(randomBytes(8))}';
    final s = sessions[sid]!, exp = _now().add(const Duration(hours: 1));
    access[a] = (sid: sid, exp: exp);
    refresh[r] = (sid: sid, used: null);
    return {
      'access': a,
      'refresh': r,
      'exp': exp.millisecondsSinceEpoch,
      'account_id': s.account,
      'acct_mask': masks[s.account],
    };
  }

  /* ---------------- 绑定 ---------------- */

  /// [bid] 是不是从 [from] 换手机换出来的。
  bool _grown(String from, String bid) {
    for (String? at = issued[bid]?.from; at != null; at = issued[at]?.from) {
      if (at == from) return true;
    }
    return false;
  }

  Json unbindCmd(String dev, String bid) {
    for (final c in unbinds.values) {
      if (c.dev == dev && c.bid == bid && !c.acked) return c.wire;
    }
    final id = randomBytes(16);
    final p = SignBytes.unbind(
      kid: Kid.cloud1,
      deviceId: dev,
      bindId: hexDecode(bid),
      cmdId: id,
      iat: _now().millisecondsSinceEpoch ~/ 1000,
    );
    final w = _wire(p);
    unbinds[hexEncode(id)] = (dev: dev, bid: bid, wire: w, acked: false);
    return w;
  }

  Json _wire(Uint8List p) => {'t': hexEncode(p), 's': hexEncode(sign.sign(p))};

  void _ended(FakeClip dev, Json e) {
    final bid = e['bind_id'] as String, why = e['why'] == 'reset' ? EEndedWhy.reset : EEndedWhy.unbind;
    final mac = Proof.ended(dev.deviceKey, dev.deviceId, hexDecode(bid), why, e['ctr'] as int);
    if (e['mac'] != hexEncode(mac)) throw const _Refuse(409, 'SIG_BAD');
    proofs++;
    final b = bindings[dev.deviceId];
    if (b == null || (b.bid != bid && !_grown(b.bid, bid))) return;
    if (why == EEndedWhy.reset && b.state == 'BOUND' && b.seen) {
      b.state = 'RECLAIM';
    } else if (why == EEndedWhy.unbind || b.state != 'RECLAIM') {
      bindings.remove(dev.deviceId);
    }
  }

  Json _device(String what, String id, String op, Json b, SimSession w) {
    final dev = devices[id], x = bindings[id], mine = x != null && x.account == w.account;
    String hex(String k, int n) => _str(b, k, '^[0-9a-f]{${n * 2}}\$');
    final bid = b['bind_id'] == null ? null : hex('bind_id', 16);
    void owner() {
      if (!mine) throw const _Refuse(403, 'NOT_OWNER');
    }

    switch (op) {
      case 'precheck':
        final chal = hex('challenge', 16), st = b['st'];
        if (dev == null || b['auth'] != hexEncode(Proof.info(dev.deviceKey, id, hexDecode(chal)))) {
          return {'verdict': 'unknown'};
        }
        if (b['ended'] case final Json e) _ended(dev, e);
        _checked[chal] = (account: w.account, dev: id);
        final now = bindings[id], idle = st == 'unbound' || st == 'pending';
        if (now == null || now.state == 'UNBIND_PENDING') {
          if (idle) return {'verdict': 'ok'};
          return {'verdict': 'unbind_pending', 'cmd': unbindCmd(id, bid ?? now!.bid)};
        }
        final own = now.account == w.account;
        if (now.state == 'RECLAIM') return {'verdict': own ? 'reclaim_mine' : 'reclaim_other'};
        return {'verdict': own ? 'ok' : 'taken'};
      case 'bind-token':
        final chal = hex('challenge', 16), phone = _str(b, 'phone_id', r'^[A-Za-z0-9._:-]{1,64}$');
        final c = _checked[chal];
        if (c == null || c.dev != id || c.account != w.account) throw const _Refuse(409, 'TOKEN_EXPIRED');
        final iat = _now().millisecondsSinceEpoch ~/ 1000, nb = randomBytes(16);
        final p = SignBytes.token(
          kid: Kid.cloud1,
          deviceId: id,
          bindId: nb,
          accountTag: sha256(utf8.encode(w.account)).sublist(0, 8),
          chal: hexDecode(chal),
          iat: iat,
          exp: iat + Lim.bindTokenTtlS,
          acctMask: masks[w.account]!,
        );
        issued[hexEncode(nb)] = (dev: id, account: w.account, from: null, phoneId: phone);
        return {
          'token': hexEncode(p),
          'sig': hexEncode(sign.sign(p)),
          'bind_id': hexEncode(nb),
          'exp': iat + Lim.bindTokenTtlS,
        };
      case 'bind-confirm':
        final y = hex('bind_id', 16);
        if (dev == null || hex('mac', 32) != hexEncode(Proof.bind(dev.deviceKey, id, hexDecode(y)))) {
          throw const _Refuse(409, 'SIG_BAD');
        }
        expect(utf8.encode(b['fw'] as String).length, lessThanOrEqualTo(32));
        if (x?.bid == y) return {'state': 'BOUND'};
        final c = issued[y];
        if (c == null || c.account != w.account) throw const _Refuse(409, 'TOKEN_EXPIRED');
        bindings[id] = Bound(y, w.account, c.phoneId)..seen = c.from != null;
        return {'state': 'BOUND'};
      case 'unbind':
        owner();
        if (x!.state == 'RECLAIM') throw const _Refuse(409, 'NOT_BOUND');
        if (bid != null && bid != x.bid && _grown(x.bid, bid)) x.bid = bid;
        x.state = 'UNBIND_PENDING';
        return {'cmd': unbindCmd(id, x.bid), 'state': x.state};
      case 'unbind-ack':
        final cmd = hex('cmd_id', 16), c = unbinds[cmd];
        if (dev == null || c == null) throw const _Refuse(404, 'not_found');
        if (b['mac'] != hexEncode(Proof.unbind(dev.deviceKey, id, hexDecode(c.bid), hexDecode(cmd)))) {
          throw const _Refuse(409, 'SIG_BAD');
        }
        unbinds[cmd] = (dev: c.dev, bid: c.bid, wire: c.wire, acked: true);
        if (x != null && (x.state == 'UNBIND_PENDING' || x.bid == c.bid)) bindings.remove(id);
        return {'state': 'ENDED'};
      case 'swap':
        owner();
        if (x!.state == 'RECLAIM') throw const _Refuse(409, 'NOT_BOUND');
        final chal = hex('challenge', 16), phone = _str(b, 'phone_id', r'^[A-Za-z0-9._:-]{1,64}$');
        final from = bid != null && _grown(x.bid, bid) ? bid : x.bid, nb = randomBytes(16);
        expect(const ['swap', 'rekey'], contains(b['op']));
        issued[hexEncode(nb)] = (dev: id, account: w.account, from: from, phoneId: phone);
        final p = SignBytes.renew(
          typ: b['op'] == 'rekey' ? SignTyp.rekey : SignTyp.swap,
          kid: Kid.cloud1,
          deviceId: id,
          bindId: hexDecode(from),
          chal: hexDecode(chal),
          newBindId: nb,
          iat: _now().millisecondsSinceEpoch ~/ 1000,
        );
        return {'cmd': _wire(p), 'new_bind_id': hexEncode(nb)};
      case 'end-report':
        if (dev == null) throw const _Refuse(409, 'SIG_BAD');
        _ended(dev, b);
        return {'state': bindings[id]?.state ?? 'ENDED'};
      case 'reclaim':
        owner();
        if (b['answer'] != 'not_me') bindings.remove(id);
        return {'state': bindings[id]?.state ?? 'ENDED'};
      case 'heartbeat':
        expect(const ['bound', 'unbound', 'pending', 'unbinding'], contains(b['st']));
        expect(utf8.encode(b['fw'] as String).length, lessThanOrEqualTo(32));
        if (b['batt'] case final Object n) expect(n, inInclusiveRange(0, 100));
        if (!mine) {
          final c = issued[bid];
          if (x == null && c != null && c.account == w.account) {
            return {'state': 'ENDED', 'cmd': unbindCmd(id, bid!)};
          }
          throw const _Refuse(403, 'NOT_OWNER');
        }
        if (bid != null && bid != x.bid && x.state != 'RECLAIM' && _grown(x.bid, bid)) {
          x
            ..bid = bid
            ..phoneId = issued[bid]!.phoneId;
        }
        if (bid == x.bid) x.seen = true;
        switch (x.state) {
          case 'BOUND':
            return {'state': 'BOUND', if (bid != x.bid) 'next': 'swap'};
          case 'UNBIND_PENDING':
            return {
              'state': x.state,
              if (issued.containsKey(bid ?? x.bid)) 'cmd': unbindCmd(id, bid ?? x.bid),
            };
          default:
            return {'state': x.state};
        }
    }
    throw const _Refuse(404, 'not_found');
  }
}

/// 一次 App 进程到云端的那条线。进程没了，路上的应答也就没人听了。
class SimWire implements Wire {
  SimWire(this.cloud, {required this.online});
  final CloudSim cloud;
  final bool Function() online;
  bool dead = false;

  /// 下载地址 → 要回什么：字节、要跳去的地址（String）、状态码（int）、要抛的 [WireFail]。
  final Map<String, Object> files = {};

  /// 下载时带了哪些头。
  final List<Map<String, String>> asked = [];

  /// 一片多大、隔多久来一片。
  int slice = 1000;
  Duration every = const Duration(milliseconds: 10);

  @override
  void close() => dead = true;

  @override
  Future<WireRsp> send(
    String method,
    Uri url, {
    Map<String, String> headers = const {},
    Uint8List? body,
    int max = kReplyMax,
    Duration idle = kCallLimit,
    void Function(int done, int total)? onProgress,
    CancelToken? cancel,
  }) async {
    if (dead) return Completer<WireRsp>().future;
    if (!online()) throw const WireFail(WireErr.offline);
    final f = files['$url'];
    if (f != null) return _file(f, headers, max, onProgress, cancel);
    final r = await cloud.handle(method, url, headers, body);
    if (dead) return Completer<WireRsp>().future;
    if (!online()) throw const WireFail(WireErr.offline, sent: true);
    return r;
  }

  Future<WireRsp> _file(
    Object f,
    Map<String, String> headers,
    int max,
    void Function(int done, int total)? onProgress,
    CancelToken? cancel,
  ) async {
    asked.add(headers);
    await Future<void>.delayed(every);
    if (f is WireFail) throw f;
    if (f is int) return WireRsp(f, Uint8List(0));
    if (f is String) return WireRsp(302, Uint8List(0), location: f);
    final b = f as Uint8List;
    for (var n = 0; n < b.length; n += slice) {
      if (cancel?.cancelled ?? false) throw const WireFail(WireErr.cancelled, sent: true);
      if (n > max) throw const WireFail(WireErr.tooBig, sent: true);
      onProgress?.call(n, b.length);
      await Future<void>.delayed(every);
    }
    return WireRsp(200, b);
  }
}

/// 比价中转的约定。飞猪和同程没有手机能直连的地址，要由一台自己架的服务代查。
/// 手机这头和服务那头（cloud）共用这里的编解码，别各写一份。
///
/// ```
/// GET  {地址}/healthz
///   200 {"flights":{"fliggy":"ok","tongcheng":"need_key"}}，取值见 [RelayStatus]
///
/// POST {地址}/v1/flights/search
///   头 x-platform-key: 用户自己在那一家的 key。没填就没有这个头，由服务用它自己的
///   {"platform":"fliggy","from":"深圳","to":"上海","date":"2026-12-18","direct":true}
///   200 {"offers":[{"airline":"南航","no":"CZ3595","dep":"2026-12-18T07:20:00+08:00",
///        "arr":"2026-12-18T09:45:00+08:00","dep_airport":"宝安","arr_airport":"虹桥",
///        "price":680,"direct":true,"seats":9,"link":"https://…"}],"left_today":12}
///   不是 200 {"error":"bad_key"}，取值见 [RelayError]
/// ```
/// price 是含税的到手价，单位元，整数；seats、link、left_today 没有就不给。
library;

import 'dart:convert';

import 'api.dart';
import 'errors.dart';
import 'net.dart';
import 'tuniu.dart' show bareCity, dayText;

enum RelayPlatform {
  fliggy('飞猪'),
  tongcheng('同程');

  const RelayPlatform(this.label);
  final String label;
}

/// 一家平台在中转上是什么情况。
enum RelayStatus {
  /// 接好了，服务自己有 key，用户不用填。
  ok('ok'),

  /// 接好了，要用户带自己的 key。
  needKey('need_key'),

  /// 没接。
  off('off');

  const RelayStatus(this.code);
  final String code;
}

/// 服务那头能回的错。[status] 是建议用的 HTTP 状态码。
enum RelayError {
  noKey('no_key', 400),
  badKey('bad_key', 401),
  quota('quota', 429),
  rateLimit('rate_limit', 429),
  noCity('no_city', 400),
  unsupported('unsupported', 404),
  upstream('upstream', 502),
  timeout('timeout', 504);

  const RelayError(this.code, this.status);
  final String code;
  final int status;
}

const relayHealthPath = '/healthz';
const relaySearchPath = '/v1/flights/search';
const relayKeyHeader = 'x-platform-key';

class RelayQuery {
  const RelayQuery(this.platform, this.from, this.to, this.day, {this.directOnly = false});
  final RelayPlatform platform;

  /// 城市名不带「市」。
  final String from;
  final String to;
  final DateTime day;
  final bool directOnly;

  Map<String, dynamic> toJson() => {
    'platform': platform.name,
    'from': from,
    'to': to,
    'date': dayText(day),
    'direct': directOnly,
  };

  /// 少了哪项、写得不对都抛 [FormatException]，服务据此回 400。
  static RelayQuery fromJson(Map<String, dynamic> j) {
    final p = RelayPlatform.values.where((p) => p.name == j['platform']).firstOrNull;
    final from = j['from'], to = j['to'], day = DateTime.tryParse('${j['date']}');
    if (p == null || from is! String || from.isEmpty || to is! String || to.isEmpty || day == null) {
      throw const FormatException('查询条件不全');
    }
    return RelayQuery(p, from, to, day, directOnly: j['direct'] == true);
  }
}

Map<String, dynamic> offerToJson(FlightOffer o) => {
  'airline': o.airline,
  'no': o.no,
  'dep': _beijing(o.dep),
  'arr': _beijing(o.arr),
  'dep_airport': o.depAirport,
  'arr_airport': o.arrAirport,
  'price': o.price,
  'direct': o.direct,
  'seats': ?o.seats,
  if (o.link != null) 'link': '${o.link}',
};

FlightOffer offerFromJson(RelayPlatform p, Map<String, dynamic> j) {
  final link = Uri.tryParse('${j['link'] ?? ''}');
  return FlightOffer(
    platform: p.label,
    airline: j['airline'] as String,
    no: j['no'] as String,
    dep: DateTime.parse(j['dep'] as String).toLocal(),
    arr: DateTime.parse(j['arr'] as String).toLocal(),
    depAirport: j['dep_airport'] as String,
    arrAirport: j['arr_airport'] as String,
    price: (j['price'] as num).ceil(),
    direct: j['direct'] != false,
    seats: (j['seats'] as num?)?.toInt(),
    // 这个链接最后会在手机上打开，只认网页。
    link: link != null && link.scheme == 'https' ? link : null,
  );
}

String _beijing(DateTime t) =>
    '${t.toUtc().add(const Duration(hours: 8)).toIso8601String().split('.').first}+08:00';

class Relay {
  Relay(this.gate, this.base);
  final ServiceGate gate;

  /// 可以带一段路径，比如 https://example.com/pisen 。
  final Uri base;

  Future<NetReply> _send(
    String what,
    String method,
    String path, {
    Map<String, String>? headers,
    Object? body,
  }) async {
    final prefix = base.path.replaceAll(RegExp(r'/+$'), '');
    final NetReply r;
    try {
      r = await gate.net.send(
        ServiceId.relay,
        what,
        method,
        base.replace(path: '$prefix$path'),
        headers: {
          'accept': 'application/json',
          if (body != null) 'content-type': 'application/json',
          ...?headers,
        },
        body: body == null ? null : utf8.encode(jsonEncode(body)),
        // 它还要再去问一次平台，比直接查多给 5 秒。
        timeout: const Duration(seconds: 15),
      );
    } on NetException catch (e) {
      // 地址是用户自己填的，连都没连上多半是填错了或者服务没开，域名查不到也是。
      if (e.unsure || e.code == 'net:timeout' || e.code == 'net:unreachable') rethrow;
      throw _down(e.code);
    }
    if (!r.ok && r.json?['error'] == null) {
      throw r.status >= 500
          ? netFailure(ServiceId.relay, 'http:${r.status}', sent: true)
          : _down('http:${r.status}');
    }
    return r;
  }

  static ServiceException _down(String? code) =>
      ServiceException(ServiceId.relay, ServiceErr.upstream, relayDown, code: code, next: 'configure');

  /// 两家各自能不能用。
  Future<Map<RelayPlatform, RelayStatus>> health() => gate.query(() async {
    final r = await _send('healthz', 'GET', relayHealthPath);
    final f = r.json?['flights'];
    // 连上了，但不是我们的中转。
    if (f is! Map) throw _down('not_relay');
    return {
      for (final p in RelayPlatform.values)
        p: RelayStatus.values.firstWhere((s) => s.code == f[p.name], orElse: () => RelayStatus.off),
    };
  }, count: false);
}

class RelayFlights implements FlightService {
  RelayFlights(this.relay, this.at, {this.key = ''});
  final Relay relay;
  final RelayPlatform at;
  final String key;

  @override
  String get platform => at.label;

  /// 服务说了才知道。
  @override
  int? get leftToday => _left;
  int? _left;

  @override
  Future<List<FlightOffer>> search(String fromCity, String toCity, DateTime day, {bool directOnly = false}) =>
      relay.gate.query(() async {
        final r = await relay._send(
          'flights/${at.name}',
          'POST',
          relaySearchPath,
          headers: {if (key.isNotEmpty) relayKeyHeader: key},
          body: RelayQuery(at, bareCity(fromCity), bareCity(toCity), day, directOnly: directOnly).toJson(),
        );
        final j = r.json;
        if (!r.ok || j == null || j['error'] != null) throw _fail('${j?['error']}');
        _left = (j['left_today'] as num?)?.toInt();
        final out = [
          for (final o in (j['offers'] as List).cast<Map<String, dynamic>>()) offerFromJson(at, o),
        ];
        if (directOnly) out.removeWhere((f) => !f.direct);
        return out..sort((a, b) => a.price.compareTo(b.price));
      });

  ServiceException _fail(String code) {
    final who = at.label;
    ServiceException f(ServiceErr k, String t, {bool retriable = false, String? next}) =>
        ServiceException(ServiceId.relay, k, t, code: '${at.name}:$code', retriable: retriable, next: next);
    return switch (RelayError.values.where((e) => e.code == code).firstOrNull) {
      RelayError.noKey => f(ServiceErr.auth, '还没填$who的 Key', next: 'open_console'),
      RelayError.badKey => f(ServiceErr.auth, '$who的 Key 不对', next: 'open_console'),
      RelayError.quota => f(ServiceErr.quota, '$who今天的查询次数用完了'),
      RelayError.rateLimit => f(ServiceErr.rateLimit, '$who太忙，稍后再试', retriable: true, next: 'retry'),
      RelayError.noCity => f(ServiceErr.badRequest, '$who没认出这个城市'),
      RelayError.unsupported => f(ServiceErr.unsupported, '比价服务还没接上$who'),
      RelayError.upstream ||
      RelayError.timeout ||
      null => f(ServiceErr.upstream, '$who没回应，过一会儿再试', retriable: true, next: 'retry'),
    };
  }
}

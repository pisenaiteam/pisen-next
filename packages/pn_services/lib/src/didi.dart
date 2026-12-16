/// 滴滴：搜地点、估价、叫车、查单、取消、打开滴滴的链接。没填高德时也靠它算路。
///
/// 工具、字段、错误码出处：https://mcp.didichuxing.com/api.md （v1.1.4）。
/// 打车工具回 structuredContent；地图工具只回一段文字，里面是 JSON。
/// 数字一律传成文字，传数字会报 -32010。
library;

import 'dart:math';

import 'amap.dart' show degree, lngLat;
import 'api.dart';
import 'errors.dart';
import 'mcp.dart';
import 'net.dart';

const _tools = {
  'maps_textsearch': '搜地点',
  'maps_regeocode': '看这是哪里',
  'maps_direction_driving': '算路',
  'taxi_estimate': '估价',
  'taxi_create_order': '叫车',
  'taxi_query_order': '查订单',
  'taxi_cancel_order': '取消订单',
  'taxi_generate_ride_app_link': '打开滴滴叫车',
};

McpClient didiClient(
  Net net,
  String key, {
  Uri? base,
  McpTools? cached,
  void Function(McpTools)? onTools,
  DateTime Function()? now,
}) => McpClient(
  ServiceId.didi,
  net,
  (base ?? Uri.parse('https://mcp.didichuxing.com/mcp-servers')).replace(queryParameters: {'key': key}),
  allow: _tools,
  explain: _explain,
  cached: cached,
  onTools: onTools,
  now: now,
);

ServiceException? _explain(McpProblem p) {
  if (p.status == 401) return didiError(-32002);
  if (p.status == 429) return didiError(-32001);
  // 官方没写错误码放在 JSON-RPC 的 error 里，还是混在工具返回的文字里，两处都认。
  for (final code in [p.rpc, int.tryParse(RegExp(r'-32\d{3}').stringMatch(p.text) ?? '')]) {
    final s = didiCodes[code];
    if (s == null) continue;
    // 服务内部错误时单子建没建不知道，按「可能办了」算。
    return code == -32050
        ? NetException(
            ServiceId.didi,
            s.kind,
            s.text,
            code: '$code',
            retriable: s.retriable,
            next: s.next,
            unsure: true,
          )
        : didiError(code!);
  }
  // 工具自己报了错，又没给认得的错误码：叫没叫成、取消没取消，说不准。
  if (!p.isTool) return null;
  return const NetException(
    ServiceId.didi,
    ServiceErr.upstream,
    '滴滴没办成，过一会儿再试',
    code: 'tool_error',
    retriable: true,
    next: 'retry',
    unsure: true,
  );
}

/// 「深圳」→「深圳市」。滴滴要写全。
String fullCity(String city) {
  final c = city.trim();
  return c.isEmpty || RegExp(r'(市|州|盟|地区|区|县)$').hasMatch(c) ? c : '$c市';
}

/// 对方给的「38.50」→「约 ¥38.5」；本来就带单位的照原样。
String ridePrice(String raw) {
  final n = double.tryParse(raw.trim());
  if (n == null) return raw.trim();
  final s = n.toStringAsFixed(2);
  return '约 ¥${s.replaceFirst(RegExp(r'\.?0+$'), '')}';
}

class Didi implements RideService, MapService {
  Didi(this.gate, this.client, {this.allowOrder = false, this.recheck = const Duration(seconds: 3)});
  final ServiceGate gate;
  final McpClient client;

  /// 用户打开了「允许我确认后直接叫车」。默认关，关着就绝不下单。
  final bool allowOrder;

  /// 下单没回音时，第一次没查到单子，隔多久再查一次。
  final Duration recheck;

  static const _write = Duration(seconds: 15);

  /// 要先拉过一次工具表才知道；估价时一定会拉。
  @override
  bool get canOrder => allowOrder && client.known?['taxi_create_order'] != null;

  /* ---------------- 地点和路 ---------------- */

  @override
  Future<List<Place>> search(String keywords, {String city = '', Place? near}) async {
    final words = keywords.trim();
    if (words.isEmpty) return const [];
    if (city.trim().isEmpty) {
      throw const ServiceException(
        ServiceId.didi,
        ServiceErr.badRequest,
        '还不知道在哪个城市找，先填上所在城市',
        code: 'no_city',
        next: 'set_city',
      );
    }
    return gate.query(() async {
      final r = await client.call('maps_textsearch', {
        'keywords': words,
        'city': fullCity(city),
        if (near != null) 'location': lngLat(near),
      });
      // 两份官方文档写的不一样：一份是文字里的数组，一份是 structuredContent.data。
      final d = r.data;
      final list = d is Map ? d['data'] : d;
      return [for (final p in (list as List).whereType<Map<String, dynamic>>()) ?_place(p, fullCity(city))];
    });
  }

  static Place? _place(Map<String, dynamic> p, String city) {
    String s(String k) => p[k] is String ? (p[k] as String).trim() : '';
    final at = p['location'];
    final double? lng, lat;
    if (at is Map) {
      (lng, lat) = (double.tryParse('${at['lng']}'), double.tryParse('${at['lat']}'));
    } else {
      final xy = '$at'.split(',');
      (lng, lat) = xy.length == 2 ? (double.tryParse(xy[0]), double.tryParse(xy[1])) : (null, null);
    }
    final name = s('display_name').isEmpty ? s('name') : s('display_name');
    if (lng == null || lat == null || name.isEmpty) return null;
    return Place(
      name,
      lat,
      lng,
      address: s('address').isEmpty ? s('address_all') : s('address'),
      city: s('city').isEmpty ? city : s('city'),
    );
  }

  static const _needAmap = ServiceException(
    ServiceId.didi,
    ServiceErr.unsupported,
    '手机定位要靠高德换成国内坐标：填上高德的 Key，或者选一个常用地点当起点',
    code: 'wgs84',
    next: 'set_place',
  );

  /// 起点坐标差几百米，司机就到了马路对面，所以没换过的手机定位一律不收。
  static void _mustBeLocal(Place p) {
    if (p.crs == 'wgs84') throw _needAmap;
  }

  @override
  Future<Place> nameOf(Place here) async {
    _mustBeLocal(here);
    final r = await gate.query(() => client.call('maps_regeocode', {'location': lngLat(here)}));
    // 官方没写这个工具回什么字段：认得的名字挑一个，都没有就保留原来的名字。
    final d = r.data;
    final m = d is List ? d.firstOrNull : d;
    String? found;
    if (m is Map) {
      for (final k in const ['display_name', 'name', 'formatted_address', 'address', 'address_all']) {
        final v = m[k];
        if (v is String && v.trim().isNotEmpty) {
          found = v.trim();
          break;
        }
      }
    } else if (d == null && r.text.trim().isNotEmpty && r.text.length <= 80) {
      found = r.text.trim();
    }
    return Place(found ?? here.name, here.lat, here.lng, address: here.address, city: here.city, id: here.id);
  }

  @override
  Future<RouteInfo> drive(Place from, Place to) => gate.query(() async {
    final r = await client.call('maps_direction_driving', {
      'origin': lngLat(from),
      'destination': lngLat(to),
    });
    // 官方只说「返回路线、时间和距离」，没写字段。高德那套写法和直接给数都认，都没有就当看不懂。
    Object? d = r.data;
    d = d is Map ? d['route'] ?? d : d;
    d = d is Map ? d['paths'] ?? d['routes'] ?? d : d;
    d = d is List ? d.first : d;
    final m = d as Map;
    final meters = _int(m['distance']), seconds = _int(m['duration']);
    // 单位官方也没写，按米和秒理解。车速离谱说明单位不是这个，宁可说看不懂，也不给一个错的出发时间。
    final speed = meters / max(1, seconds);
    if (meters > 1000 && (speed < 0.5 || speed > 50)) throw const FormatException('单位不对');
    return RouteInfo(meters, Duration(seconds: seconds));
  });

  static int _int(Object? v) => num.parse('$v').round();

  /// 滴滴没有换坐标的工具。
  @override
  Future<Place> here(double lat, double lng) async => throw _needAmap;

  /* ---------------- 打车 ---------------- */

  @override
  Future<List<RideQuote>> quote(Place from, Place to) async {
    _mustBeLocal(from);
    _mustBeLocal(to);
    return gate.query(() async {
      final m = (await client.call('taxi_estimate', {
        ..._fromTo(from, to),
        'from_name': from.name,
        'to_name': to.name,
      })).map;
      final trace = m['traceId'] as String, at = gate.now();
      return [
        for (final i in (m['items'] as List).whereType<Map<String, dynamic>>())
          if (i['productCategory'] != null)
            RideQuote(
              trace,
              '${i['productCategory']}',
              '${i['productName'] ?? ''}',
              ridePrice('${i['priceText'] ?? ''}'),
              at,
            ),
      ];
    });
  }

  static Map<String, dynamic> _fromTo(Place a, Place b) => {
    'from_lng': degree(a.lng),
    'from_lat': degree(a.lat),
    'to_lng': degree(b.lng),
    'to_lat': degree(b.lat),
  };

  @override
  Future<RideOrder> order(RideQuote q, {String? phone}) async {
    if (!allowOrder) {
      throw const ServiceException(
        ServiceId.didi,
        ServiceErr.denied,
        '还没打开「允许我确认后直接叫车」，去「连接与授权」的滴滴那一行打开',
        code: 'order_off',
        next: 'configure',
      );
    }
    try {
      final id = await gate.write(() async {
        final r = await client.call('taxi_create_order', {
          'product_category': q.category,
          'estimate_trace_id': q.traceId,
          if (phone != null && phone.isNotEmpty) 'caller_car_phone': phone,
        }, timeout: _write);
        // 没给单号不能当成没叫成，交给下面去查。
        return '${r.map['orderId'] ?? (throw const FormatException('没有 orderId'))}';
      });
      return RideOrder(id, RidePhase.matching);
    } on ServiceException catch (e) {
      if (!e.maybeDone) rethrow;
      // 下单没有防重复的参数，绝不重发：先看是不是其实已经叫上了。
      for (final wait in [Duration.zero, recheck]) {
        await Future<void>.delayed(wait);
        try {
          final o = await query();
          if (o != null) return o;
        } on ServiceException {
          // 查也查不了，和没查到一样说。
        }
      }
      throw ServiceException(
        ServiceId.didi,
        ServiceErr.timeout,
        rideUnsure,
        code: e.code,
        maybeDone: true,
        next: 'open_app',
      );
    }
  }

  @override
  Future<RideOrder?> query([String? id]) => gate.query(() async {
    final McpResult r;
    try {
      r = await client.call('taxi_query_order', {'order_id': ?id});
    } on ServiceException catch (e) {
      if (e.code == '-32011') return null;
      rethrow;
    }
    final m = r.data;
    final status = m is Map ? int.tryParse('${m['statusCode']}') : null;
    if (m is! Map || status == null) {
      // 没有进行中的订单时回什么，官方没写。指明了单号还看不懂，才算对方有问题。
      return id == null ? null : throw const FormatException('没有 statusCode');
    }
    final driver = m['driver'] is Map ? m['driver'] as Map : const {};
    final map = m['map'] is Map ? m['map'] as Map : const {};
    String s(Object? v) => v is String ? v.trim() : '';
    num? n(Object? v) => num.tryParse(RegExp(r'\d+(\.\d+)?').stringMatch('${v ?? ''}') ?? '');
    return RideOrder(
      '${id ?? m['orderId'] ?? m['order_id'] ?? ''}',
      switch (status) {
        0 => RidePhase.matching,
        1 => RidePhase.accepted,
        2 => RidePhase.arrived,
        4 => RidePhase.onTrip,
        5 => RidePhase.finished,
        // 官方写明其他都是终止状态。
        _ => RidePhase.cancelled,
      },
      driver: s(driver['name']),
      car: s(driver['carModel']),
      plate: s(driver['carPlate']),
      phone: s(driver['phone']).isEmpty ? null : s(driver['phone']),
      etaMin: n(map['eta'])?.ceil(),
      km: n(map['distanceKm'])?.toDouble(),
    );
  });

  @override
  Future<void> cancel(String id, {String reason = ''}) => gate.write(() async {
    try {
      final r = await client.call('taxi_cancel_order', {
        'order_id': id,
        if (reason.isNotEmpty) 'reason': reason,
      }, timeout: _write);
      if ('${r.map['success']}' != 'true') throw didiError(-32041);
    } on ServiceException catch (e) {
      // 本来就取消了，正是想要的结果。
      if (e.code != '-32040') rethrow;
    }
  }, unsureText: '取消没确认，去滴滴看看这一单还在不在');

  @override
  Future<Uri> appLink(Place from, Place to, {String? category}) async {
    _mustBeLocal(from);
    _mustBeLocal(to);
    return gate.query(() async {
      // 车型这个参数，一份文档写文字，一份写数组，以对方给的定义为准。
      final tool = await client.need('taxi_generate_ride_app_link');
      final r = await client.call('taxi_generate_ride_app_link', {
        ..._fromTo(from, to),
        if (category != null)
          'product_category': tool.types['product_category'] == 'array' ? [category] : category,
      });
      // 链接放在哪个字段官方没写，从整个返回里找第一个。
      final link = _link(r.structured) ?? _link(r.text);
      return link ?? (throw const FormatException('没有链接'));
    });
  }

  /// 拨号、发短信、本地文件这类不是「打开滴滴」，不认。
  static const _never = {'tel', 'sms', 'mailto', 'file', 'content', 'javascript', 'data', 'intent', 'http'};

  static Uri? _link(Object? v) {
    if (v is Map) {
      for (final x in v.values) {
        final u = _link(x);
        if (u != null) return u;
      }
    }
    if (v is! String) return null;
    for (final m in RegExp(r'''[A-Za-z][A-Za-z0-9+.\-]*://[^\s"'<>)\]，。）]+''').allMatches(v)) {
      final u = Uri.tryParse(m[0]!);
      if (u != null && !_never.contains(u.scheme)) return u;
    }
    return null;
  }
}

/// 高德：算路、搜地点、把手机定位换成国内坐标和地名。
///
/// 走 Web 服务接口，不走高德的 MCP，两边认的是同一把 Key：
/// 1. 换坐标 MCP 里没有，反正要走这边；
/// 2. MCP 搜地点不给坐标，每个结果还要再查一次详情，个人 Key 的次数经不起；
/// 3. 这边每个返回字段、每个错误码官方都写了，MCP 的返回没写。
///
/// 出处：https://lbs.amap.com/api/webservice/guide/api/direction 、/georegeo 、/convert ，
/// 搜索是 https://lbs.amap.com/api/webservice/guide/api-advanced/newpoisearch 。
library;

import 'dart:math';

import 'api.dart';
import 'errors.dart';
import 'net.dart';

/// 「经度,纬度」。高德和滴滴都是经度在前；高德要求小数不超过 6 位。
String lngLat(Place p) => '${degree(p.lng)},${degree(p.lat)}';
String degree(double v) => v.toStringAsFixed(6);

/// 两点的直线距离，米。
double metersBetween(Place a, Place b) {
  double rad(double d) => d * pi / 180;
  final dLat = rad(b.lat - a.lat), dLng = rad(b.lng - a.lng);
  final h = pow(sin(dLat / 2), 2) + cos(rad(a.lat)) * cos(rad(b.lat)) * pow(sin(dLng / 2), 2);
  return 2 * 6371000 * asin(min(1, sqrt(h)));
}

class Amap implements MapService {
  Amap(this.gate, this._key, {Uri? base}) : _base = base ?? Uri.parse('https://restapi.amap.com');
  final ServiceGate gate;
  final String _key;
  final Uri _base;

  Future<Map<String, dynamic>> _get(String what, String path, Map<String, String> query) async {
    final r = await gate.net.send(
      ServiceId.amap,
      what,
      'GET',
      _base.replace(path: path, queryParameters: {...query, 'key': _key}),
    );
    if (!r.ok) throw netFailure(ServiceId.amap, 'http:${r.status}', sent: true);
    final j = r.json ?? (throw const FormatException('不是 JSON 对象'));
    if ('${j['status']}' != '1') throw amapError('${j['infocode']} ${j['info']}');
    return j;
  }

  /// 官方写明：没有值的字段回的是空数组，不是空字符串。
  static String _s(Object? v) => v is String ? v.trim() : '';

  static Place? _place(Object? at, String name, {String address = '', String city = '', String? id}) {
    final p = _s(at).split(',');
    if (p.length != 2) return null;
    final lng = double.tryParse(p[0]), lat = double.tryParse(p[1]);
    if (lng == null || lat == null) return null;
    return Place(name, lat, lng, address: address, city: city, id: id);
  }

  /// 手机定位是 GPS 坐标，直接拿去用会偏几百米。
  Future<Place> _gcj(Place p) async {
    if (p.crs != 'wgs84') return p;
    final j = await gate.query(
      () => _get('convert', '/v3/assistant/coordinate/convert', {'locations': lngLat(p), 'coordsys': 'gps'}),
    );
    return _place(j['locations'], p.name, address: p.address, city: p.city) ??
        (throw const ServiceException(
          ServiceId.amap,
          ServiceErr.upstream,
          '高德没换出坐标，过一会儿再试',
          code: 'convert',
        ));
  }

  @override
  Future<RouteInfo> drive(Place from, Place to) async {
    final a = await _gcj(from), b = await _gcj(to);
    return gate.query(() async {
      final j = await _get('drive', '/v3/direction/driving', {
        'origin': lngLat(a),
        'destination': lngLat(b),
        // 10 和高德地图 App 什么都不勾时的走法一样，官方建议用它。
        'strategy': '10',
        'extensions': 'base',
        'nosteps': '1',
      });
      final paths = (j['route'] as Map)['paths'];
      if (paths is! List || paths.isEmpty) throw amapError('20802');
      final p = paths.first as Map;
      return RouteInfo(int.parse('${p['distance']}'), Duration(seconds: int.parse('${p['duration']}')));
    });
  }

  @override
  Future<List<Place>> search(String keywords, {String city = '', Place? near}) async {
    // 官方上限 80 个字符。
    final words = String.fromCharCodes(keywords.trim().runes.take(80));
    if (words.isEmpty) return const [];
    final center = city.isEmpty && near != null ? await _gcj(near) : null;
    return gate.query(() async {
      final j = await _get('search', center == null ? '/v5/place/text' : '/v5/place/around', {
        'keywords': words,
        'page_size': '10',
        if (center != null) ...{
          'location': lngLat(center),
          'radius': '50000',
          'sortrule': 'weight',
        } else if (city.isNotEmpty) ...{
          'region': city,
          'city_limit': 'true',
        },
      });
      return [
        for (final p in (j['pois'] as List? ?? const []).whereType<Map<String, dynamic>>())
          ?_place(
            p['location'],
            _s(p['name']),
            address: '${_s(p['adname'])}${_s(p['address'])}',
            city: _s(p['cityname']),
            id: p['id'] as String?,
          ),
      ];
    });
  }

  @override
  Future<Place> here(double lat, double lng) async {
    final at = await _gcj(Place('', lat, lng, crs: 'wgs84'));
    return gate.query(() async {
      final j = await _get('regeo', '/v3/geocode/regeo', {
        'location': lngLat(at),
        'radius': '300',
        'extensions': 'all',
      });
      final r = j['regeocode'] as Map<String, dynamic>;
      final c = r['addressComponent'] as Map<String, dynamic>? ?? const {};
      String named(Object? v) => v is Map ? _s(v['name']) : '';
      Iterable<Map<String, dynamic>> all(Object? v) => v is List ? v.whereType() : const [];
      final street = c['streetNumber'];
      final name = [
        // 人站在哪个园区、小区里，比旁边哪家店说得清。
        for (final a in all(r['aois']))
          if ('${a['distance']}' == '0') _s(a['name']),
        named(c['building']),
        named(c['neighborhood']),
        for (final p in all(r['pois']).take(1)) _s(p['name']),
        if (street is Map) '${_s(street['street'])}${_s(street['number'])}',
        _s(r['formatted_address']),
      ].firstWhere((x) => x.isNotEmpty, orElse: () => '当前位置');
      // 直辖市的 city 是空的，名字在 province 里。
      final city = _s(c['city']);
      return Place(
        name,
        at.lat,
        at.lng,
        address: _s(r['formatted_address']),
        city: city.isEmpty ? _s(c['province']) : city,
      );
    });
  }

  /// 地址变坐标。只有「测试」按钮用，顺便验证这把 Key 是不是「Web 服务」类型。
  Future<Place> locate(String address) => gate.query(() async {
    final j = await _get('geo', '/v3/geocode/geo', {'address': address});
    final g = (j['geocodes'] as List).whereType<Map<String, dynamic>>().firstOrNull;
    return _place(g?['location'], address) ??
        (throw const ServiceException(ServiceId.amap, ServiceErr.notFound, '高德没找到这个地址', code: 'no_geocode'));
  });
}

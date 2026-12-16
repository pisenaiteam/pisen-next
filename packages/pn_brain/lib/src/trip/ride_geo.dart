/// 从哪出发、去的地方在哪、要走多久。能省的查询都省：地点记住，路程只在该算的时候算。
library;

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../kernel.dart';
import '../live.dart';
import 'cities.dart';
import 'places.dart';
import 'ride_book.dart';

/// 这些时间人多半在家：早上 9 点前、晚上 9 点后、周末。只在拿不到定位时用来挑「家」还是「公司」。待样机定。
const int _kHomeBefore = 9;
const int _kHomeAfter = 21;

/// 开车超过这么久的结果不可信，多半是把地点认到外地去了。
const Duration _kMaxDrive = Duration(hours: 12);

/// 出发的地方。[guess] = 没拿到定位，用的是填过的常用地点，要告诉用户。
class Origin {
  const Origin(this.at, {this.guess = false});
  final Place at;
  final bool guess;
}

final class RideGeo {
  RideGeo(this.k, this.book);
  final Kernel k;
  final RideBook book;

  /// 高德在前；没填高德，或者高德这次没查成，再用滴滴的地图。
  Iterable<MapService> get _maps {
    final map = k.hub.map, ride = k.hub.ride;
    return {?map, if (ride is MapService) ride as MapService};
  }

  /// 定位拿不到、换不成国内坐标时，退到常用地点。都没有就抛错，说清楚该去补哪一样。
  Future<Origin> origin() async {
    final raw = await k.host.places.here(), here = await local(raw);
    if (here != null) return Origin(here);
    final p = await local(_usual(k.now()));
    if (p != null) return Origin(p, guess: true);
    throw raw == null
        ? const BrainError(
            '拿不到你的位置，不知道从哪出发。去手机设置里允许 App 用定位，或者填好常用地点「公司」和「家」。',
            fix: Fix.permission,
            arg: 'location',
            code: 'no_place',
          )
        : k.hub.map == null
        ? const BrainError(
            '手机定位要靠高德换成地图上的位置。去「连接与授权」填上高德的 Key，或者填好常用地点「公司」和「家」。',
            fix: Fix.configure,
            arg: 'amap',
            code: 'notConfigured',
          )
        : const BrainError('这会儿查不到你在地图上的位置，过一会儿再试。', fix: Fix.retry, code: 'no_place');
  }

  /// 换成国内坐标。手机定位、拿定位存下来的常用地点都是 GPS 坐标，直接拿去叫车，司机会停到马路对面。
  Future<Place?> local(Place? p) async {
    if (p == null || !placeOk(p)) return null;
    if (p.crs != 'wgs84') return p;
    for (final m in _maps) {
      try {
        final at = await m.here(p.lat, p.lng);
        if (placeOk(at)) return at;
      } on Object {
        // 换下一家；都不行就当没有。
      }
    }
    return null;
  }

  Place? _usual(DateTime t) {
    final atHome = t.hour < _kHomeBefore || t.hour >= _kHomeAfter || t.weekday > DateTime.friday;
    final pr = k.prefs.value;
    return atHome ? pr.home ?? pr.office : pr.office ?? pr.home;
  }

  /// 「公司」「家」指的是填过的常用地点，没填是 null。这两个词不许拿去搜，搜出来的是附近随便哪家公司。
  Place? named(String words) => kOfficeWords.contains(words)
      ? k.prefs.value.office
      : kHomeWords.contains(words)
      ? k.prefs.value.home
      : null;

  /// 在哪个城市里找：地点原文里写了就用它，没写用人现在的城市，再没有用常住城市。
  String cityFor(String words, Place? near) =>
      citiesIn(words).firstOrNull ??
      (near != null && near.city.isNotEmpty ? bareCity(near.city) : k.prefs.value.homeCity);

  /// 搜地点。空 = 查了，没有。几家都没查成就抛最后那家的错，下次再试。
  /// [raw] 是人写的原文，里面可能带着城市名；[words] 是从它里面洗出来、拿去搜的字。
  Future<List<Place>> find(String words, {Place? near, String? raw}) async {
    final life = book.life;
    final city = cityFor(raw ?? words, near), key = '$city|$words';
    final old = book.geo[key];
    if (old != null) return old.places;
    Object why = const ServiceException(ServiceId.amap, ServiceErr.notConfigured, '还没接上地图，查不了地点。');
    for (final m in _maps) {
      try {
        final r = await m.search(words, city: city, near: near);
        final places = r.where(placeOk).take(10).toList();
        if (life == book.life) book.geo[key] = (at: k.now(), places: places);
        return places;
      } on Object catch (e) {
        why = e;
      }
    }
    throw why;
  }

  /// 开车多久、多远。算不出返回 null，业务按提前 45 分钟。
  Future<RouteInfo?> route(Place from, Place to) async {
    for (final m in _maps) {
      try {
        final r = await k.svc(TraceName.rideRoute, () => m.drive(from, to));
        if (r.meters > 0 && r.duration > Duration.zero && r.duration < _kMaxDrive) return r;
      } on Object {
        // 换下一家。
      }
    }
    return null;
  }
}

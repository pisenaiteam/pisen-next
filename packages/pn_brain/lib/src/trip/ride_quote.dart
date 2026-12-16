/// 估一次价要问的：从哪上车、去哪、多少钱、路上多久。只问，不改当前这一单。
library;

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'places.dart';
import 'ride_book.dart';
import 'ride_geo.dart';
import 'ride_text.dart';
import 'util.dart';

/// 出行计划算过的路程，这么久以内直接用，省一次查询。
const Duration _kRouteFresh = Duration(minutes: 15);

/// 车型最多看这么多种，再多屏上也放不下。
const int _kMaxQuotes = 20;

/// 问到的。[to] 为空 = 没认准去哪：[many] 有东西就让人挑，也没有就是没找到。
typedef Quoted = ({
  Origin from,
  Place? to,
  List<Place> many,
  List<RideQuote> quotes,
  int? routeS,
  int? distM,
});

/// 默认先看哪种车。
RideQuote plainQuote(List<RideQuote> all) =>
    all.where((q) => q.name.contains('快车')).firstOrNull ??
    all.where((q) => !isLux(q.name)).firstOrNull ??
    all.first;

final class RideQuoter {
  RideQuoter(this.k, this.geo);
  final Kernel k;
  final RideGeo geo;

  RideService need() =>
      k.hub.ride ??
      (throw const BrainError('还没接上滴滴，去手机上填。', fix: Fix.configure, arg: 'didi', code: 'notConfigured'));

  /// 要去哪：说的话优先，其次是日程里的地点。「公司」「家」换成填过的常用地点。
  (String, Place?) where(String? words, String? place) {
    final said = cut(words ?? '', 90), raw = (place ?? '').trim();
    final s = said.isEmpty ? placeWords(raw) : placeWords(said) ?? said;
    if (s == null) {
      throw BrainError(
        raw.isEmpty
            ? '还不知道要去哪。给日程填上地点，或者直接说「打车去虹桥站」。'
            : '日程里写的「${cut(raw, 48)}」认不出具体是哪里。在日历里写清楚一点，或者直接说「打车去虹桥站」。',
        code: 'no_dest',
      );
    }
    if (!isUsual(s)) return (s, null);
    final at = geo.named(s);
    if (at == null) throw BrainError('还没填「$s」在哪。去手机的「常用地点」里填一下。', code: 'no_usual');
    return (at.name, at);
  }

  /// [words] 拿去搜的字，[raw] 人写的原文。[known] 已经认准的地方：人挑过、常用地点、出行计划里算过的。
  Future<Quoted> ask(
    RideService svc, {
    required String id,
    required String words,
    required String raw,
    Place? known,
    RidePlan? plan,
  }) async {
    final from = await _pickup(svc, id);
    final spot = known == null ? null : await geo.local(known);
    if (known != null && spot == null) {
      throw BrainError('这会儿查不到「${known.name}」在地图上的位置，过一会儿再试。', fix: Fix.retry, code: 'no_place');
    }
    final city = spot != null && spot.city.isNotEmpty ? spot.city : geo.cityFor(raw, from.at);
    if (spot == null && city.isEmpty) {
      throw BrainError('不知道你在哪个城市，找不到「$words」。去手机的「常用地点」里填上所在城市。', code: 'no_city');
    }
    final got = await k.svc(
      TraceName.rideQuote,
      () async {
        final (to, many) = await _dest(svc, words, spot, city, from.at);
        if (to == null) return (to: null, many: many, quotes: const <RideQuote>[], road: null as (int, int)?);
        final road = _road(plan, from.at, to);
        final quotes = sane(await svc.quote(from.at, to));
        return (to: to, many: many, quotes: quotes, road: await road);
      },
      s: id,
      ok: (r) => r.quotes.isEmpty ? null : (a: null, b: r.quotes.length, c: null),
    );
    if (got.quotes.isEmpty) _none(got.to == null ? 'no_place' : 'no_quote');
    return (
      from: from,
      to: got.to,
      many: got.many,
      quotes: got.quotes,
      routeS: got.road?.$1,
      distM: got.road?.$2,
    );
  }

  /// 同一段路再估一次。
  Future<List<RideQuote>> again(RideService svc, RideJob j) async {
    final r = await k.svc(
      TraceName.rideQuote,
      () async => sane(await svc.quote(j.from!, j.to!)),
      s: j.actId,
      ok: (r) => r.isEmpty ? null : (a: null, b: r.length, c: null),
    );
    if (r.isEmpty) _none('no_quote');
    return r;
  }

  void _none(String why) => k.trace(TraceName.rideQuote, ok: false, s: why);

  /// 车要开到滴滴认得的那个点，所以终点用它自己搜出来的；它没有这一处，再用已经认准的坐标。
  /// 「公司」「家」不拿去搜：搜出来的是附近随便哪家公司。
  static Future<(Place?, List<Place>)> _dest(
    RideService svc,
    String words,
    Place? spot,
    String city,
    Place near,
  ) async {
    if (spot != null && isUsual(spot.name)) return (spot, const <Place>[]);
    try {
      final found = await svc.search(spot?.name ?? words, city: city, near: near);
      if (spot != null) return (sameSpot(spot, found) ?? spot, const <Place>[]);
      final r = pickPlace(words, found);
      return (r.one, r.many);
    } on ServiceException {
      if (spot == null) rethrow;
      return (spot, const <Place>[]);
    }
  }

  /// 上车点。滴滴自己给的地名司机才认得，问不到就用地图给的。
  Future<Origin> _pickup(RideService svc, String id) async {
    final t0 = k.now();
    final Origin o;
    try {
      o = await geo.origin();
    } on BrainError catch (e) {
      k.trace(TraceName.rideFrom, ok: false, a: k.now().difference(t0).inMilliseconds, s: e.code);
      rethrow;
    }
    k.trace(TraceName.rideFrom, a: k.now().difference(t0).inMilliseconds, s: id);
    if (o.guess) return o;
    try {
      final named = await svc.nameOf(o.at);
      return placeOk(named) ? Origin(named) : o;
    } on ServiceException {
      return o;
    }
  }

  /// 秒和米。出行计划刚算过同一段路就直接用。
  Future<(int, int)?> _road(RidePlan? p, Place from, Place to) async {
    final at = p?.dest, s = p?.routeS, m = p?.distM;
    if (at != null && s != null && m != null) {
      if (!passed(p!.calcAt, _kRouteFresh, k.now()) && metersBetween(at, to) <= kSamePlaceM) return (s, m);
    }
    final r = await geo.route(from, to);
    return r == null ? null : (r.duration.inSeconds, r.meters);
  }

  /// 对方给的报价先检查：缺编号的下不了单，没价格的没法让人确认。
  static List<RideQuote> sane(List<RideQuote> all) => [
    for (final q in all.take(_kMaxQuotes))
      if (q.traceId.isNotEmpty &&
          q.category.isNotEmpty &&
          q.name.trim().isNotEmpty &&
          q.priceText.trim().isNotEmpty)
        RideQuote(q.traceId, q.category, cut(q.name, 48), cut(q.priceText, 24), q.at),
  ];
}

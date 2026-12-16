/// 日程里哪几场要买机票（docs/08 第 4 节）：14 天内、4 小时以外、在 800 公里以外的城市、日程里看不到已经订了票。
///
/// 拿不准的一律不算：少推一张卡，好过对着一场线上会说「还没订票」。
library;

import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../kernel.dart';
import '../plan/rules.dart' show isRealPlace;
import 'cities.dart';
import 'places.dart';
import 'price_book.dart';
import 'util.dart';

const Duration _kAhead = Duration(days: 14);
const Duration kPriceSoonest = Duration(hours: 4);

/// 直线这么远才比机票，再近坐高铁更快。
const double _kFlyM = 800 * 1000;

/// 同一个城市、隔得不到这么久的几场是同一趟，只看最早的那场。待样机定。
const Duration _kSameTrip = Duration(days: 3);

/// 日程前后这么久里有去那边的机票、高铁，就算订过了。待样机定。
const Duration _kTicketBefore = Duration(days: 2), _kTicketAfter = Duration(days: 1);

/// 这么快就要到的，从人现在在的城市走；再远的从常住的城市走。待样机定。
const Duration _kSoon = Duration(hours: 24);

/// 一遍里最多去地图上问几个地点，剩下的下一遍再问。
const int _kMaxAsk = 4;

/// 地图没查成，隔这么久再问。日程每变一下都会重看一遍，断网时不能跟着一遍遍白问。待样机定。
const Duration _kMapRetry = Duration(minutes: 30);

/// 定位的结果用这么久：重看一遍不用再定一次位。待样机定。
const Duration _kHereKeep = Duration(minutes: 10);

/// 国内航空公司的代码。只认这些，「FY2026 预算」才不会被当成航班号。
const String _kLines =
    '3U|8L|9C|9H|A6|AQ|BK|CA|CN|CZ|DR|DZ|EU|FM|FU|G5|GJ|GS|GT|GX|GY|HO|HU|JD|KN|KY|LT|MF|MU|NS|OQ|PN|QW|RY|SC|TV|UQ|Y8|ZH|'
    'CX|HX|UO|KA|NX|CI|BR';

/// 说明已经有票了。
final _ticket = RegExp(
  '航班|飞机|机票|登机|值机|高铁|动车|火车|列车|车次|'
  '(?<![A-Za-z0-9])(?:$_kLines)\\d{3,4}(?![A-Za-z0-9])|(?<![A-Za-z0-9])[GDCZTK]\\d{1,4}次',
);

/// 「记得订去上海的机票」：提醒自己去买票的。既不是已经有票，也不是那一刻要到上海。
final _toBuy = RegExp(r'[订买抢看比](?![了好到完]).{0,8}票');

/// 一场要买票的日程。
typedef Need = ({DayEvent e, String from, String to});

final class PriceScout {
  PriceScout(this.k, this.book);
  final Kernel k;
  final PriceBook book;

  /// 这一遍里问了地图几次。[more] = 问够了，还有地点要等下一遍。
  int _asked = 0;
  bool more = false;
  DateTime? _failedAt;
  (DateTime, String)? _spot;

  /// 换人用了、停掉了：记在内存里的也不留。
  void forget() {
    _failedAt = null;
    _spot = null;
  }

  /// 从哪个城市出发：常住城市；没填就看定位，再看常用地点。都没有是空的，要先问人。
  Future<String> home() async {
    final p = k.prefs.value;
    if (p.homeCity.isNotEmpty) return bareCity(p.homeCity);
    final here = await _here();
    if (here.isNotEmpty) return here;
    for (final at in [?p.office, ?p.home]) {
      final c = at.city.isNotEmpty ? bareCity(at.city) : cityNear(at);
      if (c.isNotEmpty) return c;
    }
    return '';
  }

  /// 人现在在哪个城市，拿不到是空的。手机只给经纬度，查表就够了，不用花一次地图查询。
  Future<String> _here() async {
    final now = k.now(), old = _spot;
    if (old != null && !passed(old.$1, _kHereKeep, now)) return old.$2;
    final p = await k.host.places.here();
    if (p == null || !placeOk(p)) return '';
    final city = p.city.isNotEmpty ? bareCity(p.city) : cityNear(p);
    _spot = (now, city);
    return city;
  }

  /// 为 [start] 那场从哪个城市走。
  Future<String> from(DateTime start) async {
    final here = start.difference(k.now()) < _kSoon ? await _here() : '';
    return here.isEmpty ? home() : here;
  }

  /// 要买票的几场，近的在前。null = 不知道人在哪个城市，没法判断。
  Future<List<Need>?> needs() async {
    _asked = 0;
    more = false;
    final now = k.now();
    final all = [
      for (final e in k.agenda.events.value)
        if (!e.raw.cancelled && e.raw.myReply != Reply.declined) e,
    ]..sort((a, b) => a.raw.start.compareTo(b.raw.start));
    final near = all.where(
      (e) =>
          e.raw.joinUrl == null &&
          !_errand(e.raw) &&
          e.raw.start.isAfter(now.add(kPriceSoonest)) &&
          e.raw.start.isBefore(now.add(_kAhead)),
    );
    String? base, here;
    final out = <Need>[];
    for (final e in near) {
      base ??= await home();
      if (base.isEmpty) return null;
      final to = await cityOf(e.raw, base);
      if (to == null || !_far(base, to) || _sameTrip(all, e, to) || _hasTicket(all, e.raw, to)) continue;
      here ??= await _here();
      if (here == to) continue;
      final from = here.isNotEmpty && e.raw.start.difference(now) < _kSoon ? here : base;
      if (_far(from, to)) out.add((e: e, from: from, to: to));
    }
    return out;
  }

  /// 在哪个城市。地点里写了城市就用它；没写地点的看标题里说去哪；只写了大楼名的去地图上找。
  /// 会议室、线上会议是 null。[must] = 用户自己问的，不管这一遍问过地图几次。
  Future<String?> cityOf(CalEvent e, String from, {bool must = false}) async {
    final place = e.place.trim(), named = citiesIn(place).firstOrNull;
    if (named != null) return named;
    if (place.isEmpty) return cityToGo(e.title);
    if (!isRealPlace(place)) return null;
    final words = placeWords(place);
    final found = words == null ? '' : await _onMap(words, from, must);
    return found.isEmpty ? cityToGo(e.title) : found;
  }

  /// 先在本地找，本地有这么个地方就是本地；没有再全国找，搜出来的都在同一个城市才算数。
  Future<String> _onMap(String words, String from, bool must) async {
    final known = book.cities[words], map = k.hub.map;
    if (known != null) return known;
    if (map == null || (!must && !passed(_failedAt, _kMapRetry, k.now()))) return '';
    if (!must && _asked >= _kMaxAsk) {
      more = true;
      return '';
    }
    _asked++;
    try {
      final close = pickPlace(words, await map.search(words, city: from));
      var city = close.one != null || close.many.isNotEmpty ? from : '';
      if (city.isEmpty) {
        final r = pickPlace(words, await map.search(words));
        final all = {
          for (final p in [?r.one, ...r.many]) p.city.isEmpty ? cityNear(p) : bareCity(p.city),
        };
        if (all.length == 1) city = all.single;
      }
      return book.cities[words] = city;
    } on Object {
      _failedAt = k.now();
      return '';
    }
  }

  static bool _far(String a, String b) {
    final x = cityPoint(a), y = cityPoint(b);
    return x != null && y != null && metersBetween(x, y) > _kFlyM;
  }

  /// 前两天就在那边有安排，这场是同一趟里的。
  bool _sameTrip(List<DayEvent> all, DayEvent e, String to) => all.any((x) {
    final gap = e.raw.start.difference(x.raw.start);
    final first = gap > Duration.zero || (gap == Duration.zero && x.id.compareTo(e.id) < 0);
    return x.id != e.id && first && gap <= _kSameTrip && x.raw.joinUrl == null && written(x.raw) == to;
  });

  static bool _errand(CalEvent e) => _toBuy.hasMatch('${e.title} ${e.place}');

  /// 这场要去哪个城市，不用问地图就知道的才有。
  String? written(CalEvent e) {
    if (_errand(e)) return null;
    final place = e.place.trim();
    return citiesIn(place).firstOrNull ??
        (place.isEmpty ? cityToGo(e.title) : book.cities[placeWords(place)]);
  }

  /// 日程里有去那边的票：这一场自己就是航班，或者前两天里有一条。
  static bool _hasTicket(List<DayEvent> all, CalEvent e, String to) => all.any((x) {
    final text = '${x.raw.title} ${x.raw.place}', gap = x.raw.start.difference(e.start);
    final near = gap >= -_kTicketBefore && gap <= _kTicketAfter;
    if (!near || !_ticket.hasMatch(text) || _errand(x.raw)) return false;
    final at = citiesIn(text);
    return at.isEmpty || at.contains(to);
  });
}

/// 外面几家服务的替身：高德、滴滴、卖机票的。数得清问了什么、问了几次，能演慢、没网、没回音其实办成了。
///
/// App 被杀时它们照样在：测试台给每次启动各接一条线（[Wire]），App 没了，那条线上的请求就再也回不来。
library;

import 'dart:async';

import 'package:pn_services/pn_services.dart';

/// 一次启动用的线。
class Wire {
  bool dead = false;

  Future<T> call<T>(Future<T> f) async {
    try {
      final r = await f;
      if (!dead) return r;
    } on Object {
      if (!dead) rethrow;
    }
    return Completer<T>().future;
  }
}

ServiceException oops(
  ServiceErr kind, {
  ServiceId from = ServiceId.didi,
  String text = '滴滴没回应，过一会儿再试',
  bool maybe = false,
}) => ServiceException(from, kind, text, maybeDone: maybe);

/// 共用的那一套：记下来、等一会儿、该出错时出错。
mixin _Scripted {
  /// 问过什么，按先后。
  final did = <String>[];

  /// 操作名 → 抛什么。留着不拿掉就一直错。
  final fail = <String, Object>{};
  final lag = <String, Duration>{};

  int count(String op) => did.where((s) => s.split(' ').first == op).length;

  Future<T> run<T>(String op, T Function() f, {String more = ''}) async {
    did.add('$op $more'.trim());
    await Future<void>.delayed(lag[op] ?? Duration.zero);
    if (fail[op] case final Object e) throw e;
    return f();
  }
}

/// 高德：一张小地图，按名字找。
class Amap with _Scripted {
  Amap(this.places);
  List<Place> places;
  RouteInfo road = const RouteInfo(12000, Duration(minutes: 35));
  MapService on(Wire w) => _AmapOn(this, w);

  /// 和真的一样认得松：「星巴克海岸城店」「星巴克 海岸城店」都搜得到「星巴克（海岸城店）」。
  List<Place> find(String words, String city) {
    String bare(String s) => s.replaceAll(RegExp(r'[\s（）()]'), '');
    final q = bare(words);
    return [
      for (final p in places)
        if ((city.isEmpty || p.city == city) &&
            (bare(p.name).contains(q) || q.contains(bare(p.name)) || bare(p.address).contains(q)))
          p,
    ];
  }
}

class _AmapOn implements MapService {
  _AmapOn(this.a, this.w);
  final Amap a;
  final Wire w;
  @override
  Future<RouteInfo> drive(Place from, Place to) =>
      w(a.run('drive', () => a.road, more: '${from.name}→${to.name}'));
  @override
  Future<List<Place>> search(String keywords, {String city = '', Place? near}) =>
      w(a.run('search', () => a.find(keywords, city), more: '$keywords|$city'));
  @override
  Future<Place> here(double lat, double lng) => w(a.run('here', () => Place('科兴科学园', lat, lng, city: '深圳')));
}

/// 滴滴：真有一单在外面走，[cur] 就是它。
class Didi with _Scripted {
  Didi(this.map, this.now);

  /// 它自己的地图，和高德认的地方一样。
  final Amap map;
  final DateTime Function() now;
  bool canOrder = true;
  RideOrder? cur;

  /// 下单时抛错，可车其实叫上了。
  bool landed = false;
  String eco = '约 ¥38', lux = '约 ¥72';
  bool hasLux = true;
  Uri? link = Uri.parse('https://example.invalid/didi');
  int _traces = 0;

  /// 给了就替掉报价。
  List<RideQuote>? quotes;

  /// 没填高德时，滴滴自己也能当地图用。
  bool asMap = false;
  RideService on(Wire w) => asMap ? _DidiMapOn(this, w) : _DidiOn(this, w);

  /// 这一单走到哪了，测试里直接改。
  void go(RidePhase p, {int? eta, String plate = '粤B·D2741', String car = '白色比亚迪秦', String id = 'o1'}) =>
      cur = p == RidePhase.matching
      ? RideOrder(id, p)
      : RideOrder(id, p, driver: '王师傅', car: car, plate: plate, phone: '13800138000', etaMin: eta);

  int get orders => count('order');
}

class _DidiOn implements RideService {
  _DidiOn(this.d, this.w);
  final Didi d;
  final Wire w;
  @override
  bool get canOrder => d.canOrder;
  @override
  Future<List<Place>> search(String keywords, {required String city, Place? near}) =>
      w(d.run('search', () => d.map.find(keywords, city), more: '$keywords|$city'));
  @override
  Future<Place> nameOf(Place here) =>
      w(d.run('nameOf', () => Place('科兴科学园B座', here.lat, here.lng, city: '深圳')));
  @override
  Future<List<RideQuote>> quote(Place from, Place to) => w(
    d.run('quote', () {
      final t = 'trace-${++d._traces}';
      return d.quotes ??
          [RideQuote(t, '1', '快车', d.eco, d.now()), if (d.hasLux) RideQuote(t, '8', '专车', d.lux, d.now())];
    }, more: '${from.name}→${to.name}'),
  );
  @override
  Future<RideOrder> order(RideQuote q, {String? phone}) {
    if (d.landed || d.fail['order'] == null) d.cur = const RideOrder('o1', RidePhase.matching);
    return w(d.run('order', () => d.cur!, more: '${q.name} ${q.traceId}'));
  }

  @override
  Future<RideOrder?> query([String? id]) => w(
    d.run('query', () {
      final o = d.cur;
      if (id != null) return o?.id == id ? o : null;
      return o == null || o.phase == RidePhase.finished || o.phase == RidePhase.cancelled ? null : o;
    }, more: id ?? ''),
  );
  @override
  Future<void> cancel(String id, {String reason = ''}) =>
      w(d.run('cancel', () => d.cur = RideOrder(id, RidePhase.cancelled), more: id));
  @override
  Future<Uri> appLink(Place from, Place to, {String? category}) =>
      w(d.run('appLink', () => d.link ?? (throw oops(ServiceErr.upstream)), more: to.name));
}

class _DidiMapOn extends _DidiOn implements MapService {
  _DidiMapOn(super.d, super.w);
  @override
  Future<List<Place>> search(String keywords, {String city = '', Place? near}) =>
      super.search(keywords, city: city, near: near);
  @override
  Future<RouteInfo> drive(Place from, Place to) => w(d.run('drive', () => d.map.road));
  @override
  Future<Place> here(double lat, double lng) => w(d.run('here', () => Place('科兴科学园', lat, lng, city: '深圳')));
}

/// 一家卖机票的。只给问的那一天的。
class Shop with _Scripted {
  Shop(this.platform, this.offers, {this.left = 50});
  final String platform;
  List<FlightOffer> offers;
  int? left;
  FlightService on(Wire w) => _ShopOn(this, w);
  int get asked => did.length;
}

class _ShopOn implements FlightService {
  _ShopOn(this.s, this.w);
  final Shop s;
  final Wire w;
  @override
  String get platform => s.platform;
  @override
  int? get leftToday => s.left;
  @override
  Future<List<FlightOffer>> search(String fromCity, String toCity, DateTime day, {bool directOnly = false}) {
    if (s.left case final int n) s.left = n - 1;
    return w(
      s.run(
        '$fromCity-$toCity',
        () => [
          for (final o in s.offers)
            if (o.dep.year == day.year && o.dep.month == day.month && o.dep.day == day.day) o,
        ],
        more: '${day.month}/${day.day}',
      ),
    );
  }
}

/// [dep]、[arr] 写「11-27 07:50」。
FlightOffer flight(
  String shop,
  String no,
  String dep,
  String arr,
  int yuan, {
  String airline = '中国东方航空',
  String from = '宝安国际机场T3',
  String to = '虹桥国际机场T2',
  bool direct = true,
  String? link,
}) => FlightOffer(
  platform: shop,
  airline: airline,
  no: no,
  dep: DateTime.parse('2026-$dep:00'),
  arr: DateTime.parse('2026-$arr:00'),
  depAirport: from,
  arrAirport: to,
  price: yuan,
  direct: direct,
  link: link == null ? null : Uri.parse(link),
);

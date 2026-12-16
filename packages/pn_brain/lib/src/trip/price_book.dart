/// 比价要记住的全部东西，存在 price.json：每一趟查到了什么、选了哪个、自动查过几次、地点在哪个城市。
library;

import '../kernel.dart';
import 'board.dart';
import 'price_pick.dart';
import 'util.dart';

const String kPriceFile = 'price.json';

/// 价格多久算过期（调研 01 第 3.4 节：航班价 10 分钟就不准）。也是缓存的时长，和背夹用同一个数（pn_price.c）。
const Duration kPriceTtl = Duration(minutes: 10);

/// 最多记几趟，多了先扔没有日程的、再扔早的。
const int _kMaxTrips = 12;

/// 地点在哪个城市，记这么多条。地址很少换城市，不用定期重查。
const int _kMaxCities = 80;

/// 一趟要买机票的行程。
final class PriceTrip {
  PriceTrip(
    this.id, {
    required this.from,
    required this.to,
    required this.day,
    required this.on,
    this.eventId,
    this.start,
    this.title = '',
    this.place = '',
  });

  /// 日程编号；没有日程、只是说了一句「看看周五去上海的机票」的，自己编一个，同样的话编出来一样。
  final String id;
  final String? eventId;
  final String from;
  final String to;

  /// 查哪天的航班（零点）。
  final DateTime day;

  /// 哪天要在那边（零点）：日程那天；没有日程就是查的那天。早一天走的，按它说「前一晚走」。
  final DateTime on;

  /// 几点要到。没有日程、或者是全天的，是 null，不判断赶不赶得上。
  final DateTime? start;

  /// 日程的标题和地点原文。地点变了，这份结果就不算数了。
  final String title;
  final String place;

  /// 这份结果的编号，也是背夹上这一次比价的编号。
  String actId = '';

  /// 什么时候查成的。null = 还没查成过。
  DateTime? at;
  List<Flight> found = const [];

  /// 没查到的是哪几家 → 原因（[ServiceErr] 的名字）。
  Map<String, String> missed = const {};

  /// 只看直飞。[said] = 用户自己要求的，才告诉背夹；不然会盖掉他在背夹上点的。
  bool direct = false;
  bool said = false;

  /// 选了哪一班（[Flight.id]），已经在手机上打开。
  String pick = '';

  /// 用户说自己订，这一趟不再管。
  bool own = false;

  /// 这份结果是自己查出来的，要推一张卡告诉他。他自己问过的就不用再推了。
  bool auto = false;

  /// 上次自动查是什么时候，那一天查过几次。先记次数再去查，重启多少遍也不会多花。
  DateTime? autoAt;
  int autoN = 0;

  /// 不用再查一遍。一班都没有、又有一家没查到的，再问时重新查：说不定有的就在那一家。
  bool fresh(DateTime now) =>
      at != null && !passed(at, kPriceTtl, now) && (found.isNotEmpty || missed.isEmpty);

  /// 他已经定了：选了一班，或者说自己订。
  bool get settled => own || pick.isNotEmpty;

  List<Choice> picks(DateTime now) => choose(found, now: now, day: on, start: start, direct: direct);

  /// 里面有没有赶得上的。
  bool hit(List<Flight> all, DateTime now) =>
      choose(all, now: now, day: on, start: start).any((c) => !c.late);

  Flight? get picked => found.where((f) => f.id == pick).firstOrNull;

  Map<String, dynamic> json() => {
    'id': id,
    'event_id': ?eventId,
    'from': from,
    'to': to,
    'day': ms(day),
    'on': ms(on),
    'start': ?ms(start),
    'title': title,
    'place': place,
    'act_id': actId,
    'at': ?ms(at),
    'found': [for (final f in found) f.json()],
    'missed': missed,
    if (direct) 'direct': true,
    if (said) 'said': true,
    if (pick.isNotEmpty) 'pick': pick,
    if (own) 'own': true,
    if (auto) 'auto': true,
    'auto_at': ?ms(autoAt),
    'auto_n': autoN,
  };

  static PriceTrip? restore(Object? v) {
    final m = mapOf(v);
    final id = strOf(m?['id']), to = strOf(m?['to']), day = atMs(m?['day']);
    if (m == null || id.isEmpty || to.isEmpty || day == null) return null;
    return PriceTrip(
        id,
        from: strOf(m['from']),
        to: to,
        day: day,
        on: atMs(m['on']) ?? day,
        eventId: strOrNull(m['event_id']),
        start: atMs(m['start']),
        title: strOf(m['title']),
        place: strOf(m['place']),
      )
      ..actId = strOf(m['act_id'])
      ..at = atMs(m['at'])
      ..found = [
        if (m['found'] case final List<dynamic> l)
          for (final f in l) ?Flight.from(f),
      ]
      ..missed = {for (final e in (mapOf(m['missed']) ?? const {}).entries) e.key: strOf(e.value)}
      ..direct = m['direct'] == true
      ..said = m['said'] == true
      ..pick = strOf(m['pick'])
      ..own = m['own'] == true
      ..auto = m['auto'] == true
      ..autoAt = atMs(m['auto_at'])
      ..autoN = intOf(m['auto_n']) ?? 0;
  }
}

final class PriceBook {
  PriceBook(this.k);
  final Kernel k;

  /// 停过或清空过就换一个新的：在那之前发出去的请求，回来以后不作数。
  Object life = Object();
  bool _shut = false;

  final trips = <String, PriceTrip>{};

  /// 地点 → 在哪个城市。空 = 查过，说不准。
  final cities = <String, String>{};

  /// 背夹手上那份是哪一趟的。它只放得下一份，别的趟变了不用告诉它。[owe] = 这份变过，还没送到。
  String last = '';
  bool owe = false;

  /// 手机上挂着什么。
  late final board = Board(k, 'price');

  Future<void> load() async {
    _shut = false;
    board.forget();
    final was = life, m = await k.store.json(kPriceFile);
    if (m == null || was != life) return;
    for (final t in mapsOf(m['trips']).map(PriceTrip.restore).nonNulls) {
      trips[t.id] = t;
    }
    for (final e in (mapOf(m['cities']) ?? const {}).entries) {
      cities[e.key] = strOf(e.value);
    }
    last = strOf(m['last']);
    owe = m['owe'] == true;
    board.read(m);
  }

  /// 存不下返回 false。
  Future<bool> save() async {
    if (_shut) return false;
    while (trips.length > _kMaxTrips) {
      final old = trips.values.where((t) => t.eventId == null).firstOrNull ?? trips.values.first;
      trips.remove(old.id);
    }
    while (cities.length > _kMaxCities) {
      cities.remove(cities.keys.first);
    }
    try {
      await k.store.putJson(kPriceFile, {
        'trips': [for (final t in trips.values) t.json()],
        'cities': cities,
        'last': last,
        if (owe) 'owe': true,
        ...board.json(),
      });
      return true;
    } on Object {
      return false;
    }
  }

  /// 停了：内存里的不要了，也不许再往盘上写，盘上那份留给下次启动。手机上挂着的也留着，下次启动照盘上的接着管。
  void close() {
    clear();
    _shut = true;
  }

  void clear() {
    life = Object();
    trips.clear();
    cities.clear();
    last = '';
    owe = false;
  }
}

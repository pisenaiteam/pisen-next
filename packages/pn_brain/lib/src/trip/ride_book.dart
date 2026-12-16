/// 叫车要记住的全部东西，存在 ride.json：每场日程的出行计划、当前这一单、不再推的日程、搜过的地点。
/// 手机随时会杀掉 App，所以内存里有什么，盘上就有什么。
library;

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../kernel.dart';
import 'board.dart';
import 'places.dart';
import 'util.dart';

const String kRideFile = 'ride.json';

/// 出发点前多久弹卡（docs/08 第 4 节）。
const Duration kCardAhead = Duration(minutes: 10);

/// 搜过的地点留多久：地址很少变，同一个地方每周开会不用每次花一次查询。
const Duration _kGeoKeep = Duration(days: 30);
const int _kGeoMax = 60;

/// 这一趟该不该推叫车。
enum Reach {
  /// 还没算，或者算不出来：照样按时间提醒。
  unknown,

  /// 走路就到，不推。
  near,
  go,

  /// 外地，先买票，叫车没有用。
  far,
}

/// 一场日程的出行计划。
final class RidePlan {
  RidePlan(this.eventId, {required this.start, required this.place, required this.words});
  final String eventId;

  /// 日程的开始时间和地点原文，变了就要重新算。
  DateTime start;
  final String place;

  /// 拿去搜的字：从 [place] 里洗出来的，或者用户对着卡改的「改去虹桥站」。
  String words;

  Place? dest;

  /// 同名的好几处，等人挑。
  List<Place> options = const [];
  Reach reach = Reach.unknown;
  int? routeS;
  int? distM;

  /// 几点该出门。卡上写的就是它，路况变化不到 5 分钟时不动。
  DateTime? depart;

  /// 上次算的时间；null = 要重新算。
  DateTime? calcAt;
  bool lux = false;

  /// 用户说过「晚 10 分钟再提醒」，用它代替出发前 10 分钟。
  DateTime? remindAt;

  /// 几点弹卡：用户改过的优先，不然是出发前 10 分钟（docs/08 第 4 节）。[depart] 算好了才能用。
  DateTime get shows => remindAt ?? depart!.subtract(kCardAhead);

  /// 算好了，也值得叫车。
  bool get go => depart != null && reach != Reach.near && reach != Reach.far;

  Map<String, dynamic> json() => {
    'start': ms(start),
    'place': place,
    'words': words,
    if (dest != null) 'dest': placeJson(dest!),
    if (options.isNotEmpty) 'options': [for (final p in options) placeJson(p)],
    'reach': reach.name,
    'route_s': ?routeS,
    'dist_m': ?distM,
    'depart': ?ms(depart),
    'calc_at': ?ms(calcAt),
    if (lux) 'lux': true,
    'remind_at': ?ms(remindAt),
  };

  static RidePlan? from(String eventId, Object? v) {
    final m = mapOf(v);
    final start = atMs(m?['start']), words = strOf(m?['words']);
    if (m == null || start == null || words.isEmpty) return null;
    return RidePlan(eventId, start: start, place: strOf(m['place']), words: words)
      ..dest = placeFrom(m['dest'])
      ..options = [for (final p in mapsOf(m['options'])) ?placeFrom(p)]
      ..reach = enumOf(Reach.values, m['reach']) ?? Reach.unknown
      ..routeS = intOf(m['route_s'])
      ..distM = intOf(m['dist_m'])
      ..depart = atMs(m['depart'])
      ..calcAt = atMs(m['calc_at'])
      ..lux = m['lux'] == true
      ..remindAt = atMs(m['remind_at']);
  }
}

/// 在哪按的「确认」。决定那场日程的出发卡由谁收。
enum Via {
  phone,

  /// 在背夹上，但不是从出发卡点进去的。
  clip,

  /// 从出发卡点进去的：背夹自己把那张卡收进「已处理」。
  card,
}

/// 当前这一单。从估价开始，到清掉为止。
final class RideJob {
  RideJob({
    required this.actId,
    required this.cardId,
    this.eventId,
    this.place = '',
    required this.st,
    required this.stAt,
  }) : at = stAt;

  /// 动作编号，也是背夹上这一单的编号。
  final String actId;

  /// 推送卡和「今天」那张卡共用的编号。
  final String cardId;
  final String? eventId;

  /// 估价时日程上写的地点。没变的话，再估一次还去同一处，不用重新找。
  final String place;

  ERideSt st;
  DateTime stAt;
  Via via = Via.phone;

  /// 起点终点。在滴滴里已经有的单子不知道从哪到哪，是 null。
  Place? from;
  Place? to;
  int? routeS;
  int? distM;
  DateTime? depart;

  List<RideQuote> quotes = const [];

  /// 选中的车型，对应 [RideQuote.category]。
  String category = '';

  /// 这个价格什么时候摆到人面前的。在它之前按的「确认」，确认的不是这个价格。
  DateTime? shownAt;

  String? orderId;

  /// 什么时候把下单请求发出去的。
  DateTime? sentAt;
  String driver = '';
  String car = '';
  String plate = '';
  int? etaMin;

  /// 这份状态是什么时候知道的。查失败时不动它，背夹据此写「N 分钟前更新」。
  DateTime at;

  /// 要特别说一句的。不带句号，用的地方自己加。
  String note = '';

  /// 连着几次查不到这一单。
  int misses = 0;

  /// 是用户自己取消的。
  bool byMe = false;

  /// 「还没找到司机」说过了，不反复说。
  bool slow = false;

  /// 日程已经没了，提醒过「车还叫着」。
  bool lone = false;

  RideQuote? get quote => quotes.where((q) => q.category == category).firstOrNull;

  /// 车已经在叫、在路上，或者不知道叫没叫成：这时不许再叫一辆。
  bool get live => const {
    ERideSt.submit,
    ERideSt.match,
    ERideSt.called,
    ERideSt.arrived,
    ERideSt.trip,
    ERideSt.unknown,
  }.contains(st);

  /// 只有一个价格，还没叫。
  bool get priced => st == ERideSt.estimate || st == ERideSt.expired;

  void turn(ERideSt s, DateTime now) {
    st = s;
    stAt = now;
    at = now;
  }

  Map<String, dynamic> json() => {
    'act_id': actId,
    'card_id': cardId,
    'event_id': ?eventId,
    if (place.isNotEmpty) 'place': place,
    'st': st.name,
    'st_at': ms(stAt),
    'via': via.name,
    if (from != null) 'from': placeJson(from!),
    if (to != null) 'to': placeJson(to!),
    'route_s': ?routeS,
    'dist_m': ?distM,
    'depart': ?ms(depart),
    'quotes': [
      for (final q in quotes)
        {'trace': q.traceId, 'cat': q.category, 'name': q.name, 'price': q.priceText, 'at': ms(q.at)},
    ],
    'category': category,
    'shown_at': ?ms(shownAt),
    'order_id': ?orderId,
    'sent_at': ?ms(sentAt),
    'driver': driver,
    'car': car,
    'plate': plate,
    'eta_min': ?etaMin,
    'at': ms(at),
    'note': note,
    'misses': misses,
    if (byMe) 'by_me': true,
    if (slow) 'slow': true,
    if (lone) 'lone': true,
  };

  static RideJob? restore(Object? v) {
    final m = mapOf(v);
    final st = enumOf(ERideSt.values, m?['st']), stAt = atMs(m?['st_at']);
    final act = strOf(m?['act_id']), card = strOf(m?['card_id']);
    final ok = st != null && st != ERideSt.none && stAt != null && act.isNotEmpty && card.isNotEmpty;
    if (m == null || !ok) return null;
    final j =
        RideJob(
            actId: act,
            cardId: card,
            eventId: strOrNull(m['event_id']),
            place: strOf(m['place']),
            st: st,
            stAt: stAt,
          )
          ..via = enumOf(Via.values, m['via']) ?? Via.phone
          ..from = placeFrom(m['from'])
          ..to = placeFrom(m['to'])
          ..routeS = intOf(m['route_s'])
          ..distM = intOf(m['dist_m'])
          ..depart = atMs(m['depart'])
          ..quotes = [
            for (final q in mapsOf(m['quotes']))
              RideQuote(
                strOf(q['trace']),
                strOf(q['cat']),
                strOf(q['name']),
                strOf(q['price']),
                atMs(q['at']) ?? stAt,
              ),
          ]
          ..category = strOf(m['category'])
          ..shownAt = atMs(m['shown_at'])
          ..orderId = strOrNull(m['order_id'])
          ..sentAt = atMs(m['sent_at'])
          ..driver = strOf(m['driver'])
          ..car = strOf(m['car'])
          ..plate = strOf(m['plate'])
          ..etaMin = intOf(m['eta_min'])
          ..at = atMs(m['at']) ?? stAt
          ..note = strOf(m['note'])
          ..misses = intOf(m['misses']) ?? 0
          ..byMe = m['by_me'] == true
          ..slow = m['slow'] == true
          ..lone = m['lone'] == true;
    // 还没叫的单子，少了价格或者起点终点就没法接着办，当没有。
    final whole = j.quote != null && j.from != null && j.to != null;
    return whole || (j.live || j.st == ERideSt.pay || j.st == ERideSt.cancelled) ? j : null;
  }
}

/// 没有日程、直接说「打车去星巴克」，而星巴克有好几家：先记下来，等人挑好了接着估价。
final class RideAsk {
  RideAsk({
    required this.actId,
    required this.cardId,
    required this.words,
    required this.options,
    required this.at,
    this.eventId,
    this.lux,
  });
  final String actId;
  final String cardId;
  final String? eventId;
  final String words;
  final List<Place> options;
  final DateTime at;
  final bool? lux;

  Map<String, dynamic> json() => {
    'act_id': actId,
    'card_id': cardId,
    'event_id': ?eventId,
    'words': words,
    'options': [for (final p in options) placeJson(p)],
    'at': ms(at),
    'lux': ?lux,
  };

  static RideAsk? restore(Object? v) {
    final m = mapOf(v);
    final at = atMs(m?['at']), act = strOf(m?['act_id']), card = strOf(m?['card_id']);
    final options = [for (final p in mapsOf(m?['options'])) ?placeFrom(p)];
    if (m == null || at == null || act.isEmpty || card.isEmpty || options.isEmpty) return null;
    final lux = m['lux'];
    return RideAsk(
      actId: act,
      cardId: card,
      eventId: strOrNull(m['event_id']),
      words: strOf(m['words']),
      options: options,
      at: at,
      lux: lux is bool ? lux : null,
    );
  }
}

final class RideBook {
  RideBook(this.k);
  final Kernel k;

  /// 停过或清空过就换一个新的：在那之前发出去的请求，回来以后不作数。
  Object life = Object();
  bool _shut = false;

  final plans = <String, RidePlan>{};

  /// 日程编号 → 到什么时候为止不主动推：说过不办、已经叫过、取消过。
  final quiet = <String, DateTime>{};

  /// 「城市|地点」→ 搜到的结果。空列表也记，免得反复搜一个搜不到的。
  final geo = <String, ({DateTime at, List<Place> places})>{};
  RideJob? cur;
  RideAsk? ask;

  /// 手机上挂着什么。
  late final board = Board(k, 'ride');

  Future<void> load() async {
    _shut = false;
    board.forget();
    final was = life, m = await k.store.json(kRideFile);
    if (m == null || was != life) return;
    for (final e in (mapOf(m['plans']) ?? const {}).entries) {
      final p = RidePlan.from(e.key, e.value);
      if (p != null) plans[e.key] = p;
    }
    for (final e in (mapOf(m['quiet']) ?? const {}).entries) {
      final t = atMs(e.value);
      if (t != null) quiet[e.key] = t;
    }
    for (final e in (mapOf(m['geo']) ?? const {}).entries) {
      final v = mapOf(e.value), at = atMs(v?['at']);
      if (at != null) geo[e.key] = (at: at, places: [for (final p in mapsOf(v?['places'])) ?placeFrom(p)]);
    }
    cur = RideJob.restore(m['cur']);
    ask = RideAsk.restore(m['ask']);
    board.read(m);
  }

  /// 存不下返回 false。下单前必须看它：没记下来就不能下单，不然重启后会不知道叫过车。
  Future<bool> save() async {
    if (_shut) return false;
    final now = k.now();
    geo.removeWhere((_, v) => now.difference(v.at) > _kGeoKeep);
    while (geo.length > _kGeoMax) {
      geo.remove(geo.keys.first);
    }
    try {
      await k.store.putJson(kRideFile, {
        'plans': {for (final p in plans.values) p.eventId: p.json()},
        'quiet': {for (final e in quiet.entries) e.key: ms(e.value)},
        'geo': {
          for (final e in geo.entries)
            e.key: {
              'at': ms(e.value.at),
              'places': [for (final p in e.value.places) placeJson(p)],
            },
        },
        if (cur != null) 'cur': cur!.json(),
        if (ask != null) 'ask': ask!.json(),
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
    plans.clear();
    quiet.clear();
    geo.clear();
    cur = null;
    ask = null;
  }
}

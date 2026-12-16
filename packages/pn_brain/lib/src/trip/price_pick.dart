/// 查到的一堆航班里挑三个，并说得出为什么。规则按先后：
/// 1. 赶得上：落地、出机场、再到要去的地方，不晚于日程开始（docs/03 第 5 节 D14）。赶不上的只用来补位，标明赶不上，从不推荐。
/// 2. 直飞排在要中转的前面。
/// 3. 便宜的在前；赶得上的里头最便宜的那一班一定在三个之内，哪怕要中转，让人自己比。
///
/// 航班来自外面的平台：时间、价格、航班号先检查，再合并、再挑。全是纯函数。
library;

import 'package:pn_services/pn_services.dart';

import '../fmt.dart';
import '../ids.dart';
import 'util.dart';

/// 落地到走出机场（docs/03 第 5 节：「落地加 45 分钟，再加路程」）。
const Duration kOffPlane = Duration(minutes: 45);

/// 从机场到要去的地方。没有为它单独算路，先按这么久。待样机定。
const Duration kFromAirport = Duration(minutes: 60);

/// 现在到起飞至少要留这么久，再近的去不了机场。待样机定。
const Duration kToAirport = Duration(hours: 2);

/// 前一天几点以后起飞的，才算「前一晚走」。待样机定。
const int kEvening = 16;

/// 背夹上一次最多列三个（协议 price.items）。
const int kMaxFlights = 3;

/// 一天里的航班最多留这么多，再多也挑不到。
const int kMaxKept = 40;

const int _kMinPrice = 50, _kMaxPrice = 50000;
const Duration _kMaxFly = Duration(hours: 24);

final class Flight {
  Flight(this.o) : id = shortId('fl', '${o.no}|${toSec(o.dep)}|${o.platform}');
  final FlightOffer o;

  /// 同一班、同一家，再查一次编号也不变：背夹上按的是旧列表里的那一行，也认得出。
  final String id;

  Map<String, dynamic> json() => {
    'p': o.platform,
    'al': o.airline,
    'no': o.no,
    'dep': ms(o.dep),
    'arr': ms(o.arr),
    'from': o.depAirport,
    'to': o.arrAirport,
    'yuan': o.price,
    if (!o.direct) 'stop': true,
    if (o.link != null) 'link': '${o.link}',
  };

  static Flight? from(Object? v) {
    final m = mapOf(v);
    final dep = atMs(m?['dep']), arr = atMs(m?['arr']), yuan = intOf(m?['yuan']), no = strOf(m?['no']);
    if (m == null || dep == null || arr == null || yuan == null || no.isEmpty) return null;
    final link = strOrNull(m['link']);
    return Flight(
      FlightOffer(
        platform: strOf(m['p']),
        airline: strOf(m['al']),
        no: no,
        dep: dep,
        arr: arr,
        depAirport: strOf(m['from']),
        arrAirport: strOf(m['to']),
        price: yuan,
        direct: m['stop'] != true,
        link: link == null ? null : Uri.tryParse(link),
      ),
    );
  }
}

/// 挑出来的一个。[why] 是为什么推荐，或者为什么赶不上。
typedef Choice = ({Flight f, bool rec, bool late, String why});

/// 中转的有时把两段写在一起：「MU5331/MU2158」。
final _no = RegExp(r'^[A-Z0-9]{2}\d{2,4}[A-Z]?(?:[/+,-][A-Z0-9]{2}\d{2,4}[A-Z]?)?$');

/// 一家平台给的一条。哪一样不对就不要这一条，免得把人带到一班不存在的飞机上。
FlightOffer? _clean(FlightOffer o, DateTime day) {
  final no = o.no.toUpperCase().replaceAll(RegExp(r'\s+'), '');
  final fly = o.arr.difference(o.dep), link = o.link;
  final ok =
      _no.hasMatch(no) &&
      o.price >= _kMinPrice &&
      o.price <= _kMaxPrice &&
      fly > Duration.zero &&
      fly <= _kMaxFly &&
      dateOf(o.dep) == day;
  if (!ok) return null;
  final name = cut(o.airline, 24);
  return FlightOffer(
    platform: o.platform,
    airline: name.isEmpty ? no.substring(0, 2) : name,
    no: cut(no, 16),
    dep: o.dep,
    arr: o.arr,
    depAirport: cut(o.depAirport, 60),
    arrAirport: cut(o.arrAirport, 60),
    price: o.price,
    direct: o.direct,
    // 链接是对方给的，只认 https。
    link: link != null && link.scheme == 'https' && link.host.isNotEmpty && '$link'.length < 1000
        ? link
        : null,
  );
}

/// 洗干净、合并：几家都有的同一班只留最便宜的；一样贵时留能直接打开那一页的。
/// [evening] = 只要前一晚的。
List<Flight> sane(Iterable<FlightOffer> all, DateTime day, {bool evening = false}) {
  final best = <String, FlightOffer>{};
  for (final raw in all) {
    final o = _clean(raw, day);
    if (o == null || (evening && o.dep.hour < kEvening)) continue;
    final key = '${o.no}|${toSec(o.dep)}', old = best[key];
    final better =
        old == null || o.price < old.price || (o.price == old.price && old.link == null && o.link != null);
    if (better) best[key] = o;
  }
  final out = best.values.toList()..sort(_byWorth);
  return [for (final o in out.take(kMaxKept)) Flight(o)];
}

/// 直飞在前，再比价格；一样贵的，飞得短的在前。
int _byWorth(FlightOffer a, FlightOffer b) {
  if (a.direct != b.direct) return a.direct ? -1 : 1;
  if (a.price != b.price) return a.price.compareTo(b.price);
  final d = a.arr.difference(a.dep).compareTo(b.arr.difference(b.dep));
  return d != 0 ? d : a.dep.compareTo(b.dep);
}

/// 坐这一班赶不赶得上 [start]。没有日程（只说了哪天去）就没有赶不上这回事。
bool inTime(FlightOffer o, DateTime? start) =>
    start == null || !o.arr.add(kOffPlane + kFromAirport).isAfter(start);

/// 挑三个，推荐的在最前。[direct] 只看直飞；一班直飞都没有时照旧列出来，由背夹写「没有直飞的」。
List<Choice> choose(
  List<Flight> all, {
  required DateTime now,
  required DateTime day,
  DateTime? start,
  bool direct = false,
}) {
  final can = all.where((f) => f.o.dep.difference(now) >= kToAirport).toList();
  final nonstop = can.where((f) => f.o.direct).toList();
  final pool = (direct && nonstop.isNotEmpty ? nonstop : can)..sort((a, b) => _byWorth(a.o, b.o));
  final ok = pool.where((f) => inTime(f.o, start)).toList();
  final top = ok.take(kMaxFlights).toList();
  if (ok.length > kMaxFlights) {
    final cheap = ok.reduce((a, b) => b.o.price < a.o.price ? b : a);
    if (!top.contains(cheap)) top.last = cheap;
  }
  // 差得最少的先补：说不定能把见面往后挪一点。
  final late = pool.where((f) => !inTime(f.o, start)).toList()..sort((a, b) => a.o.arr.compareTo(b.o.arr));
  return [
    for (final (i, f) in top.indexed) (f: f, rec: i == 0, late: false, why: _why(f.o, ok, day, start)),
    for (final f in late.take(kMaxFlights - top.length))
      (f: f, rec: false, late: true, why: '落地 ${fmtClock(f.o.arr)}，赶不上 ${fmtClock(start!)}'),
  ];
}

String _why(FlightOffer o, List<Flight> ok, DateTime day, DateTime? start) {
  bool least(Iterable<Flight> of) => of.length > 1 && of.every((x) => o.price <= x.o.price);
  final all = least(ok), direct = !all && o.direct && least(ok.where((x) => x.o.direct));
  final early = day.difference(dateOf(o.dep)).inHours ~/ 24;
  return [
    if (early > 1) '早 $early 天走' else if (early == 1) o.dep.hour < kEvening ? '前一天走' : '前一晚走',
    if (start != null) '赶得上',
    if (direct) '直飞里最便宜' else o.direct ? '直飞' : '要中转',
    if (all) '最便宜',
  ].join(' · ');
}

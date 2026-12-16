/// 比价里「查」的那一半：说的是哪一趟、问哪几家、几家的结果合成一份。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'cities.dart';
import 'price_book.dart';
import 'price_pick.dart';
import 'price_scout.dart';
import 'price_text.dart';
import 'util.dart';

/// 各家并行，最多等这么久；当天都赶不上时再查一次前一晚的。两次加起来不超过步骤表里 price.query 的 20 秒。
const Duration _kFirst = Duration(seconds: 12), _kSecond = Duration(seconds: 7);

/// 没说是哪场日程、只说「去上海」时，往后看这么多天里有没有一场就在那边：早一两天走也算。
const int _kNearDays = 2;

const _noHome = BrainError('不知道你从哪个城市出发。去手机的「常用地点」里填上所在城市，再查一次。', code: 'no_city');

/// 没说清是哪一趟时给的例子。
const _likeThis = '可以说「看看周五去上海的机票」。';

/// 一轮问下来：[flights] 已经洗过、合并过，[ok] 答上来的，[bad] 没答上来的和原因。
typedef _Round = ({List<Flight> flights, List<FlightService> ok, Map<String, BrainError> bad});

/// 去不成、不用去的日程，没什么好比的。
bool calledOff(CalEvent e) => e.cancelled || e.myReply == Reply.declined;

/// 几点要到；全天的日程没有几点。
DateTime? startOf(CalEvent e) => e.allDay ? null : e.start;

/// 已经开始了，来不及买票了。全天的到那天结束为止都还来得及。
bool begun(CalEvent e, DateTime now) => !(e.allDay ? e.end : e.start).isAfter(now);

final class PriceFinder {
  PriceFinder(this.k, this.book, this.scout, {required this.onFound});
  final Kernel k;
  final PriceBook book;
  final PriceScout scout;

  /// 查成了一份，手机上看得见的几处要重画。
  final void Function() onFound;

  /// 正在查的。同一趟同时来问，等同一次结果。
  final _busy = <String, Future<PriceTrip>>{};

  void stop() => _busy.clear();

  /* ================= 说的是哪一趟 ================= */

  /// 这份结果说的还是不是这场日程：时间、地点都没变。
  static bool fits(PriceTrip t, CalEvent e) =>
      t.on == dateOf(e.start) && t.start == startOf(e) && t.place == e.place;

  /// 这场日程对应的那一趟。[day] = 说了要看别的哪一天。
  /// 日子、出发地变了的给一个新的，查成了才换掉原来那份；自动查过几次接着算。
  PriceTrip tripOf(DayEvent e, {required String from, required String to, DateTime? day}) {
    final old = book.trips[e.id], raw = e.raw, on = dateOf(raw.start);
    final same = old != null && old.from == from && old.to == to && fits(old, raw);
    if (same && (day == null || day == old.day)) return old;
    return PriceTrip(
        e.id,
        from: from,
        to: to,
        day: day ?? on,
        on: on,
        eventId: e.id,
        start: startOf(raw),
        title: raw.title,
        place: raw.place,
      )
      ..direct = old?.direct ?? false
      ..said = old?.said ?? false
      ..autoAt = old?.autoAt
      ..autoN = old?.autoN ?? 0;
  }

  /// [id] = 日程编号；也可能是以前一份结果的编号（对话里「看方案」那颗按钮、背夹上的「重新查」带的是它）。
  /// 说不清是哪一趟的抛 [BrainError]，请人补一句。
  Future<PriceTrip> aim({String id = '', String? to, DateTime? day}) async {
    final now = k.now(), said = (to ?? '').trim(), fly = day == null ? null : dateOf(day);
    if (fly != null && fly.isBefore(dateOf(now))) {
      throw const BrainError('这一天已经过了，换一天再说一遍。', code: 'past');
    }
    final city = citiesIn(said).firstOrNull ?? bareCity(cut(said, 30));
    var e = _ahead(id);
    if (said.isNotEmpty) {
      final where = e == null ? null : scout.written(e.raw);
      if (where != null && where != city) e = null;
      e ??= _eventAt(city, fly, now);
      return e == null ? _plain(city, fly) : _forEvent(e, fly, to: city);
    }
    if (e != null) return _forEvent(e, fly);
    if (id.isNotEmpty && !id.startsWith('ac-')) {
      throw const BrainError('这场日程已经开始，或者改过、取消了。$_likeThis', code: 'no_event');
    }
    // 认不出是哪份结果、或者什么都没带：说的是背夹手上那份。
    final t =
        book.trips.values.where((t) => t.actId == id && id.isNotEmpty).firstOrNull ?? book.trips[book.last];
    e = _ahead(t?.eventId ?? '');
    if (e != null) return _forEvent(e, fly);
    if (t != null && t.eventId == null) {
      final when = fly ?? t.day;
      if (!when.isBefore(dateOf(now))) return when == t.day ? t : _plain(t.to, when);
    }
    final needs = await scout.needs();
    if (needs == null) throw _noHome;
    if (needs.isEmpty) throw const BrainError('没看到要出远门的日程。$_likeThis', code: 'no_trip');
    final n = needs.first;
    return tripOf(n.e, from: n.from, to: n.to, day: fly);
  }

  DayEvent? _ahead(String id) {
    final e = id.isEmpty ? null : k.agenda.byId(id);
    return e == null || calledOff(e.raw) || begun(e.raw, k.now()) ? null : e;
  }

  /// 那边正好有一场日程，就按它算赶不赶得上：说的是那一天，或者早一两天走。
  DayEvent? _eventAt(String city, DateTime? day, DateTime now) {
    final all = k.agenda.events.value.where((e) {
      if (calledOff(e.raw) || begun(e.raw, now) || scout.written(e.raw) != city) return false;
      final gap = day == null ? 0 : dateOf(e.raw.start).difference(day).inHours / 24;
      return gap >= 0 && gap <= _kNearDays;
    }).toList()..sort((a, b) => a.raw.start.compareTo(b.raw.start));
    return all.firstOrNull;
  }

  Future<PriceTrip> _forEvent(DayEvent e, DateTime? day, {String? to}) async {
    final from = await _leave(e.raw.start), name = cut(e.raw.title, 48);
    final city = to ?? await scout.cityOf(e.raw, from, must: true);
    if (city == null) throw BrainError('看不出「$name」在哪个城市。$_likeThis', code: 'no_dest');
    if (city == from) throw BrainError('「$name」就在$city，不用买机票。', code: 'no_need');
    return tripOf(e, from: from, to: city, day: day);
  }

  /// 没有日程，只说了去哪、哪天去。
  Future<PriceTrip> _plain(String city, DateTime? day) async {
    if (day == null) {
      throw BrainError('哪天去$city？带上日子再说一遍，比如「看看明天去$city的机票」。', code: 'no_day');
    }
    final from = await _leave(day);
    if (from == city) throw BrainError('你就在$city，不用买机票。', code: 'no_need');
    final id = shortId('v', '$from|$city|${toSec(day)}');
    return book.trips[id] ?? PriceTrip(id, from: from, to: city, day: day, on: day);
  }

  Future<String> _leave(DateTime start) async {
    final from = await scout.from(start);
    return from.isEmpty ? throw _noHome : from;
  }

  /* ================= 查 ================= */

  /// 用户要看的。10 分钟内查过的直接用，正在查的等它。返回的是记在本子上的那一份。
  /// [traced] = 背夹正等着看，从头到尾记一遍步骤。[onSlow] = 还要再查一轮，先告诉等着的人。
  Future<PriceTrip> ask(
    PriceTrip t, {
    String? actId,
    bool traced = false,
    Future<void> Function()? onSlow,
  }) async {
    if (!t.fresh(k.now())) {
      final shops = k.hub.flights;
      if (shops.isEmpty) {
        throw const BrainError(
          '比价要先接上途牛，或者飞猪和同程。去「连接与授权」填一家。',
          fix: Fix.configure,
          arg: 'tuniu',
          code: 'notConfigured',
        );
      }
      t = await find(t, shops, actId: actId, onSlow: onSlow, traced: traced);
    }
    // 选过、说过自己订，又回来看：把几个方案重新摆出来。他自己来看的，也就不用再推卡。
    t
      ..pick = ''
      ..own = false
      ..auto = false;
    await book.save();
    onFound();
    return t;
  }

  /// 去问。一家都没答上来就抛错，原来那份还在。没有人在背夹上等着的（自己去查的、手机上点的）只记每家一条：
  /// 步骤表里「送到背夹」是必经的一步，记了开头没有它，会显示断在那里。
  Future<PriceTrip> find(
    PriceTrip t,
    List<FlightService> shops, {
    String? actId,
    Future<void> Function()? onSlow,
    bool traced = false,
  }) {
    final key = '${t.id}|${t.from}|${t.to}|${ms(t.day)}', busy = _busy[key];
    if (busy != null) return busy;
    late final Future<PriceTrip> me;
    me = _run(t, shops, actId ?? newId('ac'), onSlow, traced).whenComplete(() {
      if (identical(_busy[key], me)) _busy.remove(key);
    });
    return _busy[key] = me;
  }

  Future<PriceTrip> _run(
    PriceTrip t,
    List<FlightService> shops,
    String id,
    Future<void> Function()? onSlow,
    bool traced,
  ) async {
    final life = book.life, start = t.start;
    if (traced) k.trace(TraceName.priceAsk, a: shops.length, s: id);
    final one = await _round(shops, t, t.day, _kFirst, id);
    var all = one.flights;
    // 当天的都赶不上，看前一晚走的。自己挑了哪一天的，只看那一天。
    final eve = DateTime(t.on.year, t.on.month, t.on.day - 1);
    final sameDay = start != null && t.day == t.on && !eve.isBefore(dateOf(k.now()));
    if (one.ok.isNotEmpty && sameDay && !t.hit(all, k.now())) {
      await onSlow?.call();
      final two = await _round(one.ok, t, eve, _kSecond, id, evening: true);
      all = [...two.flights, ...all];
    }
    final ok = one.ok.isNotEmpty;
    if (traced) {
      k.trace(
        TraceName.priceQuery,
        ok: ok,
        a: one.ok.length,
        b: one.bad.length,
        s: ok ? id : one.bad.values.first.code,
      );
    }
    if (life != book.life) throw const BrainError('已经停了。', code: 'cancelled');
    if (!ok) throw _nobody(one.bad);
    final names = {for (final s in shops) s.platform};
    t
      ..actId = id
      ..at = k.now()
      ..found = all
      ..missed = {
        // 今天的次数要留给人自己问，这次没去查的，也写明没查。
        for (final s in k.hub.flights)
          if (!names.contains(s.platform)) s.platform: ServiceErr.quota.name,
        for (final e in one.bad.entries) e.key: e.value.code ?? '',
      };
    book.trips[t.id] = t;
    await book.save();
    return t;
  }

  /// 几家一起查一天。一家出错、太慢，不耽误别家。
  Future<_Round> _round(
    List<FlightService> shops,
    PriceTrip t,
    DateTime day,
    Duration wait,
    String id, {
    bool evening = false,
  }) async {
    final ok = <FlightService>[], bad = <String, BrainError>{}, order = [...kShopHome.keys];
    final got = await Future.wait([
      for (final s in shops)
        () async {
          try {
            final r = await k.svc(
              TraceName.priceOne,
              () => s.search(t.from, t.to, day).timeout(wait, onTimeout: () => throw _slow(s.platform)),
              s: id,
              ok: (r) => (a: null, b: order.indexOf(s.platform) + 1, c: r.length),
            );
            ok.add(s);
            return r;
          } on BrainError catch (e) {
            bad[s.platform] = e;
          } on Object {
            // 回来的东西看不懂，当这家没查到。
            bad[s.platform] = BrainError('${s.platform}没查到，过一会儿再试', code: ServiceErr.upstream.name);
          }
          return const <FlightOffer>[];
        }(),
    ]);
    return (flights: sane(got.expand((l) => l), day, evening: evening), ok: ok, bad: bad);
  }

  static ServiceException _slow(String shop) => ServiceException(
    shop == '途牛' ? ServiceId.tuniu : ServiceId.relay,
    ServiceErr.timeout,
    '$shop没回应，过一会儿再试',
  );

  /// 一家都没答上来。只有一家、或者原因都一样（手机没网）的，照实说那个原因。
  static BrainError _nobody(Map<String, BrainError> bad) {
    final e = bad.values.first, same = bad.values.every((x) => x.code == e.code && x.text == e.text);
    if (same) return BrainError(dot(e.text), fix: e.fix, arg: e.arg, code: e.code);
    return BrainError('${bad.keys.join('、')}都没查到。过一会儿再试，或者去手机看看。', fix: Fix.retry, code: e.code);
  }
}

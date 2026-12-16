/// 什么时候提醒出发：给接下来一天里要出门的日程算好出发点，提前把卡发到背夹上。
///
/// 背夹用自己的钟到点弹卡，手机不在身边也弹，所以卡要早早发好；路况会变，出发前再算几次，
/// 差得多才换卡。每次都从「现在该有哪些卡」重新推一遍，重启、漏掉定时器、时间往回跳都不怕。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../cards/cards.dart' show kDoneOnPhone;
import '../fmt.dart';
import '../kernel.dart';
import '../live.dart';
import 'cities.dart';
import 'places.dart';
import 'ride_book.dart';
import 'ride_geo.dart';
import 'ride_text.dart';
import 'ride_words.dart';
import 'util.dart';

/// 提前一天就把卡发过去：明早的会，今晚睡前手机和背夹还连着。
const Duration _kPlanAhead = Duration(hours: 24);

/// 算不出路程时按提前这么多（docs/08 第 4 节）。
const Duration kRoughAhead = Duration(minutes: 45);

/// 出发前这几个时刻各重算一次路程（任务书；调研 01 第 1.4.21 节说路况会变）。
const List<Duration> _kRecalc = [Duration(minutes: 60), Duration(minutes: 30), Duration(minutes: 15)];

/// 出发点变了这么多才换卡，免得卡上的时间一跳一跳（任务书）。
const Duration _kShift = Duration(minutes: 5);

/// 这么近走路就到（docs/08 第 4 节）。
const int _kNearM = 1500;

/// 直线超过这么远就是外地，该买票不该打车。待样机定。
const int _kFarM = 100 * 1000;

/// 上次没算成的，回到前台时隔了这么久才再试，免得反复切换 App 把查询次数用光。
const Duration _kRetry = Duration(minutes: 10);

const _gone = CardEdit(null, '这张卡已经过时了，看最新的那张。');

final class RidePlanner {
  RidePlanner(this.k, this.book, this.geo, {required this.onChanged, required this.onMoved});
  final Kernel k;
  final RideBook book;
  final RideGeo geo;

  /// 出行计划变了，手机上的几处要跟着换。
  final void Function() onChanged;

  /// 换了地点、晚点再走：为这一场估过的价不算数了。[why] 写给正看着那个价格的人。
  final Future<void> Function(String eventId, String why) onMoved;

  /// 推一遍和换地点都要查地图，排着队来，免得两边同时改一个计划。
  final _line = Serial();
  Timer? _timer;

  /// 排着、还没开始的那一遍。
  Future<void>? _next;

  /// 日程读出来过没有。刚启动时列表是空的，不能当成「日程都没了」去撤卡。
  bool _seen = false;

  void stop() {
    _timer?.cancel();
    _timer = null;
    _next = null;
    _seen = false;
  }

  RidePlan? byCard(String cardId) =>
      book.plans.values.where((p) => rideCardId(p.eventId) == cardId).firstOrNull;

  /// 接下来要出门的几场，近的在前。
  List<RidePlan> get coming =>
      book.plans.values.where((p) => p.go).toList()..sort((a, b) => a.start.compareTo(b.start));

  /// 以前没算出来路程的重算。[now] = 地图刚接上、常用地点刚改，马上算；否则离上次够久才算。
  void retryRough({bool now = false}) {
    for (final p in book.plans.values) {
      final rough = p.routeS == null && p.reach == Reach.unknown;
      if (rough && (now || passed(p.calcAt, _kRetry, k.now()))) p.calcAt = null;
    }
  }

  /// 「出发前多留几分钟」改了，路不用重算。
  void respare() {
    for (final p in book.plans.values) {
      if (p.routeS != null) p.depart = _leave(p);
    }
  }

  /// 推一遍。已经排着一遍还没开始的，等它就行：它开始时看到的就是最新的。
  Future<void> sweep({bool events = false}) {
    if (events || k.agenda.events.value.isNotEmpty) _seen = true;
    if (!_seen) return Future.value();
    return _next ??= _line.run(() {
      _next = null;
      return _pass();
    });
  }

  Future<void> _pass() async {
    final life = book.life, now = k.now();
    book.quiet.removeWhere((_, until) => !until.isAfter(now));
    final want = {
      for (final e in k.agenda.events.value)
        if (_goes(e, now) && !book.quiet.containsKey(e.id)) e.id: e,
    };
    for (final p in [...book.plans.values]) {
      final e = want[p.eventId];
      if (e == null) {
        book.plans.remove(p.eventId);
        // 到点开始了的，卡在背夹上自己过期，进「错过的」；提前没了的才去撤。
        if (p.start.isAfter(now)) await k.cards.del(rideCardId(p.eventId), why: 'gone');
      } else if (p.place != e.raw.place) {
        // 换了地方，从头算。卡的编号不变，新卡会盖掉旧的。
        book.plans[p.eventId] = _fresh(e)..lux = p.lux;
      } else if (p.start != e.raw.start) {
        p
          ..start = e.raw.start
          ..depart = null
          ..remindAt = null
          ..calcAt = null;
      }
      if (life != book.life) return;
    }
    // 一遍里定位只问一次，没有要算的就不问。
    Future<Place?>? from;
    for (final e in want.values.toList()..sort((a, b) => a.raw.start.compareTo(b.raw.start))) {
      final p = book.plans.putIfAbsent(e.id, () => _fresh(e));
      if (_nextCalc(p, now) == null) {
        await _calc(p, await (from ??= _here()));
        if (life != book.life) return;
      }
      // 等结果的工夫里，人说了不叫，或者已经叫上了。
      if (!identical(book.plans[e.id], p)) continue;
      await _send(p, e.raw);
      if (life != book.life) return;
    }
    await book.save();
    if (life != book.life) return;
    onChanged();
    _arm();
  }

  /// 要不要出门：日程那边说得去的地方（没取消、没拒绝也由它判断）、认得出具体是哪、还没开始、就在这一天里。
  static bool _goes(DayEvent e, DateTime now) =>
      e.canRide &&
      !e.raw.allDay &&
      e.raw.start.isAfter(now) &&
      !e.raw.start.isAfter(now.add(_kPlanAhead)) &&
      placeWords(e.raw.place) != null;

  static RidePlan _fresh(DayEvent e) =>
      RidePlan(e.id, start: e.raw.start, place: e.raw.place, words: placeWords(e.raw.place)!);

  /// 拿不到就不算路，按提前 45 分钟提醒。
  Future<Place?> _here() async {
    try {
      return (await geo.origin()).at;
    } on BrainError {
      return null;
    }
  }

  /// 下一次该算的时刻；null = 现在就该算。
  DateTime? _nextCalc(RidePlan p, DateTime now) {
    final last = p.calcAt, leave = p.depart;
    if (last == null || leave == null || last.isAfter(now.add(const Duration(minutes: 1)))) return null;
    for (final before in _kRecalc) {
      final t = leave.subtract(before);
      if (!t.isAfter(last)) continue;
      // 一下子错过了几个时刻（手机睡了一觉），只补算一次。
      return t.isAfter(now) ? t : null;
    }
    return p.start;
  }

  DateTime _leave(RidePlan p) {
    final road = p.routeS;
    return p.start.subtract(
      road == null ? kRoughAhead : Duration(seconds: road, minutes: k.prefs.value.spareMin),
    );
  }

  /// 算终点、路程、几点该走。哪一步查不到就停在哪一步，按提前 45 分钟提醒；以前算出来过就接着用旧的。
  Future<void> _calc(RidePlan p, Place? from) async {
    p.calcAt = k.now();
    if (p.dest == null && p.options.isEmpty) {
      if (isUsual(p.words)) {
        p.dest = await geo.local(geo.named(p.words));
      } else {
        final r = pickPlace(p.words, await _find(p.words, from, p.place) ?? const []);
        p
          ..dest = r.one
          ..options = r.many;
      }
    }
    final to = p.dest;
    // 没有定位、没搜到终点时，地点里写着城市名的，照样看得出是不是外地。
    final a = from ?? cityPoint(k.prefs.value.homeCity),
        b = to ?? cityPoint(citiesIn(p.place).firstOrNull ?? '');
    if (a != null && b != null && metersBetween(a, b) > _kFarM) p.reach = Reach.far;
    if (from != null && to != null) {
      final straight = metersBetween(from, to);
      p.reach = straight <= _kNearM
          ? Reach.near
          : straight > _kFarM
          ? Reach.far
          : Reach.go;
      final r = p.reach == Reach.go ? await geo.route(from, to) : null;
      if (r != null) {
        final leave = p.start.subtract(r.duration + Duration(minutes: k.prefs.value.spareMin));
        final old = p.routeS == null ? null : p.depart;
        if (old == null || leave.difference(old).abs() >= _kShift) {
          p
            ..depart = leave
            ..routeS = r.duration.inSeconds
            ..distM = r.meters;
        }
      }
    }
    p.depart ??= _leave(p);
  }

  /// null = 没查成，下次再试。
  Future<List<Place>?> _find(String words, Place? near, String raw) async {
    try {
      return await geo.find(words, near: near, raw: raw);
    } on Object {
      return null;
    }
  }

  /// 内容没变时 cards 不会重发。走路就到的、在外地的不推，以前推过的收走。
  Future<void> _send(RidePlan p, CalEvent e) async {
    final j = book.cur;
    if (j != null && j.eventId == p.eventId && j.st == ERideSt.unknown) return;
    if (!p.go) return k.cards.del(rideCardId(p.eventId), why: p.reach.name);
    await k.cards.put(_card(p, e));
  }

  PushCard _card(RidePlan p, CalEvent e) => planCard(p, e, now: k.now(), spareMin: k.prefs.value.spareMin);

  /// 这一场叫上车了，或者交给手机滴滴了：不再推，出发卡收掉。
  Future<void> taken(RideJob j) async {
    final id = j.eventId;
    if (id == null) return;
    final p = book.plans.remove(id), end = k.agenda.byId(id)?.raw.end ?? p?.start;
    if (end != null) book.quiet[id] = end;
    await book.save();
    onChanged();
    // 从卡上点进去确认的，背夹自己会把卡收进「已处理」。
    if (j.via != Via.card) await k.cards.del(rideCardId(id), why: j.via == Via.clip ? 'done' : kDoneOnPhone);
  }

  /// 用户说这次不叫：今天不再推（docs/08 第 4 节）。[onClip] = 在背夹上按的，卡它自己收好了。
  Future<void> refuse(String eventId, {required bool onClip}) async {
    final now = k.now();
    book.quiet[eventId] = midnight(now);
    book.plans.remove(eventId);
    await book.save();
    onChanged();
    if (!onClip) await k.cards.del(rideCardId(eventId), why: 'no');
  }

  /* ================= 改条件 ================= */

  /// 挑好了去哪一处。
  Future<CardEdit> choose(RidePlan p, int i) =>
      i < 0 || i >= p.options.length ? Future.value(_gone) : goTo(p, p.options[i]);
  Future<CardEdit> goTo(RidePlan p, Place to) => _reroute(p, to: to);

  Future<CardEdit> later(RidePlan p) => _remind(p, _base(p).add(kCardAhead));

  /// 对着卡说的话，由 [parseRideWords] 听出要改哪一样。
  Future<CardEdit> edit(RidePlan p, String words) async {
    final w = parseRideWords(words, k.now());
    if (w.shift != null) return _remind(p, _base(p).add(w.shift!));
    if (w.at != null) return _remind(p, w.at!);
    if (w.lux != null) return lux(p, w.lux!);
    if (w.dest != null) return _reroute(p, words: placeWords(w.dest!) ?? w.dest);
    return const CardEdit(null, '没听懂要改什么。可以说「换专车」「6 点半再提醒我」「改去虹桥站」。');
  }

  Future<CardEdit> lux(RidePlan p, bool want) {
    p.lux = want;
    return _edited(p, want ? '换成专车了，估价时按专车算。' : '换成快车了。');
  }

  /// 「晚 10 分钟」从哪算起：卡已经弹出来了就从现在，还没弹就从原定的提醒时间。
  DateTime _base(RidePlan p) {
    p.depart ??= _leave(p);
    final now = k.now();
    return p.shows.isAfter(now) ? p.shows : now;
  }

  /// 只改提醒的时间。滴滴没有「几点出发」，到点再估价、再让人确认。
  Future<CardEdit> _remind(RidePlan p, DateTime at) async {
    final last = p.start.subtract(Duration(seconds: p.routeS ?? 0));
    if (!at.isBefore(p.start)) return CardEdit(null, '${fmtClock(p.start)} 就开始了，最晚 ${fmtClock(last)} 要走。');
    if (at.isBefore(k.now())) return const CardEdit(null, '这个时间已经过了。可以说「晚 10 分钟再提醒」。');
    p.remindAt = at;
    final text = '好，${fmtClock(at)} 再提醒你。${at.isAfter(last) ? '那时走会晚到一会儿。' : ''}';
    await onMoved(p.eventId, text);
    return _edited(p, text);
  }

  /// 换了地点，重新算路。改得慢时由 cards 先发一张「正在重新估价…」，这里不用管。
  Future<CardEdit> _reroute(RidePlan p, {Place? to, String? words}) => _line.run(() async {
    if (!identical(book.plans[p.eventId], p)) return _gone;
    final from = await _here();
    var many = const <Place>[];
    if (words != null) {
      final found = await _find(words, from ?? p.dest, words);
      if (found == null) return const CardEdit(null, '这会儿查不了地点，过一会儿再说一次。');
      final r = pickPlace(words, found);
      if (r.one == null && r.many.isEmpty) return CardEdit(null, '没找到「$words」。说全一点，比如加上区名、分店名。');
      p.words = words;
      to = r.one;
      many = r.many;
    }
    p
      ..dest = to
      ..options = many
      ..reach = Reach.unknown
      ..routeS = null
      ..distM = null
      ..depart = null
      ..remindAt = null;
    await _calc(p, from);
    if (!identical(book.plans[p.eventId], p)) return _gone;
    await onMoved(p.eventId, '地点换了，要用车就重新估价。');
    final name = p.dest?.name ?? p.words;
    if (!p.go) {
      await book.save();
      onChanged();
      return CardEdit(null, p.reach == Reach.near ? '「$name」很近，走过去就行。' : '「$name」在外地，叫车到不了。');
    }
    return _edited(
      p,
      many.isNotEmpty ? '「$words」有 ${many.length} 处，点一个。' : '改去「$name」了，${fmtClock(p.depart!)} 该出发。',
    );
  });

  /// 改好了：存盘，把新卡交给来改的人去发。
  Future<CardEdit> _edited(RidePlan p, String text) async {
    final e = k.agenda.byId(p.eventId);
    if (e == null || !identical(book.plans[p.eventId], p)) return _gone;
    p.depart ??= _leave(p);
    await book.save();
    onChanged();
    _arm();
    return CardEdit(_card(p, e.raw), text);
  }

  /* ================= 定时 ================= */

  /// 只排最近的一件：该重算了、该在手机上也出卡了、日程开始了，还有过零点（「周五去」要换成「今天去」）。
  void _arm() {
    _timer?.cancel();
    _timer = null;
    final now = k.now();
    DateTime? at = book.plans.isEmpty ? null : midnight(now);
    for (final p in book.plans.values) {
      for (final t in [_nextCalc(p, now), if (p.depart != null) p.shows, p.start]) {
        if (t != null && t.isAfter(now) && (at == null || t.isBefore(at))) at = t;
      }
    }
    if (at != null) _timer = Timer(at.difference(now), () => unawaited(sweep()));
  }
}

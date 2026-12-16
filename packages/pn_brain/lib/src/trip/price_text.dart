/// 比价在各处怎么写：背夹上的方案、推送卡、「今天」的卡、日程上那句话、对话里那句话。全是纯函数。
///
/// 每一处都说清楚两件事：价格是几点查的；只是打开了平台，还没下单。
///
/// 「今天」那张卡的按钮：`pick:<航班编号>` 选这一班、`again` 重新查一次、`no` 我自己订、`back` 再打开一次平台。
library;

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import 'price_book.dart';
import 'price_pick.dart';
import 'util.dart';

const String kChipDirect = 'direct';
const String kPick = 'pick:';

/// 推荐的航班起飞前这么久，卡就不用再出了（docs/08 第 4 节「出发前 4 小时」）。
/// 行程太近、已经不到 4 小时的，留到起飞前 2 小时：再晚也到不了机场。
const Duration _kCardOff = Duration(hours: 4);

/// 几家的首页。没有这一班的链接时打开它，人自己搜航班号。三个地址都没在真机上点过，见交接说明。
final Map<String, Uri> kShopHome = {
  '途牛': Uri.parse('https://m.tuniu.com/'),
  '飞猪': Uri.parse('https://www.fliggy.com/'),
  '同程': Uri.parse('https://m.ly.com/'),
};

/// 各家写法不一（「东方航空」「中国东方航空」），常坐的几家按代码统一叫短名。
const _short = {
  'MU': '东航', 'CZ': '南航', 'CA': '国航', 'HU': '海航', 'ZH': '深航', '3U': '川航', //
  'MF': '厦航', 'SC': '山航', 'FM': '上航', '9C': '春秋', 'HO': '吉祥', 'KN': '中联航',
};

/// 推送卡和「今天」那张卡共用的编号（docs/08 第 4 节）。
String priceCardId(PriceTrip t) => cut('cp-${t.id.substring(t.id.indexOf('-') + 1)}', 32);

/// 「周五去上海」
String tripName(PriceTrip t, DateTime now) => '${dayName(t.day, now)}去${t.to}';

/// 航空公司。不是那一天飞的，把哪天写在前面：背夹的列表里只有钟点。
String _line(FlightOffer o, PriceTrip t, DateTime now) {
  final name = _short[o.no.substring(0, 2)] ?? o.airline;
  return dateOf(o.dep) == t.day ? name : '${dayName(o.dep, now)} $name';
}

/// 「上海虹桥国际机场T2」→「虹桥」。认不出就写城市。
String _port(String airport, String city) {
  final s = airport.replaceFirst(RegExp(r'\s*(国际)?机场.*$'), '').replaceFirst(RegExp(r'\s*T\d.*$'), '').trim();
  final bare = s.startsWith(city) && s.length > city.length ? s.substring(city.length) : s;
  return bare.isEmpty ? city : cut(bare, 18);
}

String _to(FlightOffer o, PriceTrip t) => _port(o.arrAirport, t.to);

/// 「07:50 → 09:55」，第二天才到的写明。
String _hours(FlightOffer o) =>
    '${fmtClock(o.dep)} → ${dateOf(o.arr) == dateOf(o.dep) ? '' : '次日 '}${fmtClock(o.arr)}';

/// 「东航 MU5331 · ¥620」
String flightName(Flight f, PriceTrip t, DateTime now) => '${_line(f.o, t, now)} ${f.o.no} · ¥${f.o.price}';

/// 「途牛、同程没查到」，不带句号。都查到了是空的。
String _lost(PriceTrip t) => t.missed.isEmpty ? '' : '${t.missed.keys.join('、')}没查到';

bool _needSetup(PriceTrip t) => t.missed.values.any(
  {ServiceErr.auth.name, ServiceErr.notConfigured.name, ServiceErr.denied.name}.contains,
);

/* ================= 背夹上的方案 ================= */

/// [event] 写不写是哪场日程的。背夹问的时候带来的编号不是这场日程时不能写，不然它当成别人的结果丢掉。
/// [hint] 打开平台以后要补的一句。
PriceInfo priceInfo(PriceTrip t, DateTime now, {bool event = true, String? hint}) {
  final picks = t.picks(now), got = t.picked;
  return PriceInfo(
    actId: t.actId,
    eventId: event ? t.eventId : null,
    st: got != null
        ? EPriceSt.handed
        : picks.isEmpty
        ? EPriceSt.empty
        : !t.fresh(now)
        ? EPriceSt.expired
        : t.missed.isEmpty
        ? EPriceSt.ready
        : EPriceSt.partial,
    title: cut(tripName(t, now), 96),
    at: toSec(t.at ?? now),
    items: [
      if (got != null)
        _option((f: got, rec: true, late: false, why: ''), t, now)
      else
        for (final c in picks) _option(c, t, now),
    ],
    directOnly: t.said ? t.direct : null,
    pick: got?.id,
    // 背夹把它和推荐的理由接在一起写，所以不带句号；没有航班时单独成句。
    note: cut(hint ?? (picks.isEmpty && got == null ? emptyText(t, now) : _lost(t)), 96),
  );
}

/// 还在查，请背夹接着等。
PriceInfo priceAsking(PriceTrip t, String actId, DateTime now, {required bool event}) => PriceInfo(
  actId: actId,
  eventId: event ? t.eventId : null,
  st: EPriceSt.querying,
  title: cut(tripName(t, now), 96),
  at: toSec(now),
  items: const [],
);

FlightOption _option(Choice c, PriceTrip t, DateTime now) {
  final o = c.f.o;
  return FlightOption(
    id: c.f.id,
    carrier: cut(_line(o, t, now), 48),
    no: o.no,
    dep: toSec(o.dep),
    arr: toSec(o.arr),
    from: cut(_port(o.depAirport, t.from), 32),
    to: cut(_to(o, t), 32),
    priceText: '¥${o.price}',
    platform: cut(o.platform, 24),
    rec: c.rec,
    direct: o.direct,
    late: c.late,
    why: c.why.isEmpty ? null : cut(c.why, 48),
  );
}

/// 一班都没有。
String emptyText(PriceTrip t, DateTime now) => '${dayName(t.day, now)}从${t.from}飞${t.to}没查到合适的。换一天，或者看看高铁。';

/* ================= 推送卡 ================= */

/// 卡几点失效。行程太近、已经来不及的返回 null，不推。
DateTime? cardEnds(Flight best, DateTime now) {
  final end = best.o.dep.subtract(_kCardOff), last = best.o.dep.subtract(kToAirport);
  return end.isAfter(now)
      ? end
      : last.isAfter(now)
      ? last
      : null;
}

/// [picks] 的第一个是推荐的、赶得上的。
PushCard priceCard(PriceTrip t, List<Choice> picks, DateTime now, {required DateTime ends}) {
  final best = picks.first.f, o = best.o, n = picks.length, name = tripName(t, now), start = t.start;
  final when = start == null ? dayName(t.on, now) : '${dayName(start, now)} ${fmtClock(start)}';
  final shops = {for (final f in t.found) f.o.platform};
  final both = t.found.any((f) => f.o.direct) && t.found.any((f) => !f.o.direct);
  return PushCard(
    id: priceCardId(t),
    kind: ECardKind.price,
    pri: 2,
    // 查到的那一刻。写死一个时刻，同一份结果再送来时才认得出是同一张。
    showAt: toSec(t.at!),
    expireAt: toSec(ends),
    pill: cut('$name还没订票，我比了 $n 个航班', 96),
    title: cut('$name：${_line(o, t, now)} ${fmtClock(o.dep)} ¥${o.price} 最合适', 96),
    body: cut(
      [
        '${t.title.isEmpty ? '' : '「${cut(t.title, 90)}」'}$when${start == null ? '要到' : ' 开始'}，日程里没看到机票。',
        '${fmtWeekday(t.at!)} ${fmtClock(t.at!)} 查的，${picks.first.why}。',
        if (t.missed.isNotEmpty) '${_lost(t)}。',
        '选一个在手机上打开，不会替你下单。',
      ].join(),
      360,
    ),
    facts: cut('$when ${start == null ? '' : '要到'}${t.to}，还没订票，我比了 $n 个航班', 96),
    say: cut('${_line(o, t, now)} ${fmtClock(o.dep)} ¥${o.price} 最合适，${fmtClock(o.arr)} 到${_to(o, t)}。', 160),
    tl: [
      Tl(at: toSec(o.dep), label: cut('${t.from}起飞', 24)),
      Tl(at: toSec(o.arr), label: cut('${_to(o, t)}落地', 24)),
      if (start != null) Tl(at: toSec(start), label: '开始'),
    ],
    src: cut(shops.join(' / '), 48),
    yes: '看 $n 个方案',
    no: '我自己订',
    chips: both ? [CardChip(key: kChipDirect, label: '只看直飞', sel: t.direct)] : null,
    yesRun: ERun.priceQuery,
    ref: t.eventId,
    rev: 0,
  );
}

/* ================= 手机上 ================= */

/// 没有值得看的返回 null。
TodayCard? priceToday(PriceTrip t, DateTime now) {
  final at = t.at, got = t.picked;
  if (at == null || t.own) return null;
  if (got != null) {
    return TodayCard(
      id: priceCardId(t),
      kind: TodayKind.price,
      kicker: '比价 · 已在平台打开',
      title: flightName(got, t, now),
      lines: [
        '${dayName(got.o.dep, now)} ${_hours(got.o)} · ${got.o.platform}',
        '还没下单，在${got.o.platform}里订好才算数。${got.o.link == null ? '搜航班号 ${got.o.no}。' : ''}',
      ],
      at: at,
      actions: [TodayAction('back', '回到${got.o.platform}')],
    );
  }
  final picks = t.picks(now);
  if (picks.isEmpty) return null;
  // 前一天查的价格早就变了：先重新查，再给人选。
  final old = dateOf(at) != dateOf(now);
  return TodayCard(
    id: priceCardId(t),
    kind: TodayKind.price,
    kicker: '比价 · 要你定',
    title: '${tripName(t, now)} · ${picks.length} 个方案',
    lines: [
      for (final c in picks)
        [
          '${_line(c.f.o, t, now)} ${c.f.o.no}',
          _hours(c.f.o),
          if (!c.f.o.direct) '中转',
          '¥${c.f.o.price}',
          '${c.f.o.platform}${c.rec
              ? '（推荐）'
              : c.late
              ? '（赶不上）'
              : ''}',
        ].join(' · '),
      picks.first.late ? '${fmtClock(t.start!)} 就开始了，这几班都赶不上。' : '推荐的理由：${picks.first.why}。',
      if (t.missed.isNotEmpty) '${t.missed.keys.join('、')}这次没查到${_needSetup(t) ? '，去「连接与授权」看一下' : ''}。',
      old ? '${fmtWhen(at, now)} 查的，价格多半变了。' : '${fmtClock(at)} 查的，价格以平台详情页为准。',
    ],
    at: keepUp(at, now),
    actions: [
      if (old)
        const TodayAction('again', '重新查一次', primary: true)
      else
        for (final c in picks)
          TodayAction('$kPick${c.f.id}', '${_line(c.f.o, t, now)} ¥${c.f.o.price}', primary: c.rec),
      TodayAction('no', t.eventId == null ? '先不订' : '我自己订'),
    ],
  );
}

/// 日程上那句话。
String? priceHint(PriceTrip t, DateTime now) {
  if (t.own) return '你自己订票';
  final got = t.picked;
  if (got != null) return cut('选了${flightName(got, t, now)}，在${got.o.platform}里下单', 160);
  final picks = t.at == null ? const <Choice>[] : t.picks(now);
  if (picks.isEmpty) return null;
  return picks.first.late ? '还没订票 · 查到的航班都赶不上' : '还没订票 · 比了 ${picks.length} 个航班';
}

TrackItem? priceTrack(PriceTrip t, DateTime now) {
  final hint = t.own ? null : priceHint(t, now);
  return hint == null
      ? null
      : TrackItem(
          id: 'tk-${priceCardId(t)}',
          title: cut('${tripName(t, now)} · 机票', 120),
          hint: hint,
          act: ClipAction(type: EActionType.price, label: '看方案', arg: t.eventId ?? t.actId),
        );
}

/// 回答「看看机票」。第一句当标题用（voice 模块的 Doer._said），所以要短。
String priceAnswer(PriceTrip t, DateTime now) {
  final picks = t.picks(now);
  if (picks.isEmpty) return emptyText(t, now);
  final c = picks.first, o = c.f.o, lost = t.missed.isEmpty ? '' : '${_lost(t)}。';
  final head = '${_line(o, t, now)} ${fmtClock(o.dep)} · ¥${o.price}';
  if (c.late) {
    return '${tripName(t, now)}的都赶不上。最早 ${fmtClock(o.arr)} 到${_to(o, t)}，${fmtClock(t.start!)} 就开始了。$lost';
  }
  final wish = t.direct && !o.direct ? '没有直飞的。' : '';
  return '$head。$wish${picks.length == 1 ? '只有这一班合适' : '${picks.length} 个方案里最合适'}：'
      '${c.why}，${fmtClock(o.arr)} 到${_to(o, t)}。$lost选好了在平台上下单，这里不会替你订。';
}

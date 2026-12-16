/// 叫车在各处怎么写：推送卡、背夹上的这一单、「今天」的卡、日程上那句话、对话里那句话、办事的结果。
/// 全是纯函数，给什么数据出什么字。背夹和手机的说法放在一起，才不会各写各的。
///
/// 按钮的 key 固定：`order` 确认叫车、`cancel` 取消、`open` 打开滴滴、`check` 再查一次、`no` 先不叫、`again` 再叫一次、
/// `lux` 换车型、`go` 看估价、`to:<序号>` 挑地点。
library;

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import 'out.dart';
import 'places.dart';
import 'ride_book.dart';
import 'util.dart';

/// 匹配中、已接单隔多久查一次；已到达、行程中隔多久（docs/08 第 5 节，滴滴官方的节奏）。
const Duration kPollFast = Duration(seconds: 30);
const Duration kPollSlow = Duration(seconds: 60);

/// 估价过多久要重新估。滴滴没写准，原型写「几分钟内有效」，和背夹用同一个数（pn_ride_i.h）。待样机定。
const Duration kQuoteTtl = Duration(minutes: 5);

const String kChipLater = 'later10';
const String kChipLux = 'lux';

/// 挑地点的小标签和按钮：`to:0` `to:1` `to:2`。
const String kChoose = 'to:';

const String _kKicker = '打车 · 滴滴';
const String _kMaybeFee = '可能要付取消费';

/// 「cr-」+ 日程编号去掉前缀（docs/08 第 4 节）。同一场日程的推送卡和「今天」那张卡是同一张。
String rideCardId(String eventId) => cut('cr-${eventId.substring(eventId.indexOf('-') + 1)}', 32);

bool isLux(String product) => RegExp('专车|舒适|豪华|商务').hasMatch(product);

String _min(int? routeS) => '约 ${((routeS ?? 0) / 60).ceil()} 分钟';

/* ================= 该出发了（还没估价） ================= */

/// 没算出路程时照样提醒，但要说清楚是怎么来的。
PushCard planCard(RidePlan p, CalEvent e, {required DateTime now, required int spareMin}) {
  final leave = p.depart!, show = p.shows;
  final dest = p.dest?.name ?? p.words, pick = p.options.isNotEmpty, road = p.routeS;
  // 看到这张卡的时候，出发点可能已经过了：日程是临时加的，或者用户往后推过提醒。
  final seen = show.isAfter(now) ? show : now, past = seen.isAfter(leave);
  final late = road != null && seen.add(Duration(seconds: road)).isAfter(p.start);
  final head = cut(past ? '该出发了 · 去$dest' : '${fmtClock(leave)} 该出发 · 去$dest', 96);
  return PushCard(
    id: rideCardId(p.eventId),
    kind: ECardKind.ride,
    pri: 1,
    showAt: toSec(show),
    dueAt: toSec(leave),
    expireAt: toSec(p.start),
    loud: true,
    pill: head,
    title: head,
    body: cut(
      [
        '「${cut(e.title, 90)}」${fmtClock(p.start)} 开始。',
        if (pick)
          '日程里写的「$dest」有 ${p.options.length} 处，点一个，再算路上要多久。'
        else if (road != null)
          '路上${_min(road)}，多留了 $spareMin 分钟。'
        else
          '没算出路上要多久，按提前 45 分钟提醒。',
        if (!pick) '先看估价，你确认了才叫车。',
      ].join(),
      360,
    ),
    facts: cut('${fmtClock(p.start)} 在$dest${road == null ? '' : ' · 路上${_min(road)}'}', 96),
    say: cut(
      pick
          ? '去哪个「$dest」？点一个。'
          : late
          ? '现在走会晚到一会儿。现在叫车？'
          : past
          ? '该走了。现在叫车？'
          : '${fmtClock(leave)} 出发正好。现在叫车？',
      160,
    ),
    tl: [
      Tl(at: toSec(show), label: '提醒'),
      Tl(at: toSec(leave), label: '出发'),
      road == null
          ? Tl(at: toSec(p.start), label: '开始')
          : Tl(
              at: toSec(leave.add(Duration(seconds: road))),
              label: '到',
            ),
    ],
    src: switch (e.source) {
      'dingtalk' => '钉钉日历',
      'phone' => '手机日历',
      _ => '日程',
    },
    yes: '叫车',
    no: '这次不叫',
    chips: pick
        ? [
            for (final (i, o) in p.options.indexed)
              CardChip(key: '$kChoose$i', label: cut(choiceLabel(o, p.options), 48)),
          ]
        : [
            if (p.start.difference(seen) > kCardAhead * 2)
              const CardChip(key: kChipLater, label: '10 分钟后再提醒'),
            CardChip(key: kChipLux, label: '专车', sel: p.lux),
          ],
    yesRun: ERun.rideEstimate,
    ref: p.eventId,
    rev: 0,
  );
}

/// 日程上那句话。
String planHint(RidePlan p) => p.options.isNotEmpty
    ? '去哪个「${p.words}」？挑一个才能算路'
    : p.routeS == null
    ? '${fmtClock(p.depart!)} 该出发 · 没算出路程，按提前 45 分钟'
    : '${fmtClock(p.depart!)} 该出发 · 路上${_min(p.routeS)}';

TrackItem planTrack(RidePlan p, DateTime now) => TrackItem(
  id: 'tk-${rideCardId(p.eventId)}',
  title: cut('${dayName(p.start, now)}去${p.dest?.name ?? p.words}', 120),
  hint: cut(
    p.options.isNotEmpty ? planHint(p) : '${fmtClock(p.depart!)} 出发正好 · ${fmtClock(p.shows)} 提醒你叫车',
    160,
  ),
  act: ClipAction(type: EActionType.ride, label: '叫车', arg: p.eventId),
);

/// 到点以后，或者要人挑地点时，手机上也留一张。
TodayCard planToday(RidePlan p, DateTime now) => p.options.isNotEmpty
    ? choiceToday(rideCardId(p.eventId), p.words, p.options, keepUp(p.calcAt ?? now, now))
    : TodayCard(
        id: rideCardId(p.eventId),
        kind: TodayKind.ride,
        kicker: _kKicker,
        title: '${fmtClock(p.depart!)} 该出发 · 去${p.dest?.name ?? p.words}',
        lines: [
          p.routeS == null
              ? '${fmtClock(p.start)} 开始。没算出路上要多久，按提前 45 分钟提醒。'
              : '${fmtClock(p.start)} 开始 · 路上${_min(p.routeS)}',
        ],
        at: keepUp(p.shows, now),
        actions: const [TodayAction('go', '看估价', primary: true), TodayAction('no', '这次不叫')],
      );

TodayCard choiceToday(String id, String words, List<Place> options, DateTime at) => TodayCard(
  id: id,
  kind: TodayKind.ride,
  kicker: _kKicker,
  title: '去哪个「$words」？',
  lines: ['有 ${options.length} 处都像，挑一个。'],
  level: Level.warn,
  at: at,
  actions: [
    for (final (i, o) in options.indexed)
      TodayAction('$kChoose$i', cut(choiceLabel(o, options), 96), primary: i == 0),
    const TodayAction('no', '先不叫'),
  ],
);

/* ================= 当前这一单 ================= */

String _go(RideJob j) => j.to == null ? '在滴滴里叫的车' : '去${j.to!.name}';

/// 「白色比亚迪秦 · 粤B·D2741」
String _car(RideJob j) => [j.car, j.plate].where((s) => s.isNotEmpty).join(' · ');

/// 行程中几点到。滴滴没给就按出发时算的路程推。
String? _arriveAt(RideJob j) {
  final min = j.etaMin;
  if (min != null && min > 0) return fmtClock(j.at.add(Duration(minutes: min)));
  return j.routeS == null ? null : fmtClock(j.stAt.add(Duration(seconds: j.routeS!)));
}

/// 这一单现在怎么样，一行。「今天」的标题、日程上那句、跟进都用它。
String rideState(RideJob j) => switch (j.st) {
  ERideSt.estimate => '${j.quote?.name ?? '打车'} · ${j.quote?.priceText ?? ''}',
  ERideSt.expired => '刚才的估价过期了',
  ERideSt.submit => '正在下单',
  ERideSt.match => j.slow ? '还没找到司机' : '正在叫车',
  ERideSt.called => j.etaMin == null ? '司机已接单' : '司机已接单 · ${j.etaMin} 分钟到',
  ERideSt.arrived => j.from == null ? '司机到了' : '司机到了 · ${j.from!.name}',
  ERideSt.trip => _arriveAt(j) == null ? '行程中' : '行程中 · ${_arriveAt(j)} 到',
  ERideSt.pay => '到了，去滴滴付款',
  ERideSt.unknown => j.note.isEmpty ? '叫车结果没确认' : j.note,
  ERideSt.phone => '等你在滴滴里点「呼叫」',
  ERideSt.cancelled => j.byMe ? '这趟车取消了' : j.note,
  ERideSt.none => '',
};

/// 日程上那句话。只有价格、还没叫的时候不写，免得看着像已经叫了。
String? rideHint(RideJob j) => switch (j.st) {
  ERideSt.estimate || ERideSt.expired || ERideSt.cancelled || ERideSt.none => null,
  ERideSt.submit || ERideSt.match => j.slow ? '还没找到司机' : '正在叫车',
  ERideSt.called => '已叫车 · ${j.etaMin == null ? '司机在路上' : '司机 ${j.etaMin} 分钟到'}',
  ERideSt.pay => '到了',
  _ => rideState(j),
};

TrackItem? rideTrack(RideJob j) {
  final hint = rideHint(j);
  if (hint == null) return null;
  return TrackItem(
    id: 'tk-${j.cardId}',
    title: cut('${_go(j)} · 打车', 120),
    hint: cut(hint, 160),
    act: ClipAction(type: EActionType.ride, label: '看一下', arg: j.eventId),
  );
}

/// 对话、通知、办事结果里那句补充：接下来会怎样、该做什么。
String rideNext(RideJob j, {bool direct = true}) => switch (j.st) {
  ERideSt.estimate || ERideSt.expired => [
    if (j.note.isNotEmpty) '${j.note}。',
    '${_go(j)}${j.routeS == null ? '' : '，路上${_min(j.routeS)}'}。',
    direct ? '你确认后马上开始叫车。' : '要在手机滴滴里确认才会叫车。',
  ].join(),
  ERideSt.submit => '滴滴回话之前，不会再叫第二辆。',
  ERideSt.match => '${j.note.isEmpty ? _go(j) : j.note}。有司机接单会告诉你。',
  ERideSt.called || ERideSt.arrived => [
    if (_car(j).isNotEmpty) '${_car(j)}。',
    if (j.from != null) '上车点 ${j.from!.name}。',
    '现在取消，$_kMaybeFee。',
  ].join(),
  ERideSt.trip => _car(j).isEmpty ? '要改行程，去滴滴 App。' : '${_car(j)}。',
  ERideSt.pay => '付款在滴滴 App 里，背夹不碰钱。',
  ERideSt.unknown => j.note.isEmpty ? '滴滴一直没回音，没有再叫一次，免得叫出两辆车。去滴滴看看有没有这一单。' : '去滴滴看看还在不在，先别再叫。',
  ERideSt.phone => '${j.note.isEmpty ? '目的地已经填好' : j.note}。在滴滴里点「呼叫」才会叫车。',
  ERideSt.cancelled => j.byMe ? '${j.note}。' : _kNotAgain,
  ERideSt.none => '',
};

const String _kNotAgain = '没有替你再叫。要用车就重新估一次价。';

/// 弹通知时怎么写。锁着屏别人也看得见，所以不写去哪、在哪上车；车牌要留，找车靠它。
({String title, String text}) rideNote(RideJob j) => switch (j.st) {
  ERideSt.arrived => (title: '司机到了', text: _car(j).isEmpty ? '在上车点等你。' : '${_car(j)}，在上车点等你。'),
  ERideSt.called => (title: rideState(j), text: _car(j).isEmpty ? '点开看车到哪了。' : '${_car(j)}。'),
  ERideSt.match => (title: rideState(j), text: '有司机接单会告诉你。'),
  ERideSt.unknown => (title: rideState(j), text: '去滴滴看看有没有这一单，先别再叫。'),
  _ => (title: rideState(j), text: rideNext(j)),
};

/* ================= 办事的结果 ================= */

ClipButton openDidi(RideJob j) => ClipButton(label: '打开滴滴', run: ERun.rideOpen, arg: j.actId);

/// 这一单现在的样子。
Out stateOut(RideJob j, {bool direct = true}) => Out(
  switch (j.st) {
    ERideSt.unknown => EActSt.unknown,
    ERideSt.phone => EActSt.needPhone,
    ERideSt.cancelled when !j.byMe => EActSt.failed,
    _ => EActSt.success,
  },
  rideState(j),
  rideNext(j, direct: direct),
  yes: j.st == ERideSt.unknown ? openDidi(j) : null,
);

/// 没有照办，要对着现在这个价格再点一次头。
Out confirmOut(RideJob j, {required bool direct}) => Out(
  EActSt.needConfirm,
  '${j.quote!.name} ${j.quote!.priceText}',
  rideNext(j, direct: direct),
  yes: ClipButton(label: j.st == ERideSt.expired ? '按新价格叫车' : '确认叫车', run: ERun.rideOrder, arg: j.actId),
  no: const ClipButton(label: '先不叫'),
);

Out cancelAsk(RideJob j) => Out(
  EActSt.needConfirm,
  '要取消这趟车吗？',
  j.st == ERideSt.called || j.st == ERideSt.arrived ? '司机已经接单，现在取消$_kMaybeFee，按滴滴的规则算。' : '还没有司机接单，取消后不会再找。',
  yes: ClipButton(label: '还是取消', run: ERun.rideCancel, arg: j.actId),
  no: const ClipButton(label: '不取消'),
);

Out tooLate(RideJob j) => Out(
  EActSt.failed,
  j.st == ERideSt.pay ? '已经到了' : '已经上车了',
  '上车以后不能在这里取消。要改行程，去滴滴 App。',
  err: 'on_trip',
  yes: openDidi(j),
);

/* ================= 「今天」的卡 ================= */

TodayCard rideToday(RideJob j, DateTime now, {required bool direct}) {
  final q = j.quote;
  final from = j.from == null ? null : '上车点 ${j.from!.name}';
  final (List<String> lines, Level level, List<TodayAction> acts) = switch (j.st) {
    ERideSt.estimate => (
      [
        [_go(j), if (j.routeS != null) _min(j.routeS), ?from].join(' · '),
        if (j.note.isNotEmpty) '${j.note}。',
        direct ? '你确认后马上开始叫车，估价几分钟内有效。' : '要在手机滴滴里确认。确认前不会下单、不会产生费用。',
      ],
      Level.plain,
      [
        direct
            ? const TodayAction('order', '确认叫车', primary: true)
            : const TodayAction('open', '去手机滴滴确认', primary: true),
        if (_other(j) != null) TodayAction('lux', '换成${_other(j)!.name}'),
        const TodayAction('no', '先不叫'),
      ],
    ),
    ERideSt.expired => (
      [
        '重新估了一次：${q?.name ?? ''} ${q?.priceText ?? ''}${j.note.isEmpty ? '' : '，${j.note}'}。',
        '要你再确认一次，不会按旧价格下单。',
      ],
      Level.warn,
      [
        direct
            ? const TodayAction('order', '按新价格叫车', primary: true)
            : const TodayAction('open', '去手机滴滴确认', primary: true),
        const TodayAction('no', '先不叫'),
      ],
    ),
    ERideSt.submit => ([_go(j), '滴滴回话之前，不会再叫第二辆。'], Level.busy, const [TodayAction('cancel', '取消叫车')]),
    ERideSt.match => (
      [
        [_go(j), if (q != null) '${q.name} ${q.priceText}'].join(' · '),
        if (j.note.isNotEmpty) '${j.note}。',
        j.slow ? '继续等，还是取消？' : '有司机接单，背夹会告诉你。',
      ],
      j.slow ? Level.warn : Level.busy,
      const [TodayAction('cancel', '取消叫车')],
    ),
    ERideSt.called || ERideSt.arrived => (
      [
        [_go(j), if (_car(j).isNotEmpty) _car(j)].join(' · '),
        if (j.note.isNotEmpty) '${j.note}。',
        [?from, '现在取消，$_kMaybeFee'].join('。'),
      ],
      Level.ok,
      const [TodayAction('cancel', '取消叫车')],
    ),
    ERideSt.trip => (
      [
        [_go(j), if (_car(j).isNotEmpty) _car(j)].join(' · '),
      ],
      Level.ok,
      const [],
    ),
    ERideSt.pay => (
      [_go(j), '付款在滴滴 App 里，背夹不碰钱。'],
      Level.warn,
      const [TodayAction('open', '打开滴滴', primary: true)],
    ),
    ERideSt.unknown => (
      j.note.isEmpty ? const ['滴滴一直没回音，没有再叫一次，免得叫出两辆车。', '去滴滴看看有没有这一单。'] : [rideNext(j)],
      Level.bad,
      const [TodayAction('open', '打开滴滴', primary: true), TodayAction('check', '再查一次')],
    ),
    ERideSt.phone => (
      ['${_go(j)} · ${j.note.isEmpty ? '目的地已经填好' : j.note}', '在滴滴里点「呼叫」才会叫车。'],
      Level.warn,
      const [TodayAction('open', '打开滴滴', primary: true), TodayAction('no', '不叫了')],
    ),
    ERideSt.cancelled || ERideSt.none => (
      [_go(j), rideNext(j)],
      j.byMe ? Level.plain : Level.warn,
      [if (!j.byMe && j.to != null) const TodayAction('again', '重新估价', primary: true)],
    ),
  };
  return TodayCard(
    id: j.cardId,
    kind: TodayKind.ride,
    kicker: _kKicker,
    title: rideState(j),
    lines: lines,
    level: level,
    at: keepUp(j.at, now),
    actions: acts,
  );
}

/// 和现在选中的相反的那种车：快车 ↔ 专车。
RideQuote? _other(RideJob j) => otherQuote(j.quotes, j.category);
RideQuote? otherQuote(List<RideQuote> all, String category) {
  final now = all.where((q) => q.category == category).firstOrNull;
  return now == null ? null : all.where((q) => isLux(q.name) != isLux(now.name)).firstOrNull;
}

/// 背夹上的这一单。待付款、没确认、等手机确认这几种，背夹自己有写好的话，不用给 note。
/// [direct] 能不能在背夹上直接下单；[later] 还来不来得及「10 分钟后再提醒」；[slow] 被限流时放慢几倍。
RideInfo rideInfo(RideJob j, {required bool direct, bool later = false, int slow = 1}) {
  final q = j.quote, priced = j.priced, gap = pollGap(j.st);
  final car = const {ERideSt.called, ERideSt.arrived, ERideSt.trip}.contains(j.st);
  return RideInfo(
    actId: j.actId,
    eventId: j.eventId,
    st: j.st,
    pickup: j.from == null ? null : cut(j.from!.name, 96),
    dest: j.to == null ? null : cut(j.to!.name, 96),
    depart: j.depart == null ? null : toSec(j.depart!),
    routeS: j.routeS,
    distM: j.distM,
    product: q == null ? null : cut(q.name, 48),
    priceText: q == null ? null : cut(q.priceText, 24),
    etaMin: car ? j.etaMin : null,
    plate: car ? cut(j.plate, 24) : null,
    car: car ? cut(j.car, 48) : null,
    driver: car ? cut(j.driver, 48) : null,
    cancelFee: const {ERideSt.called, ERideSt.arrived}.contains(j.st) ? _kMaybeFee : null,
    pollS: gap == null ? null : gap.inSeconds * slow,
    at: toSec(j.at),
    chips: priced
        ? [
            if (later) const CardChip(key: kChipLater, label: '10 分钟后再提醒'),
            if (_other(j) != null) CardChip(key: kChipLux, label: '专车', sel: isLux(q!.name)),
          ]
        : null,
    direct: priced ? direct : null,
    // 估价、车没了的时候，这句接在别的话中间，或者单独当标题，不带句号；其余单独成句（固件 pn_ride_view.c）。
    note: j.note.isEmpty || const {ERideSt.unknown, ERideSt.phone, ERideSt.pay}.contains(j.st)
        ? null
        : cut(priced || (j.st == ERideSt.cancelled && !j.byMe) ? j.note : '${j.note}。', 96),
    // 自己取消的要说明，不然背夹当成司机那边没了，弹出来问「再叫一次吗」。
    byMe: j.st == ERideSt.cancelled && j.byMe ? true : null,
  );
}

/// 隔多久查一次；null = 不用查。背夹也按这个数来叫醒手机。
/// 等人在滴滴里点「呼叫」时也查，查到了就接着跟。
Duration? pollGap(ERideSt st) => switch (st) {
  ERideSt.match || ERideSt.called || ERideSt.unknown => kPollFast,
  ERideSt.arrived || ERideSt.trip || ERideSt.phone => kPollSlow,
  _ => null,
};

/// 新旧价格差多少。有一边不是单个数（「38-45」）就不硬算。
String priceDiff(String old, String now) {
  double? one(String s) {
    final m = RegExp(r'\d+(\.\d+)?').allMatches(s).toList();
    return m.length == 1 ? double.parse(m.first[0]!) : null;
  }

  final a = one(old), b = one(now);
  if (a == null || b == null) return old == now ? '价格没变' : '价格变了';
  final d = ((b - a).abs() * 100).round() / 100;
  if (d == 0) return '价格没变';
  final yuan = d == d.roundToDouble() ? '${d.round()}' : '$d';
  return '比刚才${b > a ? '贵' : '便宜'} ¥$yuan';
}

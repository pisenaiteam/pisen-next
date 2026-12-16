/// 入会在各处怎么写：推送卡、背夹上的进度、「今天」的卡、日程上那句话。全是纯函数，给什么数据出什么字。
///
/// 步骤和结果的说法照原型（调研 01 第 3.5 节、第 1.4.20 节）。有两处照验收用例改了（docs/06 的 JOIN-01）：
/// - 卡上的主钮写「入会」，只打开会议软件，不替他回复「参加」。回复是对外答应的事，钮上写明了才做。
/// - 打开以后只说「已在钉钉打开」，在参会名单里查到他了才说「已入会」。
library;

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CalEvent, Reply;

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import '../plan/book.dart' show kDing;
import '../plan/rules.dart';
import '../plan/sync.dart' show joinable;
import 'join_book.dart';

/// 开会多久以后就不叫他了（docs/08 第 4 节）。
const Duration kJoinLive = Duration(minutes: 10);

/// 卡上唯一能点的小标签，四个固定取值之一（docs/02 第 13 节）。
const String kChipAcceptOnly = 'accept_only';

// 卡和进度的字段最多几个字节，抄自 protocol.json 的 card、act_put。
const int _kHeadMax = 96;
const int _kBodyMax = 360;
const int _kSayMax = 160;

// 写在一句话中间的，截短一点，后面的字才露得出来。
const int _kWhoMax = 30;
const int _kPlaceMax = 60;

/// 到点了该怎么叫他。
enum Ask {
  /// 有入会链接，问他要不要进去。
  join,

  /// 没有链接，只提醒一声该开会了（docs/06 的 JOIN-07）。
  tell,
}

/// 一句标题、一句补充。
typedef Say = ({String title, String text});

/* ================= 该不该叫他 ================= */

/// 这条日程到点要不要叫他。null = 不用。
///
/// 没有链接的，看得出是开会才提醒：手机日历里还有「取快递」「健身」，每条都响就没人看了。
/// 写着去得了的地点的不归这里，叫车那边会提醒几点出发。
Ask? askOf(CalEvent e) {
  if (e.allDay || e.cancelled || e.myReply == Reply.declined) return null;
  if (e.joinUrl != null) return Ask.join;
  final meets = e.people > 1 || _meetWords.hasMatch(e.title);
  return meets && !isRealPlace(e.place) ? Ask.tell : null;
}

final _meetWords = RegExp(
  r'会议|开会|[周例晨早月站组班]会|(?<!生)日会|(?:部门|项目|启动|沟通|讨论|研讨|座谈|说明|动员|总结|策划|规划|需求|对齐|同步)会|'
  r'评审|复盘|汇报|面试|面谈|访谈|述职|答辩|路演|碰头|1\s*对\s*1|\b(?:meeting|sync|stand-?up|review|interview|kick-?off|1:1|1on1|retro)\b',
  caseSensitive: false,
);

/// 钉钉的日程、还没回复过「参加」，才有得回复。
bool canAccept(CalEvent e) => e.source == kDing && e.myReply != Reply.accepted;

/// 卡上选过的按法现在还算不算数：他在钉钉里已经回复过了，就退回只入会。
Way stillWay(CalEvent e, Way w) => switch (w) {
  Way.open => w,
  Way.decline => e.source == kDing ? w : Way.open,
  Way.both || Way.accept => canAccept(e) ? w : Way.open,
};

/// 卡什么时候过期。会比 10 分钟还短的，散会就收。
DateTime joinGone(CalEvent e) {
  final t = e.start.add(kJoinLive);
  return e.end.isAfter(e.start) && e.end.isBefore(t) ? e.end : t;
}

/* ================= 推送卡 ================= */

/// 「cj-」+ 日程编号去掉前缀（docs/08 第 4 节）。同一场会，推送卡和「今天」的卡是同一个编号。
String joinCardId(String eventId) => cut('cj-${eventId.substring(eventId.indexOf('-') + 1)}', 32);

PushCard joinCard(DayEvent d, Ask ask, Way way, DateTime show) {
  final e = d.raw, join = ask == Ask.join;
  final app = _app(e), who = _who(e);
  return PushCard(
    id: joinCardId(d.id),
    kind: ECardKind.join,
    pri: 0,
    showAt: toSec(show),
    dueAt: toSec(e.start),
    expireAt: toSec(joinGone(e)),
    pill: fit(e.title, _kHeadMax, tail: ' · ${fmtClock(e.start)}'),
    title: fit(e.title, _kHeadMax),
    body: cut(
      _about(e) +
          (!join
              ? (e.place.isEmpty ? '日程里没有入会链接，别误了时间。' : '别误了时间。')
              : switch (way) {
                  Way.open => '按「入会」，在手机上打开$app。${canAccept(e) ? '不会替你回复「参加」。' : ''}',
                  Way.both => '按「参加并入会」，先回复「参加」，再在手机上打开$app。$who那边能看到。',
                  Way.accept => '按「回复参加」，只回复，不打开$app。$who那边能看到。',
                  Way.decline => '按「回复不参加」，$who那边能看到。这场会还在日历里。',
                }),
      _kBodyMax,
    ),
    facts: fit('${fmtClock(e.start)} ${e.title}', _kHeadMax, tail: _tail(e)),
    say: cut(
      !join
          ? '会快开始了，${e.place.isEmpty ? '别误了时间' : '在${fit(e.place, _kPlaceMax)}'}'
          : switch (way) {
              Way.open => '现在入会，在手机上打开$app',
              Way.both => '先回复「参加」，再打开$app',
              Way.accept => '只回复「参加」，不打开$app',
              Way.decline => '回复「不参加」，$who那边能看到',
            },
      _kSayMax,
    ),
    tl: [
      Tl(at: toSec(show), label: '现在'),
      Tl(at: toSec(e.start), label: '开会'),
      if (e.end.isAfter(e.start)) Tl(at: toSec(e.end), label: '结束'),
    ],
    src: e.source == kDing ? '钉钉日历' : '手机日历',
    yes: join ? way.label : '知道了',
    no: join ? '不加入' : null,
    chips: join && canAccept(e)
        ? [CardChip(key: kChipAcceptOnly, label: '只回复「参加」', sel: way == Way.accept)]
        : null,
    yesRun: join ? way.run : null,
    doneText: !join
        ? null
        : way.opens
        ? openedIn(app)
        : repliedAs(yes: way == Way.accept),
    ref: d.id,
    rev: 0,
  );
}

String _app(CalEvent e) => e.joinUrl == null ? kAnyApp : meetingApp(e.joinUrl!);

String _who(CalEvent e) => e.organizer.isEmpty ? '发起人' : fit(e.organizer, _kWhoMax);

/// 「14:30 钉钉会议，李娜发起，6 人。」没有链接的写在哪间会议室。
String _about(CalEvent e) =>
    '${['${fmtClock(e.start)} ${e.joinUrl == null ? '开会' : meetingName(e.joinUrl!)}', if (e.organizer.isNotEmpty) '${_who(e)}发起', if (e.people > 1) '${e.people} 人', if (e.joinUrl == null && e.place.isNotEmpty) '在${fit(e.place, _kPlaceMax)}'].join('，')}。';

/// 事实句的后半截：「，钉钉会议，李娜发起，6 个人」。标题太长时截的是标题，这几样留着。
String _tail(CalEvent e) => [
  if (e.joinUrl != null) '，${meetingName(e.joinUrl!)}',
  if (e.organizer.isNotEmpty) '，${_who(e)}发起',
  if (e.people > 1) '，${e.people} 个人',
].join();

/* ================= 办到哪了 ================= */

/// 「已在钉钉打开」；认不出是哪家的写「已在手机上打开」。
String openedIn(String app) => app == kAnyApp ? '已在手机上打开' : '已在$app打开';

String repliedAs({required bool yes}) => '已回复「${yes ? '参加' : '不参加'}」';

/// 背夹上的那几步。没答应回复的，就没有第一步。
List<String> joinSteps(String app, {required bool reply}) => [if (reply) '回复参加', '打开$app', '在$app里入会'];

Say replyingSay(CalEvent e, {required bool yes}) =>
    (title: '正在回复「${yes ? '参加' : '不参加'}」…', text: '${_who(e)}那边会看到。');

Say repliedSay(CalEvent e, {required bool yes}) => (
  title: repliedAs(yes: yes),
  text: yes ? '${_who(e)}那边能看到你会参加。${joinable(e) ? '开会时在日程里按「入会」。' : ''}' : '${_who(e)}那边能看到。这场会不再提醒你。',
);

Say openingSay(String app) => (title: '正在打开手机$app…', text: '用日程里的入会链接打开$app。');

/// [note] 是「参加」回复出去没有，没替他回复的是空的。
Say openedSay(String app, String note) =>
    (title: '会议${openedIn(app)}', text: '$note在手机${app == kAnyApp ? '上' : '$app里'}点「加入」就进会了。');

Say tapSay(String note) => (title: '去手机上点一下', text: '$note手机上有一条通知，点开就进会。');

/// 手机上那条通知。锁着屏别人也看得见，不写是什么会、谁发起的。
Say noteSay(CalEvent e, String app) => (title: '点一下进会', text: '${fmtClock(e.start)} 的会，点开就打开$app。');

Say insideSay(CalEvent e, String app) =>
    (title: fit('已入会 · ${e.title}', _kHeadMax), text: '你已经在会里了。麦克风、摄像头按你在$app里的设置。');

/// 「先回复再打开」里，回复那一半怎么样了。没回复出去也照样打开会议，但要说清楚。
String replyNote(String? why) => why == null ? '${repliedAs(yes: true)}。' : '「参加」没回复成：$why';

/// 没有他刚按过的确认，先问这一句。
Say askReply(CalEvent e, Way way) => (
  title: '要回复「${way == Way.decline ? '不参加' : '参加'}」吗',
  text: '「${fit(e.title, 120)}」。回复以后，${_who(e)}那边看得到。',
);

const String _kUnsure = '不确定回复了没有';

String _failed(Way w) => w.opens ? '会议没打开' : '没回复出去';

/// 办完以后主页对话里留的那句（docs/08 第 5 节第 6 条）：办成什么样、哪一场、还要补的话。
Say resultLine(CalEvent e, Stand at, Way way, String note, DateTime now) {
  final what = '${_at(e, now)} ${fit(e.title, _kHeadMax)}';
  return switch (at) {
    Stand.tap => (title: tapSay('').title, text: '$what。${tapSay(note).text}'),
    _ => (
      title: switch (at) {
        Stand.replied || Stand.refused => repliedAs(yes: at == Stand.replied),
        Stand.unsure => _kUnsure,
        Stand.failed => _failed(way),
        _ => openedIn(_app(e)),
      },
      text: note.isEmpty ? what : '$what。$note',
    ),
  };
}

/// 今天的只写几点，别的日子写上哪天。
String _at(CalEvent e, DateTime now) =>
    JoinBook.dayOf(e.start) == JoinBook.dayOf(now) ? fmtClock(e.start) : fmtWhen(e.start, now);

/* ================= 日程上那句话 ================= */

/// [due] = 到点会叫他。null = 没什么可说的。
String? joinHint(
  CalEvent e,
  Seat? s, {
  required bool due,
  required Ask? ask,
  required DateTime show,
  required DateTime now,
}) {
  if (due) return now.isBefore(e.start) ? '${fmtClock(show)} 提醒你${ask == Ask.tell ? '开会' : '入会'}' : null;
  final open = now.isBefore(e.end);
  return switch (s?.at) {
    Stand.no => '不加入 · 会还在日历里',
    Stand.opened => openedIn(_app(e)),
    Stand.tap when open => '手机上点一下通知就能入会',
    Stand.inside => '已入会',
    Stand.replied => '${repliedAs(yes: true)}${joinable(e) ? ' · 没入会' : ''}',
    Stand.unsure when open => _kUnsure,
    Stand.failed when open => '${_failed(s!.way)}${s.way.opens ? '，再按一次「入会」' : ''}',
    _ => null,
  };
}

/// 日程上现在那句是不是这里写的。不是就不动：同一格里可能是叫车写的「18:20 该出发」。
bool isJoinHint(String s) => _mine.hasMatch(s);

final _mine = RegExp(
  r'^(?:\d\d:\d\d 提醒你(?:入会|开会)|不加入 · 会还在日历里|已在.{1,12}打开|手机上点一下通知就能入会|已入会|'
  r'已回复「参加」(?: · 没入会)?|不确定回复了没有|会议没打开，再按一次「入会」|没回复出去)$',
);

/* ================= 「今天」的卡 ================= */

/// 到点了，背夹上那张卡在手机上也有一份，在哪边办都行（docs/06 的 CARD-12）。
TodayCard askToday(DayEvent d, Ask ask, DateTime show) => ask == Ask.tell
    ? _today(
        d,
        '该开会了',
        show,
        [if (d.raw.place.isEmpty) '日程里没有入会链接，别误了时间。' else '在${d.raw.place}。'],
        acts: const [TodayAction('know', '知道了')],
      )
    : _today(
        d,
        '该入会了',
        show,
        const [],
        acts: [
          const TodayAction('join', '入会', primary: true),
          if (canAccept(d.raw)) const TodayAction('accept', '只回复「参加」'),
          const TodayAction('no', '不加入'),
        ],
      );

/// 办过的、错过的那一张。null = 不用留。
TodayCard? doneToday(DayEvent d, Seat s, DateTime now) {
  final e = d.raw, app = _app(e), who = _who(e);
  final on = joinable(e) && now.isBefore(e.end);
  final again = [if (on) const TodayAction('join', '再打开一次')];
  final inApp = '进没进会，以${app == kAnyApp ? '手机上' : '$app里'}为准。';
  return switch (s.at) {
    Stand.wait || Stand.no || Stand.seen => null,
    // 没按过我们的钮、自己从电脑上进去的，不用在这里说。
    Stand.inside when s.act.isEmpty => null,
    Stand.inside => _today(d, '已入会', s.when, const [], level: Level.ok),
    Stand.opened => _today(d, openedIn(app), s.when, ['${s.note}$inApp'], level: Level.ok, acts: again),
    // 他点了通知以后进没进去，这里不知道。开会一阵子了就不再催。
    Stand.tap when now.isBefore(joinGone(e)) => _today(
      d,
      '点一下进会',
      s.when,
      ['${s.note}刚才手机锁着，或者开着别的 App，没能直接打开$app。'],
      level: Level.warn,
      acts: [if (on) TodayAction('join', '打开$app', primary: true)],
    ),
    Stand.tap => _today(d, '已发到手机', s.when, ['${s.note}$inApp'], acts: again),
    Stand.replied => _today(
      d,
      repliedAs(yes: true),
      s.when,
      ['$who那边能看到你会参加。'],
      level: Level.ok,
      acts: [if (on) const TodayAction('join', '入会')],
    ),
    Stand.refused => _today(d, repliedAs(yes: false), s.when, ['$who那边能看到。这场会不再提醒你。']),
    // 不给「再回复一次」：对方可能已经收到了。他看清楚了再自己决定。
    Stand.unsure => _today(
      d,
      _kUnsure,
      s.when,
      [s.note],
      level: on ? Level.warn : Level.plain,
      acts: [if (on) const TodayAction('join', '入会')],
    ),
    Stand.failed => _today(
      d,
      _failed(s.way),
      s.when,
      [s.note],
      level: on ? Level.bad : Level.plain,
      acts: [
        if (on)
          s.way.opens ? const TodayAction('join', '再试一次', primary: true) : const TodayAction('join', '入会'),
      ],
    ),
    Stand.missed => _today(d, '没来得及处理', s.when, const []),
  };
}

TodayCard _today(
  DayEvent d,
  String what,
  DateTime at,
  List<String> lines, {
  Level level = Level.plain,
  List<TodayAction> acts = const [],
}) {
  final e = d.raw;
  return TodayCard(
    id: joinCardId(d.id),
    kind: TodayKind.meeting,
    kicker: e.joinUrl == null ? '会议' : meetingName(e.joinUrl!),
    title: '$what · ${e.title}',
    lines: [
      [
        _at(e, at),
        if (e.organizer.isNotEmpty) '${e.organizer}发起',
        if (e.people > 1) '${e.people} 人',
      ].join(' · '),
      ...lines,
    ],
    level: level,
    at: at,
    actions: acts,
    route: '/today/event?id=${d.id}',
  );
}

/* ================= 对着卡说的话 ================= */

/// 按着 AI 键对着入会卡说了一句，是想怎么办。听不出来是 null。
/// 听错了也不会直接办：只是换掉主钮上的字，还要他再按一次。
Way? parseWay(String words) {
  final raw = words.replaceAll(_wNoise, '');
  // 「回复我会晚到」「先回个暂定」，这张卡替不了他说：能按的只有参加、不参加。
  if (_wElse.hasMatch(raw)) return null;
  if (_wNo.hasMatch(raw)) return Way.decline;
  // 「参加会议」说的是进去，不是回复。
  final w = raw.replaceAll(_wInto, '进会');
  final quiet = _wNoReply.hasMatch(w);
  final reply = !quiet && _wReply.hasMatch(w), enter = !_wNoEnter.hasMatch(w) && _wEnter.hasMatch(w);
  if (reply) return enter ? Way.both : Way.accept;
  return enter || quiet ? Way.open : null;
}

final _wNoise = RegExp(r'[\s\p{P}]+', unicode: true);
final _wElse = RegExp(r'[晚迟]|暂定|待定|可能|不一定|[不没]确定|说不准|没准(?!备)|看情况');
final _wNo = RegExp(
  r'[不没无](?:有|能|会|想|打算|准备|方便|办法|法|空|时间|再)*(?:参加|出席|去|来)|(?:参加|出席|去|来)不[了成]|'
  r'拒绝|推掉|婉拒|请假',
);
final _wInto = RegExp(r'参加(?:这[个场])?的?(?:线上|视频|钉钉)?会议?');
final _wNoReply = RegExp(r'(?:不用?|别|不要|不必|先不)(?:帮我|替我)?回复');
final _wReply = RegExp(r'回复|答复|参加|出席|答应|接受');
final _wNoEnter = RegExp(r'只(?:要|想|用)?(?:帮我|替我)?(?:回复|答复|参加|答应)|(?:不用?|别|不要|先不)(?:急着)?(?:入会|进会|进去|加入|打开)');
final _wEnter = RegExp(r'[入进]会|进去|加入|打开|进入');

const String kWayUnknown = '没听懂要改什么。可以说「只回复参加」「参加并入会」「回复不参加」。';
const String kWayNotDing = '这场会不是钉钉里的日程，不能替你回复。可以直接按「入会」。';
const String kWayAccepted = '已经回复过「参加」了，直接按「入会」就行。';
const String kWayNoLink = '这场会没有入会链接，只是提醒你一声，没有可改的。';
const String kWayGone = '这场会已经取消或者改期了，看日程里最新的。';
const String kWayDone = '这场会刚才在手机上办过了。';

/// 改好以后说的那句。
String waySay(Way w, String app) => switch (w) {
  Way.open => '改好了，按左键只打开$app，不回复。',
  Way.both => '改好了，按左键先回复「参加」，再打开$app。',
  Way.accept => '改好了，按左键只回复「参加」，不打开$app。',
  Way.decline => '改好了，按左键就回复「不参加」。',
};

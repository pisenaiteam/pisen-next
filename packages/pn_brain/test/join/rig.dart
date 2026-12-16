/// 入会测试用的一部手机：日程和入会是真模块，别的是假的。
library;

import 'dart:async';
import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/join/join.dart';
import 'package:pn_brain/src/join/join_text.dart';
import 'package:pn_brain/src/plan/plan.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

const dingLink = 'https://meeting.dingtalk.com/j/abc';
const kName = '产品评审';

DateTime at(int d, int h, [int m = 0, int s = 0]) => DateTime(2026, 11, d, h, m, s);

/// 默认是今天 14:30 的「产品评审」，钉钉的，有入会链接。
CalEvent meet({
  String id = 'd1',
  String title = kName,
  DateTime? start,
  int min = 60,
  String source = 'dingtalk',
  String place = '',
  String who = '李娜',
  int people = 6,
  String? url = dingLink,
  Reply reply = Reply.none,
  bool cancelled = false,
}) {
  final s = start ?? at(26, 14, 30);
  return CalEvent(
    id: id,
    source: source,
    title: title,
    start: s,
    end: s.add(Duration(minutes: min)),
    place: place,
    organizer: who,
    people: people,
    joinUrl: url == null ? null : Uri.parse(url),
    myReply: reply,
    cancelled: cancelled,
  );
}

/// 记得住回复的钉钉日历：回复过的，下次拉回来就是那个样子。
class LiveCalendar extends FakeCalendar {
  LiveCalendar(super.events);

  /// 回复到了钉钉那边，回音却一直不来。
  bool mute = false;

  /// 钉钉过多久才收到回复。
  Duration slow = Duration.zero;
  @override
  Future<void> reply(String eventId, Reply r) async {
    if (slow > Duration.zero) await Future<void>.delayed(slow);
    await super.reply(eventId, r);
    events = [
      for (final e in events)
        e.id != eventId
            ? e
            : CalEvent(
                id: e.id,
                source: e.source,
                title: e.title,
                start: e.start,
                end: e.end,
                place: e.place,
                organizer: e.organizer,
                people: e.people,
                joinUrl: e.joinUrl,
                myReply: r,
              ),
    ];
    if (mute) await Completer<void>().future;
  }
}

/// 叫去办的一件事，和它抛出来的错。
class Shot {
  Shot(this.act);
  final FakeAct act;
  BrainError? err;
  bool over = false;

  /// 报过的进度，写成一行字：状态、第几步、标题。
  List<String> get said => [
    for (final (i, p) in act.puts.indexed) '${p.st.wire} ${act.steps[i].step ?? '-'} ${p.title}',
  ];
}

/// [again] = 同一部手机把 App 杀掉重开。
class Rig {
  Rig(
    this.t, {
    List<CalEvent>? ding,
    List<CalEvent>? phone = const [],
    Rig? again,
    DateTime? now,
    bool roster = false,
    FakeActs? acts,
  }) {
    w = FakeWorld(at: now ?? again?.w.now() ?? at(26, 14), real: {'agenda', if (acts != null) 'acts'});
    this.acts = acts ?? w.acts;
    if (acts != null) w.k.acts = acts;
    if (again != null) {
      w.store.files.addAll(again.w.store.files);
      w.hub
        ..calendar = again.w.hub.calendar
        ..meeting = again.w.hub.meeting;
      w.host.phoneEvents = again.w.host.phoneEvents;
      w.host.front = again.w.host.front;
      w.bus.settings.value = again.w.bus.settings.value;
    } else {
      w.hub.calendar = LiveCalendar(ding ?? const []);
      if (roster) w.hub.meeting = FakeMeeting();
      w.host.phoneEvents = phone;
    }
    cal = w.hub.calendar! as FakeCalendar;
    w.k.agenda = plan = PlanModule(w.k);
    join = JoinModule(w.k);
  }

  final FakeAsync t;
  late final FakeWorld w;
  late final FakeCalendar cal;
  late final PlanModule plan;
  late final JoinModule join;
  late final FakeActs acts;
  int _n = 0;

  FakeMeeting get roster => w.hub.meeting! as FakeMeeting;

  void start() {
    plan.start();
    join.start();
    pass(1500);
  }

  void pass(int ms) => t.elapse(Duration(milliseconds: ms));

  /// 快进到今天几点几分。
  void to(int h, int m, [int s = 0]) => t.elapse(at(26, h, m, s).difference(w.now()));

  /// 日程换成这些，并马上拉一次。
  void change(List<CalEvent> ding) {
    cal.events = ding;
    plan.refresh(force: true);
    pass(20000);
  }

  void set({bool? pushJoin, int? before}) {
    w.bus.settings.value = ClipSettings(pushJoin: pushJoin, joinBeforeMin: before);
    pass(100);
  }

  DayEvent? day([String title = kName]) => plan.events.value.where((d) => d.raw.title == title).firstOrNull;
  String id([String title = kName]) => day(title)!.id;
  String cid([String title = kName]) => joinCardId(id(title));

  /// 背夹那边的卡、「今天」的卡、日程上那句话。
  PushCard? card([String title = kName]) => w.cards.cards[cid(title)];
  TodayCard? today([String title = kName]) => w.today.cards[cid(title)];
  String hint([String title = kName]) => day(title)!.hint;

  /// 「今天」的卡写成一行字。
  String page([String title = kName]) {
    final c = today(title);
    return c == null ? '没有' : '${c.title}｜${c.actions.map((a) => a.label).join('、')}';
  }

  Map<String, dynamic>? get disk => w.store.files['join.json'] == null
      ? null
      : jsonDecode(utf8.decode(w.store.files['join.json']!)) as Map<String, dynamic>;
  Map<String, dynamic>? seat([String title = kName]) => seatOf(id(title));
  Map<String, dynamic>? seatOf(String id) =>
      (disk?['seats'] as Map<String, dynamic>?)?[id] as Map<String, dynamic>?;

  List<String> get opened => [for (final o in acts.opened) '${o.uri}'];
  List<(String, Reply)> get replies => cal.replies;
  List<({String text, String head, ClipButton? link})> get said => w.talk.said;

  /// 「一键入会」那条链的埋点，没给的写「-」。回复「参加」是日程那边的另一条。
  List<String> get trace => [
    for (final x in w.trace.steps)
      if (x.step.startsWith('join.'))
        if (x.step != 'join.reply')
          '${x.step} ${x.ok ? 'ok' : 'x'} a=${x.a ?? '-'} b=${x.b ?? '-'} ${x.s ?? '-'}',
  ];

  /// 背夹上按了这张卡去办（act_do）。[late] = 按下去过了几秒才传到。
  Shot press({
    ERun? run,
    String title = kName,
    List<String>? chips,
    bool confirmed = true,
    int late = 0,
    bool card = true,
    int ms = 300,
  }) {
    final c = this.card(title);
    return fire(
      run ?? c!.yesRun!,
      cardId: card ? cid(title) : null,
      ref: card ? id(title) : null,
      arg: card ? null : id(title),
      chips: chips ?? [...?c?.chips?.where((x) => x.sel ?? false).map((x) => x.key)],
      confirmed: confirmed,
      sentAt: toSec(w.now()) - late,
      ms: ms,
    );
  }

  Shot fire(
    ERun run, {
    String? cardId,
    String? ref,
    String? arg,
    List<String>? chips,
    bool confirmed = false,
    int? sentAt,
    int ms = 300,
  }) {
    final s = Shot(
      FakeAct(
        PushActDo(
          actId: 'ac-c${++_n}',
          run: run,
          cardId: cardId,
          ref: ref,
          arg: arg,
          chips: chips,
          confirmed: confirmed,
          at: sentAt ?? toSec(w.now()),
        ),
      ),
    );
    acts.fns[run]!(s.act).then<void>(
      (_) => s.over = true,
      onError: (Object e) {
        s
          ..over = true
          ..err = e as BrainError;
      },
    );
    pass(ms);
    return s;
  }

  /// 卡上按了一下（card_ack）。返回主人有没有收好。
  bool key(ECardKey k, {String title = kName, DateTime? when}) {
    final c = card(title)!;
    var ok = false;
    join
        .onKey(
          c,
          PushCardAck(
            id: c.id,
            rev: c.rev,
            key: k,
            at: when == null ? toSec(w.now()) : toSec(when),
            via: EVia.key,
          ),
        )
        .then<void>((_) => ok = true, onError: (Object _) {});
    pass(100);
    return ok;
  }

  /// 点了小标签，或者对着卡说了一句。
  CardEdit edit({String? chip, String? words, String title = kName}) {
    final c = card(title)!;
    late CardEdit out;
    join.onEdit(c, chip: chip, words: words).then((r) {
      out = r;
      if (r.card != null) w.cards.cards[c.id] = r.card!;
    });
    pass(100);
    return out;
  }

  /// 在「今天」的卡上点一颗按钮，返回抛出来的错。
  BrainError? tap(String key, {String title = kName, int ms = 300}) {
    BrainError? out;
    w.today
        .tap(cid(title), key)
        .then<void>(
          (_) {},
          onError: (Object e) {
            out = e as BrainError;
          },
        );
    pass(ms);
    return out;
  }
}

void run(String name, void Function(FakeAsync t) body) => test(name, () => fakeAsync(body));

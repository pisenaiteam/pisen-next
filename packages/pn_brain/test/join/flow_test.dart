/// 日程、入会、推送卡、办事四个真模块接在一起，对着同一台假背夹。
/// 只看「发了什么」会漏掉「背夹应答收下却不显示」「两边各收一次」这一类错，所以都对着背夹上最后剩什么来核对。
library;

import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/act/act.dart';
import 'package:pn_brain/src/cards/cards.dart';
import 'package:pn_brain/src/join/join.dart';
import 'package:pn_brain/src/join/join_text.dart';
import 'package:pn_brain/src/plan/plan.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import '../act/act_rig.dart' show SimActs;
import '../cards/sim_clip.dart';
import 'rig.dart' show LiveCalendar, at, dingLink, kName, meet, run;

/// [old] = App 被杀后重新打开：存盘还在，背夹没变，重新连。
class Flow {
  Flow(this.t, {Flow? old, List<CalEvent> ding = const [], bool roster = false}) {
    w = FakeWorld(at: old?.w.now() ?? at(26, 14), real: {'agenda', 'acts', 'cards', 'today'});
    if (old != null) {
      w.store.files.addAll(old.w.store.files);
      w.hub
        ..calendar = old.w.hub.calendar
        ..meeting = old.w.hub.meeting;
      w.host.front = old.w.host.front;
      mine.addAll(old.mine);
      _n = old._n;
    } else {
      w.hub.calendar = LiveCalendar(ding);
      if (roster) w.hub.meeting = FakeMeeting();
    }
    cal = w.hub.calendar! as LiveCalendar;
    clip = SimClip(w, from: old?.clip);
    acts = SimActs(w.bus)..then = _result;
    cards = CardsModule(w.k);
    plan = PlanModule(w.k);
    join = JoinModule(w.k);
    final act = ActModule(w.k);
    w.k
      ..agenda = plan
      ..cards = cards
      ..today = cards.today
      ..acts = act;
    for (final BrainModule m in [plan, cards, act, join]) {
      m.start();
    }
    pass(1500);
  }

  final FakeAsync t;
  late final FakeWorld w;
  late final LiveCalendar cal;
  late final SimClip clip;
  late final SimActs acts;
  late final CardsModule cards;
  late final PlanModule plan;
  late final JoinModule join;

  /// 在背夹上按出来的动作编号。
  final mine = <String>{};
  int _n = 0;

  void pass(int ms) => t.elapse(Duration(milliseconds: ms));
  void to(int h, int m, [int s = 0]) => t.elapse(at(26, h, m, s).difference(w.now()));
  void up() {
    w.bus.up().then((_) => clip.flush());
    pass(1500);
  }

  void change(List<CalEvent> ding) {
    cal.events = ding;
    plan.refresh(force: true);
    pass(20000);
  }

  /// 有结果了，背夹怎么动那张卡（pn_act.c 的 to_card、on_act_put）：办好了就收，没办成就让它摆着。
  void _result(ActPutReq p) {
    final good = const {EActSt.handedOff, EActSt.submitted, EActSt.success}.contains(p.st);
    if (good && clip.slots.containsKey(p.cardId)) clip.press(p.cardId!, ECardKey.yes);
  }

  String id([String title = kName]) => plan.events.value.singleWhere((d) => d.raw.title == title).id;
  String cid([String title = kName]) => joinCardId(id(title));
  PushCard? card([String title = kName]) => clip.slots[cid(title)];

  String _do(ERun run, {String? card, String? ref, List<String>? chips, int late = 0, String? id}) {
    final act = id ?? 'ac-c${++_n}';
    mine.add(act);
    w.bus.push(
      PushActDo(
        actId: act,
        run: run,
        cardId: card,
        ref: ref,
        chips: chips,
        confirmed: true,
        at: toSec(w.now()) - late,
      ),
    );
    return act;
  }

  /// 卡上按左键：先请手机办，再把卡收进「已处理」（pn_card.c 的 do_yes）。
  String yes({String title = kName, int late = 0}) {
    final c = card(title)!;
    final act = _do(
      c.yesRun!,
      card: c.id,
      ref: c.ref,
      chips: c.chips == null
          ? null
          : [
              for (final h in c.chips!)
                if (h.sel ?? false) h.key,
            ],
      late: late,
    );
    clip.press(c.id, ECardKey.yes);
    pass(300);
    return act;
  }

  /// 日程那一行按「入会」：等着的那张卡也一起带上（pn_act.c 的 pn_act_do）。
  String row([String title = kName]) {
    final act = _do(ERun.dingJoin, card: card(title)?.id, ref: id(title));
    pass(300);
    return act;
  }

  List<String> get opened => [for (final u in w.host.opened) '$u'];
  List<CardDelReq> get dels => w.bus.sent<CardDelReq>().toList();
  TodayCard? today([String title = kName]) =>
      cards.today.cards.value.where((c) => c.id == cid(title)).firstOrNull;
  String page([String title = kName]) {
    final c = today(title);
    return c == null ? '没有' : '${c.title}｜${c.actions.map((a) => a.label).join('、')}';
  }

  String hint([String title = kName]) => plan.byId(id(title))!.hint;
  Map<String, dynamic> get seat =>
      ((jsonDecode(utf8.decode(w.store.files['join.json']!)) as Map<String, dynamic>)['seats']
              as Map<String, dynamic>)[id()]
          as Map<String, dynamic>;
  List<String> get chain => [
    for (final s in w.trace.steps)
      if (s.step.startsWith('join.')) '${s.step}${s.ok ? '' : ' 失败'}',
  ];
}

void main() {
  run('到点弹卡，按入会：先已打开，进去了再已入会；背夹收一次卡，手机不再去撤（JOIN-01）', (t) {
    final f = Flow(t, ding: [meet()], roster: true)..up();
    expect([f.card()!.yes, f.clip.live], ['入会', isEmpty]);
    f.to(14, 25);
    expect(f.clip.live, [f.cid()]);
    final act = f.yes();
    expect(f.acts.sts(act).last, EActSt.handedOff);
    expect(f.opened, [dingLink]);
    expect(f.card(), isNull);
    (f.w.hub.meeting! as FakeMeeting).inIt = true;
    f.pass(10500);
    expect(f.acts.last(act)!.title, '已入会 · 产品评审');
    expect((f.page(), f.hint()), ('已入会 · 产品评审｜', '已入会'));
    f.to(14, 45);
    expect([f.card(), f.dels, f.cal.replies, f.opened.length], [isNull, isEmpty, isEmpty, 1]);
    expect(f.w.talk.said, hasLength(1), reason: '对话里只留一句');
    expect(f.chain, ['join.recv', 'join.open', 'join.put', 'join.in', 'join.put']);
  });

  run('点「只回复」：背夹上换一版，按下去只回复一次（JOIN-04）', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    f.clip.press(f.cid(), ECardKey.chip, chip: kChipAcceptOnly);
    f.pass(300);
    expect((f.card()!.yes, f.card()!.yesRun, f.card()!.chips!.single.sel), ('回复参加', ERun.dingAccept, true));
    final act = f.yes();
    f.pass(500);
    expect(f.acts.last(act)!.title, '已回复「参加」');
    expect(f.cal.replies, [('d1', Reply.accepted)]);
    expect(f.opened, isEmpty);
    f.to(14, 45);
    expect([f.card(), f.dels], [isNull, isEmpty]);
  });

  run('对着卡说「参加并入会」：背夹上换成那颗钮，按下去先回复再打开', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    CardEdit? e;
    f.cards.edit(f.cid(), '参加并入会').then((v) => e = v);
    f.pass(300);
    expect(e!.text, startsWith('改好了'));
    expect(f.card()!.yes, '参加并入会');
    final act = f.yes();
    f.pass(500);
    expect((f.acts.last(act)!.st, f.cal.replies.length, f.opened.length), (EActSt.handedOff, 1, 1));
  });

  run('在手机上点了入会：背夹那张收掉，再也不推（CARD-12）', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    f.cards.today.run(f.cid(), 'join');
    f.pass(1500);
    expect(
      [f.opened, f.card()],
      [
        [dingLink],
        isNull,
      ],
    );
    expect(f.clip.done[f.cid()]!.key, ECardKey.yes);
    f.to(14, 39);
    expect(f.card(), isNull);
    expect(f.page(), '已在钉钉打开 · 产品评审｜再打开一次');
  });

  run('在手机上点「只回复」：回复完日程先变，背夹那张不跟着换一版，直接收掉', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    final n = f.w.bus.sent<CardPutReq>().length;
    f.cards.today.run(f.cid(), 'accept');
    f.pass(1500);
    expect(f.cal.replies, [('d1', Reply.accepted)]);
    expect(f.page(), '已回复「参加」 · 产品评审｜入会');
    expect([f.card(), f.w.bus.sent<CardPutReq>().length], [isNull, n]);
    expect(f.dels.single.why, kDoneOnPhone);
  });

  run('在手机上点了不加入：背夹那张也收', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    f.cards.today.run(f.cid(), 'no');
    f.pass(1500);
    expect([f.card(), f.page(), f.hint()], [isNull, '没有', '不加入 · 会还在日历里']);
    f.to(14, 39);
    expect(f.card(), isNull);
  });

  run('一早从日程里打开过：背夹顺手把卡收了，到点照样再弹一次', (t) {
    final f = Flow(t, ding: [meet(start: at(26, 16))])..up();
    final act = f.row();
    expect([f.acts.last(act)!.st, f.card()], [EActSt.handedOff, isNull]);
    f.pass(5000);
    expect(f.card(), isNotNull, reason: '又放回去等着');
    expect(f.clip.live, isEmpty);
    f.to(15, 55, 1);
    expect(f.clip.live, [f.cid()]);
    expect((f.page(), f.card()!.yes), ('该入会了 · 产品评审｜入会、只回复「参加」、不加入', '入会'));
    expect(fromSec(f.card()!.tl!.first.at), at(26, 15, 55, 1));
    f.yes();
    expect(f.opened, hasLength(2));
    f.to(16, 20);
    expect(f.card(), isNull);
  });

  run('一早打开过，App 马上又没了：重开以后到点照样再弹', (t) {
    final f = Flow(t, ding: [meet(start: at(26, 16))])..up();
    f.row();
    final g = Flow(t, old: f)..up();
    g.pass(5000);
    g.to(15, 55, 1);
    expect(g.clip.live, [g.cid()]);
  });

  run('一早在手机上又点开一次：背夹那张还没到点，不收，到点照样弹', (t) {
    final f = Flow(t, ding: [meet(start: at(26, 16))])..up();
    f.row();
    f.pass(5000);
    f.cards.today.run(f.cid(), 'join');
    f.pass(1500);
    expect((f.opened.length, f.dels.length), (2, 0));
    f.to(15, 55, 1);
    expect(f.clip.live, [f.cid()]);
  });

  run('开会前几分钟从日程里按，手机锁着：等他点通知，到点不再弹一遍', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.w.host.front = false;
    f.to(14, 20);
    final act = f.row();
    expect(f.acts.last(act)!.st, EActSt.needPhone);
    expect(f.card(), isNotNull, reason: '没办成的，背夹让卡摆着');
    f.pass(4000);
    expect(f.card(), isNull);
    expect(f.dels.single.why, kDoneOnPhone);
    f.to(14, 26);
    expect(f.clip.live, isEmpty);
    expect(f.w.host.notes.single.title, '点一下进会');
  });

  run('同一个动作来五次，App 重启后再来一次：只打开一次（SEC-04）', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    for (var i = 0; i < 5; i++) {
      f._do(ERun.dingJoin, card: f.cid(), ref: f.id(), id: 'ac-same');
      f.pass(200);
    }
    expect(f.opened, hasLength(1));
    final g = Flow(t, old: f)..up();
    g._do(ERun.dingJoin, card: g.cid(), ref: g.id(), id: 'ac-same');
    g.pass(1000);
    expect(g.opened, isEmpty);
    expect(g.acts.last('ac-same')!.st, EActSt.handedOff, reason: '把上次的结果再报一次');
  });

  run('App 被停住，一分钟后才收到：不打开，背夹上写清楚（JOIN-06）', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 27);
    final act = f.yes(late: 60);
    expect([f.acts.last(act)!.st, f.opened], [EActSt.failed, isEmpty]);
    expect(f.acts.last(act)!.text, startsWith('按下去过了好一会儿，手机才收到，就没替你办'));
    f.row();
    expect(f.opened, hasLength(1), reason: '再按一次就办');
  });

  run('回复「参加」刚发出去 App 就没了：重开后查到已经回复，不重发；会照样进得去', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    f.clip.press(f.cid(), ECardKey.chip, chip: kChipAcceptOnly);
    f.pass(300);
    f.cal.mute = true;
    final act = f.yes();
    expect(f.acts.last(act)!.st, EActSt.running);
    final g = Flow(t, old: f)..up();
    g.pass(10000);
    expect((g.acts.last(act)!.st, g.acts.last(act)!.title), (EActSt.success, '已回复「参加」'));
    expect(g.page(), '该入会了 · 产品评审｜入会、不加入');
    expect(g.card(), isNull, reason: '背夹上那张他已经按过了');
    g.row();
    expect(g.opened, [dingLink]);
    g.pass(120000);
    expect(g.cal.replies, hasLength(1));
  });

  run('说了不加入：当天改时间也不再弹，挪到明天再弹一次（JOIN-05、CARD-11）', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    f.clip.press(f.cid(), ECardKey.no);
    f.pass(300);
    expect(f.hint(), '不加入 · 会还在日历里');
    f.change([meet(start: at(26, 17))]);
    f.to(16, 56);
    expect(f.card(), isNull);
    f.change([meet(start: at(27, 10))]);
    expect(fromSec(f.card()!.showAt), at(27, 9, 55));
    f.change([meet(start: at(27, 10), cancelled: true)]);
    expect(f.card(), isNull, reason: '取消了就撤');
  });

  run('进过会以后挪到下午：背夹上又有一张新的', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    f.yes();
    f.change([meet(start: at(26, 17))]);
    expect(fromSec(f.card()!.showAt), at(26, 16, 55));
  });

  run('零点刚过就开的会：昨晚就在叫他，过了零点「今天」的卡还在', (t) {
    final f = Flow(t, ding: [meet(start: at(27, 0, 3))])..up();
    f.to(23, 59);
    expect(f.clip.live, [f.cid()]);
    expect(f.today()!.lines.first, '明天 00:03 · 李娜发起 · 6 人');
    t.elapse(const Duration(minutes: 2));
    expect((f.page(), f.today()!.lines.first), ('该入会了 · 产品评审｜入会、只回复「参加」、不加入', '00:03 · 李娜发起 · 6 人'));
    f.yes();
    expect(f.opened, hasLength(1));
    expect(f.page(), '已在钉钉打开 · 产品评审｜再打开一次');
  });

  run('断线时过点：背夹自己放进错过的，连上以后不来回折腾', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.w.bus.down();
    f.to(14, 50);
    expect(f.page(), '没来得及处理 · 产品评审｜');
    f.up();
    expect(
      [f.dels, f.clip.slots.keys],
      [
        isEmpty,
        [f.cid()],
      ],
      reason: '留在「错过的」里',
    );
  });

  run('断线时按了不加入：连上以后才知道，照样记下', (t) {
    final f = Flow(t, ding: [meet()])..up();
    f.to(14, 26);
    f.w.bus.down();
    f.clip.press(f.cid(), ECardKey.no);
    f.pass(60000);
    expect(f.page(), startsWith('该入会了'));
    f.up();
    f.pass(4000);
    expect([f.page(), f.card(), f.seat['at']], ['没有', isNull, 'no']);
  });

  run('App 重启、钉钉又拉不到：照上次存的日程，背夹上的卡不动', (t) {
    final f = Flow(t, ding: [meet()])..up();
    final c = f.card()!;
    f.cal.fail = const ServiceException(ServiceId.dingtalk, ServiceErr.offline, '没网');
    final g = Flow(t, old: f)..up();
    g.pass(10000);
    expect([g.card()?.toJson(), g.dels], [c.toJson(), isEmpty]);
  });

  run('没有链接的会：到点提醒，按「知道了」就完（JOIN-07）', (t) {
    final f = Flow(t, ding: [meet(url: null)])..up();
    f.to(14, 25);
    expect(
      [f.clip.live, f.card()!.yes, f.card()!.yesRun],
      [
        [f.cid()],
        '知道了',
        null,
      ],
    );
    f.clip.press(f.cid(), ECardKey.yes);
    f.pass(300);
    expect((f.page(), f.seat['at']), ('没有', 'seen'));
    expect(f.w.bus.sent<ActPutReq>(), isEmpty);
    f.to(14, 45);
    expect([f.card(), f.page()], [isNull, '没有']);
  });
}

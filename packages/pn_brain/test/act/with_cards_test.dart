/// 推送卡和办事两个真模块接在一起，对着同一台假背夹。
/// `card_ack(yes)` 只说明拍了板，去办的是随后的 `act_do`；两条谁先到、到几遍，结果都要一样（docs/08 第 4 节）。
library;

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/act/act.dart';
import 'package:pn_brain/src/cards/cards.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import '../cards/sim_clip.dart';
import 'act_rig.dart' show SimActs, actTest, t0;

final PushCard _meet = PushCard(
  id: 'cj-1',
  kind: ECardKind.join,
  pri: 0,
  showAt: toSec(t0),
  expireAt: toSec(t0) + 900,
  pill: '会议开始了',
  title: '产品评审',
  yes: '加入会议',
  no: '不加入',
  yesRun: ERun.dingJoin,
  noRun: ERun.dingDecline,
  ref: 'ev-1',
  rev: 0,
);

class _Owner implements CardOwner {
  final keys = <ECardKey>[];
  @override
  Future<void> onKey(PushCard c, PushCardAck a) async => keys.add(a.key);
  @override
  Future<CardEdit> onEdit(PushCard c, {String? chip, String? words}) async => CardEdit(c, '');
}

class _Both {
  _Both(this.t, {_Both? old}) {
    w = FakeWorld(at: old?.w.now() ?? t0, real: {'acts', 'cards', 'today'});
    if (old != null) w.store.files.addAll(old.w.store.files);
    clip = SimClip(w, from: old?.clip);
    acts = SimActs(w.bus)
      ..then = (p) {
        // 不是背夹上按的、办成了、带着卡号：背夹自己把那张卡收进「已处理」，并回一条 card_ack（pn_act.c 的 on_act_put）。
        final good = const {EActSt.handedOff, EActSt.submitted, EActSt.success}.contains(p.st);
        if (!pressed.contains(p.actId) && good && clip.slots.containsKey(p.cardId)) {
          clip.press(p.cardId!, ECardKey.yes);
        }
      };
    cards = CardsModule(w.k);
    act = ActModule(w.k);
    w.k
      ..cards = cards
      ..today = cards.today
      ..acts = act;
    cards.own(ECardKind.join, owner);
    act.on(ERun.dingJoin, (a) async {
      joined++;
      if (hang) return Future<void>.delayed(const Duration(seconds: 30));
      await a.put(EActSt.handedOff, title: '已在手机上打开');
    });
    cards.start();
    act.start();
    settle();
  }
  final FakeAsync t;
  late final FakeWorld w;
  late final SimClip clip;
  late final SimActs acts;
  late final CardsModule cards;
  late final ActModule act;
  final owner = _Owner();

  /// 在背夹上按出来的动作编号。
  final pressed = <String>{};
  int joined = 0;
  bool hang = false;

  void settle() => t.elapse(const Duration(milliseconds: 20));
  void up() {
    w.bus.up().then((_) => clip.flush());
    settle();
  }

  void doIt({String id = 'ac-1'}) {
    pressed.add(id);
    w.bus.push(
      PushActDo(
        actId: id,
        run: ERun.dingJoin,
        cardId: 'cj-1',
        ref: 'ev-1',
        confirmed: true,
        at: toSec(w.now()),
      ),
    );
    settle();
  }

  List<String> get chain => [
    for (final s in w.trace.steps)
      if (s.s == 'cj-1') '${s.step}${s.ok ? '' : ' 失败'}',
  ];
}

void main() {
  for (final first in ['拍板先到', '去办先到']) {
    actTest('背夹上按「加入会议」，$first，各重复一遍：只办一次，卡不用手机去收', (t) {
      final r = _Both(t)..up();
      r.cards.put(_meet);
      r.settle();
      expect(r.clip.live, ['cj-1']);

      PushCardAck? ack;
      void yes() {
        if (ack case final a?) {
          r.w.bus.push(a);
        } else {
          r.clip.press('cj-1', ECardKey.yes).then((a) => ack = a);
        }
        r.settle();
      }

      for (var i = 0; i < 2; i++) {
        first == '拍板先到' ? yes() : r.doIt();
        first == '拍板先到' ? r.doIt() : yes();
      }
      expect(r.joined, 1);
      expect(r.owner.keys, [ECardKey.yes]);
      expect(r.acts.sts('ac-1').first, EActSt.accepted);
      expect(r.acts.last('ac-1')!.st, EActSt.handedOff);
      expect(r.w.bus.sent<CardDelReq>(), isEmpty);
      expect(r.cards.get('cj-1'), isNull);
      // 从做卡到办完，埋点用同一个编号串得起来，每步一次。
      expect(
        r.chain,
        unorderedEquals([TraceName.cardMake, TraceName.cardPut, TraceName.cardYes, TraceName.cardDone]),
      );

      // 主人下次同步又送来同一张，不再推。
      r.cards.put(_meet);
      r.settle();
      expect((r.clip.slots.length, r.w.bus.sent<CardPutReq>().length), (0, 1));
    });
  }

  actTest('在手机上点「加入会议」：背夹上那张收走，算办过了；没连着的，连上就收', (t) {
    final r = _Both(t)..up();
    r.cards.put(_meet);
    r.settle();
    r.act.run(ERun.dingJoin, cardId: 'cj-1', ref: 'ev-1');
    r.settle();
    expect(r.clip.slots, isEmpty);
    expect(r.clip.done['cj-1']!.key, ECardKey.yes);
    expect(r.w.bus.sent<CardDelReq>().single.why, kDoneOnPhone);
    expect(r.joined, 1);

    final b = _Both(t)..up();
    b.cards.put(_meet);
    b.settle();
    b.w.bus.down();
    b.settle();
    b.act.run(ERun.dingJoin, cardId: 'cj-1', ref: 'ev-1');
    b.settle();
    expect(b.clip.live, ['cj-1']);
    b.up();
    expect(b.clip.slots, isEmpty);
    expect(b.acts.got.single.st, EActSt.handedOff);
    // 主人照旧同步同一张，不再推。
    b.cards.put(_meet);
    b.settle();
    expect(b.clip.slots, isEmpty);
  });

  actTest('手机上办成了，撤卡的那条慢了一步：背夹先自己收了卡、报了「办」，两边照样对得上', (t) {
    final r = _Both(t)..up();
    r.cards.put(_meet);
    r.settle();
    // 背夹说忙，撤卡要等 5 秒再发；结果这条先到。
    r.w.bus.on_<CardDelReq>((_) => throw const BrainError('忙', code: ClipErr.busy));
    r.act.run(ERun.dingJoin, cardId: 'cj-1', ref: 'ev-1');
    r.settle();
    expect(r.clip.done['cj-1']!.key, ECardKey.yes);
    // 和先收到撤卡时一样：就是在手机上办的，不用再告诉主人。
    expect(r.owner.keys, isEmpty);
    expect(r.joined, 1);
    final tries = r.w.bus.sent<CardDelReq>().length;
    t.elapse(const Duration(minutes: 2));
    expect(r.w.bus.sent<CardDelReq>().length, tries);
    expect(r.cards.get('cj-1'), isNull);
    r.cards.put(_meet);
    r.settle();
    expect(r.w.bus.sent<CardPutReq>(), hasLength(1));
  });

  actTest('手机上点了、还没办完 App 就被杀了：卡还在，再按一次照样能办', (t) {
    final a = _Both(t)..hang = true;
    a.up();
    a.cards.put(_meet);
    a.settle();
    a.act.run(ERun.dingJoin, cardId: 'cj-1', ref: 'ev-1');
    a.settle();
    expect(a.joined, 1);
    final b = _Both(t, old: a)..up();
    expect(b.clip.live, ['cj-1']);
    expect(b.joined, 0);
    b.clip.press('cj-1', ECardKey.yes);
    b.doIt(id: 'ac-2');
    expect((b.joined, b.acts.last('ac-2')!.st), (1, EActSt.handedOff));
  });
}

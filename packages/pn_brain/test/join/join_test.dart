import 'dart:async';
import 'dart:convert';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/join/join_text.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  group('到点叫他', () {
    run('一拉到日程就把卡提前送到背夹，到点才在「今天」露面', (t) {
      final r = Rig(t, ding: [meet()])..start();
      final c = r.card()!;
      expect((c.kind, c.pri, c.ref), (ECardKind.join, 0, r.id()));
      expect((fromSec(c.showAt), fromSec(c.expireAt)), (at(26, 14, 25), at(26, 14, 40)));
      expect((c.yes, c.yesRun, c.no), ('入会', ERun.dingJoin, '不加入'));
      expect(r.hint(), '14:25 提醒你入会');
      expect(r.today(), isNull, reason: '还没到点');
      expect(r.seat(), {
        'start': toSec(at(26, 14, 30)),
        'way': 'open',
        'at': 'wait',
        'till': toSec(at(26, 14, 40)),
      });

      r.to(14, 24, 59);
      expect(r.today(), isNull);
      r.to(14, 25);
      expect(r.page(), '该入会了 · 产品评审｜入会、只回复「参加」、不加入');
      r.to(14, 30);
      expect(r.hint(), '', reason: '已经开会了，「几点提醒你」不用再写');
      expect(r.w.cards.deleted, isEmpty);
      expect([r.opened, r.replies], [isEmpty, isEmpty], reason: '没按就什么都不办');
    });

    run('一直没理：过点了「今天」写没来得及处理，背夹上那张不去撤（它自己放进错过的）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 39, 59);
      expect(r.page(), startsWith('该入会了'));
      r.to(14, 40);
      expect(r.page(), '没来得及处理 · 产品评审｜');
      expect(r.w.cards.deleted, isEmpty);
      expect(r.seat(), containsPair('at', 'missed'));
      r.to(14, 50);
      expect(r.w.cards.puts, greaterThan(0));
      expect(fromSec(r.card()!.expireAt), at(26, 14, 40), reason: '没有又给一张新的');
    });

    run('今天、明天、后天的都提前给；三天以外的先不给，到时候再给', (t) {
      final r = Rig(
        t,
        ding: [
          meet(id: 'a', title: '今天的会', start: at(26, 18)),
          meet(id: 'b', title: '周末前的会', start: at(29, 9)),
          meet(id: 'c', title: '下周的会', start: at(30, 9)),
        ],
      )..start();
      expect([r.card('今天的会'), r.card('周末前的会')], everyElement(isNotNull));
      expect(r.card('下周的会'), isNull);
      expect(r.hint('下周的会'), '08:55 提醒你入会', reason: '日程上照样写明到时候会叫他');
      expect((r.disk!['seats'] as Map).keys, isNot(contains(r.id('下周的会'))));
      t.elapse(const Duration(hours: 19));
      expect(r.card('下周的会'), isNotNull);
    });

    run('设置：关掉就撤回来，开回来又有；提前几分钟跟着改（CARD-01）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.set(pushJoin: false);
      expect(r.w.cards.deleted, [(r.cid(), '')]);
      expect((r.card(), r.hint()), (null, ''));
      r.to(14, 26);
      expect(r.today(), isNull);
      r.set(pushJoin: true, before: 10);
      expect(fromSec(r.card()!.showAt), at(26, 14, 20));
      expect(r.page(), startsWith('该入会了'));
      r.set(before: 0);
      expect(fromSec(r.card()!.showAt), at(26, 14, 30));
      expect(r.today(), isNull, reason: '改成开会时才叫，现在还早');
      expect(r.hint(), '14:30 提醒你入会');
      r.set(before: 99999);
      expect(fromSec(r.card()!.showAt), at(26, 13, 30), reason: '存坏的数不照办');
    });

    run('没回复过、待定的照样叫；取消的、回复了不参加的、全天的不叫', (t) {
      final r = Rig(
        t,
        ding: [
          meet(id: 'a', title: '待定的会', reply: Reply.tentative),
          meet(id: 'b', title: '取消的会', cancelled: true),
          meet(id: 'c', title: '不去的会', reply: Reply.declined),
        ],
      )..start();
      expect(r.w.cards.cards.keys, [r.cid('待定的会')]);
      expect(r.hint('取消的会'), '已取消，不再提醒');
      expect(r.hint('不去的会'), '你回复了不参加，不再提醒');
    });

    run('没有链接的会只提醒一声，按「知道了」就收；取快递这种不响（JOIN-07）', (t) {
      final r = Rig(
        t,
        phone: [
          meet(id: 'p1', title: '供应商碰头会', source: 'phone', url: null, who: '', people: 0),
          meet(id: 'p2', title: '取快递', source: 'phone', url: null, who: '', people: 0),
        ],
      )..start();
      final c = r.card('供应商碰头会')!;
      expect((c.yes, c.no, c.yesRun, c.chips), ('知道了', null, null, null));
      expect(r.w.cards.cards, hasLength(1));
      expect(r.hint('供应商碰头会'), '14:25 提醒你开会');
      r.to(14, 26);
      expect(r.page('供应商碰头会'), '该开会了 · 供应商碰头会｜知道了');
      expect(r.key(ECardKey.yes, title: '供应商碰头会'), isTrue);
      expect(r.today('供应商碰头会'), isNull);
      expect(r.seat('供应商碰头会'), containsPair('at', 'seen'));
      r.to(14, 45);
      expect(r.today('供应商碰头会'), isNull, reason: '说过知道了，不算错过');
      expect([r.opened, r.replies, r.acts.runs], everyElement(isEmpty));
    });
  });

  group('按了入会', () {
    run('只打开钉钉，不替他回复；先说已打开（JOIN-01）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final s = r.press();
      expect(s.err, isNull);
      expect(s.said, ['running 0 正在打开手机钉钉…', 'handed_off 1 会议已在钉钉打开']);
      expect(s.act.steps.last.steps, ['打开钉钉', '在钉钉里入会']);
      expect(s.act.puts.last.text, '在手机钉钉里点「加入」就进会了。');
      expect(r.opened, [dingLink]);
      expect(r.replies, isEmpty);
      expect(r.hint(), '已在钉钉打开');
      expect(r.page(), '已在钉钉打开 · 产品评审｜再打开一次');
      expect(r.seat(), {
        'start': toSec(at(26, 14, 30)),
        'way': 'open',
        'at': 'opened',
        'when': toSec(at(26, 14, 26)),
        'till': toSec(at(26, 14, 40)),
        'act': 'ac-c1',
        'on_clip': true,
        'card': r.cid(),
      });
      expect(r.w.cards.deleted, isEmpty, reason: '背夹自己会收，刚按完先别去动它');
      expect(r.said.single, (head: '已在钉钉打开', text: '14:30 产品评审', link: null));
      expect(r.trace, ['join.open ok a=1 b=- ac-c1']);
      r.pass(3000);
      expect(r.seat(), isNot(contains('till')), reason: '过了这一会儿，卡的事也了结了');
    });

    run('说话办的：不往对话里写，语音那边自己会答', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.acts.run(ERun.dingJoin, ref: r.id(), arg: r.id());
      r.pass(300);
      expect([r.opened, r.said], [hasLength(1), isEmpty]);
    });

    run('打开之前已经存了盘：会议软件一起来，这个 App 就可能被停住', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final a = FakeAct(PushActDo(actId: 'ac-x', run: ERun.dingJoin, ref: r.id(), confirmed: true, at: 0));
      String? onDisk;
      final peek = _Peek(a.req, (st) {
        if (st == EActSt.handedOff) onDisk = r.seat()?['at'] as String?;
      });
      r.acts.fns[ERun.dingJoin]!(peek);
      r.pass(300);
      expect(onDisk, 'opened', reason: '报给背夹之前就写下了');
    });

    run('手机锁着：弹通知等他点，背夹写去手机上点一下（JOIN-03）', (t) {
      final r = Rig(t, ding: [meet(title: '裁员名单讨论会')])..start();
      r.to(14, 26);
      r.acts.front = false;
      final s = r.press(title: '裁员名单讨论会');
      expect(s.said.last, 'need_phone 0 去手机上点一下');
      expect(s.act.puts.last.text, '手机上有一条通知，点开就进会。');
      expect(r.acts.opened.single, (uri: Uri.parse(dingLink), title: '点一下进会', text: '14:30 的会，点开就打开钉钉。'));
      expect(r.said.single.head, '去手机上点一下');
      expect(r.hint('裁员名单讨论会'), '手机上点一下通知就能入会');
      expect(r.page('裁员名单讨论会'), '点一下进会 · 裁员名单讨论会｜打开钉钉');
      expect(r.trace, ['join.open ok a=1 b=- ac-c1'], reason: '这条链要走完，不算失败');
      r.to(14, 40);
      expect(r.page('裁员名单讨论会'), '已发到手机 · 裁员名单讨论会｜再打开一次', reason: '开会一阵子了就不催了');
    });

    run('没装钉钉、链接坏了：说清楚，卡还在，能再试', (t) {
      final r = Rig(t, ding: [meet()], acts: _NoApp())..start();
      r.to(14, 26);
      final s = r.press();
      expect(s.err!.text, '手机上没有装钉钉，装好再试。');
      expect(r.said.single, (head: '会议没打开', text: '14:30 产品评审。手机上没有装钉钉，装好再试。', link: null));
      expect(r.hint(), '会议没打开，再按一次「入会」');
      expect(r.page(), '会议没打开 · 产品评审｜再试一次');
      expect(r.today()!.lines.last, '手机上没有装钉钉，装好再试。');
      expect(r.trace, ['join.open x a=1 b=- not_installed']);
      expect(r.card()!.yesRun, ERun.dingJoin);
      expect(r.seat(), containsPair('at', 'failed'));
    });

    run('回复过「参加」的，后来入会没打开：照实说没打开，回复过的那一笔不抹掉', (t) {
      final r = Rig(t, ding: [meet()], acts: _NoApp())..start();
      r.to(14, 26);
      r.tap('accept');
      expect(r.press(run: ERun.dingJoin, chips: const []).err!.text, '手机上没有装钉钉，装好再试。');
      expect(r.said.last.head, '会议没打开');
      expect((r.hint(), r.page()), ('已回复「参加」 · 没入会', '已回复「参加」 · 产品评审｜入会'));
    });

    run('手机没电话号那种别家会议：记成别家', (t) {
      final r = Rig(
        t,
        phone: [meet(id: 'p', source: 'phone', url: 'https://meeting.tencent.com/dm/x', who: '')],
      )..start();
      r.to(14, 26);
      final s = r.press();
      expect(s.said.last, 'handed_off 1 会议已在腾讯会议打开');
      expect(r.card(), isNotNull);
      expect(r.hint(), '已在腾讯会议打开');
      expect(r.trace, ['join.open ok a=2 b=- ac-c1']);
    });

    run('手机刚醒、过了好一会儿才收到：不打开，也不回复（JOIN-06）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final s = r.press(late: 60);
      expect((s.err!.code, s.err!.text), ('late', '按下去过了好一会儿，手机才收到，就没替你办。还要办的话再按一次。'));
      expect(s.act.puts, isEmpty);
      final yes = r.press(run: ERun.dingAccept, chips: [kChipAcceptOnly], late: 60);
      expect(yes.err!.code, 'late');
      expect([r.opened, r.replies, r.trace], everyElement(isEmpty));
      expect(r.hint(), '没回复出去');
      expect(r.page(), '没回复出去 · 产品评审｜入会');
      expect(r.press().said.last, startsWith('handed_off'), reason: '再按一次就办');
      expect(r.opened, hasLength(1));
    });

    run('差几秒的、背夹没对过时的、两边的钟没对上的，照办', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      expect(r.press(late: 15).err, isNull);
      expect(r.press(late: -600).err, isNull, reason: '背夹的钟快了');
      expect(r.press(late: 3600 * 24 * 300).err, isNull);
      expect(r.fire(ERun.dingJoin, ref: r.id(), confirmed: true, sentAt: 0).err, isNull);
      expect(r.opened, hasLength(4));
    });

    run('从日程里按的、说话说的，没有卡号也认得是哪一场', (t) {
      final r = Rig(t, ding: [meet()])..start();
      expect(r.press(run: ERun.dingJoin, card: false).said.last, startsWith('handed_off'));
      expect(r.fire(ERun.dingJoin, cardId: r.cid(), confirmed: true).err, isNull, reason: '只有卡号');
      final gone = r.fire(ERun.dingJoin, ref: 'ev-nope', confirmed: true);
      expect((gone.err!.code, gone.err!.fix), ('gone', Fix.retry));
      expect(r.opened, hasLength(2));
    });

    run('取消了的、没有链接的，说清楚不打开', (t) {
      final r = Rig(
        t,
        ding: [
          meet(id: 'a', title: '取消的会', cancelled: true),
          meet(id: 'b', title: '没链接的会议', url: null),
        ],
      )..start();
      String why(String title) => r.fire(ERun.dingJoin, arg: r.id(title)).err!.text;
      expect(why('取消的会'), '这场会已经取消了，不用进。');
      expect(why('没链接的会议'), '这场会没有入会链接。去日历里看看在哪儿开。');
      expect([r.opened, r.trace], everyElement(isEmpty));
    });

    run('App 刚被叫醒、日程还在读盘：等它一下再办', (t) {
      final a = Rig(t, ding: [meet()])..start();
      a.to(14, 26);
      final id = a.id(), cid = a.cid();
      final b = Rig(t, again: a);
      b.join.start();
      b.pass(1);
      final s = Shot(
        FakeAct(
          PushActDo(
            actId: 'ac-w',
            run: ERun.dingJoin,
            cardId: cid,
            ref: id,
            confirmed: true,
            at: toSec(b.w.now()),
          ),
        ),
      );
      b.acts.fns[ERun.dingJoin]!(s.act).then<void>((_) {}, onError: (Object e) => s.err = e as BrainError);
      b.pass(1000);
      expect(s.act.puts, isEmpty);
      b.plan.start();
      b.pass(1500);
      expect((s.err, s.said.last), (null, 'handed_off 1 会议已在钉钉打开'));
    });

    run('日程一直读不出来：等不到就说，不会一直挂着', (t) {
      final r = Rig(t)
        ..join.start()
        ..pass(10);
      final s = r.fire(ERun.dingJoin, ref: 'ev-1', confirmed: true, ms: 3100);
      expect(s.err!.code, 'gone');
    });
  });

  group('回复「参加」', () {
    run('点了「只回复」：钮跟着变，按下去只回复，不打开（JOIN-04）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final c = r.edit(chip: kChipAcceptOnly).card!;
      expect((c.yes, c.yesRun, c.chips!.single.sel, c.doneText), ('回复参加', ERun.dingAccept, true, '已回复「参加」'));
      expect(r.seat(), containsPair('way', 'accept'), reason: '改过的要记下来，重启还是这样');
      final s = r.press();
      expect(s.said, ['running 0 正在回复「参加」…', 'success 1 已回复「参加」']);
      expect(s.act.puts.last.text, '李娜那边能看到你会参加。开会时在日程里按「入会」。');
      expect(r.replies, [('d1', Reply.accepted)]);
      expect([r.opened, r.trace], everyElement(isEmpty));
      expect(r.said.single, (head: '已回复「参加」', text: '14:30 产品评审', link: null));
      expect(r.hint(), '已回复「参加」 · 没入会');
      expect(r.page(), '已回复「参加」 · 产品评审｜入会');
      // 回复过了，再从「今天」进会。
      expect(r.tap('join'), isNull);
      expect(r.opened, [dingLink]);
      expect(r.hint(), '已在钉钉打开');
    });

    run('再点一下「只回复」：换回入会；同一下送到两次也只翻一次', (t) {
      final r = Rig(t, ding: [meet()])..start();
      final before = r.card()!;
      r.edit(chip: kChipAcceptOnly);
      r.edit(chip: kChipAcceptOnly);
      expect((r.card()!.yes, r.card()!.yesRun, r.card()!.chips!.single.sel), ('入会', ERun.dingJoin, false));
      expect(r.card()!.toJson(), before.toJson());
      r.w.cards.cards[r.cid()] = before;
      r.edit(chip: kChipAcceptOnly);
      r.w.cards.cards[r.cid()] = before;
      r.edit(chip: kChipAcceptOnly);
      expect(r.card()!.yesRun, ERun.dingAccept);
      expect(r.edit(chip: 'direct').card, isNull, reason: '不是这张卡的标签');
    });

    run('旧背夹把勾着的标签连同「入会」一起发来：照标签办，只回复', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final s = r.press(run: ERun.dingJoin, chips: [kChipAcceptOnly]);
      expect(s.act.last, EActSt.success);
      expect([r.opened, r.replies], [isEmpty, hasLength(1)]);
    });

    run('没有他刚按过的确认：先问一句，不回复（AI-13、SEC-03）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      for (final (run, label, title) in [
        (ERun.dingAccept, '回复参加', '要回复「参加」吗'),
        (ERun.dingDecline, '回复不参加', '要回复「不参加」吗'),
      ]) {
        final s = r.press(run: run, confirmed: false);
        expect((s.act.last, s.act.puts.last.title), (EActSt.needConfirm, title));
        final yes = s.act.puts.last.yes!;
        expect((yes.label, yes.run, yes.arg), (label, run, r.id()));
        expect(s.act.puts.last.no!.label, '先不回');
      }
      final chip = r.press(run: ERun.dingJoin, chips: [kChipAcceptOnly], confirmed: false);
      expect(chip.act.last, EActSt.needConfirm, reason: '动作写的是入会，其实要回复，也得问');
      expect([r.replies, r.opened], everyElement(isEmpty));
      expect(r.hint(), '14:25 提醒你入会', reason: '什么都没办');
    });

    run('说「参加并入会」：换一颗钮，按下去先回复再打开', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final e = r.edit(words: '帮我参加，然后打开钉钉');
      expect((e.card!.yes, e.card!.yesRun), ('参加并入会', ERun.dingAccept));
      expect(e.text, '改好了，按左键先回复「参加」，再打开钉钉。');
      expect([r.replies, r.opened], everyElement(isEmpty), reason: '只是换了钮，还没办');
      final s = r.press();
      expect(s.said, ['running 0 正在回复「参加」…', 'running 1 正在打开手机钉钉…', 'handed_off 2 会议已在钉钉打开']);
      expect(s.act.steps.last.steps, ['回复参加', '打开钉钉', '在钉钉里入会']);
      expect(s.act.puts.last.text, '已回复「参加」。在手机钉钉里点「加入」就进会了。');
      expect(
        [r.replies, r.opened],
        [
          [('d1', Reply.accepted)],
          [dingLink],
        ],
      );
      expect(r.trace, isEmpty, reason: '「一键入会」那条链只记入会');
    });

    run('「参加并入会」回复不出去：照样打开会议，写明没回复成', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.edit(words: '参加并入会');
      r.cal.fail = const ServiceException(ServiceId.dingtalk, ServiceErr.auth, '钉钉登录过期了');
      final s = r.press(ms: 9000);
      expect(s.act.last, EActSt.handedOff);
      expect(s.act.puts.last.text, startsWith('「参加」没回复成：'));
      expect(r.opened, [dingLink]);
      expect(r.today()!.lines.last, startsWith('「参加」没回复成：'));
      expect(r.seat()!['note'], startsWith('「参加」没回复成：'));
    });

    run('「参加并入会」回复一直没回音：等 8 秒就先打开，不让他误了会', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.edit(words: '参加并入会');
      r.w.hub.calendar = _Stuck(r.cal);
      r.w.hub.changed(ServiceId.dingtalk);
      r.pass(1500);
      final s = r.press(ms: 7000);
      expect([s.act.last, r.opened], [EActSt.running, isEmpty]);
      r.pass(1500);
      expect(
        [s.act.last, r.opened],
        [
          EActSt.handedOff,
          [dingLink],
        ],
      );
      expect(s.act.puts.last.text, '「参加」没回复成：钉钉一直没回音，过会儿去看一眼。在手机钉钉里点「加入」就进会了。');
    });

    run('从日程里说「回复参加」，哪怕卡上选的是「参加并入会」，也只回复', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.edit(words: '参加并入会');
      final s = r.press(run: ERun.dingAccept, card: false);
      expect([s.act.last, r.opened, r.replies], [EActSt.success, isEmpty, hasLength(1)]);
      expect(r.card(), isNotNull, reason: '离开会还早，到点照样叫他');
      r.to(14, 25);
      expect(r.page(), '该入会了 · 产品评审｜入会、不加入', reason: '已经回复过了，不再给「只回复」');
      expect(r.hint(), '14:25 提醒你入会');
    });

    run('回复不参加：卡收走、不再提，日程上写明', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final e = r.edit(words: '我去不了');
      expect((e.card!.yes, e.card!.yesRun), ('回复不参加', ERun.dingDecline));
      final s = r.press();
      expect(s.said, ['running 0 正在回复「不参加」…', 'success 1 已回复「不参加」']);
      expect(s.act.steps.last.steps, ['回复不参加'], reason: '背夹上只摆一步，别看着像还要打开会议');
      expect(r.said.single, (head: '已回复「不参加」', text: '14:30 产品评审', link: null));
      expect(r.replies, [('d1', Reply.declined)]);
      expect(r.hint(), '你回复了不参加，不再提醒');
      expect(r.page(), '已回复「不参加」 · 产品评审｜');
      r.to(14, 29);
      expect(r.page(), '已回复「不参加」 · 产品评审｜');
    });

    run('没授权、没网：说清楚，没有重发，能再试', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.edit(chip: kChipAcceptOnly);
      r.cal.fail = const ServiceException(ServiceId.dingtalk, ServiceErr.auth, '钉钉登录过期了');
      final s = r.press(ms: 30000);
      expect(s.err, isNotNull);
      expect(s.err!.maybeDone, isFalse);
      expect(r.hint(), '没回复出去');
      expect(r.page(), '没回复出去 · 产品评审｜入会');
      expect(r.today()!.lines.last, s.err!.text);
      expect(s.err!.fix, Fix.configure);
      expect(r.said, isEmpty, reason: '带着「去手机上填」的那句，由背夹连按钮一起写');
      expect([r.today()!.level, r.replies], [Level.bad, isEmpty]);
      r.cal.fail = null;
      expect(r.press(run: ERun.dingAccept, chips: [kChipAcceptOnly]).err, isNull);
      expect(r.replies, hasLength(1));
    });

    run('回复发出去没有说不准：不重发，也不说「没回复成」，让他去钉钉看（SEC-04）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.edit(chip: kChipAcceptOnly);
      final cut = _CutOff(r.cal);
      r.w.hub.calendar = cut;
      r.w.hub.changed(ServiceId.dingtalk);
      r.pass(1500);
      final s = r.press(ms: 60000);
      expect((s.err!.maybeDone, cut.sent), (true, 1));
      expect(s.err!.text, '不知道回复发出去没有。去钉钉里看一眼，别重复点。');
      expect(r.said.single, (head: '不确定回复了没有', text: '14:30 产品评审。不知道回复发出去没有。去钉钉里看一眼，别重复点。', link: null));
      expect(r.hint(), '不确定回复了没有');
      expect(r.page(), '不确定回复了没有 · 产品评审｜入会', reason: '不给「再回复一次」');
      expect(r.today()!.level, Level.warn);
      r.pass(120000);
      expect(cut.sent, 1);
    });

    run('对着卡说了别的：卡不动，告诉他能说什么', (t) {
      final r = Rig(t, ding: [meet()])..start();
      final e = r.edit(words: '今天天气怎么样');
      expect((e.card, e.text), (null, kWayUnknown));
      expect(r.seat(), containsPair('way', 'open'));
    });

    run('不是钉钉的、已经回复过的、没有链接的、取消了的：不能改，说为什么', (t) {
      final r = Rig(
        t,
        ding: [
          meet(id: 'a', title: '回复过的会', reply: Reply.accepted),
          meet(id: 'b', title: '没链接的会议', url: null),
        ],
        phone: [meet(id: 'p', title: '腾讯的会', source: 'phone', url: 'https://meeting.tencent.com/dm/x')],
      )..start();
      expect(r.edit(words: '只回复参加', title: '腾讯的会').text, kWayNotDing);
      expect(r.edit(words: '只回复参加', title: '回复过的会').text, kWayAccepted);
      expect(r.edit(words: '只回复参加', title: '没链接的会议').text, kWayNoLink);
      final c = r.card('回复过的会')!;
      r.change([]);
      r.w.cards.cards[c.id] = c;
      CardEdit? out;
      r.join.onEdit(c, words: '只回复参加').then((v) => out = v);
      r.pass(50);
      expect(out!.text, kWayGone);
    });
  });

  group('不加入', () {
    run('当天不再提，日程里还能进（JOIN-05）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      expect(r.key(ECardKey.no), isTrue);
      expect(r.hint(), '不加入 · 会还在日历里');
      expect(r.today(), isNull);
      expect(r.seat(), containsPair('at', 'no'));
      // 同一天里改期，也不再提。
      r.change([meet(start: at(26, 16))]);
      r.to(15, 56);
      expect((r.today(), r.hint()), (null, '不加入 · 会还在日历里'));
      expect(r.press(run: ERun.dingJoin, card: false).act.last, EActSt.handedOff);
      expect(r.hint(), '已在钉钉打开');
    });

    run('挪到别的日子：再问一次', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.key(ECardKey.no);
      r.change([meet(start: at(27, 10))]);
      expect(fromSec(r.card()!.showAt), at(27, 9, 55));
      expect(r.hint(), '09:55 提醒你入会');
    });

    run('重启以后还记得', (t) {
      final a = Rig(t, ding: [meet()])..start();
      a.to(14, 26);
      a.key(ECardKey.no);
      final b = Rig(t, again: a)..start();
      expect((b.card(), b.today(), b.hint()), (null, null, '不加入 · 会还在日历里'));
    });

    run('手机存不下：报给 cards 没收好，它会再送一次', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.w.store.broken = true;
      expect(r.key(ECardKey.no), isFalse);
      r.w.store.broken = false;
      expect(r.key(ECardKey.no), isTrue);
      expect(r.seat(), containsPair('at', 'no'));
    });

    run('办完那一下没存住：照样告诉背夹，下次再算的时候补写', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.w.store.broken = true;
      expect(r.press().act.last, EActSt.handedOff);
      r.pass(5000);
      expect(r.seat(), containsPair('at', 'wait'));
      r.w.store.broken = false;
      r.to(14, 31);
      expect(r.seat(), containsPair('at', 'opened'), reason: '账没有再变，也要记得上次没写进去');
    });

    run('「不加入」送到得晚，他已经又进会了：不把进会盖掉', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.press();
      r.key(ECardKey.no);
      expect((r.hint(), r.seat()!['at']), ('已在钉钉打开', 'opened'));
    });

    run('断线时按的，隔了一夜才送到：算他按的那天', (t) {
      final r = Rig(t, ding: [meet()])..start();
      final c = r.card()!;
      r.to(14, 50);
      t.elapse(const Duration(hours: 19));
      r.w.cards.cards[c.id] = c;
      r.key(ECardKey.no, when: at(26, 14, 27));
      expect(r.seat(), allOf(containsPair('at', 'no'), containsPair('when', toSec(at(26, 14, 27)))));
      r.change([meet(start: at(27, 15))]);
      expect(fromSec(r.card()!.showAt), at(27, 14, 55), reason: '昨天说的不加入，不算今天的');
    });
  });

  group('日程变了', () {
    run('改期：卡跟着改时间，原来那次不算错过（CARD-11）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      final id = r.cid();
      r.change([meet(start: at(26, 15, 30))]);
      expect(r.cid(), id, reason: '还是同一场会');
      expect(fromSec(r.card()!.showAt), at(26, 15, 25));
      expect(r.card()!.pill, '产品评审 · 15:30');
      expect(r.w.cards.deleted, isEmpty);
      r.to(14, 41);
      expect((r.today(), r.hint()), (null, '15:25 提醒你入会'));
      r.to(15, 25);
      expect(r.page(), startsWith('该入会了'));
    });

    run('取消：卡撤掉，不再响', (t) {
      final r = Rig(t, ding: [meet()])..start();
      final id = r.cid();
      r.to(14, 26);
      r.change([meet(cancelled: true)]);
      expect(r.w.cards.deleted, [(id, '')]);
      expect((r.today(), r.hint()), (null, '已取消，不再提醒'));
      expect(r.disk!['seats'], isEmpty);
    });

    run('整条没了：卡和「今天」的都撤，账不留', (t) {
      final r = Rig(t, ding: [meet()])..start();
      final id = r.cid();
      r.to(14, 26);
      r.change([]);
      expect(r.w.cards.deleted, [(id, '')]);
      expect(r.w.today.cards, isEmpty);
      expect(r.disk!['seats'], isEmpty);
    });

    run('在钉钉里回复了不参加：卡收回来', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.change([meet(reply: Reply.declined)]);
      expect(r.w.cards.deleted, hasLength(1));
      expect(r.hint(), '你回复了不参加，不再提醒');
    });

    run('链接后来才加上：从只提醒变成能入会', (t) {
      final r = Rig(t, ding: [meet(url: null)])..start();
      expect(r.card()!.yes, '知道了');
      r.change([meet()]);
      expect((r.card()!.yes, r.card()!.yesRun), ('入会', ERun.dingJoin));
    });

    run('进过会以后改到下午：到点再问一次；早先回复过「参加」的也是', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.press();
      r.change([meet(start: at(26, 17))]);
      expect(r.hint(), '16:55 提醒你入会');
      expect(fromSec(r.card()!.showAt), at(26, 16, 55));
      r.to(16, 55);
      expect(r.page(), startsWith('该入会了'));
      expect(r.seat(), containsPair('at', 'wait'));
    });

    run('提前很久点开看了一眼，到点照样叫他；开会前几分钟打开的不再叫', (t) {
      final r = Rig(
        t,
        ding: [
          meet(id: 'a', title: '早开的会', start: at(26, 16)),
          meet(id: 'b', title: '快开的会'),
        ],
      )..start();
      r.press(run: ERun.dingJoin, card: false, title: '早开的会');
      expect(r.card('早开的会'), isNotNull);
      r.to(14, 20);
      r.press(run: ERun.dingJoin, card: false, title: '快开的会');
      r.pass(3000);
      expect(r.card('快开的会'), isNull, reason: '十分钟后就开会，多半已经进去等着了');
      expect(r.w.cards.deleted.last, (r.cid('快开的会'), 'done_on_phone'));
      r.to(14, 26);
      expect(r.page('快开的会'), startsWith('已在钉钉打开'));
      r.to(15, 55);
      expect(r.page('早开的会'), startsWith('该入会了'));
    });

    run('手机的钟往回拨：不重复弹已经办过的', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.press();
      r.w.skew = const Duration(minutes: -10);
      r.pass(60 * 60000);
      expect(r.page(), startsWith('已在钉钉打开'));
      expect(r.seat(), containsPair('at', 'opened'));
    });
  });

  group('「今天」的卡', () {
    run('点入会：和背夹上按的一样办，办完背夹那张也收（CARD-12），主页对话留一句', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      expect(r.tap('join'), isNull);
      expect(r.acts.runs.single, (
        run: ERun.dingJoin,
        cardId: r.cid(),
        ref: r.id(),
        arg: null,
        chips: const <String>[],
        confirmed: false,
      ));
      expect(r.opened, [dingLink]);
      expect(r.w.cards.deleted, [(r.cid(), 'done_on_phone')]);
      expect(r.said.single, (head: '已在钉钉打开', text: '14:30 产品评审', link: null));
      expect(r.trace, isEmpty, reason: '那条链从背夹按键算起');
      expect(r.tap('join'), isNull, reason: '再打开一次');
      expect(r.opened, hasLength(2));
    });

    run('点只回复「参加」：钮上写明了，直接回复', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      expect(r.tap('accept'), isNull);
      expect(
        [r.replies, r.opened],
        [
          [('d1', Reply.accepted)],
          isEmpty,
        ],
      );
      expect(r.w.cards.deleted, [(r.cid(), 'done_on_phone')]);
      expect(r.said.single, (head: '已回复「参加」', text: '14:30 产品评审', link: null));
    });

    run('点不加入：背夹上那张也收', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      expect(r.tap('no'), isNull);
      expect((r.today(), r.hint()), (null, '不加入 · 会还在日历里'));
      expect(r.w.cards.deleted, [(r.cid(), 'done_on_phone')]);
      expect(r.said, isEmpty);
    });

    run('没办成：页面上看得到为什么', (t) {
      final r = Rig(t, ding: [meet()], acts: _Told())..start();
      r.to(14, 26);
      r.cal.fail = const ServiceException(ServiceId.dingtalk, ServiceErr.auth, '钉钉登录过期了');
      final e = r.tap('accept', ms: 30000)!;
      expect(e.text, r.today()!.lines.last);
      expect(r.page(), startsWith('没回复出去'));
      expect(r.said, isEmpty, reason: '没办成的不往对话里写办好了');
    });

    run('重启以后，昨天留下的、今天留着的按钮都还能按', (t) {
      final a = Rig(t, ding: [meet()])..start();
      a.to(14, 26);
      a.press();
      final b = Rig(t, again: a)..start();
      expect(b.page(), '已在钉钉打开 · 产品评审｜再打开一次');
      expect(b.tap('join'), isNull);
      expect(b.opened, [dingLink]);
    });

    run('明天的会今天先回复了：今天留一张，写明是明天的；过了今天就收', (t) {
      final r = Rig(t, ding: [meet(start: at(27, 10))])..start();
      r.press(run: ERun.dingAccept, card: false);
      expect(r.page(), '已回复「参加」 · 产品评审｜入会');
      expect(r.today()!.lines.first, startsWith('明天 10:00'));
      t.elapse(const Duration(hours: 10, minutes: 5));
      expect(r.today(), isNull);
      t.elapse(const Duration(hours: 9, minutes: 50));
      expect(r.w.now(), at(27, 9, 55).add(const Duration(milliseconds: 1800)));
      expect(r.page(), '该入会了 · 产品评审｜入会、不加入');
    });
  });

  group('他进会了没有', () {
    run('查到在名单里才说已入会（JOIN-01）', (t) {
      final r = Rig(t, ding: [meet()], roster: true)..start();
      r.to(14, 26);
      r.roster.inIt = false;
      final s = r.press();
      r.pass(10000);
      expect(s.said.last, 'handed_off 1 会议已在钉钉打开', reason: '还没进去，不改口');
      r.roster.inIt = true;
      r.pass(20000);
      expect(s.said.last, 'success 2 已入会 · 产品评审');
      expect(s.act.puts.last.text, '你已经在会里了。麦克风、摄像头按你在钉钉里的设置。');
      expect((r.hint(), r.page()), ('已入会', '已入会 · 产品评审｜'));
      expect(r.seat(), containsPair('at', 'inside'));
      expect(r.trace, ['join.open ok a=1 b=- ac-c1', 'join.in ok a=0 b=0 ac-c1', 'join.in ok a=0 b=1 ac-c1']);
      r.pass(120000);
      expect(r.trace, hasLength(3), reason: '查到了就不再查');
    });

    run('没连会议那一项：一直是「已在钉钉打开」，不去查（JOIN-02）', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final s = r.press();
      r.w.bus.push(const PushPoke(why: EPokeWhy.meetingCheck));
      r.pass(120000);
      expect(s.said.last, 'handed_off 1 会议已在钉钉打开');
      expect(r.trace, ['join.open ok a=1 b=- ac-c1']);
    });

    run('查不出来（没授权、没网）：不打「查到没进会」的点，也不改口', (t) {
      final r = Rig(t, ding: [meet()], roster: true)..start();
      r.to(14, 26);
      r.roster.inIt = null;
      final s = r.press();
      r.pass(120000);
      expect(s.said.last, 'handed_off 1 会议已在钉钉打开');
      expect(r.trace, ['join.open ok a=1 b=- ac-c1']);
    });

    run('背夹来问：只看那一个；早就查到了、那句没送到的，再说一遍', (t) {
      final r = Rig(
        t,
        ding: [
          meet(),
          meet(id: 'd2', title: '并行的会'),
        ],
        roster: true,
      )..start();
      r.to(14, 26);
      final a = r.press(), b = r.press(title: '并行的会');
      r.pass(61000);
      r.roster.inIt = true;
      r.w.bus.push(const PushPoke(why: EPokeWhy.meetingCheck, actId: 'ac-c1'));
      r.pass(100);
      expect((a.act.last, b.act.last), (EActSt.success, EActSt.handedOff));
      final n = a.act.puts.length;
      r.w.bus.push(const PushPoke(why: EPokeWhy.meetingCheck, actId: 'ac-c1'));
      r.pass(100);
      expect(a.act.puts, hasLength(n + 1));
      r.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
      r.pass(100);
      expect(b.act.last, EActSt.handedOff, reason: '别的事不归这里');
      r.w.bus.push(const PushPoke(why: EPokeWhy.meetingCheck));
      r.pass(100);
      expect(b.act.last, EActSt.success, reason: '没说是哪一个就都看');
    });

    run('从钉钉切回来时看一眼', (t) {
      final r = Rig(t, ding: [meet()], roster: true)..start();
      r.to(14, 26);
      final s = r.press();
      r.pass(90000);
      r.roster.inIt = true;
      r.w.host.frontC.add(true);
      r.pass(100);
      expect(s.act.last, EActSt.success);
    });

    run('在几个 App 之间切来切去：刚查过就不再查，别一直去敲钉钉的门', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final roster = _CountRoster();
      r.w.hub.meeting = roster;
      r.press();
      r.pass(90000);
      expect(roster.asked, 3);
      for (var i = 0; i < 10; i++) {
        r.w.host.frontC.add(true);
        r.pass(1500);
      }
      expect(roster.asked, 4);
      r.pass(20000);
      r.w.host.frontC.add(true);
      r.pass(100);
      expect(roster.asked, 5);
    });

    run('锁着屏弹了通知，他点通知进来：会议软件打开以后再查', (t) {
      final r = Rig(t, ding: [meet()], roster: true)..start();
      r.to(14, 26);
      r.acts.front = false;
      final s = r.press();
      r.pass(70000);
      r.w.host.frontC.add(true);
      r.pass(5000);
      expect(s.act.last, EActSt.needPhone);
      r.roster.inIt = true;
      r.pass(5000);
      expect(s.said.last, 'success 2 已入会 · 产品评审');
    });

    run('App 被杀了重开：查到以后直接告诉背夹', (t) {
      final a = Rig(t, ding: [meet()], roster: true)..start();
      a.to(14, 26);
      a.press();
      a.roster.inIt = true;
      final b = Rig(t, again: a);
      b.w.bus.up();
      b.start();
      final p = b.w.bus.sent<ActPutReq>().single;
      expect((p.actId, p.cardId, p.run, p.st), ('ac-c1', b.cid(), ERun.dingJoin, EActSt.success));
      expect(
        [p.title, p.step, p.steps],
        [
          '已入会 · 产品评审',
          2,
          ['打开钉钉', '在钉钉里入会'],
        ],
      );
      expect(b.hint(), '已入会');
    });

    run('重开时没连着背夹：手机上照样改成已入会', (t) {
      final a = Rig(t, ding: [meet()], roster: true)..start();
      a.to(14, 26);
      a.press();
      a.roster.inIt = true;
      final b = Rig(t, again: a)..start();
      expect(b.w.bus.sent<ActPutReq>(), isEmpty);
      expect(b.page(), startsWith('已入会'));
    });

    run('他已经从电脑上进去了：到点前看一眼，就不叫他了', (t) {
      final r = Rig(t, ding: [meet()], roster: true)..start();
      r.roster.inIt = true;
      r.to(14, 24, 29);
      expect(r.card(), isNotNull);
      r.to(14, 24, 31);
      expect(r.w.cards.deleted, [(r.cid(), '')]);
      r.to(14, 26);
      expect((r.today(), r.hint()), (null, '已入会'));
      expect(r.trace, isEmpty, reason: '没按过键，不算一键入会');
    });

    run('弹出来以后才从电脑上进去：开会时再看一眼，收掉', (t) {
      final r = Rig(t, ding: [meet()], roster: true)..start();
      r.to(14, 26);
      r.roster.inIt = true;
      expect(r.page(), startsWith('该入会了'));
      r.to(14, 30, 1);
      expect(
        [r.today(), r.w.cards.deleted],
        [
          isNull,
          [(r.cid(), '')],
        ],
      );
    });

    run('查名单的工夫里改了期：他在原来那场里，不等于在新的这场里', (t) {
      final r = Rig(t, ding: [meet()], roster: true)..start();
      final slow = _SlowRoster(const Duration(seconds: 5));
      r.w.hub.meeting = slow;
      r.to(14, 24, 31);
      expect(slow.asked, 1);
      r.change([meet(start: at(26, 16))]);
      expect(r.seat(), containsPair('at', 'wait'));
      expect(fromSec(r.card()!.showAt), at(26, 15, 55));
    });

    run('手机日历来的会查不了名单，不去查', (t) {
      final r = Rig(
        t,
        phone: [meet(id: 'p', source: 'phone', url: 'https://meeting.tencent.com/dm/x')],
        roster: true,
      )..start();
      r.roster.inIt = true;
      r.to(14, 26);
      final s = r.press();
      r.pass(90000);
      expect(s.act.last, EActSt.handedOff);
    });

    run('查一次要很久：不叠着查，超时就算了', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      final slow = _SlowRoster();
      r.w.hub.meeting = slow;
      final s = r.press();
      r.pass(61000);
      expect(slow.asked, 1, reason: '前一次还没回来');
      r.pass(30000);
      expect(s.act.last, EActSt.handedOff);
      r.w.bus.push(const PushPoke(why: EPokeWhy.meetingCheck));
      r.pass(100);
      expect(slow.asked, 2, reason: '超时以后还能再查');
    });
  });

  group('重启、断线、清空', () {
    run('重启时日程还没读出来：不把背夹上的卡撤掉', (t) {
      final a = Rig(t, ding: [meet()])..start();
      final id = a.cid();
      final b = Rig(t, again: a);
      b.w.cards.cards[id] = a.card()!;
      b.join.start();
      b.pass(5000);
      // 这时别的地方变了也不许先算：手上一场会都没有，会当成全都没了。
      b.set(before: 10);
      b.w.host.frontC.add(true);
      b.pass(1000);
      expect([b.w.cards.deleted, b.seatOf(id.replaceFirst('cj-', 'ev-'))], [isEmpty, isNotNull]);
      b.plan.start();
      b.pass(1500);
      expect([b.w.cards.deleted, b.card()], [isEmpty, isNotNull]);
    });

    run('手机重启后还没解锁过：说过的「不加入」读不出来，不当成没说过，先不叫他', (t) {
      final a = Rig(t, ding: [meet()])..start();
      a.to(14, 26);
      a.key(ECardKey.no);
      Rig locked() {
        final r = Rig(t, again: a);
        r.plan.start();
        r.pass(1500);
        r.w.store.locked = true;
        r.join.start();
        r.pass(10000);
        return r;
      }

      final b = locked(), was = jsonEncode(b.disk);
      b.set(before: 4);
      b.w.host.frontC.add(true);
      b.pass(1000);
      expect((b.w.cards.puts, b.today(), jsonEncode(b.disk)), (0, null, was));
      b.w.store.locked = false;
      b.pass(3000);
      expect((b.w.cards.puts, b.hint(), b.seat()!['at']), (0, '不加入 · 会还在日历里', 'no'));

      // 还没读出来就清空了：盘上那份马上要删，不去读它，照刚装好那样接着用。
      final c = locked();
      c.join.wipe();
      c.w.store.locked = false;
      c.pass(10000);
      c.w.store.wipe();
      c.change([meet(start: at(26, 16))]);
      expect(fromSec(c.card()!.showAt), at(26, 15, 55));

      // 还没读出来就停了，后来也不再开工。
      final d = locked();
      d.join.stop();
      d.w.store.locked = false;
      d.change([meet(start: at(26, 17))]);
      expect(d.w.cards.puts, 0);
    });

    run('改过的按法、错过的，重启后都一样', (t) {
      final a = Rig(t, ding: [meet()])..start();
      a.edit(chip: kChipAcceptOnly);
      final b = Rig(t, again: a)..start();
      expect(b.card()!.yes, '回复参加');
      b.to(14, 41);
      final c = Rig(t, again: b)..start();
      expect(c.page(), '没来得及处理 · 产品评审｜');
      expect(c.card(), isNull, reason: '过点了不再给一张');
    });

    run('App 关着时过了点，会又挪到几天以后：不算错过，到时候照样叫', (t) {
      final a = Rig(t, ding: [meet()])..start();
      a.join.stop();
      a.plan.stop();
      a.to(14, 50);
      final b = Rig(t, again: a);
      b.cal.events = [meet(start: DateTime(2026, 12, 2, 10))];
      b.plan.start();
      b.pass(1500);
      b.join.start();
      b.pass(1500);
      expect([b.card(), b.today()], [isNull, isNull]);
      t.elapse(DateTime(2026, 12, 1, 9).difference(b.w.now()));
      expect(fromSec(b.card()!.showAt), DateTime(2026, 12, 2, 9, 55));
    });

    run('开完两天以后，账不留', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.to(14, 26);
      r.press();
      final id = r.id();
      t.elapse(const Duration(days: 1));
      expect(r.seatOf(id), isNotNull);
      t.elapse(const Duration(days: 2));
      expect(r.disk!['seats'], isEmpty);
    });

    run('App 关着时过了点：重开后算错过，不去动背夹上的', (t) {
      final a = Rig(t, ding: [meet()])..start();
      final b = Rig(t, again: a, now: at(26, 15))..start();
      expect([b.page(), b.w.cards.deleted], ['没来得及处理 · 产品评审｜', isEmpty]);
    });

    run('没连着背夹：日程、「今天」的卡照常', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.w.bus.down();
      r.to(14, 26);
      expect(r.page(), startsWith('该入会了'));
      expect(r.tap('join'), isNull);
      expect(r.opened, hasLength(1));
    });

    run('解绑：以前的动作不再往新背夹上报，手机上办过的还记得', (t) {
      final r = Rig(t, ding: [meet()], roster: true)..start();
      r.to(14, 26);
      final s = r.press();
      r.join.unbound();
      r.w.bus.up();
      r.roster.inIt = true;
      r.pass(61000);
      expect(s.act.last, EActSt.handedOff);
      expect(r.w.bus.sent<ActPutReq>(), isEmpty);
      expect(r.page(), startsWith('已入会'));
      expect(r.seat(), isNot(contains('on_clip')));
    });

    run('正在回复、正在查名单的时候清空：回来的结果不要，什么都不留', (t) {
      void erase(Rig r) {
        r.join.wipe();
        r.plan.wipe();
        r.w.today.cards.clear();
        r.w.store.wipe();
      }

      final a = Rig(t, ding: [meet()])..start();
      a.to(14, 26);
      (a.cal as LiveCalendar).slow = const Duration(seconds: 5);
      a.edit(chip: kChipAcceptOnly);
      a.press();
      erase(a);
      a.pass(10000);
      expect(a.replies, hasLength(1));
      expect((a.disk, a.said.length, a.w.today.cards.length), (null, 0, 0));

      final b = Rig(t, ding: [meet(start: at(26, 15))])..start();
      b.to(14, 56);
      b.w.hub.meeting = _SlowRoster(const Duration(seconds: 5));
      final s = b.press();
      b.pass(11000);
      erase(b);
      b.pass(50000);
      expect((s.act.last, b.disk), (EActSt.handedOff, null));
    });

    run('清空：什么都不留，之后照常能用', (t) {
      final r = Rig(t, ding: [meet()], roster: true)..start();
      r.to(14, 26);
      r.key(ECardKey.no);
      r.join.wipe();
      r.plan.wipe();
      r.w.store.wipe();
      r.w.today.cards.clear();
      r.w.cards.cards.clear();
      r.pass(5000);
      expect(r.w.store.files.keys.where((f) => f.startsWith('join')), isEmpty);
      r.change([meet(start: at(26, 16))]);
      expect(fromSec(r.card()!.showAt), at(26, 15, 55), reason: '以前说的不加入也忘了');
    });

    run('停了以后不再动；再开接着来', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.join.stop();
      r.pass(100);
      final n = r.w.cards.puts;
      r.change([meet(start: at(26, 16))]);
      expect(r.w.cards.puts, n);
      r.join.start();
      r.pass(100);
      expect(fromSec(r.card()!.showAt), at(26, 15, 55));
    });

    run('存盘坏了：当没有记录，照样能用', (t) {
      final r = Rig(t, ding: [meet()]);
      r.w.store.files['join.json'] = utf8.encode('{坏的');
      r.start();
      expect(r.card(), isNotNull);
      expect(r.seat(), containsPair('at', 'wait'));
    });
  });

  group('日程上那句话', () {
    run('叫车写的「几点该出发」不盖掉；它收走以后再写上自己的', (t) {
      final r = Rig(t, ding: [meet(place: '上海市南京西路 1266 号')]);
      r.plan.start();
      r.pass(1500);
      r.plan.hint(r.id(), '13:50 该出发 · 路上约 25 分钟');
      r.join.start();
      r.pass(1500);
      expect(r.hint(), '13:50 该出发 · 路上约 25 分钟');
      expect(r.card(), isNotNull, reason: '卡照样给');
      r.plan.hint(r.id(), null);
      r.pass(100);
      expect(r.hint(), '14:25 提醒你入会');
    });

    run('背夹日程上的句子跟着变：一次办完只发一条', (t) {
      final r = Rig(t, ding: [meet()])..start();
      r.w.bus.up();
      r.to(14, 26);
      final before = r.w.bus.sent<CalSyncReq>().length;
      r.press();
      r.pass(1500);
      final sent = r.w.bus.sent<CalSyncReq>().skip(before).toList();
      expect(sent, hasLength(1));
      expect(sent.single.events.single.hint, '已在钉钉打开');
    });
  });

  run('手机上的日程页点入会：主页对话也留一句（docs/08 第 5 节第 6 条）', (t) {
    final r = Rig(t, ding: [meet(start: at(27, 10))])..start();
    r.plan.join(r.id());
    r.pass(300);
    expect(r.opened, [dingLink]);
    expect(r.said.single, (head: '已在钉钉打开', text: '明天 10:00 产品评审', link: null));
    r.acts.front = false;
    r.plan.join(r.id());
    r.pass(300);
    expect(r.said, hasLength(1), reason: '没打开成，等他点通知');
  });
}

/// 报进度的那一刻，看看别处已经是什么样了。
class _Peek implements Act {
  _Peek(this.req, this.look);
  final void Function(EActSt st) look;
  @override
  final PushActDo req;
  @override
  bool get fromPhone => false;
  @override
  Future<void> put(
    EActSt st, {
    String? title,
    String? text,
    int? step,
    List<String>? steps,
    ClipButton? yes,
    ClipButton? no,
    String? err,
  }) async => look(st);
}

/// 手机上没装钉钉。
class _NoApp extends FakeActs {
  @override
  Future<EActSt> openOnPhone(Uri uri, {Uri? fallback, required String title, required String text}) async =>
      throw const BrainError('手机上没有装钉钉，装好再试。', code: 'not_installed');
}

/// 和真的一样：手机上点的没办成，不抛错，回「没办成」和原因。
class _Told extends FakeActs {
  @override
  Future<({EActSt st, String text})> run(
    ERun run, {
    String? cardId,
    String? ref,
    String? arg,
    List<String> chips = const [],
    bool confirmed = false,
  }) async {
    try {
      return await super.run(run, cardId: cardId, ref: ref, arg: arg, chips: chips, confirmed: confirmed);
    } on BrainError catch (e) {
      return (st: e.maybeDone ? EActSt.unknown : EActSt.failed, text: e.text);
    }
  }
}

/// 回复一直没回音的钉钉。
class _Stuck extends FakeCalendar {
  _Stuck(FakeCalendar c) : super(c.events);
  @override
  Future<void> reply(String eventId, Reply r) => Completer<void>().future;
}

/// 回复发出去就断了，查也查不到的钉钉。
class _CutOff extends FakeCalendar {
  _CutOff(FakeCalendar c) : super(c.events);
  int sent = 0;
  @override
  Future<void> reply(String eventId, Reply r) async {
    sent++;
    throw const ServiceException(ServiceId.dingtalk, ServiceErr.timeout, '钉钉没回应', maybeDone: true);
  }
}

/// 名单里一直没有他，只数查了几次。
class _CountRoster implements MeetingService {
  int asked = 0;
  @override
  Future<bool?> amIn(CalEvent e) async {
    asked++;
    return false;
  }
}

/// 查一次要很久的名单，默认一分半；他在里面。
class _SlowRoster implements MeetingService {
  _SlowRoster([this.takes = const Duration(seconds: 90)]);
  final Duration takes;
  int asked = 0;
  @override
  Future<bool?> amIn(CalEvent e) async {
    asked++;
    await Future<void>.delayed(takes);
    return true;
  }
}

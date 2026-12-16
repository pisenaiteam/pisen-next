/// 听懂以后办了什么：每一种话落到哪个模块、带了什么、背夹上显示什么、怎么撤。
library;

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

Map<String, dynamic> btn(String label, [String? run, String? arg]) => {
  'label': label,
  'run': ?run,
  'arg': ?arg,
};

List<Map<String, dynamic>>? btns(AiPutReq p) => p.btns?.map((b) => b.toJson()).toList();

void main() {
  group('问日程', () {
    test(
      '那天只有一场：时间、标题、地点，链到那一天',
      () => rig((r) {
        final p = r.say('明天有什么会');
        expect((p.phase, p.kicker, p.head), (EAiPhase.result, '日程', '10:00 · 客户拜访'));
        expect(p.body, '明天就这一件。地点：南山智园。');
        expect(p.link!.toJson(), btn('看日程', 'open_phone', 'event:e3'));
        expect((p.undo, p.record), (null, ERecKind.chat));
      }),
    );
    test(
      '好几场：列出来',
      () => rig((r) {
        final p = r.say('今天有什么会');
        expect((p.head, p.body), ('今天有 2 件', '14:30 产品评审；18:30 和王总吃饭'));
      }),
    );
    test(
      '不参加的、取消了的不算；开完的不列',
      () => rig((r) {
        r.w.agenda.events.value = [
          event('a', '开完的', DateTime(2026, 11, 26, 9)),
          event('b', '不去的', DateTime(2026, 11, 26, 15), reply: Reply.declined),
          event('c', '取消的', DateTime(2026, 11, 26, 16), cancelled: true),
          event('d', '要去的', DateTime(2026, 11, 26, 17)),
        ];
        expect(r.say('今天有什么会').head, '17:00 · 要去的');
      }),
    );
    test(
      '下一场：还有多久；五分钟内能直接进',
      () => rig((r) {
        r.w.agenda.events.value = [
          event('e1', '产品评审', DateTime(2026, 11, 26, 14, 30), canJoin: true, hint: '14:20 提醒你入会'),
        ];
        var p = r.say('下一场会是几点');
        expect((p.head, p.body, p.btns), ('14:30 · 产品评审', '还有 29 分钟。14:20 提醒你入会。', null));
        r.t.elapse(const Duration(minutes: 26));
        p = r.say('下一场会是几点');
        expect(p.body, contains('现在就能加入。'));
        expect(btns(p), [btn('加入会议', 'ding_join', 'e1')]);
        r.t.elapse(const Duration(minutes: 8));
        expect(r.say('下一场会是几点').body, startsWith('已经开始'));
      }),
    );
    test(
      '问的是叫这个名字的那一场：答它，不答下一场',
      () => rig((r) {
        var p = r.say('客户拜访是什么时候？');
        expect((p.head, p.body), ('明天 10:00 · 客户拜访', '还有 19 小时 59 分钟。地点：南山智园。'));
        expect(p.link!.arg, 'event:e3');
        r.w.agenda.events.value = [
          event('a', '周会', DateTime(2026, 11, 26, 9)),
          event('b', '年会', DateTime(2026, 11, 28), allDay: true),
          event('c', '周会', DateTime(2026, 12, 3, 9)),
          event('d', '周会', DateTime(2026, 12, 10, 9)),
        ];
        expect(r.say('周会是几点').head, '12月3日 09:00 · 周会', reason: '这周的开完了，答最近的那次');
        p = r.say('年会在哪里');
        expect((p.head, p.body), ('后天 · 年会', '全天。'));
      }),
    );
    test(
      '没连日历又没有日程：告诉他去连',
      () => rig((r) {
        r.w.agenda.events.value = const [];
        r.w.hub.calendar = null;
        final p = r.say('明天有什么会');
        expect(p.head, '日程是空的');
        expect(btns(p), [btn('去手机上连', 'open_phone', 'setup:dingtalk')]);
      }),
    );
    test(
      '连了日历，那天就是没有',
      () => rig((r) {
        r.w.agenda.events.value = const [];
        expect(r.say('明天有什么会').head, '明天没有日程');
        expect(r.say('下一场会是几点').head, '后面没有日程了');
      }),
    );
  });

  test(
    '问待办',
    () => rig((r) {
      final p = r.say('我有哪些待办');
      expect((p.kicker, p.head), ('待办', '还有 3 件没做'));
      expect(p.body, '交产品评审报告（今天 17:00）；给张三回电话；买牛奶');
      expect(r.say('明天有什么待办').head, '明天没有待办');
    }),
  );

  group('加待办', () {
    test(
      '时间、重要都带过去，并说出听懂成了什么',
      () => rig((r) {
        final p = r.say('加一个重要待办明天下午三点前交合同');
        final d = r.todos.drafts.single;
        expect((d.title, d.due, d.allDay, d.important), ('交合同', DateTime(2026, 11, 27, 15), false, true));
        expect((p.phase, p.kicker, p.head, p.body), (EAiPhase.result, '已加待办', '交合同', '明天 15:00 提醒你。'));
        expect((p.undo, p.record), (true, null));
        final t = r.todos.all.last;
        expect(t.src!.type, ESrcType.voice);
        expect(p.link!.toJson(), btn('看待办', 'open_phone', 'todo:${t.id}'));
      }),
    );
    test(
      '重复、提前提醒',
      () => rig((r) {
        r.say('每个工作日早上九点半提醒我站会');
        expect(
          (r.todos.drafts.last.repeat, r.todos.drafts.last.due),
          (ERepeat.workday, DateTime(2026, 11, 27, 9, 30)),
        );
        final p = r.say('明天三点交报告提前十分钟提醒我');
        expect(r.todos.drafts.last.remindAt, DateTime(2026, 11, 27, 14, 50));
        expect(p.body, '明天 15:00，明天 14:50 提醒你。');
      }),
    );
    test(
      '没说时间：不追问，先放着',
      () => rig((r) {
        final p = r.say('加个待办买鸡蛋');
        expect((r.todos.drafts.single.due, p.body), (null, '没说时间，先放在「随时」。'));
      }),
    );
    test(
      '只有日子',
      () => rig((r) {
        expect(r.say('明天要交房租').body, '记在明天，09:00 提醒你。');
        expect(r.todos.drafts.single.allDay, isTrue);
      }),
    );
    test(
      '说的是今天，早上的点已经过了：告诉他不会响',
      () => rig((r) {
        expect(r.say('今天提醒我交房租').body, '记在今天。没说几点，到时候不响；要响就再说个钟点。');
        expect(r.say('改到五点').body, '今天 17:00 提醒你。');
      }),
    );
    test(
      '农历：事情记下，时间说清楚没记',
      () => rig((r) {
        final p = r.say('农历八月十五提醒我买月饼');
        expect((p.head, r.todos.drafts.single.due), ('买月饼', null));
        expect(p.body, allOf(contains('说公历几月几号'), endsWith('先记成没有时间的。')));
      }),
    );
    test(
      '没连手机时说的，连上才办，时间已经过了：不装作记好了',
      () => rig((r) {
        final p = r.say('半小时后提醒我关火', at: toSec(r.now) - 3 * 3600);
        expect(p.head, '关火');
        expect(r.todos.drafts.single.due, isNull);
        expect(p.body, '说的是今天 11:30，已经过了。先记成没有时间的。');
      }),
    );
    test(
      '背夹的钟不准：差几秒、差几年都按现在算',
      () => rig((r) {
        r.say('半小时后提醒我关火', at: toSec(r.now) - 30);
        expect(r.todos.drafts.last.due, DateTime(2026, 11, 26, 14, 30));
        r.say('半小时后提醒我关灯', at: 100);
        expect(r.todos.drafts.last.due, DateTime(2026, 11, 26, 14, 30));
      }),
    );
    test(
      '标题太长截到协议收得下',
      () => rig((r) {
        r.say('明天三点提醒我${'整理合同' * 25}');
        expect(r.todos.drafts.single.title.length, lessThanOrEqualTo(40));
      }),
    );
  });

  group('改待办', () {
    test(
      '推迟：到期时间不动，晚点再响',
      () => rig((r) {
        final p = r.say('把交产品评审报告推迟一小时');
        expect(r.todos.laters.single, ('t1', DateTime(2026, 11, 26, 18)));
        expect((p.kicker, p.head, p.body), ('已推迟', '交产品评审报告', '今天 18:00 提醒你。'));
        expect(r.todos.edits, isEmpty);
      }),
    );
    test(
      '改时间：改掉到期时间',
      () => rig((r) {
        final p = r.say('把交产品评审报告改到周五下午');
        final (id, d) = r.todos.edits.single;
        expect((id, d.title, d.due), ('t1', '交产品评审报告', DateTime(2026, 11, 27, 15)));
        expect((p.kicker, p.body), ('改好了', '大概明天 15:00 提醒你。'));
      }),
    );
    test(
      '提前：往前挪；提前到已经过了的，或者本来就没有时间，说清楚',
      () => rig((r) {
        var p = r.say('交产品评审报告提前一小时');
        expect(r.todos.edits.single.$2.due, DateTime(2026, 11, 26, 16));
        expect((p.kicker, p.body), ('改好了', '今天 16:00 提醒你。'));
        r.undoOnClip('rq-1');
        expect(fromSec(r.todos.byId('t1')!.due!), DateTime(2026, 11, 26, 17));
        p = r.say('交产品评审报告提前一天');
        expect((p.phase, p.head), (EAiPhase.fail, '再提前就过了'));
        expect(p.body, '现在记的是今天 17:00。再说一个以后的时间。');
        p = r.say('买牛奶提前一小时');
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '这条没有时间，提前不了', '可以说「改到明天九点」。'));
        expect(fromSec(r.todos.byId('t1')!.due!), DateTime(2026, 11, 26, 17));
      }),
    );
    test(
      '说错了马上改口：「不是三点，是四点」改的是刚加的那条',
      () => rig((r) {
        r.say('明天三点交房租');
        final p = r.say('不是三点，是四点');
        expect(p.head, '交房租');
        expect(r.todos.edits.single.$2.due, DateTime(2026, 11, 27, 16), reason: '还是明天');
      }),
    );
    test(
      '让它删一条：说清楚去哪删，一条都不动',
      () => rig((r) {
        final p = r.say('把买牛奶删了。');
        expect((p.phase, p.head, p.body), (EAiPhase.result, '「买牛奶」要在手机的待办里删', '做完了就说「买牛奶完成了」，我来勾掉。'));
        expect(r.todos.byId('t3')!.state, ETodoState.open);
      }),
    );
    test(
      '原来三点的，改到明天是明天三点',
      () => rig((r) {
        r.say('把交产品评审报告改到明天');
        final (_, d) = r.todos.edits.single;
        expect((d.due, d.allDay), (DateTime(2026, 11, 27, 17), false));
      }),
    );
    test(
      '眼前开着那条时说「改到五点」',
      () => rig((r) {
        r.say('改到五点', todoId: 't3');
        expect(r.todos.edits.single.$1, 't3');
        expect(r.todos.edits.single.$2.due, DateTime(2026, 11, 26, 17));
      }),
    );
    test(
      '眼前是张待办的提醒卡，说的就是卡上那条',
      () => rig((r) {
        r.w.cards.cards['cd-1'] = cardOf(ref: 't3');
        r.say('改到五点', cardId: 'cd-1');
        expect(r.todos.edits.single.$1, 't3');
      }),
    );
    test(
      '刚加完一条，「改到五点」说的就是它',
      () => rig((r) {
        r.say('加个待办买鸡蛋');
        final id = r.todos.all.last.id;
        r.say('改到五点');
        expect(r.todos.edits.single.$1, id);
      }),
    );
    test(
      '记在明天的，「改到九点」是明天九点，不是今晚',
      () => rig((r) {
        r.todos.all.add(todo('t4', '交房租', due: DateTime(2026, 11, 27, 17)));
        final p = r.say('把交房租改到九点');
        expect(r.todos.edits.single.$2.due, DateTime(2026, 11, 27, 9));
        expect(p.body, '明天 09:00 提醒你。', reason: '不能带着「按 21:00 算的」那句');
        r.say('把交房租推迟到六点');
        expect(r.todos.laters.single, ('t4', DateTime(2026, 11, 27, 18)));
      }),
    );
    test(
      '隔了十分钟再说，就不猜了',
      () => rig((r) {
        r.say('加个待办买鸡蛋');
        r.t.elapse(const Duration(minutes: 11));
        final p = r.say('改到五点');
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '说的是哪一条？', '说全一点，比如「把交报告改到明天九点」。'));
        expect(r.todos.edits, isEmpty);
      }),
    );
    test(
      '好几条都像：问是哪一条，不替他挑',
      () => rig((r) {
        r.todos.all.add(todo('t4', '交市场评审报告'));
        final p = r.say('把评审报告推迟到后天');
        expect(p.phase, EAiPhase.fail);
        expect('${p.head}。${p.body}', allOf(contains('2 条都像'), contains('交市场评审报告'), contains('哪一条')));
        expect(r.todos.laters, isEmpty);
      }),
    );
    test(
      '没有这条',
      () => rig((r) {
        final p = r.say('把洗衣服推迟一小时');
        expect((p.phase, p.head), (EAiPhase.fail, '没找到这条待办'));
      }),
    );
    test(
      '说的是日程：告诉他去哪改',
      () => rig((r) {
        final p = r.say('把产品评审推迟到四点', page: 'today');
        expect('${p.head}${p.body}', contains('日程在这里改不了'));
      }, before: (r) => r.todos.all.clear()),
    );
    test(
      '换内容',
      () => rig((r) {
        final p = r.say('把买牛奶改成买豆浆');
        expect(r.todos.edits.single.$2.title, '买豆浆');
        expect((p.kicker, p.head), ('改好了', '买豆浆'));
      }),
    );
    test(
      '没听准时间就不动它',
      () => rig((r) {
        final p = r.say('把买牛奶推迟到昨天');
        expect(p.phase, EAiPhase.fail);
        expect(r.todos.edits, isEmpty);
        expect(r.todos.laters, isEmpty);
      }),
    );
  });

  test(
    '完成一条',
    () => rig((r) {
      final p = r.say('牛奶买了');
      expect((p.kicker, p.head, p.undo), ('已完成', '买牛奶', true));
      expect(r.todos.byId('t3')!.state, ETodoState.done);
      r.undoOnClip('rq-1');
      expect(r.todos.byId('t3')!.state, ETodoState.open);
    }),
  );

  group('叫车：永远先估价，再等他按', () {
    test(
      '估好价出确认卡，钱还没花',
      () => rig((r) {
        r.trips.after = ride(ERideSt.estimate, direct: true);
        final p = r.say('帮我打个车去虹桥机场');
        expect(r.trips.rides.single, (eventId: null, dest: '虹桥机场', product: null));
        expect((p.phase, p.kicker, p.head), (EAiPhase.needConfirm, '打车 · 等你确认', '快车 · 约 ¥38'));
        expect(p.body, '去虹桥机场 · 路上约 35 分钟 · 上车点：公司南门');
        expect(btns(p), [btn('确认叫车', 'ride_order', 'ac-ride'), btn('先不叫')]);
        expect((p.keep, p.undo, p.record), (true, null, null));
        expect(r.acts.runs, isEmpty);
      }),
    );
    test(
      '没开直接下单：按钮只把人送到手机滴滴',
      () => rig((r) {
        r.trips.after = ride(ERideSt.estimate);
        final p = r.say('帮我打个车去虹桥机场');
        expect(btns(p)!.first, btn('去手机滴滴确认', 'ride_open', 'ac-ride'));
      }),
    );
    test(
      '说的是日程里的地方',
      () => rig((r) {
        r.trips.after = ride(ERideSt.estimate, direct: true);
        r.say('叫车去晚饭的地方');
        expect(r.trips.rides.single, (eventId: 'e2', dest: null, product: null));
      }),
    );
    test(
      '眼前开着一场日程，光说「叫车」就是去那儿',
      () => rig((r) {
        r.say('叫车', eventId: 'e3');
        expect(r.trips.rides.single.eventId, 'e3');
      }),
    );
    test(
      '刚估过价，「改成专车」是同一趟换车型',
      () => rig((r) {
        r.trips
          ..after = ride(ERideSt.estimate, direct: true)
          ..current = ride(ERideSt.estimate);
        r.say('改成专车');
        expect(r.trips.rides.single, (eventId: null, dest: '虹桥机场', product: '专车'));
      }),
    );
    test(
      '光说「叫车」不沿用上一趟的地方',
      () => rig((r) {
        r.trips.current = ride(ERideSt.estimate);
        r.say('叫车');
        expect(r.trips.rides.single.dest, isNull);
      }),
    );
    test(
      '说了以后的时间：滴滴不能提前叫，记成到点提醒',
      () => rig((r) {
        final p = r.say('明天早上八点叫车去机场');
        expect(r.trips.rides, isEmpty);
        expect(
          (r.todos.drafts.single.title, r.todos.drafts.single.due),
          ('叫车去机场', DateTime(2026, 11, 27, 8)),
        );
        expect((p.kicker, p.body), ('已加待办', '滴滴不能提前叫，到时候我提醒你。明天 08:00 提醒你。'));
      }),
    );
    test(
      '没接滴滴',
      () => rig((r) {
        r.w.hub.ride = null;
        final p = r.say('帮我打个车去虹桥机场');
        expect((p.phase, p.head), (EAiPhase.fail, '还没接上滴滴'));
        expect(btns(p), [btn('去手机上填', 'open_phone', 'setup:didi')]);
        expect(r.trips.rides, isEmpty);
      }),
    );
    test(
      '估价报错、没说去哪：原话告诉他',
      () => rig((r) {
        r.trips.fail = const BrainError('没说去哪。再说一遍，带上地点，比如「叫车去机场」。', code: 'no_dest');
        final p = r.say('叫车');
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '没说去哪', '再说一遍，带上地点，比如「叫车去机场」。'));
      }),
    );
    test(
      '叫车模块要他挑上车点这类，只把话带到',
      () => rig((r) {
        r.trips.answer = '有两个虹桥。在背夹上选一个。';
        final p = r.say('帮我打个车去虹桥');
        expect((p.phase, p.head, p.body), (EAiPhase.result, '有两个虹桥', '在背夹上选一个。'));
      }),
    );
  });

  group('按确认', () {
    Rig ready(Rig r) {
      r.trips.after = ride(ERideSt.estimate, direct: true);
      r.say('帮我打个车去虹桥机场');
      return r;
    }

    test(
      '在手机上按：带 confirmed 去办，办成了背夹那张也收起来',
      () => rig((r) {
        ready(r);
        r.acts.on(ERun.rideOrder, (a) => a.put(EActSt.submitted, text: '正在找司机。'));
        expect([for (final b in r.top.buttons) b.label], ['确认叫车', '先不叫']);
        r.run(() => r.m.press('rq-1', 0));
        final run = r.acts.runs.single;
        expect((run.run, run.ref, run.arg, run.confirmed), (ERun.rideOrder, 'ac-ride', 'ac-ride', true));
        expect((r.top.st, r.top.kicker, r.top.body), (TalkSt.done, '打车', '正在找司机。'));
        expect(r.top.buttons, isEmpty);
        expect((r.puts('rq-1').last.phase, r.puts('rq-1').last.btns), (EAiPhase.result, null));
      }),
    );
    test(
      '办的时候再按一次：不办第二遍',
      () => rig((r) {
        ready(r);
        r.acts.on(ERun.rideOrder, (a) async {
          await Future<void>.delayed(const Duration(seconds: 3));
          await a.put(EActSt.submitted);
        });
        r.m.press('rq-1', 0);
        r.t.elapse(const Duration(seconds: 1));
        expect(r.fail(() => r.m.press('rq-1', 0)).text, contains('过期'));
        r.t.elapse(const Duration(seconds: 5));
        expect(r.acts.runs, hasLength(1));
        expect(r.fail(() => r.m.press('rq-1', 0)).code, 'stale');
      }),
    );
    test(
      '说不准办成没有：让他去看，不给「再办一次」',
      () => rig((r) {
        ready(r);
        r.acts.on(ERun.rideOrder, (a) => a.put(EActSt.unknown, text: '滴滴没回话，去滴滴里看看叫上没有。'));
        r.run(() => r.m.press('rq-1', 0));
        expect((r.top.st, r.top.body, r.top.canAgain), (TalkSt.failed, '滴滴没回话，去滴滴里看看叫上没有。', false));
      }),
    );
    test(
      '价格变了还要再按：按钮回来',
      () => rig((r) {
        ready(r);
        r.acts.on(ERun.rideOrder, (a) => a.put(EActSt.needConfirm, text: '涨到 ¥45 了，还叫吗？'));
        r.run(() => r.m.press('rq-1', 0));
        expect((r.top.st, r.top.body), (TalkSt.needConfirm, '涨到 ¥45 了，还叫吗？'));
        expect([for (final b in r.top.buttons) b.label], ['确认叫车', '先不叫']);
      }),
    );
    test(
      '在背夹上按：这边收起来，手机上不能再按',
      () => rig((r) {
        ready(r);
        r.w.bus.push(
          const PushActDo(actId: 'x', run: ERun.rideOrder, arg: 'ac-ride', confirmed: true, at: 0),
        );
        r.t.elapse(const Duration(milliseconds: 100));
        expect(r.top.st, TalkSt.done);
        expect(r.top.buttons, isEmpty);
        expect(r.top.body, startsWith('按了「确认叫车」。'));
        expect(r.acts.runs, isEmpty, reason: '背夹上按的由办事的模块去办');
        r.t.elapse(const Duration(minutes: 6));
        expect(r.top.st, TalkSt.done);
      }),
    );
    test(
      '背夹发来的没带确认，或者是别的单子：不动',
      () => rig((r) {
        ready(r);
        for (final p in const [
          PushActDo(actId: 'x', run: ERun.rideOrder, arg: 'ac-ride', confirmed: false, at: 0),
          PushActDo(actId: 'y', run: ERun.rideOrder, arg: 'ac-other', confirmed: true, at: 0),
        ]) {
          r.w.bus.push(p);
          r.t.elapse(const Duration(milliseconds: 100));
        }
        expect(r.top.st, TalkSt.needConfirm);
      }),
    );
    test(
      '按「先不叫」',
      () => rig((r) {
        ready(r);
        r.run(() => r.m.press('rq-1', 1));
        expect((r.top.st, r.top.kicker, r.top.body), (TalkSt.undone, '打车', '没确认，没有办。'));
        expect(r.acts.runs, isEmpty);
        expect((r.puts('rq-1').last.phase, r.puts('rq-1').last.btns), (EAiPhase.result, null));
      }),
    );
    test(
      '嘴上说「好的」「谢谢」不算：把按钮再递一次，上一张作废，绝不替他叫',
      () => rig((r) {
        for (final (i, words) in ['好的', '确认叫车', '谢谢'].indexed) {
          ready(r);
          final p = r.say(words);
          expect((p.phase, p.head), (EAiPhase.needConfirm, '快车 · 约 ¥38'), reason: words);
          expect(p.body, startsWith('还没办，要按一下「确认叫车」。去虹桥机场'));
          expect(btns(p), [btn('确认叫车', 'ride_order', i == 0 ? 'ac-ride' : 'ac-ride-${i + 1}'), btn('先不叫')]);
          expect([for (final e in r.list.take(2)) e.st], [TalkSt.needConfirm, TalkSt.undone]);
          expect(r.acts.runs, isEmpty);
          r.run(() => r.m.press(r.top.id, 1));
        }
      }),
    );
    test(
      '连说两次「好的」，提醒的话不叠两遍',
      () => rig((r) {
        ready(r);
        r.say('好的');
        expect('还没办'.allMatches(r.say('好的').body!), hasLength(1));
      }),
    );
    test(
      '没有等着确认的时候说「好的」',
      () => rig((r) {
        expect((r.say('好的').head, r.say('好的').body), ('好', '有事再按住说。'));
        expect(r.say('确认').body, '现在没有等你确认的。有事再按住说。');
      }),
    );
    test(
      '说「算了」：那件不办了，手机和背夹上都不能再按',
      () => rig((r) {
        ready(r);
        r.acts.on(ERun.rideCancel, (a) => a.put(EActSt.success, text: '没有下单，没有产生费用。'));
        final p = r.say('算了');
        expect((p.phase, p.head, p.body), (EAiPhase.result, '好，先不叫了', '没有下单，没有产生费用。'));
        final run = r.acts.runs.single;
        expect((run.run, run.ref, run.confirmed), (ERun.rideCancel, 'ac-ride', true), reason: '背夹上那份价格也收掉');
        expect((r.entry('rq-1').st, r.entry('rq-1').body), (TalkSt.undone, '没确认，没有办。'));
        expect(r.puts('rq-1').last.btns, isNull);
        expect(r.fail(() => r.m.press('rq-1', 0)).code, 'stale');
      }),
    );
    test(
      '问的就是要不要取消，再说一声「取消」是催着办，不是算了',
      () => rig((r) {
        r.trips.current = ride(ERideSt.called, cancelFee: '现在取消要付 ¥5');
        r.say('取消叫车');
        final p = r.say('取消');
        expect(
          (p.phase, p.head, p.body),
          (EAiPhase.needConfirm, '取消这趟车？', '还没办，要按一下「确认取消」。司机已经接单。现在取消要付 ¥5。'),
        );
        expect(r.acts.runs, isEmpty);
      }),
    );
    test(
      '换了车型又估一次：只留最新那张，上一张的价钱不能再按',
      () => rig((r) {
        ready(r);
        r.say('改成专车');
        expect([for (final e in r.list) e.st], [TalkSt.needConfirm, TalkSt.undone]);
        expect(r.trips.rides.last.product, '专车');
        expect(r.fail(() => r.m.press('rq-1', 0)).code, 'stale');
      }),
    );
    test(
      '两件不相干的都等着确认：互不影响',
      () => rig((r) {
        ready(r);
        r.say('不参加', eventId: 'e1');
        expect([for (final e in r.list) e.buttons.first.label], ['确认不参加', '确认叫车']);
        // 先说不参加又改口：只留后说的。
        r.say('参加', eventId: 'e1');
        expect(
          [for (final e in r.list) (e.st, e.buttons.length)],
          [(TalkSt.needConfirm, 2), (TalkSt.undone, 0), (TalkSt.needConfirm, 2)],
        );
      }),
    );
    test(
      '五分钟没人按就作废',
      () => rig((r) {
        ready(r);
        r.t.elapse(const Duration(minutes: 4, seconds: 50));
        expect(r.top.st, TalkSt.needConfirm);
        r.t.elapse(const Duration(seconds: 20));
        expect(r.top.st, TalkSt.undone);
        expect(r.top.buttons, isEmpty);
        expect(r.fail(() => r.m.press('rq-1', 0)).code, 'stale');
        expect(r.acts.runs, isEmpty);
      }),
    );
  });

  test(
    '说了几点叫车却没听准：不当成现在就叫',
    () => rig((r) {
      final p = r.say('除夕叫车去机场');
      expect((p.phase, p.head), (EAiPhase.fail, '没听准几点叫车'));
      expect(p.body, '农历的日子我还不会算，说公历几月几号我才记得准。要现在就叫，说「叫个车去机场」这样就行。');
      expect(r.trips.rides, isEmpty);
      expect(r.todos.drafts, isEmpty);
    }),
  );

  group('取消叫车', () {
    test(
      '没有在叫的车',
      () => rig((r) {
        expect(r.say('取消叫车').head, '现在没有在叫的车');
        expect(r.acts.runs, isEmpty);
      }),
    );
    test(
      '只是估过价：直接收掉',
      () => rig((r) {
        r.trips.after = ride(ERideSt.estimate, direct: true);
        r.say('帮我打个车去虹桥机场');
        r.acts.on(ERun.rideCancel, (a) => a.put(EActSt.success, text: '没有下单，没有产生费用。'));
        final p = r.say('取消叫车');
        expect((p.phase, p.head, p.body), (EAiPhase.result, '好，先不叫了', '没有下单，没有产生费用。'));
        // 不带确认会被办事模块拦下来反问「要取消这辆车吗」，那是问已经叫上的车。
        expect(r.acts.runs.single.confirmed, isTrue);
        expect(r.entry('rq-1').st, TalkSt.undone, reason: '那颗「确认叫车」也跟着作废');
      }),
    );
    test(
      '已经叫上了：说清楚要不要钱，等他确认',
      () => rig((r) {
        r.trips.current = ride(ERideSt.called, cancelFee: '现在取消要付 ¥5');
        final p = r.say('取消叫车');
        expect((p.phase, p.head, p.body), (EAiPhase.needConfirm, '取消这趟车？', '司机已经接单。现在取消要付 ¥5。'));
        expect(btns(p), [btn('确认取消', 'ride_cancel', 'ac-ride'), btn('先不取消')]);
        expect(r.acts.runs, isEmpty);
      }),
    );
    test(
      '收价格的这一会儿，在别处已经叫上了：照样要问',
      () => rig((r) {
        r.trips.current = ride(ERideSt.estimate, direct: true);
        r.acts.on(ERun.rideCancel, (a) {
          r.trips.current = ride(ERideSt.match);
          return a.put(EActSt.needConfirm, text: '要取消这趟车吗？');
        });
        final p = r.say('取消叫车');
        expect((p.phase, p.head, p.body), (EAiPhase.needConfirm, '取消这趟车？', '还没有司机接单，取消以后不会再找。'));
        expect(btns(p), [btn('确认取消', 'ride_cancel', 'ac-ride'), btn('先不取消')]);
      }),
    );
    test(
      '已经上车了、说不准取消没有：照实说',
      () => rig((r) {
        r.trips.current = ride(ERideSt.trip);
        r.acts.on(ERun.rideCancel, (a) => a.put(EActSt.failed, text: '上车以后不能在这里取消。要改行程，去滴滴 App。'));
        var p = r.say('取消叫车');
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '上车以后不能在这里取消', '要改行程，去滴滴 App。'));

        r.acts.fns.remove(ERun.rideCancel);
        r.acts.on(ERun.rideCancel, (a) => a.put(EActSt.unknown, text: '去手机滴滴里看看这一单还在不在。'));
        p = r.say('取消叫车');
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '说不准取消了没有', '去手机滴滴里看看这一单还在不在。'));
        expect(r.top.canAgain, isFalse);
      }),
    );
  });

  group('比价', () {
    test(
      '城市、日子、直飞',
      () => rig((r) {
        final p = r.say('看看明天去上海的机票');
        expect(r.trips.prices.single, (eventId: null, to: '上海', day: DateTime(2026, 11, 27), direct: null));
        expect((p.kicker, p.head, p.body), ('机票', '最便宜 ¥680', '东航，明天 08:00 起飞，在背夹上能看 3 个方案。'));
        r.say('明天飞北京的直飞航班');
        expect(r.trips.prices.last.direct, isTrue);
      }),
    );
    test(
      '说了从哪飞，跟常住的不一样：查是查了，提醒他看一眼从哪走',
      () => rig((r) {
        final p = r.say('明天从上海到北京的机票');
        expect(r.trips.prices.single.to, '北京');
        expect(p.body, endsWith('能看 3 个方案。出发城市我是按你人在哪算的，看一眼是不是从上海走。'));
        r.w.k.prefs.value = const Prefs(homeCity: '上海市');
        expect(r.say('明天从上海到北京的机票').body, endsWith('能看 3 个方案。'));
      }),
    );
    test(
      '没说去哪：交给比价模块，它知道背夹上开着哪份、最近要出哪趟远门；都没有就照它的话说',
      () => rig((r) {
        r.trips.fail = const BrainError('没看到要出远门的日程。可以说「看看周五去上海的机票」。', code: 'no_trip');
        final p = r.say('比价');
        expect(r.trips.prices.single, (eventId: null, to: null, day: null, direct: null));
        expect((p.phase, p.kicker, p.head, p.body), (EAiPhase.fail, '机票', '没看到要出远门的日程', '可以说「看看周五去上海的机票」。'));
      }),
    );
    test(
      '没接上',
      () => rig((r) {
        r.w.hub.flights = [];
        expect(r.say('看看明天去上海的机票').head, '还没接上比价');
      }),
    );
  });

  group('名片', () {
    test(
      '1.6 秒后自己亮，只带一次',
      () => rig((r) {
        r.w.bus.state = fakeState(revs: const ClipRevs(cal: 0, todo: 0, set: 0, badge: 3, call: 0));
        final p = r.say('亮出名片');
        expect((p.phase, p.head), (EAiPhase.result, '名片亮出来了'));
        expect(p.auto!.toJson(), {'type': 'badge'});
        r.hold(req: 'rq-1');
        r.t.elapse(const Duration(seconds: 1));
        expect(r.puts('rq-1').last.auto, isNull, reason: '重复送的不能让名片又亮一次');
      }),
    );
    test(
      '还没有名片',
      () => rig((r) {
        final p = r.say('亮出名片');
        expect((p.phase, p.body, p.auto), (EAiPhase.fail, '先在 App 里做一张名片。', null));
      }),
    );
    test(
      '在手机上问的就在手机上打开',
      () => rig((r) {
        r.w.bus.state = fakeState(revs: const ClipRevs(cal: 0, todo: 0, set: 0, badge: 3, call: 0));
        final e = r.type('亮出名片');
        expect([for (final b in e.buttons) b.toJson()], [btn('打开名片', 'open_phone', 'badge')]);
        r.run(() => r.m.press(e.id, 0));
        expect((r.acts.runs.single.run, r.acts.runs.single.arg), (ERun.openPhone, 'badge'));
      }),
    );
  });

  group('录音', () {
    test(
      '开始：带上正在开的会；撤销就停掉并删掉',
      () => rig((r) {
        r.t.elapse(const Duration(minutes: 25));
        final p = r.say('开始录音');
        expect(r.records.started.single, (title: '产品评审', eventId: 'e1'));
        expect((p.head, p.body, p.undo), ('开始录音了', '产品评审。要停就按一下背夹的左键。', true));
        final id = r.records.live!.id;
        final after = r.undoOnClip('rq-1');
        expect(r.records.live, isNull);
        expect(r.records.removed, [id]);
        expect((after.single.kicker, after.single.body), ('已撤销', '录音停了，刚录的几秒也删掉了。'));
      }),
    );
    test(
      '录得太短背夹自己就不留，撤销照样算成',
      () => rig((r) {
        r.say('开始录音');
        r.records.stopFail = const BrainError('录得太短，没有留下。', code: 'too_short');
        final p = r.undoOnClip('rq-1').single;
        expect((p.phase, p.body), (EAiPhase.result, '录音停了，没有留下。'));
      }),
    );
    test(
      '已经在录',
      () => rig((r) {
        r.records.live = const LiveRec('r1');
        expect(r.say('开始录音').head, '已经在录了');
        expect(r.records.started, isEmpty);
      }),
    );
    test(
      '停止',
      () => rig((r) {
        expect(r.say('停止录音').head, '现在没在录');
        r.records.live = const LiveRec('r1');
        expect(r.say('停止录音').head, '录音停了');
        expect(r.records.stops, 1);
      }),
    );
  });

  group('会议', () {
    test(
      '快开始的直接在手机上打开，不说「已入会」',
      () => rig((r) {
        r.t.elapse(const Duration(minutes: 20));
        r.acts.on(ERun.dingJoin, (a) => a.put(EActSt.handedOff));
        final p = r.say('进会');
        expect((r.acts.runs.single.run, r.acts.runs.single.ref), (ERun.dingJoin, 'e1'));
        expect((p.head, p.body), ('已在手机上打开', '产品评审'));
      }),
    );
    test(
      '手机在后台：让他去点通知',
      () => rig((r) {
        r.t.elapse(const Duration(minutes: 20));
        r.acts.on(ERun.dingJoin, (a) => a.put(EActSt.needPhone));
        expect(r.say('进会').head, '去手机上点一下');
      }),
    );
    test(
      '还早：先问一声',
      () => rig((r) {
        final p = r.say('进会');
        expect((p.phase, p.head), (EAiPhase.result, '今天 14:30 才开始'));
        expect(btns(p), [btn('现在就进', 'ding_join', 'e1')]);
        expect(r.acts.runs, isEmpty);
      }),
    );
    test(
      '没打开',
      () => rig((r) {
        r.t.elapse(const Duration(minutes: 20));
        r.acts.on(ERun.dingJoin, (a) => a.put(EActSt.failed, text: '手机上没装钉钉。'));
        final p = r.say('进会');
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '会议没打开', '手机上没装钉钉。'));
      }),
    );
    test(
      '说的那场没有线上入口',
      () => rig((r) {
        final p = r.say('参加客户拜访');
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '这场会没有线上入口', '客户拜访在南山智园。'));
      }),
    );
    test(
      '回复参加：别人会看到，先问',
      () => rig((r) {
        final p = r.say('回复参加');
        expect((p.phase, p.head, p.body), (EAiPhase.needConfirm, '回复「参加」？', '今天 14:30 · 产品评审。发起人会看到。'));
        expect(btns(p), [btn('确认参加', 'ding_accept', 'e1'), btn('先不回复')]);
        expect(r.w.agenda.replies, isEmpty);
        expect(r.acts.runs, isEmpty);
      }),
    );
    test(
      '不参加也一样；眼前开着哪场就是哪场',
      () => rig((r) {
        final p = r.say('不参加', eventId: 'e3');
        expect(btns(p)!.first, btn('确认不参加', 'ding_decline', 'e3'));
      }),
    );
    test(
      '不是钉钉的、没连钉钉的、回复过的',
      () => rig((r) {
        expect(r.say('不参加', eventId: 'e2').head, '这场不能在这里回复');
        r.w.agenda.events.value = [event('e1', '评审', DateTime(2026, 11, 26, 15), reply: Reply.accepted)];
        expect(r.say('参加', eventId: 'e1').head, '已经回复过参加了');
        r.w.hub.calendar = null;
        expect(r.say('参加', eventId: 'e1').head, '还没连上钉钉');
      }),
    );
  });

  group('闪记', () {
    test(
      '存进「记录」，背夹那边也留；撤销就删掉',
      () => rig((r) {
        final p = r.say('记一下客户说合同下周给，价格不变');
        expect((p.kicker, p.head, p.body), ('记好了', '客户说合同下周给', '客户说合同下周给，价格不变'));
        expect((p.record, p.undo), (ERecKind.memo, true));
        final s = r.records.saved.single;
        expect((s.rec.kind, s.rec.title, s.body), (ERecKind.memo, '客户说合同下周给', '客户说合同下周给，价格不变'));
        expect(s.rec.id, matches(RegExp(r'^m261126-1400-[0-9a-f]{4}$')));
        expect(r.undoOnClip('rq-1').single.body, '闪记删掉了。');
        expect(r.records.saved, isEmpty);
      }),
    );
    test(
      'kind=memo：整句都记，不去猜要不要办事',
      () => rig((r) {
        final p = r.say('叫车去机场', kind: EVoiceKind.memo);
        expect((p.record, p.body), (ERecKind.memo, '叫车去机场'));
        expect(r.trips.rides, isEmpty);
      }),
    );
  });

  group('回拨', () {
    test(
      '眼前那通',
      () => rig((r) {
        expect(r.say('回拨', callId: 'cl-1').head, '拨号盘打开了');
        expect(r.w.calls.back, ['cl-1']);
      }),
    );
    test(
      '待办里「给张三回电话」',
      () => rig((r) {
        r.todos.all.add(todo('t9', '回电 · 张三', action: const ClipAction(type: EActionType.callback)));
        r.say('给张三回电话');
        expect(r.w.calls.back, ['t9']);
      }),
    );
    test(
      '不知道是哪通',
      () => rig((r) {
        final p = r.say('回拨');
        expect((p.phase, p.head), (EAiPhase.fail, '没找到要回的电话'));
        expect(r.w.calls.back, isEmpty);
      }),
    );
  });

  group('一句话里好几件事', () {
    test(
      '不花钱的先办，花钱的单独等确认；待办照样能撤',
      () => rig((r) {
        r.trips.after = ride(ERideSt.estimate, direct: true);
        final p = r.say('叫车去虹桥，再提醒我带电脑');
        expect(r.todos.drafts.single.title, '带电脑');
        expect((p.phase, p.head), (EAiPhase.needConfirm, '快车 · 约 ¥38'));
        expect(p.body, endsWith('已加待办：带电脑。'));
        expect(btns(p)!.first['label'], '确认叫车');
        expect(p.undo, isTrue);
        r.run(() => r.m.press('rq-1', 1));
        expect((r.top.st, r.top.head, r.top.body), (TalkSt.done, '已加待办：带电脑', '另一件没确认，没有办。'));
      }),
    );
    test(
      '都不用确认的：一张卡说完，一次全撤',
      () => rig((r) {
        final p = r.say('加个待办买鸡蛋，再提醒我带电脑');
        expect((p.phase, p.head, p.body), (EAiPhase.result, '办好了 2 件', '已加待办：买鸡蛋；已加待办：带电脑。'));
        expect(r.todos.all, hasLength(5));
        r.undoOnClip('rq-1');
        expect(r.todos.all, hasLength(3));
      }),
    );
    test(
      '两句都是在问：两个回答都要有内容，不能只说「办好了 2 件」',
      () => rig((r) {
        var p = r.say('今天有什么会？再看看待办。');
        expect((p.kicker, p.head, p.record), ('日程', '今天有 2 件', ERecKind.chat));
        expect(p.body, '14:30 产品评审；18:30 和王总吃饭。还有 3 件没做：交产品评审报告（今天 17:00）；给张三回电话；买牛奶。');
        p = r.say('提醒我带电脑，再看看明天有什么会');
        expect((p.head, p.body, p.undo), ('10:00 · 客户拜访', '明天就这一件。地点：南山智园。已加待办：带电脑。', true));
      }),
    );
    test(
      '要确认的和问的一起说：确认的那张卡上也有回答',
      () => rig((r) {
        r.trips.after = ride(ERideSt.estimate, direct: true);
        final p = r.say('帮我打个车去虹桥机场，顺便看看明天有什么会');
        expect((p.phase, p.head), (EAiPhase.needConfirm, '快车 · 约 ¥38'));
        expect(p.body, endsWith('10:00 · 客户拜访：明天就这一件。地点：南山智园。'));
      }),
    );
    test(
      '里面有一条闪记：手机上单独存好，不让背夹拿这张卡再存一份「办好了 2 件」',
      () => rig((r) {
        r.calls([
          ('save_memo', {}),
          ('add_todo', {'title': '带电脑'}),
        ]);
        final p = r.say('门禁密码记着是一二三四哈出门的时候得把电脑带上');
        expect((p.head, p.record, p.undo), ('办好了 2 件', null, true));
        expect(r.records.saved.single.rec.kind, ERecKind.memo);
        r.undoOnClip('rq-1');
        expect(r.records.saved, isEmpty);
        expect(r.todos.all, hasLength(3));
      }),
    );
    test(
      '后面那件的模块崩了：前面办好的照样算，也能撤',
      () => rig((r) {
        r.trips.fail = StateError('坏了');
        final p = r.say('提醒我带电脑，然后看看明天去上海的机票');
        expect((p.phase, p.head, p.undo), (EAiPhase.result, '办好了 1 件，1 件没成', true));
        expect(p.body, '已加待办：带电脑；没办成：手机上出了点问题。');
        r.undoOnClip('rq-1');
        expect(r.todos.all, hasLength(3));
      }),
    );
    test(
      '有一件没成：说清楚哪件',
      () => rig((r) {
        r.w.hub.flights = [];
        final p = r.say('看看明天去上海的机票，再提醒我带电脑');
        expect((p.phase, p.head), (EAiPhase.result, '办好了 1 件，1 件没成'));
        expect(p.body, '没办成：还没接上比价；已加待办：带电脑。');
      }),
    );
    test(
      '两件都要确认：两颗按钮，按一颗另一颗还等着',
      () => rig((r) {
        r.trips
          ..current = ride(ERideSt.called)
          ..after = ride(ERideSt.called);
        r.calls([
          ('cancel_ride', {}),
          ('reply_meeting', {'event': 1, 'yes': false}),
        ]);
        final p = r.say('那个车我不想要了给我退了评审会我也去不成了回一声');
        expect((p.phase, p.head), (EAiPhase.needConfirm, '两件事等你确认'));
        expect([for (final b in p.btns!) b.label], ['确认取消', '确认不参加', '都先不办']);
        expect(r.acts.runs, isEmpty);
        r.run(() => r.m.press('rq-1', 0));
        expect(r.acts.runs.single.run, ERun.rideCancel);
        expect(r.top.st, TalkSt.needConfirm);
        expect([for (final b in r.top.buttons) b.label], ['确认不参加', '都先不办']);
        r.run(() => r.m.press('rq-1', 0));
        expect(r.acts.runs.last.run, ERun.dingDecline);
        expect(r.top.st, TalkSt.done);
      }),
    );
  });

  test(
    '连着说两句：按说的先后办，后一句说的是前一句刚加的',
    () => rig((r) {
      r.todos.took = const Duration(seconds: 2);
      r.stt.answers
        ..clear()
        ..addAll(['加个待办买鸡蛋', '改到五点']);
      final a = r.hold();
      r.voice(a);
      r.letGo(a);
      final b = r.hold();
      r.voice(b);
      r.letGo(b);
      r.t.elapse(const Duration(seconds: 10));
      final egg = r.todos.all.last;
      expect((egg.title, egg.due), ('买鸡蛋', toSec(DateTime(2026, 11, 26, 17))));
      expect(r.puts(a).last.head, '买鸡蛋');
      expect((r.puts(b).last.kicker, r.puts(b).last.head), ('改好了', '买鸡蛋'));
    }),
  );

  group('录音时说的备注', () {
    const at = Duration(minutes: 12, seconds: 5);
    test(
      '正录着的那场：挂到时间点，原话给背夹自己挂',
      () => rig((r) {
        r.records.live = const LiveRec('r261126-1400-0001');
        final p = r.say(
          '这里要补一张图',
          kind: EVoiceKind.note,
          recId: 'r261126-1400-0001',
          recMs: at.inMilliseconds,
        );
        expect(r.records.notes, [('r261126-1400-0001', at, '这里要补一张图')]);
        expect((p.kicker, p.head, p.body, p.say), ('私人备注', '已挂到会议时间点', '这里要补一张图', '这里要补一张图'));
        expect(r.w.bus.sent<MarkPutReq>(), isEmpty);
        expect(r.board, isEmpty, reason: '备注只给自己看，不上主页的对话');
        final s = r.traces(TraceName.pttThink).single;
        expect((s.ok, s.b), (true, 0), reason: '不用大模型，也要记，不然会被说成断在「想」');
      }),
    );
    test(
      '不拿去办事，哪怕听着像',
      () => rig((r) {
        r.records.live = const LiveRec('r1');
        r.say('叫车去机场', kind: EVoiceKind.note, recId: 'r1', recMs: 1000);
        expect(r.trips.rides, isEmpty);
        expect(r.records.notes.single.$3, '叫车去机场');
      }),
    );
    test(
      '说的是「停止录音」：也记下，并教他怎么停',
      () => rig((r) {
        r.records.live = const LiveRec('r1');
        final p = r.say('停止录音', kind: EVoiceKind.note, recId: 'r1', recMs: 1000);
        expect(p.body, '停止录音。要停录音，按一下左键。');
        expect(r.records.stops, 0);
      }),
    );
    test(
      '没连手机时录的那场：文字写回背夹；手机上还没有那场也不算错',
      () => rig((r) {
        r.records.noteFail = const BrainError('找不到这条记录。', code: 'gone');
        final p = r.say('这里要补一张图', kind: EVoiceKind.note, recId: 'r-old', recMs: 5000);
        expect(p.phase, EAiPhase.result);
        expect(r.w.bus.sent<MarkPutReq>().single.toJson(), {
          'op': 'mark_put',
          'id': 'r-old',
          'ms': 5000,
          'kind': 'note',
          'text': '这里要补一张图',
        });
      }),
    );
    test(
      '写回时断了线：连上再写，写成就不再写',
      () => rig((r) {
        r.hears('这里要补一张图');
        final id = r.hold(kind: EVoiceKind.note, recId: 'r-old', recMs: 5000);
        r.voice(id);
        r.letGo(id);
        r.down();
        r.t.elapse(const Duration(minutes: 5));
        expect(r.w.bus.sent<MarkPutReq>(), isEmpty);
        r
          ..up()
          ..down()
          ..up();
        expect(r.w.bus.sent<MarkPutReq>(), hasLength(1));
      }),
    );
    test(
      '正录着的那场挂不上：说没成',
      () => rig((r) {
        r.records
          ..live = const LiveRec('r1')
          ..noteFail = const BrainError('备注没存上。再说一遍。', code: 'disk');
        expect(r.say('补图', kind: EVoiceKind.note, recId: 'r1').phase, EAiPhase.fail);
      }),
    );
  });

  group('对着一张卡说话', () {
    test(
      '改成了：说改成什么，能撤就撤',
      () => rig((r) {
        final o = CarOwner();
        r.w.cards
          ..owners[ECardKind.ride] = o
          ..cards['cd-1'] = cardOf(kind: ECardKind.ride, lux: false);
        final p = r.say('换专车', kind: EVoiceKind.edit, cardId: 'cd-1');
        expect(o.words, ['换专车']);
        expect((p.phase, p.head, p.body, p.undo), (EAiPhase.result, '改成专车了', '约 ¥72。', true));
        expect(r.undoOnClip('rq-1').single.body, '改回原来的条件了。');
        expect(o.words, ['换专车', '换快车']);
        expect(r.top.canAgain, isFalse, reason: '卡片多半已经不是那张了');
      }),
    );
    test(
      '卡改不了、但话本身听得懂：照平常的办',
      () => rig((r) {
        r.w.cards
          ..owners[ECardKind.ride] = CarOwner()
          ..cards['cd-1'] = cardOf(kind: ECardKind.ride, lux: false);
        expect(r.say('明天三点交报告', kind: EVoiceKind.edit, cardId: 'cd-1').kicker, '已加待办');
      }),
    );
    test(
      '都听不懂：说清楚这张卡能怎么改',
      () => rig((r) {
        r.w.cards
          ..owners[ECardKind.ride] = CarOwner()
          ..cards['cd-1'] = cardOf(kind: ECardKind.ride, lux: false);
        final p = r.say('把它弄成蓝色的', kind: EVoiceKind.edit, cardId: 'cd-1');
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '这张卡没改', '没听懂要改什么，你可以说「换专车」。'));
      }),
    );
    test(
      '「算了」「好的」：卡不动，办不办按键说了算',
      () => rig((r) {
        r.w.cards
          ..owners[ECardKind.ride] = CarOwner()
          ..cards['cd-1'] = cardOf(kind: ECardKind.ride, lux: false);
        var p = r.say('算了', kind: EVoiceKind.edit, cardId: 'cd-1');
        expect((p.phase, p.head, p.body), (EAiPhase.result, '好，先放着', '这张卡没动。'));
        p = r.say('好的', kind: EVoiceKind.edit, cardId: 'cd-1');
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '还没办', '要办就按一下左键。'));
        expect(r.acts.runs, isEmpty);
        expect(r.w.cards.puts, 0);
      }),
    );
  });

  group('撤销', () {
    test(
      '十秒内在手机上撤；过了就不给，告诉他去哪改',
      () => rig((r) {
        r.say('加个待办买鸡蛋', wait: const Duration(seconds: 1));
        expect(r.top.canUndo, isTrue);
        r.t.elapse(const Duration(seconds: 10));
        expect(r.top.canUndo, isFalse);
        final e = r.fail(() => r.m.undo('rq-1'));
        expect((e.code, e.text), (ClipErr.expired, '10 秒内才能撤。去「待办」里改。'));
        expect(r.todos.all, hasLength(4));
      }),
    );
    test(
      '背夹在最后一秒按的，推送晚到几秒也算',
      () => rig((r) {
        r.say('加个待办买鸡蛋', wait: const Duration(seconds: 1));
        r.t.elapse(const Duration(seconds: 11));
        final p = r.undoOnClip('rq-1').single;
        expect((p.phase, p.kicker, p.head, p.body), (EAiPhase.result, '已撤销', '买鸡蛋', '待办删掉了。'));
        expect((r.top.st, r.top.body), (TalkSt.undone, '待办删掉了。'));
        expect(r.todos.all, hasLength(3));
        expect(r.board['rq-1']!.undone, isTrue);
      }),
    );
    test(
      '再晚就说清楚没撤',
      () => rig((r) {
        r.say('加个待办买鸡蛋');
        r.t.elapse(const Duration(seconds: 30));
        final p = r.undoOnClip('rq-1').single;
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '没撤成', '10 秒内才能撤。去「待办」里改。'));
        expect(r.todos.all, hasLength(4));
        expect(r.top.st, TalkSt.done, reason: '事情没变，对话也不变');
      }),
    );
    test(
      '撤销的推送来两次、手机上也按了：只撤一次',
      () => rig((r) {
        r.say('加个待办买鸡蛋');
        r.todos.took = const Duration(milliseconds: 300);
        r.w.bus
          ..push(const PushAiUndo(reqId: 'rq-1'))
          ..push(const PushAiUndo(reqId: 'rq-1'));
        r.t.flushMicrotasks();
        r.run(() => r.m.undo('rq-1'));
        r.t.elapse(const Duration(seconds: 1));
        expect(r.todos.all, hasLength(3));
        expect(r.top.body, '待办删掉了。');
      }),
    );
    test(
      '推迟、改时间撤回原样：整条都和原来一样',
      () => rig((r) {
        r.todos.all[0] = Todo.fromJson({
          ...r.todos.all[0].toJson(),
          'note': '发给李娜',
          'pri': 1,
          'repeat': 'weekly',
          'remind_at': toSec(DateTime(2026, 11, 26, 16, 30)),
        });
        final was = r.todos.byId('t1')!.toJson()..remove('updated_at');
        r.say('把交产品评审报告改到明天早上九点');
        expect(r.todos.byId('t1')!.due, toSec(DateTime(2026, 11, 27, 9)));
        r.undoOnClip('rq-1');
        expect(r.todos.byId('t1')!.toJson()..remove('updated_at'), was);
      }),
    );
    test(
      '撤的时候待办模块报错：照实说，过一会儿还能再撤',
      () => rig((r) {
        r.say('加个待办买鸡蛋', wait: const Duration(seconds: 1));
        r.todos.fail = const BrainError('手机空间满了。清出一点再试。', code: 'disk');
        final p = r.undoOnClip('rq-1').single;
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '没撤成', '手机空间满了。清出一点再试。'));
        expect((r.top.st, r.top.canUndo), (TalkSt.done, true));
        r.todos.fail = null;
        r.run(() => r.m.undo('rq-1'));
        expect(r.todos.all, hasLength(3));
      }),
    );
    test(
      '手机上早就没有这一句了',
      () => rig((r) {
        final p = r.undoOnClip('rq-nobody').single;
        expect((p.phase, p.head), (EAiPhase.fail, '没撤成'));
      }),
    );
    test(
      '问一句没有东西可撤',
      () => rig((r) {
        r.say('明天有什么会');
        expect(r.undoOnClip('rq-1').single.body, '这件事没有东西要撤。');
      }),
    );
    test(
      '手机上打字加的，在背夹主页的对话里撤',
      () => rig((r) {
        final e = r.type('加个待办买鸡蛋', wait: const Duration(seconds: 1));
        r.undoOnClip(e.id);
        expect(r.todos.all, hasLength(3));
        expect(r.top.st, TalkSt.undone);
        expect(r.board[e.id]!.undone, isTrue);
      }),
    );
  });

  group('办得慢、办砸了', () {
    test(
      '8 秒、18 秒各说一声，办完再换成真正的结果',
      () => rig((r) {
        r.todos.took = const Duration(seconds: 25);
        final at = <(int, EAiPhase, String?, bool?)>[];
        r.hears('明天三点交报告');
        final id = r.hold();
        r.voice(id);
        final t0 = r.now;
        r.w.bus.on_<AiPutReq>((q) {
          at.add((r.now.difference(t0).inSeconds, q.phase, q.head, q.keep));
          return const Ack();
        });
        r.letGo(id);
        r.t.elapse(const Duration(seconds: 40));
        expect(at, [
          (8, EAiPhase.thinking, '还在办，再等一下', null),
          (18, EAiPhase.result, '还在办，好了告诉你', true),
          (25, EAiPhase.result, '交报告', null),
        ]);
      }),
    );
    test(
      '一分钟还没办完：说不准办成没有，不给「再办一次」',
      () => rig((r) {
        r.todos.took = const Duration(minutes: 5);
        r.say('明天三点交报告', wait: const Duration(seconds: 70));
        expect((r.top.st, r.top.head, r.top.canAgain), (TalkSt.failed, '说不准办成没有', false));
        expect(r.puts('rq-1').last.phase, EAiPhase.fail);
      }),
    );
    test(
      '对方可能已经办了（maybeDone）：也不给「再办一次」',
      () => rig((r) {
        r.trips.fail = const BrainError('滴滴没回话。去滴滴里看一眼。', code: 'timeout', maybeDone: true);
        r.say('叫车去机场');
        expect((r.top.st, r.top.canAgain), (TalkSt.failed, false));
        expect(r.fail(() => r.m.again('rq-1')).code, 'no_again');
      }),
    );
    test(
      '别的模块抛了没想到的错：照样有一句话，不吊着他',
      () => rig((r) {
        r.todos.fail = StateError('boom');
        final p = r.say('明天三点交报告');
        expect((p.phase, p.head), (EAiPhase.fail, '手机上出了点问题'));
        expect(r.w.bus.busyBy, isEmpty);
      }),
    );
  });
}

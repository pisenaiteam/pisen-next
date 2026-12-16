/// 接着说的短句：眼前开着叫车、比价那一屏，或者刚问完一句。「现在」是 2026-11-26 14:00，周四。
library;

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/voice/follow.dart';
import 'package:pn_brain/src/voice/intent.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';
import 'rules_test.dart' show show;

String? on(String said, {ERideSt? car, bool asking = false, String topic = ''}) => follow(
  said,
  scene(ride: car == null ? null : ride(car), asking: asking, topic: topic),
)?.map(show).join(' + ');

void main() {
  group('叫车那一屏开着', () {
    const priced = {
      '取消': '取消叫车',
      '取消吧': '取消叫车',
      '算了': '取消叫车',
      '不叫了': '取消叫车',
      '先不叫了': '取消叫车',
      '不去了': '取消叫车',
      '多少钱？': '问车',
      '还要多久到': '问车',
      '晚十分钟': '叫车 没说去哪 @今天 14:10 再叫',
      '晚十分钟再叫': '叫车 没说去哪 @今天 14:10 再叫',
      '推迟半小时': '叫车 没说去哪 @今天 14:30 再叫',
      '再等十分钟': '叫车 没说去哪 @今天 14:10 再叫',
      '等会儿再叫': '叫车 没说去哪 @大概今天 14:30 再叫',
      '晚点再说': '叫车 没说去哪 @大概今天 15:00 再叫',
      '八点再叫': '叫车 没说去哪 @今天 20:00 再叫',
      '改到八点': '叫车 没说去哪 @今天 20:00 再叫',
      '改去虹桥站': '叫车 虹桥站',
      '去虹桥火车站吧': '叫车 虹桥火车站',
      '不去机场了，去虹桥站': '叫车 虹桥站',
      '目的地改成虹桥站': '叫车 虹桥站',
    };
    priced.forEach((said, want) {
      test('还没叫：「$said」→ $want', () => expect(on(said, car: ERideSt.estimate), want));
    });

    test('不是在说这辆车的，照平常的听', () {
      for (final said in ['明天三点交报告', '提醒我买牛奶', '去吃饭', '去接孩子', '晚上有什么会', '把灯换成白色', '没事', '']) {
        expect(on(said, car: ERideSt.estimate), isNull, reason: said);
      }
    });

    test('已经叫上了：时间、地方改不了，说清楚；取消、问照样', () {
      for (final st in kPlaced) {
        expect(on('晚十分钟', car: st), startsWith('答 车已经叫了，这里改不了。'), reason: st.wire);
        expect(on('改去虹桥站', car: st), startsWith('答 车已经叫了，这里改不了。'), reason: st.wire);
        expect(on('取消', car: st), '取消叫车', reason: st.wire);
        expect(on('到哪了？', car: st), '问车', reason: st.wire);
      }
      expect(on('晚十分钟', car: ERideSt.trip), isNull);
    });

    test('上一句正等着他按确认：「算了」说的是那一句', () {
      expect(on('算了', car: ERideSt.called, asking: true), isNull);
      expect(on('取消', car: ERideSt.called, asking: true), isNull);
      expect(on('到哪了', car: ERideSt.called, asking: true), '问车');
    });

    test('没开着、车已经没了：一句都不认', () {
      for (final said in priced.keys) {
        expect(on(said), isNull, reason: said);
        expect(on(said, car: ERideSt.cancelled), isNull, reason: said);
        expect(on(said, car: ERideSt.none), isNull, reason: said);
      }
    });
  });

  group('刚问完', () {
    const days = {
      '那明天呢': '明天',
      '明天呢？': '明天',
      '后天的呢': '后天',
      '那下周呢': '下周',
      '周五的': '明天',
      '那后天有吗': '后天',
      '明天下午的呢': '明天下午',
    };
    days.forEach((said, day) {
      test('「$said」接着日程、待办', () {
        expect(on(said, topic: kAgenda), '问日程 $day');
        expect(on(said, topic: kTodos), '问待办 $day');
        expect(on(said), isNull, reason: '上一句没问什么，不知道在接哪一句');
      });
    });

    const flights = {
      '那后天呢': '比价 没说去哪 11-28 接着',
      '换成周六的': '比价 没说去哪 11-28 接着',
      '只看直飞': '比价 没说去哪 直飞 接着',
      '有没有直飞的？': '比价 没说去哪 直飞 接着',
      '不要转机的': '比价 没说去哪 直飞 接着',
      '不限直飞': '比价 没说去哪 不限 接着',
      '转机也行': '比价 没说去哪 不限 接着',
      '去广州的呢': '比价 广州 接着',
      '那飞广州的机票呢': '比价 广州 接着',
      '后天去广州的呢': '比价 广州 11-28 接着',
      '后天的直飞有吗': '比价 没说去哪 11-28 直飞 接着',
    };
    flights.forEach((said, want) {
      test('「$said」接着机票', () => expect(on(said, topic: kFlights), want));
    });

    test('说的是新的一件事：照平常的听', () {
      for (final said in ['明天三点交报告', '后天有什么会', '提醒我买牛奶', '明天飞北京的直飞航班', '下午的呢', '好的', '买了']) {
        expect(on(said, topic: kFlights), isNull, reason: said);
      }
      expect(on('明天交报告', topic: kAgenda), isNull);
    });
  });

  group('背夹上：叫车那一屏', () {
    test(
      '车在路上说「取消」：问他要不要取消，不能只回一句「好」',
      () => rig((r) {
        r.trips.current = ride(ERideSt.called, cancelFee: '可能要付取消费');
        final p = r.say('取消', page: 'RIDE', actId: 'ac-ride');
        expect((p.phase, p.head, p.body), (EAiPhase.needConfirm, '取消这趟车？', '司机已经接单。可能要付取消费。'));
        expect(p.btns!.first.run, ERun.rideCancel);
        expect(r.acts.runs, isEmpty);
        // 问过以后再说「算了」，是不取消了。
        final q = r.say('算了', page: 'RIDE', actId: 'ac-ride');
        expect((q.phase, q.head), (EAiPhase.result, '好，先不办了'));
        expect(r.acts.runs, isEmpty);
      }),
    );
    test(
      '对着叫车卡说也一样；「车到哪了」不会被卡片当成改目的地',
      () => rig((r) {
        final o = CarOwner();
        r.w.cards
          ..owners[ECardKind.ride] = o
          ..cards['cd-1'] = cardOf(kind: ECardKind.ride, lux: false);
        r.trips.current = ride(ERideSt.called);
        r.acts.on(ERun.rideCheck, (a) async {
          r.trips.current = ride(ERideSt.called).copyWith(etaMin: 3);
          await a.put(EActSt.success, text: '白色丰田 沪A12345。上车点 公司南门。');
        });
        var p = r.say('车到哪了？', kind: EVoiceKind.edit, page: 'RIDE', cardId: 'cd-1', actId: 'ac-ride');
        expect((p.phase, p.head, p.body), (EAiPhase.result, '司机 3 分钟到', '白色丰田 沪A12345。上车点 公司南门。'));
        p = r.say('取消', kind: EVoiceKind.edit, page: 'RIDE', cardId: 'cd-1', actId: 'ac-ride');
        expect((p.phase, p.head), (EAiPhase.needConfirm, '取消这趟车？'));
        expect(o.words, isEmpty);
      }),
    );
    test(
      '眼前不是这一单（换过了、早没了）：不当成在说车',
      () => rig((r) {
        r.trips.current = ride(ERideSt.called);
        expect(r.say('取消', page: 'RIDE', actId: 'ac-old').head, '好');
        expect(r.say('取消', page: 'HOME').head, '好');
        r.trips.current = null;
        expect(r.say('取消', page: 'RIDE', actId: 'ac-ride').head, '好');
      }),
    );
    test(
      '开着估价说「叫吧」：按钮再递一次，不替他叫',
      () => rig((r) {
        r.trips.current = ride(ERideSt.estimate, direct: true);
        final p = r.say('叫吧', page: 'RIDE', actId: 'ac-ride');
        expect((p.phase, p.head), (EAiPhase.needConfirm, '快车 · 约 ¥38'));
        expect(p.body, startsWith('还没办，要按一下「确认叫车」。去虹桥机场'));
        expect(r.acts.runs, isEmpty);
      }),
    );
  });

  group('估完价接着说', () {
    Rig ready(Rig r) {
      r.trips.after = ride(ERideSt.estimate, direct: true);
      r.say('帮我打个车去虹桥机场');
      r.acts.on(ERun.rideCancel, (a) {
        r.trips.current = null;
        return a.put(EActSt.success, text: '没有下单，没有产生费用。');
      });
      return r;
    }

    test(
      '「晚十分钟再叫」：价格收掉，到点提醒，去的还是那里；不会把刚加的待办推后',
      () => rig((r) {
        r.say('提醒我带电脑');
        ready(r);
        final p = r.say('晚十分钟再叫');
        expect((p.phase, p.kicker, p.head), (EAiPhase.result, '已加待办', '叫车去虹桥机场'));
        expect(p.body, '滴滴不能提前叫，到时候我提醒你。今天 14:10 提醒你。');
        expect(r.todos.drafts.last.due, DateTime(2026, 11, 26, 14, 10));
        expect(r.todos.laters, isEmpty);
        expect(r.todos.edits, isEmpty);
        expect(r.entry('rq-2').st, TalkSt.undone);
        expect(r.fail(() => r.m.press('rq-2', 0)).code, 'stale');
      }),
    );
    test(
      '「改去虹桥站」：重新估，选过的专车还是专车',
      () => rig((r) {
        ready(r);
        r.trips.after = r.trips.after!.copyWith(product: '专车');
        r.say('改成专车');
        final p = r.say('改去虹桥站');
        expect(r.trips.rides.last, (eventId: null, dest: '虹桥站', product: '专车'));
        expect(p.phase, EAiPhase.needConfirm);
        expect([for (final e in r.list) e.st], [TalkSt.needConfirm, TalkSt.undone, TalkSt.undone]);
      }),
    );
    test(
      '换的地方有好几处、要去手机上挑：不能把上一次的价格当成这一次的',
      () => rig((r) {
        ready(r);
        r.trips
          ..after = null
          ..answer = '「万象城」有 3 处都像，在手机上挑一个。';
        final p = r.say('帮我叫车去万象城');
        expect((p.phase, p.head, p.body), (EAiPhase.result, '「万象城」有 3 处都像', '在手机上挑一个。'));
        expect(p.btns, isNull, reason: '这时候给「确认叫车」，去的会是虹桥机场');
      }),
    );
    test(
      '隔久了再说「晚十分钟」：不接了',
      () => rig((r) {
        ready(r);
        r.t.elapse(const Duration(minutes: 11));
        expect(r.say('晚十分钟').head, '说的是哪一条？');
      }),
    );
  });

  group('接着上一句问', () {
    test(
      '日程：「那明天呢」',
      () => rig((r) {
        expect(r.say('今天有什么会？').head, '今天有 2 件');
        expect(r.say('那明天呢？').head, '10:00 · 客户拜访');
        expect(r.say('后天呢？').head, '后天没有日程');
      }),
    );
    test(
      '机票：换日子、换城市、只看直飞，没说到的照上一次',
      () => rig((r) {
        r.say('看看明天去上海的机票');
        r.say('只看直飞');
        r.say('那后天的呢？');
        r.say('去广州的呢？');
        final fri = DateTime(2026, 11, 27), sat = DateTime(2026, 11, 28);
        expect(r.trips.prices, [
          (eventId: null, to: '上海', day: fri, direct: null),
          (eventId: null, to: '上海', day: fri, direct: true),
          (eventId: null, to: '上海', day: sat, direct: true),
          (eventId: null, to: '广州', day: sat, direct: true),
        ]);
      }),
    );
    test(
      '没查成、要他补日子：补上就行，城市不用再说一遍',
      () => rig((r) {
        r.trips.fail = const BrainError('哪天去上海？带上日子再说一遍，比如「看看明天去上海的机票」。', code: 'no_day');
        final p = r.say('看看去上海的机票');
        expect((p.phase, p.kicker, p.head), (EAiPhase.fail, '机票', '哪天去上海？'));
        r.trips.fail = null;
        r.say('明天');
        expect(r.trips.prices.last, (eventId: null, to: '上海', day: DateTime(2026, 11, 27), direct: null));
      }),
    );
    test(
      '比价那一屏开着一场日程的机票：说的是那一场，不接上一次问的',
      () => rig((r) {
        r.say('看看明天去上海的机票');
        r.say('只看直飞', page: 'PRICE', actId: 'ac-p', eventId: 'e3');
        expect(r.trips.prices.last, (eventId: 'e3', to: null, day: null, direct: true));
      }),
    );
    test(
      '比价那一屏开着、没问过：交给比价模块，它知道背夹上是哪一份',
      () => rig((r) {
        r.say('那后天的呢', page: 'PRICE', actId: 'ac-p');
        expect(r.trips.prices.single, (eventId: null, to: null, day: DateTime(2026, 11, 28), direct: null));
      }),
    );
    test(
      '中间说过别的、隔久了：不接',
      () => rig((r) {
        r.say('今天有什么会？');
        r.say('记个待办买咖啡');
        expect(r.say('那明天呢').phase, EAiPhase.fail);
        r.say('今天有什么会？');
        r.t.elapse(const Duration(minutes: 11));
        expect(r.say('那明天呢').phase, EAiPhase.fail);
      }),
    );
    test(
      '再办一次、App 重启以后再办：接的还是当时那一句',
      () => rig((r) {
        r.say('今天有什么会？');
        final id = r.puts().last.reqId;
        r.say('那明天呢？');
        final next = r.puts().last.reqId;
        r.say('记个待办买咖啡');
        expect(id, isNot(next));
        final b = r.restart();
        b.run(() => b.m.again(next));
        b.t.elapse(const Duration(seconds: 2));
        expect((b.top.heard, b.top.head), ('那明天呢？', '10:00 · 客户拜访'));
      }),
    );
  });
}

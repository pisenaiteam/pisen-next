import 'dart:async';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/act/act.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'act_rig.dart';

const _sec = Duration(seconds: 1);

/// 什么时候办完由测试说了算。
class _Work {
  final calls = <PushActDo>[];
  late Act act;
  Completer<void> _end = Completer();

  Future<void> call(Act a) {
    calls.add(a.req);
    act = a;
    _end = Completer();
    return _end.future;
  }

  void finish() => _end.complete();
  void fail(Object e) => _end.completeError(e);
}

PushCard _card(String id, {ERun? yes, ERun? no}) => PushCard(
  id: id,
  kind: ECardKind.join,
  pri: 0,
  showAt: toSec(t0),
  expireAt: toSec(t0) + 600,
  pill: '产品评审',
  title: '产品评审',
  yes: '加入会议',
  no: '不加入',
  yesRun: yes,
  noRun: no,
  rev: 1,
);

RideInfo _ride(ERideSt st, {String actId = 'ac-est'}) => RideInfo(actId: actId, st: st, at: toSec(t0));

void main() {
  group('背夹按了一下', () {
    actTest('先存盘再回「收到」，先报收到再去办，办完报结果', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideEstimate, w.call))..up();
      expect(
        r.press(ERun.rideEstimate, card: 'cr-1', ref: 'ev-1', arg: '虹桥站', chips: ['lux'], confirmed: false),
        isTrue,
      );
      expect(r.savedActs, [('ac-1', 'accepted')]);
      expect(r.clip.sts('ac-1'), [EActSt.accepted]);
      expect((r.clip.got.first.cardId, r.clip.got.first.run), ('cr-1', ERun.rideEstimate));
      final q = w.calls.single;
      expect((q.cardId, q.ref, q.arg, q.confirmed, w.act.fromPhone), ('cr-1', 'ev-1', '虹桥站', false, false));
      expect(q.chips, ['lux']);
      expect(r.w.bus.busyBy, {'act'});

      w.act.put(EActSt.running, title: '正在估价', steps: ['找地点', '算路', '查价'], step: 1);
      r.settle();
      w.act.put(EActSt.success, title: '快车 约 ¥38', text: '在背夹上确认就叫车');
      w.finish();
      r.settle();
      expect(r.clip.sts('ac-1'), [EActSt.accepted, EActSt.running, EActSt.success]);
      final p = r.clip.last('ac-1')!;
      expect((p.title, p.text, p.step, p.err), ('快车 约 ¥38', '在背夹上确认就叫车', 1, null));
      expect(p.steps, ['找地点', '算路', '查价']);
      expect(r.savedActs, [('ac-1', 'success')]);
      expect(r.w.bus.busyBy, isEmpty);
      expect(r.steps, [(TraceName.cardDone, true, 'cr-1')]);
      // 过了「太久没动静」也不会再冒出什么。
      r.settle(const Duration(minutes: 5));
      expect(r.clip.got, hasLength(3));
    });

    actTest('手机存不下：不办，把原因报给背夹；清出空间再按就能办', (t) {
      var n = 0;
      final r = ActRig(t, before: (r) => r.m.on(ERun.dingJoin, (a) async => n++))..up();
      r.w.store.broken = true;
      expect(r.press(ERun.dingJoin, card: 'cj-1', ref: 'ev-1'), isTrue);
      var p = r.clip.got.single;
      expect((p.st, p.title, p.text, p.err), (EActSt.failed, '没办成', '手机存不下东西了，这件事没有办。清出一点空间再试。', 'store'));
      expect(r.steps, [
        (TraceName.joinRecv, true, 'ac-1'),
        (TraceName.cardDone, false, 'store'),
        (TraceName.joinPut, true, 'ac-1'),
      ]);
      // 背夹没收到「收到」又发一遍，还是这句话。
      r.w.store.broken = false;
      expect(r.press(ERun.dingJoin, card: 'cj-1', ref: 'ev-1'), isTrue);
      p = r.clip.got.last;
      expect((n, r.clip.got.length, p.st, p.err), (0, 2, EActSt.failed, 'store'));
      r.press(ERun.dingJoin, id: 'ac-2', card: 'cj-1', ref: 'ev-1');
      expect((n, r.clip.last('ac-2')!.st), (1, EActSt.success));
    });

    actTest('同一个编号又来：正在办的不重办，只把进度再报一次；办完的把结果再报一次', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.press(ERun.rideOrder);
      w.act.put(EActSt.running, title: '正在下单');
      r.settle();
      expect(r.press(ERun.rideOrder), isTrue);
      expect(w.calls, hasLength(1));
      expect(r.clip.got.map((p) => (p.st, p.title)), [
        (EActSt.accepted, null),
        (EActSt.running, '正在下单'),
        (EActSt.running, '正在下单'),
      ]);
      w.act.put(EActSt.submitted, title: '已经叫车', text: '正在找司机');
      w.finish();
      r.settle();
      // 很久以后又问，也是报上次的。
      r.settle(const Duration(hours: 3));
      r.clip.got.clear();
      expect(r.press(ERun.rideOrder), isTrue);
      expect(w.calls, hasLength(1));
      final p = r.clip.got.single;
      expect((p.st, p.title, p.text), (EActSt.submitted, '已经叫车', '正在找司机'));
    });

    actTest('两份同样的几乎同时到：只办一次，两份都回「收到」', (t) {
      var n = 0;
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, (a) async => n++))..up();
      final q = PushActDo(actId: 'ac-1', run: ERun.rideOrder, confirmed: true, at: toSec(t0));
      final acks = <bool>[];
      r.w.bus.push(q).then(acks.add);
      r.w.bus.push(q).then(acks.add);
      r.settle();
      expect(acks, [true, true]);
      expect((n, r.clip.last('ac-1')!.st), (1, EActSt.success));
    });

    actTest('一句都没报就办完了，算办好；报过「正在办」就走的，后面还能报', (t) {
      late Act later;
      final r = ActRig(
        t,
        before: (r) => r.m
          ..on(ERun.rideCheck, (a) async {})
          ..on(ERun.recRetry, (a) async {
            later = a;
            await a.put(EActSt.running, title: '正在重新整理');
          }),
      )..up();
      r.press(ERun.rideCheck);
      // 没写话就空着，背夹有自己的说法。
      expect((r.clip.last('ac-1')!.st, r.clip.last('ac-1')!.title), (EActSt.success, null));
      r.press(ERun.recRetry, id: 'ac-2', ref: 'r261126-1400-0001');
      expect(r.clip.last('ac-2')!.st, EActSt.running);
      r.settle(const Duration(seconds: 40));
      later.put(EActSt.success, title: '重新整理好了');
      r.settle();
      expect((r.clip.last('ac-2')!.st, r.clip.last('ac-2')!.title), (EActSt.success, '重新整理好了'));
    });

    actTest('背夹发来的编号、长度不对：不办，说清楚怎么办；动作编号不像样的直接收下不理', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideCancel, w.call))..up();
      for (final (i, f) in <bool Function(String id)>[
        (id) => r.press(ERun.rideCancel, id: id, ref: 'ac-1 or 1=1'),
        (id) => r.press(ERun.rideCancel, id: id, card: '../../x'),
        (id) => r.press(ERun.rideCancel, id: id, arg: '字' * 22),
        (id) => r.press(ERun.rideCancel, id: id, chips: ['a', 'b', 'c', 'd', 'e']),
        (id) => r.press(ERun.rideCancel, id: id, chips: ['字' * 9]),
      ].indexed) {
        expect(f('ac-bad$i'), isTrue);
        final p = r.clip.last('ac-bad$i')!;
        expect((p.st, p.text, p.err), (EActSt.failed, '这件事现在办不了。把 App 和背夹都更新到最新再试。', 'unsupported'));
      }
      expect(w.calls, isEmpty);
      final n = r.clip.got.length;
      expect(r.press(ERun.rideCancel, id: ''), isTrue);
      expect(r.press(ERun.rideCancel, id: 'a' * 33), isTrue);
      expect((w.calls.length, r.clip.got.length), (0, n));
      // 空串当没写。
      r.press(ERun.rideCancel, ref: '', card: '', arg: '');
      expect((w.calls.single.ref, w.calls.single.cardId, w.calls.single.arg), (null, null, null));
    });

    actTest('没人会办的：背夹比 App 新、模块没登记，都说清楚下一步', (t) {
      final r = ActRig(t)..up();
      r.press(ERun.none);
      expect((r.clip.last('ac-1')!.st, r.clip.last('ac-1')!.title), (EActSt.failed, '没办成'));
      expect(r.clip.last('ac-1')!.text, '这件事现在办不了。把 App 和背夹都更新到最新再试。');
      r.press(ERun.pricePick, id: 'ac-2');
      expect(r.clip.sts('ac-2'), [EActSt.accepted]);
      r.settle(const Duration(seconds: 6));
      expect(r.clip.sts('ac-2'), [EActSt.accepted, EActSt.failed]);
    });

    actTest('App 刚被叫醒，别的模块晚一会儿才登记：等它，不说「不会办」', (t) {
      final r = ActRig(t)..up();
      r.press(ERun.rideOrder);
      r.settle(const Duration(seconds: 2));
      var n = 0;
      r.m.on(ERun.rideOrder, (a) async => n++);
      r.settle(_sec);
      expect(n, 1);
      expect(r.clip.sts('ac-1'), [EActSt.accepted, EActSt.success]);
    });

    test('一种动作只能有一个人办；自己会办的三种可以让出去', () {
      fakeAsync((t) {
        final r = ActRig(t)..up();
        r.m.on(ERun.rideOrder, (a) async {});
        expect(() => r.m.on(ERun.rideOrder, (a) async {}), throwsStateError);
        r.m.on(ERun.nav, (a) => a.put(EActSt.handedOff, title: '我来办'));
        r.press(ERun.nav);
        expect(r.clip.last('ac-1')!.title, '我来办');
      });
    });
  });

  group('要用户点头的', () {
    actTest('叫车、取消、回复参加和不参加，没确认就不办，回来要一次确认', (t) {
      final w = _Work();
      final r = ActRig(
        t,
        before: (r) {
          for (final run in kAskFirst) {
            r.m.on(run, w.call);
          }
        },
      )..up();
      expect(kAskFirst, {ERun.rideOrder, ERun.rideCancel, ERun.dingAccept, ERun.dingDecline});
      for (final (run, title, yes, no) in [
        (ERun.rideOrder, '要叫这辆车吗', '确认叫车', '先不叫'),
        (ERun.rideCancel, '要取消这辆车吗', '确认取消', '先不取消'),
        (ERun.dingAccept, '要回复「参加」吗', '回复参加', '先不回'),
        (ERun.dingDecline, '要回复「不参加」吗', '回复不参加', '先不回'),
      ]) {
        r.press(run, id: 'q-${run.name}', ref: 'ev-1', confirmed: false);
        expect(r.clip.sts('q-${run.name}'), [EActSt.needConfirm]);
        final p = r.clip.last('q-${run.name}')!;
        expect((p.title, p.yes!.label, p.yes!.run, p.yes!.arg, p.no!.label), (title, yes, run, 'ev-1', no));
        expect(p.text, isNotEmpty);
      }
      expect(w.calls, isEmpty);
      expect(r.w.bus.busyBy, isEmpty);
      // 按了确认，背夹发来的是新的一次。
      r.press(ERun.rideOrder, arg: 'ac-est');
      expect(
        (w.calls.single.run, w.calls.single.arg, w.calls.single.confirmed),
        (ERun.rideOrder, 'ac-est', true),
      );
    });

    actTest('隔了半分钟才收到的「确认」不算数，再问一次；刚按的、背夹没对过时的照办', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      final now = toSec(t0);
      expect(r.press(ERun.rideOrder, id: 'a1', ref: 'ac-est', at: now - 31), isTrue);
      final p = r.clip.got.single;
      expect(
        (p.st, p.title, p.yes!.run, p.yes!.arg),
        (EActSt.needConfirm, '要叫这辆车吗', ERun.rideOrder, 'ac-est'),
      );
      expect(w.calls, isEmpty);
      for (final (i, at) in [now - 20, now + 90, 0].indexed) {
        r.press(ERun.rideOrder, id: 'b$i', ref: 'ac-est', at: at);
        expect(w.calls, hasLength(i + 1), reason: '$at');
        w.finish();
        r.settle();
      }
    });

    actTest('连按两下叫车，编号不一样也只叫一次，两边都拿到结果', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.press(ERun.rideOrder, ref: 'ac-est');
      w.act.put(EActSt.running, title: '正在下单');
      r.settle();
      r.press(ERun.rideOrder, id: 'ac-2', card: 'cr-1');
      expect(r.clip.last('ac-2')!.title, '正在下单');
      w.act.put(EActSt.submitted, title: '已经叫车');
      w.finish();
      r.settle();
      expect(w.calls, hasLength(1));
      for (final id in ['ac-1', 'ac-2']) {
        expect((r.clip.last(id)!.st, r.clip.last(id)!.title), (EActSt.submitted, '已经叫车'));
      }
      expect(r.clip.last('ac-2')!.cardId, 'cr-1');
      expect(r.clip.last('ac-1')!.cardId, isNull);
      // 这一次完了，再按就是新的一次，由打车那边自己看有没有单。
      r.press(ERun.rideOrder, id: 'ac-3');
      expect(w.calls, hasLength(2));
    });

    actTest('卡不一样、条件不一样的各办各的；一模一样的算一次', (t) {
      final w = _Work();
      final r = ActRig(
        t,
        before: (r) => r.m
          ..on(ERun.rideEstimate, w.call)
          ..on(ERun.dingAccept, w.call),
      )..up();
      r
        ..press(ERun.rideEstimate, id: 'a1', ref: 'ev-1', arg: '虹桥站', chips: ['lux'])
        ..press(ERun.rideEstimate, id: 'a2', ref: 'ev-1', arg: '虹桥站', chips: ['lux'])
        ..press(ERun.rideEstimate, id: 'a3', ref: 'ev-1', arg: '虹桥站')
        ..press(ERun.rideEstimate, id: 'a4', ref: 'ev-1', arg: '浦东机场')
        // 没写是哪件事的，看是哪张卡。
        ..press(ERun.dingAccept, id: 'b1', card: 'cj-1')
        ..press(ERun.dingAccept, id: 'b2', card: 'cj-2')
        ..press(ERun.dingAccept, id: 'b3', card: 'cj-1');
      expect(w.calls.map((q) => q.actId), ['a1', 'a3', 'a4', 'b1', 'b2']);
    });

    actTest('两场会各回各的；同一场从卡上和日程里各按一下算一次', (t) {
      final done = <String?>[];
      final gate = Completer<void>();
      final r = ActRig(
        t,
        before: (r) => r.m.on(ERun.dingAccept, (a) async {
          done.add(a.req.ref);
          await gate.future;
        }),
      )..up();
      r
        ..press(ERun.dingAccept, ref: 'ev-1', card: 'cj-1')
        ..press(ERun.dingAccept, id: 'ac-2', ref: 'ev-2')
        ..press(ERun.dingAccept, id: 'ac-3', ref: 'ev-1');
      expect(done, ['ev-1', 'ev-2']);
      gate.complete();
      r.settle();
      expect([
        for (final i in [1, 2, 3]) r.clip.last('ac-$i')!.st,
      ], everyElement(EActSt.success));
    });
  });

  group('办砸了', () {
    actTest('说得出原因的照说；没填账号的带上「去手机上填」', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideEstimate, w.call))..up();
      r.press(ERun.rideEstimate, card: 'cr-1');
      w.act.put(EActSt.running, title: '正在估价', steps: ['找地点', '查价'], step: 1);
      w.fail(const BrainError('滴滴没回应，过一会儿再按一次。', code: 'timeout'));
      r.settle();
      var p = r.clip.last('ac-1')!;
      expect((p.st, p.title, p.text, p.err, p.step), (EActSt.failed, '没办成', '滴滴没回应，过一会儿再按一次。', 'timeout', 1));
      expect(p.yes, isNull);
      expect(r.steps, [(TraceName.cardDone, false, 'timeout')]);

      r.press(ERun.rideEstimate, id: 'ac-2');
      w.fail(const BrainError('还没填滴滴的 key。', fix: Fix.configure, arg: 'didi', code: 'notConfigured'));
      r.settle();
      p = r.clip.last('ac-2')!;
      expect(
        (p.st, p.text, p.yes!.label, p.yes!.run, p.yes!.arg),
        (EActSt.failed, '还没填滴滴的 key。', '去手机上填', ERun.openPhone, 'setup:didi'),
      );
    });

    actTest('说不准办没办成的报「不确定」，不叫人再按', (t) {
      final w = _Work();
      final r = ActRig(
        t,
        before: (r) {
          for (final run in [...kAskFirst, ERun.pricePick, ERun.dingJoin]) {
            r.m.on(run, w.call);
          }
        },
      )..up();
      for (final (run, title) in [
        (ERun.rideOrder, '不确定叫到车没有'),
        (ERun.rideCancel, '不确定取消了没有'),
        (ERun.dingAccept, '不确定回复了没有'),
        (ERun.dingDecline, '不确定回复了没有'),
      ]) {
        // 对方说不准、自己的代码出错，都一样。
        for (final (i, e) in <Object>[
          const BrainError('滴滴没回应。', code: 'timeout', maybeDone: true),
          StateError('x'),
          TimeoutException('x'),
        ].indexed) {
          final id = 'u-${run.name}$i';
          r.press(run, id: id, ref: 'ev-1');
          w.fail(e);
          r.settle();
          final p = r.clip.last(id)!;
          expect((p.st, p.title), (EActSt.unknown, title), reason: '$run $e');
          expect(p.text, isNot(contains('再按一次')));
        }
      }
      expect(r.clip.last('u-rideOrder0')!.yes!.run, ERun.rideOpen);
      expect(r.clip.last('u-rideOrder0')!.err, 'timeout');
      r.press(ERun.pricePick, id: 'ac-8', ref: 'ac-1');
      w.fail(const BrainError('途牛没回应。', code: 'timeout', maybeDone: true));
      r.settle();
      expect((r.clip.last('ac-8')!.st, r.clip.last('ac-8')!.title), (EActSt.unknown, '不确定办成没有'));
      // 重按也没有坏处的，直说没办成。
      r.press(ERun.dingJoin, id: 'ac-9', ref: 'ev-1');
      w.fail(StateError('x'));
      r.settle();
      expect(
        (r.clip.last('ac-9')!.st, r.clip.last('ac-9')!.text),
        (EActSt.failed, '手机上出了点问题。再按一次；还不行，把 App 关掉重开。'),
      );
    });

    actTest('结果报过以后收尾出错，结果不变；有结果以后不退回「正在办」', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.press(ERun.rideOrder);
      w.act.put(EActSt.submitted, title: '已经叫车');
      r.settle();
      w.act.put(EActSt.running, title: '还在查');
      w.fail(StateError('x'));
      r.settle();
      expect(r.clip.sts('ac-1'), [EActSt.accepted, EActSt.submitted]);
      expect(r.savedActs, [('ac-1', 'submitted')]);

      r.press(ERun.rideOrder, id: 'ac-2');
      w.act.put(EActSt.submitted, title: '已经叫车');
      w.fail(const BrainError('没查到司机位置。', code: 'timeout', maybeDone: true));
      r.settle();
      expect(r.clip.sts('ac-2'), [EActSt.accepted, EActSt.submitted]);
    });

    actTest('没办成报了两遍，埋点只记一次；后来又办成了再记一次', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.press(ERun.rideOrder, card: 'cr-1');
      w.act
        ..put(EActSt.failed, title: '没叫到车', err: 'no_driver')
        ..put(EActSt.failed, title: '没叫到车', text: '换快车试试。', err: 'no_driver');
      r.settle();
      expect(r.steps, [(TraceName.cardDone, false, 'no_driver')]);
      w.act
        ..put(EActSt.submitted, title: '已经叫车')
        ..put(EActSt.success, title: '司机接单了');
      r.settle();
      expect(r.steps, [(TraceName.cardDone, false, 'no_driver'), (TraceName.cardDone, true, 'cr-1')]);
    });

    actTest('一分钟没动静就收场；有进度就重新算；后来真办成了照样算数', (t) {
      final w = _Work();
      final r = ActRig(
        t,
        before: (r) => r.m
          ..on(ERun.rideOrder, w.call)
          ..on(ERun.priceQuery, w.call),
      )..up();
      r.press(ERun.rideOrder, card: 'cr-1');
      r.settle(const Duration(seconds: 50));
      w.act.put(EActSt.running, title: '正在下单');
      r.settle(const Duration(seconds: 59));
      expect(r.clip.last('ac-1')!.st, EActSt.running);
      r.settle(const Duration(seconds: 2));
      expect(
        (r.clip.last('ac-1')!.st, r.clip.last('ac-1')!.title, r.clip.last('ac-1')!.err),
        (EActSt.unknown, '不确定叫到车没有', 'timeout'),
      );
      expect(r.w.bus.busyBy, isEmpty);
      w.act.put(EActSt.submitted, title: '已经叫车');
      w.finish();
      r.settle();
      expect(r.clip.last('ac-1')!.st, EActSt.submitted);
      expect(r.steps, [(TraceName.cardDone, false, 'timeout'), (TraceName.cardDone, true, 'cr-1')]);

      r.press(ERun.priceQuery, id: 'ac-2');
      r.settle(const Duration(seconds: 61));
      expect(
        (r.clip.last('ac-2')!.st, r.clip.last('ac-2')!.text),
        (EActSt.failed, '等了一分钟还没有结果。看看手机有没有网，再按一次。'),
      );
    });

    actTest('太长的、带换行的截到背夹肯收；没写的沿用上一句，结果不沿用', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.priceQuery, w.call))..up();
      r.press(ERun.priceQuery);
      w.act.put(
        EActSt.running,
        title: '字' * 50,
        text: '第一行\n第二行\u0000${'长' * 100}',
        step: 900,
        steps: [for (var i = 0; i < 9; i++) '第 $i 步要做的事情很多很多'],
        yes: ClipButton(
          label: '按钮上的字也太长了吧',
          arg: 'x' * 80,
          do_: ClipAction(type: EActionType.openPhone, label: '同样也是很长很长的字', arg: 'y' * 80),
        ),
        no: const ClipButton(label: ' '),
        err: 'e' * 60,
      );
      r.settle();
      var p = r.clip.last('ac-1')!;
      expect(p.title, '字' * 32);
      expect(p.text, startsWith('第一行 第二行 长长'));
      expect((p.steps!.length, p.steps!.first, p.step), (5, '第 0 步要做的事情', 5));
      expect(
        (p.yes!.label, p.yes!.arg!.length, p.yes!.do_!.label, p.yes!.do_!.arg!.length),
        ('按钮上的字也太长', 64, '同样也是很长很长', 64),
      );
      expect((p.no, p.err!.length), (null, 48));

      w.act.put(EActSt.running, step: 2);
      r.settle();
      p = r.clip.last('ac-1')!;
      expect((p.title, p.step, p.steps!.length), ('字' * 32, 2, 5));
      w.act.put(EActSt.running, title: '换一句');
      r.settle();
      expect((r.clip.last('ac-1')!.title, r.clip.last('ac-1')!.text), ('换一句', null));
      w.act.put(EActSt.running, steps: ['重新来'], title: '换一套');
      r.settle();
      expect(r.clip.last('ac-1')!.steps, ['重新来']);
      expect(r.clip.last('ac-1')!.step, isNull);
      w.act.put(EActSt.success);
      r.settle();
      expect((r.clip.last('ac-1')!.title, r.clip.last('ac-1')!.text), (null, null));
    });
  });

  group('断线', () {
    actTest('断着线先记下，连上只补最后一次；排在推送卡后面、打车前面', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.press(ERun.rideOrder);
      r.down();
      w.act.put(EActSt.running, title: '正在下单');
      r.settle();
      w.act.put(EActSt.submitted, title: '已经叫车');
      w.finish();
      r.settle();
      expect(r.clip.sts('ac-1'), [EActSt.accepted]);
      expect(r.savedActs, [('ac-1', 'submitted')]);
      final order = <String>[];
      r.w.bus
        ..onReady(60, (_) async => order.add('卡 ${r.clip.got.length}'))
        ..onReady(70, (_) async => order.add('打车 ${r.clip.got.length}'));
      r.up();
      expect(r.clip.sts('ac-1'), [EActSt.accepted, EActSt.submitted]);
      expect(order, ['卡 1', '打车 2']);
      // 报过的不再报。
      r
        ..down()
        ..up();
      expect(r.clip.got, hasLength(2));
    });

    actTest('没办完的，每次连上都把最后一次进度再说一遍：背夹等着听，它断过电的也靠这一句接上', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.press(ERun.rideOrder);
      w.act.put(EActSt.running, title: '正在下单', steps: ['核对', '下单'], step: 1);
      r.settle();
      r.clip.got.clear();
      r
        ..down()
        ..up();
      final p = r.clip.got.single;
      expect((p.actId, p.st, p.title, p.step), ('ac-1', EActSt.running, '正在下单', 1));
      expect(p.steps, ['核对', '下单']);
      // 在手机上点的，背夹没在等。
      r.m.run(ERun.rideOrder, confirmed: true);
      w.act.put(EActSt.submitted, title: '已经叫车');
      r.settle();
      r.clip.got.clear();
      r
        ..down()
        ..up();
      expect(r.clip.got, isEmpty);
    });

    actTest('几件都没报出去，新的先报；隔了一个多小时的不补', (t) {
      final r = ActRig(
        t,
        before: (r) => r.m.on(ERun.dingJoin, (a) => a.put(EActSt.handedOff, title: '已在手机上打开')),
      )..up();
      r.clip.refuse = (_) => const BrainError('忙', code: ClipErr.busy);
      r.press(ERun.dingJoin, id: 'ac-old', ref: 'ev-0');
      r.settle(const Duration(minutes: 50));
      r
        ..press(ERun.dingJoin, id: 'ac-a', ref: 'ev-1')
        ..press(ERun.dingJoin, id: 'ac-b', ref: 'ev-2')
        ..down();
      r.clip.refuse = null;
      r.settle(const Duration(minutes: 20));
      r.up();
      expect(r.clip.got.map((p) => (p.actId, p.st)), [
        ('ac-b', EActSt.handedOff),
        ('ac-a', EActSt.handedOff),
      ]);
    });

    actTest('办了一个多小时才有结果，连着就照样报', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.recRetry, w.call))..up();
      r.press(ERun.recRetry, ref: 'r261126-1400-0001');
      for (var i = 1; i <= 80; i++) {
        r.settle(const Duration(seconds: 50));
        w.act.put(EActSt.running, title: '整理到第 $i 段');
      }
      r.settle();
      expect(r.clip.last('ac-1')!.title, '整理到第 80 段');
      w.act.put(EActSt.success, title: '重新整理好了');
      r.settle();
      expect(r.clip.last('ac-1')!.title, '重新整理好了');
    });

    actTest('背夹说忙：隔 5、15、60 秒再报；有新进度马上报', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.clip.refuse = (_) => const BrainError('忙', code: ClipErr.busy);
      int tries() => r.w.bus.sent<ActPutReq>().length;
      r.press(ERun.rideOrder);
      expect(tries(), 1);
      r.settle(const Duration(seconds: 5));
      expect(tries(), 2);
      r.settle(const Duration(seconds: 14));
      expect(tries(), 2);
      r.settle(_sec);
      expect(tries(), 3);
      w.act.put(EActSt.submitted, title: '已经叫车');
      r.settle();
      expect(tries(), 4);
      r.clip.refuse = null;
      r.settle(const Duration(seconds: 59));
      expect(r.clip.got, isEmpty);
      r.settle(_sec);
      expect(r.clip.got.single.title, '已经叫车');
    });

    actTest('背夹不认、早不记得这件事的，不反复发', (t) {
      final r = ActRig(t, before: (r) => r.m.on(ERun.dingJoin, (a) => a.put(EActSt.handedOff)))..up();
      for (final (i, code) in [ClipErr.notFound, ClipErr.badField, ClipErr.notSupported].indexed) {
        r.clip.refuse = (_) => BrainError('x', code: code);
        r.w.bus.log.clear();
        r.press(ERun.dingJoin, id: 'ac-$i', ref: 'ev-$i');
        r.settle(const Duration(minutes: 10));
        // accepted、handed_off 各一次。
        expect(r.w.bus.sent<ActPutReq>(), hasLength(2), reason: code);
      }
    });

    test('正在存刚报出去的结果时又有新进度：照样马上报', () {
      // 存盘、应答各要几毫秒，把新进度放在前后每一处试一遍。
      for (var us = 0; us < 30000; us += 500) {
        fakeAsync((t) {
          final sw = _SlowWorld();
          final k = Kernel(host: sw.host, hub: sw.hub, store: _SlowStore(sw.store))
            ..clip = sw.bus
            ..trace = sw.trace
            ..cards = sw.cards;
          final w = _Work();
          final r = ActRig(t, world: sw, kernel: k, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
          r.settle(_sec);
          r.w.bus.push(PushActDo(actId: 'ac-1', run: ERun.rideOrder, confirmed: true, at: toSec(t0)));
          r.settle(const Duration(milliseconds: 100));
          w.act.put(EActSt.running, title: '正在下单');
          r.settle(Duration(microseconds: us));
          w.act.put(EActSt.submitted, title: '已经叫车');
          r.settle(const Duration(milliseconds: 100));
          expect(r.clip.last('ac-1')!.title, '已经叫车', reason: '隔 $us 微秒');
          // 背夹没收到「收到」，又问了一遍：也不能掉在存盘的空当里。
          r.clip.got.clear();
          w.act.put(EActSt.success, title: '司机接单了');
          r.settle(Duration(microseconds: us));
          r.clip.got.clear();
          r.w.bus.push(PushActDo(actId: 'ac-1', run: ERun.rideOrder, confirmed: true, at: toSec(t0)));
          r.settle(const Duration(milliseconds: 100));
          expect(r.clip.got.map((p) => p.title), contains('司机接单了'), reason: '隔 $us 微秒又问');
        });
      }
    });

    actTest('入会的埋点：收到、报给背夹各一步，编号是这件事自己的', (t) {
      final r = ActRig(
        t,
        before: (r) => r.m.on(ERun.dingJoin, (a) async {
          await a.put(EActSt.running, title: '正在打开');
          await Future<void>.delayed(_sec);
          await a.put(EActSt.handedOff, title: '已在手机上打开');
        }),
      )..up();
      r.press(ERun.dingJoin, card: 'cj-1', ref: 'ev-1');
      r.settle(_sec);
      expect(r.steps, [
        (TraceName.joinRecv, true, 'ac-1'),
        (TraceName.cardDone, true, 'cj-1'),
        (TraceName.joinPut, true, 'ac-1'),
      ]);
      r.w.trace.steps.clear();
      r.clip.refuse = (p) => p.st == EActSt.handedOff ? const BrainError('忙', code: ClipErr.busy) : null;
      r.press(ERun.dingJoin, id: 'ac-2', ref: 'ev-2');
      r.settle(_sec);
      expect(r.steps, [(TraceName.joinRecv, true, 'ac-2'), (TraceName.joinPut, false, 'busy')]);
      // 正好断了线不算发失败，连上还会补。
      r.w.trace.steps.clear();
      r.clip.refuse = (p) => p.st == EActSt.handedOff ? BrainError.noClip : null;
      r.press(ERun.dingJoin, id: 'ac-3', ref: 'ev-3');
      r.settle(_sec);
      expect(r.steps, [(TraceName.joinRecv, true, 'ac-3')]);
    });
  });

  group('App 被杀了重新打开', () {
    /// 办到一半就没了，再开一次。
    (ActRig, _Work) restart(
      FakeAsync t,
      ERun run, {
      String? ref,
      String? card,
      void Function(ActRig r)? before,
    }) {
      final w = _Work();
      final a = ActRig(t, before: (r) => r.m.on(run, w.call))..up();
      a.press(run, ref: ref, card: card);
      w.act.put(EActSt.running, title: '正在办');
      a.settle();
      expect(w.calls, hasLength(1));
      final again = _Work();
      final b = ActRig(
        t,
        old: a,
        before: (r) {
          r.m.on(run, again.call);
          before?.call(r);
        },
      );
      return (b, again);
    }

    actTest('叫车：查到车了按查到的报，绝不再叫', (t) {
      final (r, w) = restart(t, ERun.rideOrder, ref: 'ac-est', card: 'cr-1');
      r.up();
      // 打车那边几秒后才查到。
      r.settle(const Duration(seconds: 5));
      expect(r.clip.last('ac-1')?.st, isNot(EActSt.unknown));
      r.w.trip.current = _ride(ERideSt.match);
      r.settle(const Duration(seconds: 2));
      final p = r.clip.last('ac-1')!;
      expect((p.st, p.title, p.text), (EActSt.submitted, '已经叫车了', '车到哪了，看手机上的「今天」。'));
      expect(w.calls, isEmpty);
      expect(r.steps, [(TraceName.cardDone, true, 'cr-1')]);
    });

    actTest('叫车：查不到就说不确定，给一颗「打开滴滴」；背夹再问也不重办', (t) {
      final (r, w) = restart(t, ERun.rideOrder, ref: 'ac-est');
      r.w.trip.current = _ride(ERideSt.estimate);
      r.up();
      r.settle(const Duration(seconds: 30));
      final p = r.clip.last('ac-1')!;
      expect((p.st, p.title, p.yes!.run, p.err), (EActSt.unknown, '不确定叫到车没有', ERun.rideOpen, 'killed'));
      expect(r.savedActs, [('ac-1', 'unknown')]);
      r.clip.got.clear();
      expect(r.press(ERun.rideOrder, ref: 'ac-est'), isTrue);
      expect((w.calls.length, r.clip.got.single.st), (0, EActSt.unknown));
    });

    actTest('叫车还在查的时候又按了一下：跟着等，不另叫一辆', (t) {
      final (r, w) = restart(t, ERun.rideOrder, ref: 'ac-est');
      r.up();
      r.settle(_sec);
      r.press(ERun.rideOrder, id: 'ac-2', ref: 'ac-est');
      r.w.trip.current = _ride(ERideSt.called);
      r.settle(const Duration(seconds: 3));
      expect(w.calls, isEmpty);
      expect([r.clip.last('ac-1')!.st, r.clip.last('ac-2')!.st], [EActSt.submitted, EActSt.submitted]);
    });

    actTest('取消叫车：看见「已取消」才说取消了；没有单也可能是还没查完，不能当取消成功', (t) {
      var (r, w) = restart(t, ERun.rideCancel, ref: 'ac-est');
      r.up();
      r.settle(const Duration(seconds: 30));
      expect((r.clip.last('ac-1')!.st, r.clip.last('ac-1')!.title), (EActSt.unknown, '不确定取消了没有'));
      (r, w) = restart(
        t,
        ERun.rideCancel,
        ref: 'ac-est',
        before: (r) => r.w.trip.current = _ride(ERideSt.cancelled),
      );
      r.up();
      r.settle(const Duration(seconds: 3));
      expect((r.clip.last('ac-1')!.st, r.clip.last('ac-1')!.title), (EActSt.success, '这辆车取消了'));
      expect(w.calls, isEmpty);
    });

    actTest('回复参加：重新拉一次日历，真回复了才说回复了', (t) {
      for (final (run, reply, ok) in [
        (ERun.dingAccept, Reply.accepted, true),
        (ERun.dingAccept, Reply.none, false),
        (ERun.dingAccept, Reply.declined, false),
        (ERun.dingDecline, Reply.declined, true),
        (ERun.dingDecline, Reply.accepted, false),
      ]) {
        final (r, w) = restart(
          t,
          run,
          ref: 'ev-1',
          before: (r) => r.w.agenda.events.value = [event('ev-1', reply: reply)],
        );
        r.up();
        r.settle(const Duration(seconds: 30));
        expect(r.clip.last('ac-1')!.st, ok ? EActSt.success : EActSt.unknown, reason: '$run $reply');
        expect(r.w.agenda.refreshes, 1);
        expect(w.calls, isEmpty);
      }
    });

    actTest('重按也没坏处的，马上说没办完、再按一次；没报出去的结果连上就补', (t) {
      for (final run in [ERun.dingJoin, ERun.rideEstimate, ERun.priceQuery, ERun.recRetry]) {
        final (r, w) = restart(t, run, ref: 'ev-1');
        expect(r.savedActs, [('ac-1', 'failed')]);
        r.up();
        final p = r.clip.last('ac-1')!;
        expect((p.st, p.text, p.err), (EActSt.failed, '刚才 App 被系统关掉了。再按一次就行。', 'killed'));
        expect(w.calls, isEmpty);
        // 再按一次是新的一次，照常办。
        r.press(run, id: 'ac-2', ref: 'ev-1');
        expect(w.calls, hasLength(1));
      }
    });

    actTest('还没来得及问「要叫这辆车吗」就被杀了：接着问，不说「不确定」', (t) {
      final a = ActRig(t)..up();
      a.press(ERun.rideOrder, ref: 'ac-est', confirmed: false);
      final j = a.saved;
      ((j['acts'] as List<dynamic>).single as Map<String, dynamic>)
        ..['put'] = {'act_id': 'ac-1', 'run': 'ride_order', 'st': 'accepted'}
        ..['sent'] = false;
      a.w.store.putJson('acts.json', j);
      t.flushMicrotasks();
      final b = ActRig(t, old: a)..up();
      final p = b.clip.got.single;
      expect((p.st, p.title, p.yes!.arg), (EActSt.needConfirm, '要叫这辆车吗', 'ac-est'));
      b.settle(const Duration(minutes: 1));
      expect(b.clip.got, hasLength(1));
    });

    actTest('办完了没来得及报就被杀：连上补报，不重办', (t) {
      final w = _Work();
      final a = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      a.press(ERun.rideOrder);
      a.down();
      w.act.put(EActSt.submitted, title: '已经叫车');
      a.settle();
      final b = ActRig(t, old: a, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      expect((b.clip.got.single.st, b.clip.got.single.title), (EActSt.submitted, '已经叫车'));
      expect(w.calls, hasLength(1));
      b.press(ERun.rideOrder);
      expect(w.calls, hasLength(1));
    });

    actTest('存盘里有坏的：坏的跳过，好的照认；整个坏了就从头来', (t) {
      final a = ActRig(t, before: (r) => r.m.on(ERun.dingJoin, (a) async {}))..up();
      a.press(ERun.dingJoin, ref: 'ev-1');
      final j = a.saved;
      (j['acts'] as List<dynamic>)
        ..insertAll(0, [
          null,
          7,
          'x',
          <String, dynamic>{},
          {'req': <String, dynamic>{}, 'put': <String, dynamic>{}},
          // 进度是别的事的。
          {
            ...(j['acts'] as List<dynamic>).last as Map<String, dynamic>,
            'sent': false,
            'req': {
              ...((j['acts'] as List<dynamic>).last as Map<String, dynamic>)['req'] as Map<String, dynamic>,
              'act_id': 'ac-7',
            },
          },
        ])
        ..add({...(j['acts'] as List<dynamic>).last as Map<String, dynamic>, 'at': '昨天'});
      j['notes'] = {
        'open': 3,
        'x': {'sum': 1, 'at': 'y'},
      };
      a.w.store.putJson('acts.json', j);
      t.flushMicrotasks();
      var n = 0;
      final b = ActRig(t, old: a, before: (r) => r.m.on(ERun.dingJoin, (a) async => n++))..up();
      expect(b.clip.got, isEmpty);
      expect(b.press(ERun.dingJoin, ref: 'ev-1'), isTrue);
      expect(n, 0);
      expect(b.savedActs, [('ac-1', 'success')]);

      a.w.store.putBytes('acts.json', b.w.store.files['acts.json']!.sublist(0, 20));
      t.flushMicrotasks();
      final c = ActRig(t, old: a, before: (r) => r.m.on(ERun.dingJoin, (a) async => n++))..up();
      expect(c.press(ERun.dingJoin, ref: 'ev-1'), isTrue);
      expect(n, 1);
    });
  });

  group('在手机上点的', () {
    actTest('第一次有结果就返回，背夹也同步到；编号自己生成', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOpen, w.call))..up();
      ({EActSt st, String text})? got;
      r.m.run(ERun.rideOpen, ref: 'ac-est', arg: 'x', chips: ['lux']).then((v) => got = v);
      r.settle();
      expect(
        (w.act.fromPhone, w.act.req.ref, w.act.req.arg, w.act.req.confirmed),
        (true, 'ac-est', 'x', false),
      );
      expect(w.act.req.chips, ['lux']);
      expect(w.act.req.actId, matches(RegExp(r'^ac-[0-9a-f]{16}$')));
      w.act.put(EActSt.running, title: '正在打开滴滴');
      r.settle();
      expect(got, isNull);
      // 手机上点的，背夹没在等，不用占着连接。
      expect(r.w.bus.busyBy, isEmpty);
      w.act.put(EActSt.handedOff, title: '已在手机上打开滴滴', text: '目的地已经填好');
      r.settle();
      expect(got, (st: EActSt.handedOff, text: '目的地已经填好'));
      expect(r.clip.sts(w.act.req.actId), [EActSt.accepted, EActSt.running, EActSt.handedOff]);
    });

    actTest('没连背夹也能办，连上补最后一次', (t) {
      final r = ActRig(t, before: (r) => r.m.on(ERun.dingJoin, (a) => a.put(EActSt.handedOff)));
      ({EActSt st, String text})? got;
      r.m.run(ERun.dingJoin, ref: 'ev-1').then((v) => got = v);
      r.settle();
      // 办的人没写话，页面上也得有一句。
      expect(got, (st: EActSt.handedOff, text: '已在手机上打开'));
      r.up();
      expect(r.clip.got.single.st, EActSt.handedOff);
    });

    actTest('办完了就把背夹上那张卡收走，写明在手机上办的；只是打开、没办成、不是那张卡的，都不收', (t) {
      var st = EActSt.handedOff;
      final r = ActRig(
        t,
        before: (r) => r.m
          ..on(ERun.dingJoin, (a) => a.put(st))
          ..on(ERun.dingDecline, (a) => a.put(st))
          ..on(ERun.rideEstimate, (a) => a.put(st))
          ..on(ERun.rideOpen, (a) => a.put(st)),
      )..up();
      void put(String id, {ERun? yes, ERun? no}) => r.w.cards.cards[id] = _card(id, yes: yes, no: no);
      put('cj-1', yes: ERun.dingJoin, no: ERun.dingDecline);
      put('cr-1', yes: ERun.rideEstimate);
      for (final s in [EActSt.failed, EActSt.unknown, EActSt.needPhone]) {
        st = s;
        r.m.run(ERun.dingJoin, cardId: 'cj-1', ref: 'ev-1');
        r.settle();
      }
      st = EActSt.success;
      r.m.run(ERun.rideEstimate, cardId: 'cr-1', ref: 'ev-1');
      r.m.run(ERun.rideOpen, cardId: 'cj-1');
      r.settle();
      expect(r.w.cards.deleted, isEmpty);
      r.m.run(ERun.dingJoin, cardId: 'cj-1', ref: 'ev-1');
      r.settle();
      expect(r.w.cards.deleted, [('cj-1', 'done_on_phone')]);
      put('cj-2', yes: ERun.dingJoin, no: ERun.dingDecline);
      r.m.run(ERun.dingDecline, cardId: 'cj-2', ref: 'ev-2', confirmed: true);
      r.settle();
      expect(r.w.cards.deleted.last, ('cj-2', 'done_on_phone'));
      // 背夹自己按的，它自己收，这里不插手。
      put('cj-3', yes: ERun.dingJoin);
      r.press(ERun.dingJoin, card: 'cj-3', ref: 'ev-3');
      expect(r.w.cards.deleted, hasLength(2));
    });

    actTest('要确认的：页面自己问，背夹上不跳出来；确认了才办', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideCancel, w.call))..up();
      ({EActSt st, String text})? got;
      r.m.run(ERun.rideCancel, ref: 'ac-est').then((v) => got = v);
      r.settle();
      expect(got, (st: EActSt.needConfirm, text: '司机已经接单的，滴滴可能会收取消费。'));
      expect((w.calls.length, r.clip.got.length), (0, 0));
      r.m.run(ERun.rideCancel, ref: 'ac-est', confirmed: true).then((v) => got = v);
      r.settle();
      w.act.put(EActSt.success, title: '已取消');
      r.settle();
      expect((w.calls.length, got), (1, (st: EActSt.success, text: '已取消')));
    });

    actTest('背夹上正办着，手机上又点了同一件：一起等，不办第二次', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.press(ERun.rideOrder, ref: 'ac-est');
      ({EActSt st, String text})? a, b;
      r.m.run(ERun.rideOrder, ref: 'ac-est', confirmed: true).then((v) => a = v);
      r.m.run(ERun.rideOrder, ref: 'ac-est', confirmed: true).then((v) => b = v);
      r.settle();
      w.act.put(EActSt.submitted, title: '已经叫车', text: '正在找司机');
      r.settle();
      expect(
        (w.calls.length, a, b),
        (1, (st: EActSt.submitted, text: '正在找司机'), (st: EActSt.submitted, text: '正在找司机')),
      );
      // 背夹上只有它自己那一条。
      expect(r.clip.got.map((p) => p.actId).toSet(), {'ac-1'});
    });

    actTest('手机存不下了：不办，说清楚；同时点的两下都有回话', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.w.store.broken = true;
      final got = <({EActSt st, String text})>[];
      r.m.run(ERun.rideOrder, confirmed: true).then(got.add);
      r.m.run(ERun.rideOrder, confirmed: true).then(got.add);
      r.settle();
      expect(w.calls, isEmpty);
      expect(got, hasLength(2));
      expect(got.toSet(), {(st: EActSt.failed, text: '手机存不下东西了，这件事没有办。清出一点空间再试。')});
      expect(r.clip.got.single.st, EActSt.failed);
    });

    actTest('办到一半盘坏了：事情照办完，结果照报', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      r.press(ERun.rideOrder);
      r.w.store.broken = true;
      w.act.put(EActSt.submitted, title: '已经叫车');
      w.finish();
      r.settle();
      expect(r.clip.last('ac-1')!.st, EActSt.submitted);
    });
  });

  group('存多少、时间、清空', () {
    actTest('只记最近 200 件；没办完的不会被挤掉', (t) {
      final w = _Work();
      var n = 0;
      final r = ActRig(
        t,
        before: (r) => r.m
          ..on(ERun.rideOrder, w.call)
          ..on(ERun.dingJoin, (a) async => n++),
      )..up();
      r.press(ERun.rideOrder, id: 'ac-order');
      for (var i = 0; i < 250; i++) {
        if (i % 50 == 0) w.act.put(EActSt.running, title: '还在办 $i');
        r.press(ERun.dingJoin, id: 'ac-$i', ref: 'ev-$i');
      }
      expect(n, 250);
      expect(r.savedActs, hasLength(200));
      expect(r.savedActs.first, ('ac-order', 'running'));
      expect(r.savedActs.last, ('ac-249', 'success'));
      // 最近的认得，挤掉的当新的。
      r.press(ERun.dingJoin, id: 'ac-100', ref: 'ev-100');
      expect(n, 250);
      r.press(ERun.dingJoin, id: 'ac-3', ref: 'ev-3');
      expect(n, 251);
    });

    actTest('手机时间往回跳两小时：照样认得、照样补报', (t) {
      var n = 0;
      final r = ActRig(
        t,
        before: (r) => r.m.on(ERun.dingJoin, (a) async {
          n++;
          await a.put(EActSt.handedOff);
        }),
      )..up();
      r.press(ERun.dingJoin, ref: 'ev-1');
      r.clip.refuse = (_) => const BrainError('忙', code: ClipErr.busy);
      r.press(ERun.dingJoin, id: 'ac-2', ref: 'ev-2');
      r.down();
      r.clip.refuse = null;
      r.w.skew = const Duration(hours: -2);
      r.up();
      expect(r.clip.last('ac-2')!.st, EActSt.handedOff);
      r.press(ERun.dingJoin, ref: 'ev-1');
      expect(n, 2);
    });

    actTest('清空：不留数据，正办着的后来报也不再写盘；等结果的页面照样等得到；之后照常能用', (t) {
      final w = _Work();
      final r = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      ({EActSt st, String text})? got;
      r.m.run(ERun.rideOrder, confirmed: true).then((v) => got = v);
      r.settle();
      final old = w.act;
      r.m.wipe();
      r.settle();
      r.w.store.wipe();
      r.clip.got.clear();
      old.put(EActSt.submitted, title: '已经叫车');
      r.settle();
      expect((r.w.store.files.length, r.clip.got.length), (0, 0));
      expect(got, (st: EActSt.submitted, text: '已经叫车'));
      expect(r.w.bus.busyBy, isEmpty);
      r.press(ERun.rideOrder);
      expect(w.calls, hasLength(2));
      expect(r.savedActs, [('ac-1', 'accepted')]);
    });

    actTest('清空以后，重启前没办完的也不再冒出来', (t) {
      final w = _Work();
      final a = ActRig(t, before: (r) => r.m.on(ERun.rideOrder, w.call))..up();
      a.press(ERun.rideOrder);
      final b = ActRig(t, old: a)..up();
      b.m.wipe();
      b.settle();
      b.w.store.wipe();
      b.settle(const Duration(minutes: 2));
      expect((b.clip.got.where((p) => p.st == EActSt.unknown).length, b.w.store.files.length), (0, 0));

      // 也不再替它去查。
      final w2 = _Work();
      final c = ActRig(t, before: (r) => r.m.on(ERun.dingAccept, w2.call))..up();
      c.press(ERun.dingAccept, ref: 'ev-1');
      final d = ActRig(t, old: c)..up();
      d.m.wipe();
      d.settle(const Duration(minutes: 2));
      expect(d.w.agenda.refreshes, 0);
    });

    actTest('还没读存盘就清空：盘上剩的也不认', (t) {
      var n = 0;
      final a = ActRig(t, before: (r) => r.m.on(ERun.dingJoin, (a) async => n++))..up();
      a.press(ERun.dingJoin, ref: 'ev-1');
      final b = ActRig(
        t,
        old: a,
        before: (r) => r.m
          ..on(ERun.dingJoin, (a) async => n++)
          ..wipe(),
      )..up();
      b.press(ERun.dingJoin, id: 'ac-2', ref: 'ev-1');
      expect(b.savedActs, [('ac-2', 'success')]);
    });

    actTest('解绑：和那台背夹之间的账清掉，换一台不会收到旧的', (t) {
      final r = ActRig(t, before: (r) => r.m.on(ERun.dingJoin, (a) => a.put(EActSt.handedOff)))..up();
      r.down();
      r.m.run(ERun.dingJoin, ref: 'ev-1');
      r.settle();
      r.m.unbound();
      r.settle();
      expect(r.savedActs, isEmpty);
      r.up();
      expect(r.clip.got, isEmpty);
    });

    actTest('背夹刚收下结果就断了电：连上后再说一遍；早写进去的、手机上点的、没重启过的都不重复说', (t) {
      PushState boot2(int up) => fakeState().copyWith(bootId: 2, upS: up);
      void own(ActRig r) => r.m.on(ERun.dingJoin, (a) => a.put(EActSt.handedOff));
      final a = ActRig(t, before: own)..up();
      a.press(ERun.dingJoin, id: 'ac-1', ref: 'ev-1');
      t.elapse(const Duration(minutes: 1));
      a.press(ERun.dingJoin, id: 'ac-2', ref: 'ev-2');
      a.m.run(ERun.dingJoin, ref: 'ev-3');
      a
        ..settle()
        ..down();
      a.clip.got.clear();
      t.elapse(const Duration(seconds: 6));
      a.w.bus.up(boot2(5));
      a.settle();
      expect(a.clip.got.map((p) => (p.actId, p.st)), [('ac-2', EActSt.handedOff)]);
      a
        ..down()
        ..up();
      expect(a.clip.got, hasLength(1));
      final b = ActRig(t, old: a, before: own);
      b.w.bus.up(boot2(5));
      b.settle();
      expect(b.clip.got, isEmpty);
    });

    actTest('停掉以后才办完的：不再报、不再存、不留定时器；背夹再按不回「收到」，重开的那一份来收尾', (t) {
      final w = _Work();
      final a = ActRig(t, before: (r) => r.m.on(ERun.dingJoin, w.call))..up();
      a.press(ERun.dingJoin, ref: 'ev-1');
      a.m.stop();
      final left = a.saved, n = a.clip.got.length;
      w.act.put(EActSt.running);
      a.settle();
      w.act.put(EActSt.handedOff);
      a.settle();
      expect(a.press(ERun.dingJoin, id: 'ac-2', ref: 'ev-2'), isFalse);
      expect(t.pendingTimers, isEmpty);
      expect(a.saved, left);
      expect(a.clip.got, hasLength(n));

      final b = ActRig(t, old: a, before: (r) => r.m.on(ERun.dingJoin, _Work().call))..up();
      expect((b.clip.last('ac-1')!.st, b.clip.last('ac-1')!.err), (EActSt.failed, 'killed'));
      expect(b.press(ERun.dingJoin, id: 'ac-2', ref: 'ev-2'), isTrue);
    });

    actTest('手机重启后还没解锁过、存盘读不出来：按键不回「收到」，不写盘；解锁后先收尾上次的，再按照常办', (t) {
      final w = _Work();
      void own(ActRig r) => r.m.on(ERun.dingJoin, w.call);
      final a = ActRig(t, before: own)..up();
      a.press(ERun.dingJoin, id: 'ac-1', ref: 'ev-1');
      final left = a.saved;

      final b = ActRig(
        t,
        old: a,
        before: (r) {
          own(r);
          r.w.store.locked = true;
        },
      )..up();
      expect(b.press(ERun.dingJoin, id: 'ac-2', ref: 'ev-2'), isFalse);
      t.elapse(const Duration(minutes: 1));
      expect(b.saved, left);
      expect((w.calls.length, b.w.bus.log.length), (1, 0));

      b.w.store.locked = false;
      t.elapse(const Duration(seconds: 4));
      expect(b.clip.got.map((p) => (p.actId, p.err)), [('ac-1', 'killed')]);
      expect(w.calls, hasLength(1), reason: '一分钟前按的那一下不能现在才办');
      expect(b.press(ERun.dingJoin, id: 'ac-3', ref: 'ev-2'), isTrue);
      expect(w.calls.last.actId, 'ac-3');
    });

    actTest('停掉以后才弹的通知：不再定收走它的闹钟，下次启动补上', (t) {
      final a = ActRig(t);
      a.w.host.front = false;
      a.m.stop();
      a.m.openOnPhone(Uri.parse('dingtalk://x'), title: '打开钉钉', text: '点一下');
      a.settle();
      expect(a.w.host.notes.single.id, 'open');
      expect(t.pendingTimers, isEmpty);
    });
  });

  actTest('报给背夹的每一句都守换词表，不把「打开了」说成「办好了」', (t) {
    final w = _Work();
    final said = <String>[];
    for (final run in ERun.values) {
      for (final how in <void Function()>[
        () {},
        () => w.fail(StateError('x')),
        () => w.fail(const BrainError('x', maybeDone: true)),
      ]) {
        final r = ActRig(
          t,
          before: (r) {
            if (run != ERun.none) r.m.on(run, w.call);
          },
        )..up();
        r.press(run, confirmed: false, id: 'ac-n');
        r.press(run, id: 'ac-y');
        if (run != ERun.none) how();
        r.settle(const Duration(minutes: 2));
        for (final p in r.clip.got) {
          said.addAll([p.title, p.text, p.yes?.label, p.no?.label].nonNulls);
        }
      }
    }
    expect(said.length, greaterThan(100));
    for (final s in said.toSet()) {
      for (final bad in ['小光', '工牌', '约车', 'AI 代接', '已入会', '已付款', 'null', 'BrainError', 'Exception']) {
        expect(s, isNot(contains(bad)));
      }
    }
  });
}

/// 写一次盘 8 毫秒、发一条 5 毫秒。假的一眨眼就完，撞不出「正在存」的空当。
class _SlowWorld extends FakeWorld {
  _SlowWorld() : super(at: t0, real: const {'acts'});
  final _slow = _SlowBus();
  @override
  FakeBus get bus => _slow;
}

class _SlowBus extends FakeBus {
  @override
  Future<R> call<R>(ClipRequest<R> r) async {
    await Future<void>.delayed(const Duration(milliseconds: 5));
    return super.call(r);
  }
}

class _SlowStore implements Store {
  _SlowStore(this._to);
  final Store _to;

  @override
  Future<Map<String, dynamic>?> json(String name) => _to.json(name);

  @override
  Future<void> putJson(String name, Map<String, dynamic> v) async {
    await Future<void>.delayed(const Duration(milliseconds: 8));
    await _to.putJson(name, v);
  }

  @override
  Object? noSuchMethod(Invocation i) => throw UnimplementedError('${i.memberName}');
}

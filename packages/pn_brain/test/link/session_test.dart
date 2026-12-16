/// 会话开张以后的那一串、推送怎么分、对时。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/link/consts.dart';
import 'package:pn_brain/src/link/link.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

PushRecSeg seg(int n) => PushRecSeg(
  id: 'r1',
  seg: RecSegment(n: n, t0Ms: 0, durMs: 1, bytes: 1, crc32: 1),
);

PushTodoOp todoOp(String id) => PushTodoOp(
  opId: id,
  todo: Todo(id: 'td-$id', title: '交报告', state: ETodoState.open, createdAt: 1, updatedAt: 1),
  what: 'done',
);
PushCardAck cardAck(String id) => PushCardAck(id: id, rev: 1, key: ECardKey.yes, at: 1, via: EVia.key);

void main() {
  group('连上以后挨个补发', () {
    test('按先后跑；有人抛错、有人卡住，都不耽误后面的；下次连上再来', () {
      inFake((t) async {
        final r = Rig(t);
        final ran = <String>[];
        ClipRevs? got;
        var bad = true;
        final p = await r.bound(
          setup: (l) {
            l.onReady(90, (_) async => ran.add('90'));
            l.onReady(40, (revs) async {
              got = revs;
              ran.add('40');
            });
            l.onReady(30, (_) async {
              ran.add('30');
              if (bad) throw StateError('名片坏了');
            });
            l.onReady(50, (_) {
              ran.add('50');
              return bad ? Completer<void>().future : Future.value();
            });
          },
        );
        await pass(kSyncLimit);
        expect(ran, ['30', '40', '50', '90']);
        expect(got, isNotNull);
        expect(p.link.ready.value, isTrue);
        expect(p.traced(TraceName.sessSync).single.ok, isFalse);
        expect(p.traced(TraceName.sessReady), hasLength(1));

        ran.clear();
        bad = false;
        r.clip.revs = r.clip.revs.copyWith(cal: 7);
        r.clip.cut('lost:8');
        await p.until(ClipPhase.ready);
        await pass(sec);
        expect(ran, ['30', '40', '50', '90']);
        expect(got!.cal, 7, reason: '给的是背夹这次报的版本');
        expect(p.traced(TraceName.sessSync).last.ok, isTrue);
      });
    });

    test('补到一半断了：剩下的不在断线上硬跑', () {
      inFake((t) async {
        final r = Rig(t);
        final ran = <String>[];
        final p = await r.bound(
          setup: (l) {
            l.onReady(40, (_) async {
              ran.add('40');
              if (ran.length == 1) r.clip.cut('lost:8');
              await pass(ms * 100);
            });
            l.onReady(50, (_) async => ran.add('50'));
          },
        );
        await p.until(ClipPhase.ready);
        await pass(sec);
        expect(ran, ['40', '40', '50']);
      });
    });

    test('第一件事是对时，时刻和时区都对', () {
      inFake((t) async {
        final r = Rig(t);
        await r.bound();
        final first = r.clip.calls.first;
        expect(first.op, 'time_set');
        final at = DateTime.fromMillisecondsSinceEpoch(first.req['epoch_ms'] as int);
        expect(r.now.difference(at).inSeconds, inInclusiveRange(0, 5));
        expect(first.req['tz_min'], r.now.timeZoneOffset.inMinutes);
        expect(r.phone.traced(TraceName.sessTime).single.ok, isTrue);
      });
    });
  });

  group('对时', () {
    Iterable<({String op, Map<String, dynamic> req})> sets(Rig r) =>
        r.clip.calls.where((c) => c.op == 'time_set');

    test('背夹来要、用户改了时间、每隔一天，各发一次；平时不发', () {
      inFake((t) async {
        final r = Rig(t);
        await r.bound();
        r.clip.calls.clear();
        await pass(const Duration(hours: 2));
        expect(sets(r), isEmpty);

        await r.clip.push(const PushTimeReq(why: 'boot'));
        await pass(sec);
        expect(sets(r), hasLength(1));

        // 往回拨三小时，也算跳了
        r.clip.calls.clear();
        r.skew = const Duration(hours: -3);
        await pass(kClockLook + sec);
        expect(sets(r), hasLength(1));
        expect(sets(r).single.req['epoch_ms'], closeTo(r.now.millisecondsSinceEpoch, 70000));
        await pass(const Duration(hours: 1));
        expect(sets(r), hasLength(1), reason: '对过就不再发');

        r.clip.calls.clear();
        await pass(kClockEvery);
        expect(sets(r), hasLength(1));
      });
    });

    test('到了别的时区：一分钟内告诉背夹', () {
      inFake((t) async {
        final r = Rig(t)..zone = const Duration(hours: 8);
        await r.bound();
        expect(sets(r).single.req['tz_min'], 480);
        r.clip.calls.clear();
        r.zone = const Duration(hours: 9);
        await pass(kClockLook + sec);
        expect(sets(r).single.req['tz_min'], 540);
        await pass(const Duration(hours: 1));
        expect(sets(r), hasLength(1));
      });
    });

    test('应答太慢的那次不准，重新对', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.calls.clear();
        r.clip.delay = kClockSlow + ms * 500;
        await r.clip.push(const PushTimeReq(why: 'drift'));
        await pass(sec);
        r.clip.delay = Duration.zero;
        await pass(sec * 5);
        expect(sets(r), hasLength(2));
        expect(p.link.ready.value, isTrue);
      });
    });
  });

  group('推送', () {
    test('状态存盘、上界面；越界的电量收回来', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.batt = 61;
        r.clip.push(r.clip.state()).ignore();
        await pass(ms * 200);
        expect(p.view.state!.batt, 61);
        expect(p.link.state!.batt, 61);
        final j = await p.store.json('clip.json');
        expect((j!['state'] as Map<String, dynamic>)['batt'], 61);
        r.clip.batt = 999;
        r.clip.push(r.clip.state()).ignore();
        await pass(ms * 200);
        expect(p.view.state!.batt, 100);
        expect(p.traced(TraceName.sessState), hasLength(1), reason: '一条线路只记一次');
      });
    });

    test('登记的人全都办完才回「收到」；有人抛错就不回，背夹重发，再办一遍', () {
      inFake((t) async {
        final r = Rig(t);
        final a = <String>[], b = <String>[];
        var bad = true;
        await r.bound(
          setup: (l) {
            l.on<PushTodoOp>((p) async {
              a.add(p.opId);
              if (bad) throw StateError('存不下');
            });
            l.on<PushTodoOp>((p) async => b.add(p.opId));
          },
        );
        final sent = r.clip.push(todoOp('td1'));
        await pass(sec * 4);
        expect(a, isNotEmpty);
        expect(b, isNotEmpty, reason: '一个出错，另一个照样办');
        bad = false;
        expect(await sent, isTrue);
        expect(a.length, greaterThan(1), reason: '没回收到，背夹又发了一遍');
        expect(r.clip.outbox, isEmpty);
      });
    });

    test('办不成的一直不回，留在背夹里，下次连上再补发', () {
      inFake((t) async {
        final r = Rig(t);
        var bad = true;
        final got = <String>[];
        final p = await r.bound(
          setup: (l) => l.on<PushCardAck>((c) async {
            if (bad) throw StateError('x');
            got.add(c.id);
          }),
        );
        expect(await r.clip.push(cardAck('c1')), isFalse);
        expect(r.clip.outbox, hasLength(1));
        bad = false;
        r.clip.cut('lost:8');
        await p.until(ClipPhase.ready);
        await pass(sec);
        expect(got, ['c1']);
        expect(r.clip.outbox, isEmpty);
      });
    });

    test('没人登记的照样回「收到」，只记一次', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        expect(await r.clip.push(todoOp('td1')), isTrue);
        expect(await r.clip.push(todoOp('td2')), isTrue);
        expect(await r.clip.pushRaw({'type': 'from_future', 'x': 1}, needAck: true), isTrue);
        expect(p.traced(kUnheard).where((s) => s.s == 'todo_op'), hasLength(1));
      });
    });

    test('应答丢了，背夹重发同一条：只办一次', () {
      inFake((t) async {
        final r = Rig(t);
        final got = <String>[];
        await r.bound(setup: (l) => l.on<PushTodoOp>((p) async => got.add(p.opId)));
        var eat = 1;
        r.clip.onRx = (c, f) => c == Chan.ctlRx && eat-- > 0 ? const [] : [f];
        expect(await r.clip.push(todoOp('td1')), isTrue);
        expect(got, ['td1']);
      });
    });

    test('同一种按到的顺序办，不同种的互不等待', () {
      inFake((t) async {
        final r = Rig(t);
        final log = <String>[];
        await r.bound(
          setup: (l) {
            l.on<PushRecSeg>((p) async {
              log.add('开始 ${p.seg.n}');
              await pass(p.seg.n == 1 ? sec : ms * 10);
              log.add('办完 ${p.seg.n}');
            });
            l.on<PushRecMark>((p) async => log.add('标记'));
          },
        );
        PushRecSeg seg(int n) => PushRecSeg(
          id: 'r1',
          seg: RecSegment(n: n, t0Ms: 0, durMs: 1, bytes: 1, crc32: 1),
        );
        final all = [
          r.clip.push(seg(1)),
          r.clip.push(seg(2)),
          r.clip.push(
            const PushRecMark(
              id: 'r1',
              mark: RecMark(ms: 1, kind: EMarkKind.mark),
            ),
          ),
        ];
        await Future.wait(all);
        await pass(sec * 2);
        expect(log, ['开始 1', '标记', '办完 1', '开始 2', '办完 2']);
      });
    });

    test('有一条卡住了：同一种后面的最多等 30 秒，不用断线重来', () {
      inFake((t) async {
        final r = Rig(t);
        final got = <int>[];
        await r.bound(
          setup: (l) => l.on<PushRecSeg>((p) async {
            got.add(p.seg.n);
            if (p.seg.n == 1) await Completer<void>().future;
          }),
        );
        for (final n in [1, 2]) {
          r.clip.push(seg(n)).ignore();
        }
        await pass(kPushLimit - sec);
        expect(got, [1]);
        await pass(sec * 2);
        expect(got, [1, 2]);
        expect(r.phone.host.dials, hasLength(1), reason: '还是原来那条连接');
      });
    });

    test('断线前没轮到的，断了就不办了', () {
      inFake((t) async {
        final r = Rig(t);
        final got = <int>[];
        final hold = Completer<void>();
        await r.bound(
          setup: (l) => l.on<PushRecSeg>((p) async {
            got.add(p.seg.n);
            if (p.seg.n == 1) await hold.future;
          }),
        );
        for (final n in [1, 2]) {
          r.clip.push(seg(n)).ignore();
        }
        await pass(ms * 100);
        r.goAway();
        await pass(ms * 100);
        hold.complete();
        await pass(sec * 5);
        expect(got, [1]);
      });
    });

    test('身份还没确认完就到的，等确认了再分', () {
      inFake((t) async {
        final r = Rig(t);
        final seen = <bool>[];
        final p = await r.bound(setup: (l) => l.on<PushTodoOp>((_) async => seen.add(l.ready.value)));
        r.goAway();
        await pass(ms * 100);
        // 紧跟在 hello 的应答后面就到：这时候还不知道对面是不是自己的背夹
        final early = sliceCtl(
          utf8.encode(jsonEncode(todoOp('td1').toJson())),
          id: 900,
          maxFrame: 244,
          needAck: true,
        );
        r.clip.onTx = (c, f) {
          if (c != Chan.ctlTx) return [f];
          r.clip.onTx = null;
          return [f, ...early];
        };
        r.clip.delay = ms * 300;
        r.come();
        await p.until(ClipPhase.checking);
        await pass(ms * 500);
        expect(p.view.phase, ClipPhase.checking);
        expect(seen, isEmpty);
        await p.until(ClipPhase.ready);
        await pass(sec);
        expect(seen, [true]);
      });
    });

    test('坏帧、重复的帧都不影响后面的', () {
      inFake((t) async {
        final r = Rig(t);
        final got = <String>[];
        final p = await r.bound(setup: (l) => l.on<PushTodoOp>((o) async => got.add(o.opId)));
        var n = 0;
        r.clip.onTx = (c, f) {
          if (c != Chan.ctlTx) return [f];
          // 内容靠蓝牙自己的校验和加密保着，坏的只会是帧头对不上、只来了半截
          final bad = Uint8List.fromList(f)..[1] = 9;
          final half = Uint8List.sublistView(f, 0, f.length - 3);
          return switch (++n % 3) {
            0 => [bad, half, f],
            1 => [f, f],
            _ => [f],
          };
        };
        for (var i = 0; i < 9; i++) {
          expect(await r.clip.push(todoOp('td$i')), isTrue);
        }
        expect(got, [for (var i = 0; i < 9; i++) 'td$i']);
        expect((await p.link.call(const StateGetReq())).batt, 80);
      });
    });
  });

  group('请求', () {
    test('应答丢了：协议包用同一个编号重发，背夹只办一次', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.calls.clear();
        var eat = 1;
        r.clip.onTx = (c, f) => c == Chan.ctlTx && eat-- > 0 ? const [] : [f];
        await p.link.call(const LocateReq(on: true));
        expect(r.clip.calls.where((c) => c.op == 'locate'), hasLength(1));
        expect(r.clip.dupRequests, 1);
      });
    });

    test('一直不应：超时，说明可能已经办了', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.mute.add('locate');
        await expectLater(
          p.link.call(const LocateReq(on: true)),
          throwsA(brainError(ClipErr.timeout, maybeDone: true, fix: Fix.retry)),
        );
      });
    });

    test('背夹不肯：错误名原样带出来，话是人话', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.on['locate'] = (_) => throw const FakeErr(ClipErr.lowBatt);
        try {
          await p.link.call(const LocateReq(on: true));
          fail('没抛');
        } on BrainError catch (e) {
          expect(e.code, ClipErr.lowBatt);
          expect(e.maybeDone, isFalse);
          expect(e.text, allOf(isNot(contains('low_batt')), endsWith('。')));
        }
      });
    });

    test('找背夹：最多响 30 秒由背夹自己停，手机只发开和关', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.calls.clear();
        await p.link.locate(true);
        await pass(const Duration(minutes: 1));
        expect(r.clip.calls.where((c) => c.op == 'locate').map((c) => c.req['on']), [true]);
        await p.link.locate(false);
        expect(r.clip.calls.last.req['on'], false);
      });
    });

    test('慢操作：结果先到、后到都接得住；失败、断线、太久都说清楚', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        final a = await p.link.call(const FsCheckReq());
        expect(await p.link.opDone(a.opId), '没发现问题');

        final b = await p.link.call(const FsCheckReq());
        await pass(sec);
        expect(await p.link.opDone(b.opId), '没发现问题', reason: '结果比等它的人先到');

        r.clip.on['fs_check'] = (_) {
          Timer(
            sec,
            () => r.clip.push(
              const PushOpDone(opId: 90, op: 'fs_check', ok: false, err: ClipErr.io, text: '卡坏了'),
            ),
          );
          return {'op_id': 90};
        };
        await p.link.call(const FsCheckReq());
        await expectLater(
          p.link.opDone(90),
          throwsA(brainError(ClipErr.io).having((e) => e.text, 'text', '卡坏了。')),
        );

        r.clip.on['fs_check'] = (_) => {'op_id': 91};
        await p.link.call(const FsCheckReq());
        await expectLater(
          p.link.opDone(91, timeout: sec * 5),
          throwsA(brainError(ClipErr.timeout, maybeDone: true)),
        );

        r.clip.on['fs_check'] = (_) => {'op_id': 92};
        await p.link.call(const FsCheckReq());
        final w = expectLater(p.link.opDone(92), throwsA(brainError(ClipError.linkLost, maybeDone: true)));
        r.clip.cut('lost:8');
        await w;
      });
    });
  });

  test('陌生手机试过连接：按最近一天的报', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      expect(p.view.strangers, 0);
      r.clip.push(const PushRejectEvt(n: 3, at: 1)).ignore();
      await pass(ms * 100);
      expect(p.view.strangers, 3);
      r.goAway();
      final q = await r.kill();
      expect(q.view.strangers, 3, reason: '重启后还在');
      await pass(kStrangerKeep);
      r.come();
      await q.until(ClipPhase.ready);
      expect(q.view.strangers, 0);
    });
  });

  test('背夹重启过：话说清楚了就接着用，重新对时', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      r.clip
        ..timeOk = false
        ..calls.clear()
        ..reboot();
      await p.until(ClipPhase.ready);
      await pass(sec);
      expect(r.clip.timeOk, isTrue);
      expect(p.link.state!.bootId, 2);
    });
  });

  test('停了以后什么都不剩', () {
    inFake((t) async {
      final r = Rig(t);
      final LinkModule l = (await r.bound()).link;
      await l.stop();
      await pass(sec);
      expect(r.clip.online, isFalse);
      final n = r.phone.host.dials.length;
      await pass(const Duration(hours: 1));
      expect(r.phone.host.dials, hasLength(n));
      expect(t.periodicTimerCount, 0);
    });
  });
}

/// 升级走一遍，和路上每一种断法：断线、断电、App 被杀、录音、没电、装坏了退回去。
library;

import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'clip_sim.dart';

void rig(String name, void Function(OtaRig r) f, {ApplyStyle style = ApplyStyle.last}) =>
    test(name, () => fakeAsync((t) => f(OtaRig(t, style: style))));

const _min = Duration(minutes: 1);

void main() {
  group('一路顺利', () {
    for (final s in ApplyStyle.values) {
      rig('三块都换好（固件按「${s.name}」换）：版本对上才算完', (r) {
        r.up();
        expect(r.run(r.api.useFile(Kit().file)), isNull);
        expect((r.v.phase, r.v.next, r.v.bytes), (OtaPhase.available, '0.2.0', 9500));
        expect(r.run(r.api.start()), isNull);
        r.t.elapse(const Duration(minutes: 6));
        expect((r.v.phase, r.v.text), (OtaPhase.done, '升级好了，现在是 0.2.0。'));
        expect(r.fw, '0.2.0 0.2.0 2');
        expect(r.v.now!.c6, '0.2.0');
        // 收尾：手机上不留几 MB 的包，连接也不再占着。
        expect(r.parts, isEmpty);
        expect(r.saved.keys, isNot(contains('plan')));
        expect(r.w.bus.busyBy, isEmpty);
      }, style: s);
    }

    rig('先换两颗芯片，站稳了再写字库：字库退不回来，要最后写', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 6));
      expect(
        [
          for (final q in r.w.bus.log)
            if (q is OtaBeginReq) q.target.wire else if (q is OtaApplyReq) '装',
        ],
        ['c6', 'p4', '装', 'res', '装'],
      );
      final q = r.w.bus.sent<OtaBeginReq>().first;
      expect((q.ver, q.size, q.kid, q.off), ('0.2.0', 1900, Kid.ota, null));
    });

    rig('界面一直有话说：进度只往前走，装的时候、检查的时候各说各的', (r) {
      r.tick = const Duration(seconds: 2);
      r.up();
      r.run(r.api.useFile(Kit().file));
      final seen = <OtaView>[];
      r.api.view.changes.listen(seen.add);
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 6));
      final ph = <OtaPhase>[];
      for (final v in seen) {
        if (ph.isEmpty || ph.last != v.phase) ph.add(v.phase);
      }
      expect(ph, [
        OtaPhase.sending, OtaPhase.verifying, OtaPhase.sending, OtaPhase.verifying, OtaPhase.applying,
        OtaPhase.sending, OtaPhase.verifying, OtaPhase.applying, OtaPhase.done, //
      ]);
      final first = seen.takeWhile((v) => v.phase != OtaPhase.applying).map((v) => v.pct).toList();
      expect(first, [...first]..sort());
      expect(first.last, 100);
      final says = [for (final v in seen) v.text];
      expect(says, contains(startsWith('正在传给背夹，还要大约 2 分钟。')));
      expect(says, contains(startsWith('正在传给背夹，快好了。')), reason: '不说「还要大约 不到 1 分钟」');
      expect(seen.last.text, '升级好了，现在是 0.2.0。');
    });

    rig('只差一块的就只传一块', (r) {
      r.change(
        r.st.copyWith(
          fw: const FwVersions(p4: '0.2.0', c6: '0.1.0', res: '2', core: '0.2.0'),
        ),
      );
      r.up();
      r.run(r.api.useFile(Kit().file));
      expect(r.v.bytes, 1900);
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 3));
      expect([for (final q in r.w.bus.sent<OtaBeginReq>()) q.target], [EOtaTarget.c6]);
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
    });

    rig('在别的 App 里：装好了弹一条通知', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.w.host.front = false;
      r.t.elapse(const Duration(minutes: 5));
      expect(r.w.acts.notes.single.title, '背夹升级好了');
      expect(r.w.acts.notes.single.route, '/device/firmware');
    });

    rig('在 App 里装好了：掉一条横幅，过一会儿自己消失', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      AppBanner? b;
      r.w.k.banner.changes.listen((v) => b = v ?? b);
      r.t.elapse(const Duration(minutes: 6));
      expect((b!.title, b!.level), ('背夹升级好了', Level.ok));
      expect(r.w.k.banner.value, isNull);
      expect(r.w.acts.notes, isEmpty);
    });

    rig('每装一轮是一次完整的升级链，诊断说得出走到头了', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 6));
      expect(
        [
          for (final s in r.w.trace.steps)
            if (s.step.startsWith('ota')) '${s.step} ${s.ok}',
        ],
        [
          for (var i = 0; i < 2; i++) ...['ota.start true', 'ota.get true', 'ota.done true'],
        ],
      );
      final runs = {for (final s in r.w.trace.steps) s.s};
      expect(runs, hasLength(2), reason: '两轮各有各的编号');
      expect(runs.every((s) => RegExp(r'^ot-[0-9a-f]{16}$').hasMatch(s!)), isTrue);
    });
  });

  group('不让升', () {
    rig('录音中、通话中、没电又没接电源：各说各的原因，一个字节都不传；接上电源就能升', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      String no() => (r.run(r.api.start())! as BrainError).text;
      r.change(r.st.copyWith(rec: 'r261126-1400-0001'));
      expect(no(), '背夹正在录音，录完再升级。');
      r.change(fakeState(batt: 25));
      expect(no(), '背夹电量只有 25%。接上电源，或者充到 30% 再升级。');
      r.w.calls.busy = true;
      r.change(fakeState());
      expect(no(), '正在通话，挂断以后再升级。');
      r.w.calls.busy = false;
      expect(r.w.bus.sent<OtaBeginReq>(), isEmpty);

      r.change(fakeState(batt: 25, ext: true));
      expect(r.run(r.api.start()), isNull);
      r.t.elapse(const Duration(minutes: 6));
      expect(r.v.phase, OtaPhase.done);
    });

    rig('不让升的时候，诊断页指着「背夹同意升级」这一步', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.change(fakeState(batt: 25));
      r.run(r.api.start());
      final ev = [
        for (final (i, s) in r.w.trace.steps.indexed)
          TraceEvt(
            t: r.w.k.now().millisecondsSinceEpoch + i,
            up: 0,
            n: s.step,
            ok: s.ok,
            layer: s.layer,
            a: s.a,
            s: s.s,
          ),
      ];
      final v = diagnoseChain('ota', ev, now: r.w.k.now().millisecondsSinceEpoch + 100);
      expect((v.state, v.step!.ev, v.layer), (TraceState.broken, TraceName.otaBegin, ELayer.user));
      expect(v.user, contains('电量 30% 以上'));
    });

    rig('没连着：说背夹没连上；什么都没选：说先做什么', (r) {
      expect((r.run(r.api.start())! as BrainError).text, '先点「检查新版本」，或者选一个升级包。');
      r.run(r.api.useFile(Kit().file));
      expect(r.run(r.api.start()), same(BrainError.noClip));
    });
  });

  group('路上断了', () {
    rig('传到一半断开，5 分钟后连上：从断的地方接着，不从头来', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.cutAfter = 1000;
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 5));
      expect(r.v.phase, OtaPhase.sending);
      expect(r.v.text, '背夹没连上。把它靠近手机，连上会自动接着升级。');
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      expect([for (final p in r.w.bus.pushed.take(2)) p.$2], [0, 1000]);
      r.t.elapse(const Duration(minutes: 6));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
    });

    for (final at in [460, 2300, 4500]) {
      rig('主控的包收到 ${at * 100 ~/ 4600}% 时背夹断电：开机后从断的地方接着，无线芯片那块不重传', (r) {
        r.up();
        r.run(r.api.useFile(Kit().file));
        r.run(r.api.start());
        r.until(() => r.mark?.t == EOtaTarget.p4 && r.mark!.got >= at);
        final got = r.mark!.got;
        r.powerCut();
        r.t.elapse(_min);
        r.up();
        r.t.elapse(const Duration(seconds: 1));
        expect([for (final q in r.w.bus.sent<OtaBeginReq>()) q.target.wire], ['c6', 'p4', 'p4']);
        expect(r.w.bus.pushed.last.$2, got);
        r.t.elapse(const Duration(minutes: 8));
        expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
      });
    }

    test('传到一半 App 被杀：再打开自己接着，不用再点', () {
      fakeAsync((t) {
        final a = OtaRig(t)..up();
        a.run(a.api.useFile(Kit().file));
        a.run(a.api.start());
        t.elapse(const Duration(seconds: 3));
        final got = a.mark!.got;
        expect(got, inExclusiveRange(0, 4600));
        a.m.stop();
        final b = OtaRig(t, after: a);
        expect(b.v.phase, OtaPhase.sending);
        b.up();
        t.elapse(const Duration(seconds: 1));
        expect(b.w.bus.pushed.first.$2, greaterThanOrEqualTo(got));
        t.elapse(const Duration(minutes: 6));
        expect((b.v.phase, b.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
      });
    });

    test('叫它重启以后 App 被杀：再打开，连上就对版本，不重装', () {
      fakeAsync((t) {
        final a = OtaRig(t)..boot = Duration.zero;
        a.up();
        a.run(a.api.useFile(Kit().file));
        a.run(a.api.start());
        t.elapse(const Duration(seconds: 15));
        expect(a.v.phase, OtaPhase.applying);
        a.m.stop();
        final b = OtaRig(t, after: a);
        expect(b.v.phase, OtaPhase.applying);
        t.elapse(const Duration(minutes: 1));
        b.up();
        t.elapse(const Duration(minutes: 6));
        expect((b.v.phase, b.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
        expect(b.w.bus.sent<OtaBeginReq>().map((q) => q.target), [EOtaTarget.res]);
      });
    });

    rig('传到一半开始录音：等录完，自己接着；不打断录音', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.t.elapse(const Duration(seconds: 1));
      r.change(r.st.copyWith(rec: 'r261126-1400-0001'));
      r.t.elapse(const Duration(minutes: 30));
      expect(r.w.bus.sent<OtaApplyReq>(), isEmpty);
      expect(r.v.text, '背夹正在录音，录完会自动接着升级。');
      r.change(fakeState());
      r.t.elapse(const Duration(minutes: 6));
      expect(r.v.phase, OtaPhase.done);
    });

    rig('都传好了才开始录音：不重启它，录完自己装', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      var rec = true;
      r.w.bus.on_<StateGetReq>(
        (_) => rec && r.staged.length == 2 ? r.st.copyWith(rec: 'r261126-1400-0001') : r.st,
      );
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 20));
      expect(r.w.bus.sent<OtaApplyReq>(), isEmpty);
      expect((r.v.phase, r.v.text), (OtaPhase.ready, '升级包都传好了。背夹正在录音，录完会自动装上。'));
      rec = false;
      r.t.elapse(const Duration(minutes: 6));
      expect(r.v.phase, OtaPhase.done);
    });

    rig('都传好了、还没装，背夹断了一次电：它忘了核对过，重新交一遍再装', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      var rec = true;
      r.w.bus.on_<StateGetReq>(
        (_) => rec && r.staged.length == 2 ? r.st.copyWith(rec: 'r261126-1400-0001') : r.st,
      );
      r.run(r.api.start());
      r.until(() => r.v.phase == OtaPhase.ready);
      r.powerCut();
      rec = false;
      r.t.elapse(const Duration(seconds: 20));
      r.up();
      r.t.elapse(const Duration(minutes: 8));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
    });

    rig('字库写到一半、隔了一天多：屏上正缺着字，连上就接着写完，不等人再点', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.until(() => r.mark?.t == EOtaTarget.res && r.mark!.got >= 1000);
      r.down();
      r.t.elapse(const Duration(hours: 30));
      expect(r.v.phase, OtaPhase.sending);
      r.up();
      r.t.elapse(const Duration(minutes: 6));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
    });

    rig('传到一半，背夹上的无线芯片换成了别的版本，包里又没有这一块：停下来说缺什么', (r) {
      final p4 = image(EOtaTarget.p4, 4600);
      r.up();
      r.run(
        r.api.useFile(
          packBytes(
            head(
              '0.2.0',
              [part(EOtaTarget.p4, '0.2.0', p4)],
              set: {'p4': '0.2.0', 'c6': r.st.fw.c6, 'res': r.st.fw.res},
            ),
            [p4],
          ),
        ),
      );
      r.run(r.api.start());
      r.until(() => (r.mark?.got ?? 0) >= 1000);
      r.powerCut();
      r.st = r.st.copyWith(fw: r.st.fw.copyWith(c6: '0.0.9'));
      r.t.elapse(const Duration(seconds: 20));
      r.up();
      r.t.elapse(_min);
      expect(r.v.phase, OtaPhase.failed);
      expect(r.v.text, startsWith('这个升级包不全：还缺「'));
      expect(r.w.bus.sent<OtaApplyReq>(), isEmpty);
    });

    rig('「装」这句话在断线时丢了：连上发现没重启过，再说一次', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.deafOnce = true;
      r.run(r.api.start());
      r.t.elapse(const Duration(seconds: 20));
      r.up();
      r.t.elapse(const Duration(minutes: 8));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
      expect(r.w.bus.sent<OtaApplyReq>(), hasLength(3));
    });

    rig('装的那一刻断了电：开机还是旧版本，不说成「没启动成功」，重新交一遍就装上；写好的不重传', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.until(() => r.w.bus.sent<OtaApplyReq>().isNotEmpty);
      r.powerCut();
      r.t.elapse(const Duration(seconds: 30));
      r.up();
      r.t.elapse(const Duration(minutes: 8));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
      expect(
        [
          for (final (i, q) in r.w.bus.sent<OtaBeginReq>().indexed)
            '${q.target.wire} ${r.w.bus.pushed[i].$2}',
        ],
        [
          'c6 0', 'p4 0', // 第一遍
          'c6 0', 'p4 0', // 续传记号只有一个，换到无线芯片时主控那份就忘了
          'res 0',
        ],
      );
    });

    rig('重启后很久没连回来：不说失败，告诉用户去看一眼背夹', (r) {
      r.boot = const Duration(minutes: 40);
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 3));
      expect(r.v.phase, OtaPhase.applying);
      expect(r.v.text, startsWith('背夹正在装新版本'));
      r.t.elapse(const Duration(minutes: 10));
      expect(r.v.phase, OtaPhase.applying);
      expect(r.v.text, startsWith('背夹还没连回来。看一眼它的屏'));
      r.t.elapse(const Duration(hours: 30));
      expect(r.v.phase, OtaPhase.done);
    });

    test('停了一天多：不再自己接着装，要用户再点一次', () {
      fakeAsync((t) {
        final a = OtaRig(t)..up();
        a.run(a.api.useFile(Kit().file));
        a.cutAfter = 500;
        a.run(a.api.start());
        t.elapse(const Duration(hours: 25));
        expect(a.v.phase, OtaPhase.available);
        expect(a.v.text, startsWith('上次的升级没做完，背夹还是原来的版本，照常能用。'));
        final b = OtaRig(t, after: a)..up();
        t.elapse(const Duration(minutes: 5));
        expect(b.w.bus.sent<OtaBeginReq>(), isEmpty);
        expect(b.run(b.api.start()), isNull);
        t.elapse(const Duration(minutes: 6));
        expect(b.v.phase, OtaPhase.done);
      });
    });

    rig('手机时间往回跳一天：不当成过期，也不会算出负数', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.t.elapse(const Duration(seconds: 2));
      r.w.skew = const Duration(days: -1);
      r.t.elapse(const Duration(minutes: 10));
      expect(r.v.phase, OtaPhase.done);
      expect(r.w.trace.steps.where((s) => s.step == 'ota.done').every((s) => s.a! >= 0), isTrue);
    });
  });

  group('装坏了', () {
    rig('新版本没过开机检查：说清楚已经退回、东西都在、下一步做什么；不自己再装一遍', (r) {
      r
        ..sick = true
        ..up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 10));
      expect(r.v.phase, OtaPhase.failed);
      expect(r.v.text, '新版本在这台背夹上没启动成功，已经自己退回 0.1.0，照常能用，东西都在。先别再装这一版，导出诊断报告发给客服。');
      expect(r.fw, '0.1.0 0.1.0 1');
      expect(r.w.bus.sent<OtaApplyReq>(), hasLength(1));
      expect(
        r.w.bus.sent<OtaBeginReq>().any((q) => q.target == EOtaTarget.res),
        isFalse,
        reason: '旧固件还要用旧字库',
      );
      expect(r.w.trace.steps.last.s, ClipErr.internal);
    });

    rig('新版本起来了、还没说检查过：等它，这时不碰字库；它自己退回去了就说退回去了', (r) {
      final old = r.st.fw;
      r
        ..boot = Duration.zero
        ..up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.until(() => r.st.fw.p4 == '0.2.0');
      r
        ..stored = null
        ..up();
      r.t.elapse(const Duration(seconds: 90));
      expect((r.v.phase, r.v.text), (OtaPhase.trial, '新版本起来了，背夹正在检查自己。'));

      r.powerCut();
      r
        ..st = r.st.copyWith(fw: old, bootWhy: EBootWhy.panic)
        ..stored = const PushOtaEvt(
          target: EOtaTarget.p4,
          st: EOtaSt.failed,
          pct: 0,
          ver: '0.2.0',
          err: 'trial',
        )
        ..up();
      r.t.elapse(_min);
      expect(r.v.phase, OtaPhase.failed);
      expect(r.v.text, startsWith('新版本在这台背夹上没启动成功，已经自己退回 0.1.0，照常能用，东西都在。'));
      expect(r.w.bus.sent<OtaBeginReq>().any((q) => q.target == EOtaTarget.res), isFalse);
    });

    rig('「检查过了」那句话丢了：等两分钟，版本还是新的就往下走', (r) {
      r
        ..boot = Duration.zero
        ..up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.until(() => r.st.fw.p4 == '0.2.0');
      r
        ..stored = null
        ..boot = const Duration(seconds: 20)
        ..up();
      r.t.elapse(const Duration(minutes: 8));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
    });

    rig('新版本说检查过了，跑一会儿又死机退回去：最多装两回，不会没完没了', (r) {
      final old = r.st.fw;
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      for (var i = 0; i < 2; i++) {
        r.until(() => r.st.fw.p4 == '0.2.0' && r.mark?.t == EOtaTarget.res && r.mark!.got >= 500);
        r.powerCut();
        r
          ..st = r.st.copyWith(fw: old, bootWhy: EBootWhy.panic)
          ..stored = null;
        r.t.elapse(const Duration(seconds: 20));
        r.up();
      }
      r.t.elapse(const Duration(minutes: 10));
      expect(r.v.phase, OtaPhase.failed);
      expect(r.v.text, '新版本在这台背夹上没启动成功，已经自己退回 0.1.0。字库只写了一半，屏上会缺字，别的照常能用。先别再装这一版，导出诊断报告发给客服。');
      expect(r.w.bus.sent<OtaApplyReq>(), hasLength(2));
    });

    rig('补推的是更早一版的「没成」：不算到这一版头上', (r) {
      r
        ..stored = const PushOtaEvt(
          target: EOtaTarget.p4,
          st: EOtaSt.failed,
          pct: 0,
          ver: '0.1.5',
          err: 'trial',
        )
        ..up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.until(() => r.w.bus.sent<OtaApplyReq>().isNotEmpty);
      r.powerCut();
      r.t.elapse(const Duration(seconds: 30));
      r.up();
      r.t.elapse(const Duration(minutes: 8));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
    });

    rig('背夹每次连上都把旧结果再推一遍：不当成新的一次', (r) {
      r
        ..sick = true
        ..up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 10));
      expect(r.v.phase, OtaPhase.failed);
      final n = r.w.trace.steps.length;
      for (var i = 0; i < 3; i++) {
        r
          ..down()
          ..up();
        r.t.elapse(_min);
      }
      expect((r.v.phase, r.w.trace.steps.length), (OtaPhase.failed, n));

      // 用户又点了一次，这回装得上：上一次的「失败」还会补推，不能拿来当这一次的结果。
      r.sick = false;
      r.run(r.api.start());
      r.t.elapse(const Duration(seconds: 2));
      r
        ..down()
        ..up();
      r.t.elapse(const Duration(minutes: 8));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
    });

    rig('不是官方签的：背夹不收，告诉用户换一个包，不说「重新绑定」', (r) {
      r.up();
      r.run(r.api.useFile(Kit(key: P256KeyPair.fromPrivate(Uint8List(32)..[31] = 77)).file));
      r.run(r.api.start());
      r.t.elapse(_min);
      expect(r.v.phase, OtaPhase.failed);
      expect(r.v.text, '这个升级包不是官方签发的，背夹没有收。背夹现在的版本不受影响，照常能用。换一个升级包。');
      expect(r.w.bus.pushed, isEmpty);
    });

    rig('传过去总是不对：试三次就停，说下一步', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.w.bus.on_<OtaEndReq>((_) {
        r.mark = null;
        r.w.bus.opResults[7] = const BrainError('内容不对', code: ClipErr.badHash);
        return const OtaEndRsp(opId: 7);
      });
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 5));
      expect(r.v.phase, OtaPhase.failed);
      expect(r.v.text, startsWith('试了几次都没传好。'));
      expect(r.w.bus.sent<OtaEndReq>(), hasLength(3));
    });
  });

  group('取消', () {
    rig('传到一半取消：回到没开始，背夹那边也停；之后还能再升', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.t.elapse(const Duration(seconds: 1));
      expect(r.run(r.api.cancel()), isNull);
      expect((r.v.phase, r.v.next), (OtaPhase.available, '0.2.0'));
      expect(r.w.bus.sent<OtaAbortReq>(), hasLength(1));
      expect(r.w.bus.busyBy, isEmpty);
      final n = r.w.bus.log.length;
      r.t.elapse(const Duration(minutes: 5));
      expect(r.w.bus.log.length, n, reason: '停了就不再发');
      expect((r.w.trace.steps.last.step, r.w.trace.steps.last.s), ('ota.done', 'cancelled'));
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 6));
      expect(r.v.phase, OtaPhase.done);
    });

    rig('已经在装了：停不下来，说清楚等多久', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.until(() => r.v.phase == OtaPhase.applying);
      expect((r.run(r.api.cancel())! as BrainError).text, contains('等它重启完'));
      r.t.elapse(const Duration(minutes: 6));
      expect(r.v.phase, OtaPhase.done);
    });

    rig('字库写到一半取消：提醒屏上会缺字', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      r.until(() => r.mark?.t == EOtaTarget.res && r.mark!.got >= 1000);
      r.run(r.api.cancel());
      expect(r.v.text, startsWith('停下了。字库只写了一半，背夹屏上会缺字，接着升级就好。'));
    });
  });

  test('解绑、清空：升级包和记录都不留；正在传的也停下', () {
    fakeAsync((t) {
      for (final f in ['unbound', 'wipe']) {
        final r = OtaRig(t)..up();
        r.run(r.api.useFile(Kit().file));
        r.run(r.api.start());
        t.elapse(const Duration(seconds: 1));
        r.run(f == 'wipe' ? r.m.wipe() : r.m.unbound());
        expect(r.w.store.files, isEmpty, reason: f);
        expect((r.v.phase, r.v.next), (OtaPhase.idle, ''));
        final n = r.w.bus.log.length;
        t.elapse(const Duration(minutes: 5));
        expect(r.w.bus.log.length, n);
        // 清完和刚装好时一样能用。
        r.run(r.api.useFile(Kit().file));
        expect(r.v.phase, OtaPhase.available);
      }
    });
  });
}

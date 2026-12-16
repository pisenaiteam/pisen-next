/// 复查时找到的毛病，一条一个测试：手机存不下、点了又反悔、时间乱跳、很久才回来、旧卡没收。
library;

import 'dart:async';
import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'clip_sim.dart';
import 'cloud_test.dart' show fill, key, rig, serve;

const _min = Duration(minutes: 1);

/// 连上、查到新版本、点升级。
void go(OtaRig r) {
  r.up();
  serve(r, Kit());
  expect(r.run(r.api.check()), isNull);
  expect(r.run(r.api.start()), isNull);
}

/// 叫它装的那一刻断了电：开机还是旧版本。
void cutPower(OtaRig r) {
  r.until(() => r.v.phase == OtaPhase.applying);
  r.powerCut();
}

void done(OtaRig r) => r.until(() => r.v.phase == OtaPhase.done);

void main() {
  group('手机存不下了', () {
    test('下到一半存不下：停下来说清楚；清出空间再点一次就升完，下好的不重下', () {
      fakeAsync((t) {
        final c = SlowCloud();
        fill(c, Kit());
        final r = OtaRig(t, slow: c)..up();
        r.run(r.api.check());
        r.run(r.api.start());
        t.elapse(const Duration(seconds: 5)); // 第一块已经存好，正在下第二块
        r.w.store.broken = true;
        t.elapse(_min * 2);
        expect(r.v.phase, OtaPhase.failed);
        expect(r.v.text, '手机存不下了。背夹现在的版本不受影响，照常能用。清出一些空间，再点一次「升级」，传好的不用重来。');
        expect(r.w.bus.busyBy, isEmpty);
        r.w.store.broken = false;
        expect(r.run(r.api.start()), isNull);
        done(r);
        expect(c.got, ['c6.bin', 'p4.bin', 'p4.bin', 'res.bin']);
      });
    });

    rig('点「升级」那一刻就存不下：没开始就是没开始，清出空间再点就行', (r) {
      r.up();
      serve(r, Kit());
      r.run(r.api.check());
      r.w.store.broken = true;
      final e = r.run(r.api.start());
      expect(e, isA<BrainError>());
      expect((e! as BrainError).text, '手机存不下了。清出一些空间，再点一次「升级」。');
      expect(r.v.phase, OtaPhase.available);
      r.w.store.broken = false;
      expect(r.run(r.api.start()), isNull);
      done(r);
    });

    rig('叫背夹装之前没存上：不叫它重启，不然它换了新、手机却不记得', (r) {
      go(r);
      r.until(() => r.v.phase == OtaPhase.sending);
      r.w.calls.busy = true; // 传完先等电话挂断
      r.until(() => r.v.phase == OtaPhase.ready);
      r.w.store.broken = true;
      r.w.calls.busy = false;
      r.t.elapse(_min * 2);
      expect(r.w.bus.sent<OtaApplyReq>(), isEmpty);
      expect(r.v.phase, OtaPhase.failed);
      expect(r.v.text, startsWith('手机存不下了。'));
      r.w.store.broken = false;
      r.run(r.api.start());
      done(r);
      expect(r.fw, '0.2.0 0.2.0 2');
    });

    test('存不下的时候点了取消：App 重开以后不会自己又升起来', () {
      fakeAsync((t) {
        final a = OtaRig(t);
        go(a);
        t.elapse(const Duration(seconds: 3));
        a.w.store.broken = true;
        expect(a.run(a.api.cancel()), isNull);
        expect(a.v.phase, OtaPhase.available);
        a.m.stop();
        final b = OtaRig(t, after: a)..up();
        t.elapse(_min * 5);
        expect(b.w.bus.sent<OtaBeginReq>(), isEmpty);
      });
    });

    rig('自动查到新版本时存不下：照样告诉用户、照样出卡，不在后台出错', (r) {
      r.w.store.broken = true;
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      expect((r.v.phase, r.v.next), (OtaPhase.available, '0.2.0'));
      expect(r.w.cards.cards.keys, ['co-0-2-0']);
      expect(r.run(r.api.check()), isNull);
    });

    rig('选升级包时存不下：说清楚，不会一直写着正在核对', (r) {
      r.up();
      r.w.store.broken = true;
      final e = r.run(r.api.useFile(Kit().file));
      expect(e, isA<BrainError>());
      expect((e! as BrainError).text, '手机存不下这个升级包。清出一些空间，再选一次。');
      expect(r.v.phase, OtaPhase.idle);
    });
  });

  test('存盘里少了几项（旧版 App 写的、写坏了）：照样走得下去，不会卡在「正在装」', () {
    fakeAsync((t) {
      final a = OtaRig(t);
      go(a);
      cutPower(a);
      a.m.stop();
      final j = a.saved;
      (j['plan'] as Map<String, dynamic>).remove('tries');
      a.w.store.files['ota.json'] = utf8.encode(jsonEncode(j));
      final b = OtaRig(t, after: a)..up();
      done(b);
      expect(b.fw, '0.2.0 0.2.0 2');
    });
  });

  test('手机重启后还没解锁过、存盘读不出来：不当成没有，读出来就接着升', () {
    fakeAsync((t) {
      final a = OtaRig(t);
      go(a);
      t.elapse(const Duration(seconds: 3));
      a.m.stop();
      final b = OtaRig(t, after: a, locked: true);
      b.up();
      t.elapse(_min);
      expect(b.w.bus.sent<OtaBeginReq>(), isEmpty);
      // 这时来点：说读不出来，不许把原来记的冲掉。
      expect((b.run(b.api.start())! as BrainError).text, '手机重启后还没解锁过，升级的进度先读不出来。解锁一次，过几秒再试。');
      expect((b.run(b.api.check())! as BrainError).code, 'locked');
      expect((b.run(b.api.useFile(Kit().file))! as BrainError).code, 'locked');
      b.w.store.locked = false;
      done(b);
      expect(b.fw, '0.2.0 0.2.0 2');
      expect(b.w.cards.owners.keys, [ECardKind.ota]);
    });
  });

  group('点了又反悔、连点两下', () {
    rig('点了「升级」马上点「取消」：过一会儿不会自己升起来', (r) {
      r.up();
      serve(r, Kit());
      r.run(r.api.check());
      r.api.start().ignore(); // 正在问背夹现在的状态
      expect(r.run(r.api.cancel()), isNull);
      r.t.elapse(_min * 5);
      expect(r.w.bus.sent<OtaBeginReq>(), isEmpty);
      expect(r.v.phase, OtaPhase.available);
    });

    rig('连点两下「检查新版本」、两次都没查到：不会一直写着正在看', (r) {
      r.up();
      r.w.cloud
        ..on = true
        ..rsp[key] = const BrainError('手机现在没网。连上网再试一次。', code: 'offline');
      r.api.check().ignore();
      expect(r.run(r.api.check()), isA<BrainError>());
      expect(r.v.phase, OtaPhase.idle);
    });
  });

  group('背夹上那张升级卡', () {
    /// 过了一天多，又连上、又自动查了一次。
    void nextDay(OtaRig r) {
      r
        ..down()
        ..t.elapse(const Duration(hours: 25))
        ..up();
      r.t.elapse(const Duration(seconds: 1));
    }

    rig('同一版天天查到：不每天重发，三天没理才收得走', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      final till = r.w.cards.cards['co-0-2-0']!.expireAt;
      nextDay(r);
      nextDay(r);
      expect(r.w.cloud.log, hasLength(3));
      expect(r.w.cards.puts, 1);
      expect(r.w.cards.cards['co-0-2-0']!.expireAt, till);
    });

    rig('又出了更新的一版：旧版那张收走', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      serve(r, Kit(ver: '0.3.0', res: '3'));
      nextDay(r);
      expect(r.w.cards.cards.keys, ['co-0-3-0']);
      expect(r.w.cards.deleted.single.$1, 'co-0-2-0');
    });

    rig('云端把这一版收回了、用户改选了别的包：旧卡也收走', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      r.w.cloud.rsp[key] = <String, dynamic>{};
      nextDay(r);
      expect(r.w.cards.cards, isEmpty);
      serve(r, Kit());
      nextDay(r);
      expect(r.w.cards.cards.keys, ['co-0-2-0']);
      r.run(r.api.useFile(Kit(ver: '0.2.5', res: '2').file));
      expect(r.w.cards.cards, isEmpty);
    });

    rig('按的是已经换掉的那一版：告诉他没开始，背夹屏上可是写着「开始升级」', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      final old = r.w.cards.cards['co-0-2-0']!;
      serve(r, Kit(ver: '0.3.0', res: '3'));
      nextDay(r);
      PushCardAck ack(ECardKey k) => PushCardAck(id: old.id, rev: 1, key: k, at: 0, via: EVia.key);
      r.run(r.m.onKey(old, ack(ECardKey.no)));
      expect(r.w.acts.notes, isEmpty);
      r.run(r.m.onKey(old, ack(ECardKey.yes)));
      expect(r.w.acts.notes.single.title, '还没开始升级');
      expect(r.w.acts.notes.single.text, '背夹上那张卡说的是更早的一版，已经换了。点开看看现在的新版本。');
      r.t.elapse(_min);
      expect(r.w.bus.sent<OtaBeginReq>(), isEmpty);
    });
  });

  group('自动查新版本', () {
    rig('一直连着、从不断开：也是每天查一次', (r) {
      serve(r, Kit());
      r.up();
      for (var i = 0; i < 6 * 25; i++) {
        r.t.elapse(const Duration(minutes: 10));
        r.change(r.st); // 背夹至少十分钟报一次状态
      }
      expect(r.w.cloud.log, hasLength(2));
    });

    rig('没查到：隔一小时再来，断断续续连上断开时不每次都问', (r) {
      r.w.cloud
        ..on = true
        ..rsp[key] = const BrainError('手机现在没网。连上网再试一次。', code: 'offline');
      for (var i = 0; i < 10; i++) {
        r.up();
        r.t.elapse(_min);
        r.down();
        r.t.elapse(_min);
      }
      expect(r.w.cloud.log, hasLength(1));
      r.t.elapse(_min * 50);
      r.up();
      r.t.elapse(_min);
      expect(r.w.cloud.log, hasLength(2));
    });

    rig('解绑以后换了一台背夹：马上重新查，不等满一天', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      r.run(r.m.unbound());
      r
        ..down()
        ..up();
      r.t.elapse(const Duration(seconds: 1));
      expect(r.w.cloud.log, hasLength(2));
      expect(r.v.phase, OtaPhase.available);
    });

    rig('上次查的时候手机时间错到了几年以后：改回来照样查', (r) {
      serve(r, Kit());
      r.w.skew = const Duration(days: 900);
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      r
        ..down()
        ..w.skew = Duration.zero
        ..up();
      r.t.elapse(const Duration(seconds: 1));
      expect(r.w.cloud.log, hasLength(2));
    });
  });

  group('很久才回来、时间乱跳', () {
    rig('叫它装以后两天才连回来、又没装上：不自己再重启它，等用户再点一次', (r) {
      go(r);
      cutPower(r);
      r.t.elapse(const Duration(days: 2));
      final sent = r.w.bus.sent<OtaBeginReq>().length;
      r.up();
      r.t.elapse(_min * 10);
      expect(r.w.bus.sent<OtaBeginReq>(), hasLength(sent));
      expect(r.w.bus.sent<OtaApplyReq>(), hasLength(1));
      expect(r.v.phase, OtaPhase.available);
      expect(r.v.text, startsWith('上次的升级没做完，背夹还是原来的版本，照常能用。要接着装就再点一次。'));
      r.run(r.api.start());
      done(r);
    });

    rig('固件换好以后两天才连回来：不自己接着写字库再重启一回，说清楚换到哪了', (r) {
      r.boot = Duration.zero; // 换好了，却一直没连回来
      go(r);
      r.until(() => r.v.phase == OtaPhase.applying);
      r.t.elapse(const Duration(days: 2));
      r.up();
      r.t.elapse(_min * 10);
      expect((r.fw, r.v.phase), ('0.2.0 0.2.0 1', OtaPhase.available));
      expect(r.v.text, startsWith('上次的升级没做完，固件已经换好，还差字库，照常能用。要接着装就再点一次。'));
      expect(r.w.bus.sent<OtaBeginReq>().map((q) => q.target), isNot(contains(EOtaTarget.res)));
      r.boot = const Duration(seconds: 20);
      r.run(r.api.start());
      done(r);
      expect(r.fw, '0.2.0 0.2.0 2');
    });

    rig('等背夹回来的时候手机时间往回跳了一天：不会跟着多等一天', (r) {
      go(r);
      cutPower(r);
      r.t.elapse(const Duration(seconds: 20));
      r.up();
      r.t.elapse(const Duration(seconds: 5));
      expect(r.v.phase, OtaPhase.applying);
      r.w.skew = const Duration(days: -1);
      done(r);
      expect(r.fw, '0.2.0 0.2.0 2');
    });

    rig('「装」没送到、时间又往回跳：一样会再说一次', (r) {
      r.w.bus.on_<OtaApplyReq>((_) => throw const BrainError('没回话', code: ClipErr.timeout, maybeDone: true));
      go(r);
      r.until(() => r.v.phase == OtaPhase.applying);
      r.w.skew = const Duration(days: -1);
      r.t.elapse(_min * 5);
      expect(r.w.bus.sent<OtaApplyReq>().length, greaterThan(1));
    });
  });

  group('等得久了就松手', () {
    rig('传到一半背夹一直不在：十分钟后不再催着重连，回来了照样接着升完', (r) {
      r.cutAfter = 1000;
      go(r);
      r.until(() => !r.w.bus.ready.value);
      r.t.elapse(_min * 5);
      expect(r.w.bus.busyBy, {'ota'});
      r.t.elapse(_min * 10);
      expect(r.w.bus.busyBy, isEmpty, reason: '占着的时候手机每几秒就连一次，人走远了一天，电就这么没的');
      r.up();
      r.until(() => r.v.phase == OtaPhase.sending);
      r.t.elapse(const Duration(seconds: 1));
      expect(r.w.bus.busyBy, {'ota'});
      done(r);
      expect(r.w.bus.busyBy, isEmpty);
    });

    rig('等一场两小时的录音：不每 15 秒问一次背夹；录完马上接着', (r) {
      go(r);
      r.until(() => r.v.phase == OtaPhase.sending);
      r.down();
      r.change(r.st.copyWith(rec: 'r261126-1400-7f3a'));
      r.up();
      final before = r.w.bus.sent<StateGetReq>().length;
      r.t.elapse(_min * 120);
      expect(r.w.bus.sent<StateGetReq>().length - before, lessThan(200));
      r.change(fakeState().copyWith(bootId: r.st.bootId, fw: r.st.fw));
      r.t.elapse(const Duration(seconds: 1));
      expect(r.v.phase, OtaPhase.sending);
    });
  });

  rig('「装」还没说出口就断了，连着两回：不算装过，连上接着装', (r) {
    var cut = 2;
    r.w.bus.on_<StateGetReq>((_) {
      if (cut > 0 && (r.saved['plan'] as Map<String, dynamic>?)?['stage'] == 'apply') {
        cut--;
        scheduleMicrotask(r.w.bus.down);
      }
      return r.st;
    });
    go(r);
    for (var i = 0; i < 2; i++) {
      r.until(() => !r.w.bus.ready.value);
      expect(r.w.bus.sent<OtaApplyReq>(), isEmpty);
      r.t.elapse(_min);
      r.up();
    }
    done(r);
  });

  rig('背夹那边把传输停了（正好在检查录音盘）：等一下接着传，不说成「已取消」', (r) {
    final real = r.w.bus.onSend!;
    var stop = 1;
    r.w.bus.onSend = (xfer, off, data, onProgress, cancel) {
      if (stop-- > 0) throw const BrainError('已取消。', code: ClipErr.cancelled);
      return real(xfer, off, data, onProgress, cancel);
    };
    go(r);
    done(r);
    r.change(fakeState());
    stop = 99;
    r.run(r.api.useFile(Kit(ver: '0.3.0', res: '3').file));
    r.run(r.api.start());
    r.until(() => r.v.phase == OtaPhase.failed);
    expect(r.v.text, '试了几次都没传好。背夹现在的版本不受影响，照常能用。把背夹放在手机旁边，再点一次「升级」。');
  });
}

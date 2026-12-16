/// 添加背夹：走得通、每一种失败都说清楚、随时被杀或断线都能接着办。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/link/consts.dart';
import 'package:pn_brain/src/link/errors.dart';
import 'package:pn_brain/src/link/saved.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 去掉连着重复的，只看走过哪些步骤。
List<BindStage> stagesOf(List<BindProgress> l) => [
  for (final (i, p) in l.indexed)
    if (i == 0 || l[i - 1].stage != p.stage) p.stage,
];

/// 存盘的和背夹认的是同一份，没有没办完的。
Future<void> expectSame(Rig r) async {
  final b = LinkBook(r.phone.k);
  await b.load();
  expect(b.next, isNull);
  expect(b.cur?.committed, isTrue);
  expect(hexEncode(b.cur!.bindId), hexEncode(r.clip.bindId!));
  expect(r.clip.st, EBindSt.bound);
}

void main() {
  test('iPhone：从找到到能用，每一步都报', () {
    inFake((t) async {
      final r = Rig(t);
      final p = r.phone;
      await p.boot();
      int? onClip;
      r.clip.onNumber = (n) async {
        onClip = n;
        return true;
      };
      r.clip.caps.remove('ancs');
      final got = <BindProgress>[];
      final done = p.link.bind(r.adv).listen(got.add).asFuture<void>();
      await pass(sec * 10);
      expect(got.last.stage, BindStage.notify);
      expect(got.last.text, contains('点「允许」'));
      expect(p.host.notes, isEmpty);
      // 用户点了「允许」
      r.clip.caps.add('ancs');
      r.clip.notifyBindState();
      await done;
      expect(stagesOf(got), [
        BindStage.genuine,
        BindStage.owner,
        BindStage.ready,
        BindStage.code,
        BindStage.secure,
        BindStage.verify,
        BindStage.commit,
        BindStage.notify,
        BindStage.test,
        BindStage.done,
      ]);
      final code = got.where((s) => s.stage == BindStage.code).toList();
      expect(code.first.code, isNull, reason: '数字还没出来，先说要对什么');
      expect(code[1].code, onClip);
      expect(code.last.clipOk, isTrue);
      expect(got.last.deviceId, 'PSN-4E1A-07C2');
      expect(p.host.notes.single.title, 'PISEN');
      expect(p.view.phase, ClipPhase.ready);
      expect(p.view.account.text, '本机');
      expect(p.view.notify.level, Level.ok);
      expect(r.clip.phoneName, 'iPhone 15 Pro');
      expect(r.issuer.log, ['precheck', 'bindToken', 'bindConfirm']);
      await expectSame(r);
      for (final s in [
        TraceName.bindOpen,
        TraceName.bindFound,
        TraceName.bindConn,
        TraceName.bindInfo,
        TraceName.bindToken,
        TraceName.bindPair,
        TraceName.bindOk,
        TraceName.bindCommit,
        TraceName.bindDone,
      ]) {
        expect(p.traced(s).map((x) => x.ok), [true], reason: s);
      }
    });
  });

  test('iPhone 上不允许通知：60 秒后跳过，写明以后在哪打开，别的照用', () {
    inFake((t) async {
      final r = Rig(t);
      r.clip.caps.remove('ancs');
      await r.phone.boot();
      final t0 = t.elapsed;
      final got = await r.phone.link.bind(r.adv).toList();
      expect(got.last.stage, BindStage.done);
      expect(got.last.text, contains('「设置 › 蓝牙」'));
      expect(got.map((s) => s.stage), isNot(contains(BindStage.test)));
      expect(t.elapsed - t0, greaterThanOrEqualTo(kAncsWait));
      expect(r.phone.view.phase, ClipPhase.ready);
      expect(r.phone.view.notify.level, Level.warn);
      // 以后自己打开了
      r.clip.caps.add('ancs');
      r.clip.notifyBindState();
      await pass(ms * 100);
      expect(r.phone.view.notify.level, Level.ok);
    });
  });

  test('绑好了、接着开会话时背夹不应：照样算绑好，断开重来，自己连上', () {
    inFake((t) async {
      final r = Rig(t);
      await r.phone.boot();
      r.clip.mute.add('hello');
      final e = (await r.phone.link.bind(r.adv).toList()).last;
      expect(e.stage, BindStage.done);
      expect(e.text, '绑好了。背夹刚断开了一下，靠近手机会自己连上。');
      r.clip.mute.clear();
      await r.phone.until(ClipPhase.ready);
      await expectSame(r);
    });
  });

  test('安卓没有通知共享这一步', () {
    inFake((t) async {
      final r = Rig(t, platform: 'android');
      await r.phone.boot();
      final got = stagesOf(await r.phone.link.bind(r.adv).toList());
      expect(got.last, BindStage.done);
      expect(got, isNot(anyElement(anyOf(BindStage.notify, BindStage.test))));
      expect(r.phone.host.notes, isEmpty);
    });
  });

  group('失败', () {
    Future<BindProgress> tryBind(Rig r) async {
      await r.phone.boot();
      return (await r.phone.link.bind(r.adv).toList()).last;
    }

    /// 没成的什么都不留下，马上能再来一次，也不占着背夹。
    Future<void> clean(Rig r) async {
      expect(r.phone.view.phase, ClipPhase.none);
      expect(r.phone.host.vault.m[kVaultBind], isNull);
      await pass(ms * 20);
      expect(r.clip.online, isFalse);
    }

    void no(
      String name,
      BindFail why,
      String says,
      Fix fix,
      void Function(Rig r) given, {
      void Function(Rig r)? after,
    }) => test(name, () {
      inFake((t) async {
        final r = Rig(t);
        given(r);
        final e = await tryBind(r);
        expect(e.stage, BindStage.failed);
        expect(e.fail, why);
        expect(e.text, contains(says));
        expect(e.text, endsWith('。'));
        expect(e.fix, fix);
        await clean(r);
        after?.call(r);
      });
    });

    no('手机蓝牙关着', BindFail.btOff, '打开', Fix.open, (r) => r.phone.host.radioNow = RadioState.off);
    no(
      '没有蓝牙权限',
      BindFail.btDenied,
      '手机设置里允许',
      Fix.permission,
      (r) => r.phone.host.radioNow = RadioState.unauthorized,
    );
    no('背夹走远了', BindFail.linkLost, '靠近手机', Fix.retry, (r) => r.air.clear());
    no('电量太低', BindFail.lowBatt, '先充', Fix.retry, (r) => r.clip.batt = 5);
    no('绑在别的手机上', BindFail.taken, '恢复出厂', Fix.none, (r) => takenByOther(r.clip));
    no('手机上没点配对', BindFail.pairRejected, '六位数', Fix.retry, (r) => r.phone.host.onNumber = (_) async => false);
    no('背夹上说数字不一样', BindFail.codeMismatch, '别人的背夹', Fix.retry, (r) => r.clip.onNumber = (_) async => false);
    no(
      '绑在别的账号',
      BindFail.taken,
      '原账号',
      Fix.none,
      (r) => r.issuer.verdict = const Precheck(BindVerdict.taken),
    );
    no(
      '恢复过出厂、还登记在别人名下',
      BindFail.waitClaim,
      '释放给别人',
      Fix.none,
      (r) => r.issuer.verdict = const Precheck(BindVerdict.reclaimOther),
    );
    no(
      '不是正品',
      BindFail.unknownDevice,
      '客服',
      Fix.none,
      (r) => r.issuer.verdict = const Precheck(BindVerdict.unknown),
    );
    no(
      '停用了',
      BindFail.unknownDevice,
      '客服',
      Fix.none,
      (r) => r.issuer.verdict = const Precheck(BindVerdict.blocked),
    );
    no(
      '手机没网',
      BindFail.net,
      '连上网',
      Fix.retry,
      (r) => r.issuer.always['precheck'] = const BindError(BindError.netDown),
    );
    no(
      '没登录',
      BindFail.other,
      '先登录',
      Fix.configure,
      (r) =>
          r.issuer.always['precheck'] = const BrainError('先登录再添加背夹。', fix: Fix.configure, code: 'need_login'),
    );
    no('背夹太旧', BindFail.clipOld, '太旧', Fix.none, (r) => speakProto(r.clip, 0));
    no('手机存不下', BindFail.other, '空间满了', Fix.retry, (r) => r.phone.store.broken = true);
    no('背夹一直不说话', BindFail.linkLost, '没', Fix.retry, (r) => r.clip.onTx = (_, _) => const []);

    test('拖过 5 分钟才确认：说超时，再来一次就好', () {
      inFake((t) async {
        final r = Rig(t);
        r.clip.onNumber = (_) async {
          await pass(const Duration(minutes: 6));
          return true;
        };
        final e = await tryBind(r);
        expect(e.fail, anyOf(BindFail.expired, BindFail.pairTimeout));
        expect(e.text, contains('超时'));
        r.clip.onNumber = null;
        expect((await r.phone.link.bind(r.adv).toList()).last.stage, BindStage.done);
      });
    });

    test('协议里的每一种错都有自己的说法和下一步', () {
      const codes = [
        'TOKEN_EXPIRED',
        'TOKEN_REPLAY',
        'SIG_BAD',
        'BUSY_BOUND',
        'LOW_BATT',
        'NOT_BOUND',
        'STORE_FAIL',
        'USER_NO',
        'PAIR_TIMEOUT',
        'RECLAIM_OTHER',
        'UNKNOWN_DEVICE',
        'BLOCKED',
        'NOT_OWNER',
        'RATE_LIMIT',
        BindError.linkLost,
        BindError.staleBond,
        BindError.noReply,
        BindError.pairNo,
        BindError.netDown,
        BindError.taken,
        BindError.cleaning,
        BindError.unbindNoAck,
        BindError.noLocal,
        'SOMETHING_NEW',
      ];
      for (final c in codes) {
        final p = bindFailed(BindError(c), deviceId: 'PSN-4E1A-07C2');
        expect(p.stage, BindStage.failed);
        expect(p.deviceId, 'PSN-4E1A-07C2');
        expect(p.text, allOf(endsWith('。'), isNot(contains(c))), reason: c);
        expect(p.text, isNot(matches('小光|工牌|约车|AI 代接')));
      }
      expect(bindFailed(const BindError('X', text: '名下最多 5 台')).text, '名下最多 5 台。', reason: '签发方自己的说法优先');
      expect(bindFailed(const BindError(BindError.staleBond)).fix, Fix.open);
      for (final why in ['stale_bond', 'not_clip', 'location_off', 'timeout', 'lost:8', null]) {
        expect(bindLinkFailed(LinkClosed(why)).text, endsWith('。'));
      }
      expect(bindLinkFailed(const LinkClosed('stale_bond')).fail, BindFail.staleBond);
    });

    test('已经绑着一台，不能再添加另一台', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        final other = FakeClip(deviceId: 'PSN-AAAA-0001', now: () => r.clock);
        r.air['R9'] = other;
        final e = (await p.link.bind(Rig.advOf('R9', other)).toList()).last;
        expect(e.text, contains('先把原来那台解绑'));
        await p.until(ClipPhase.ready);
        expect(other.st, EBindSt.unbound);
      });
    });

    test('正在添加时又点一次', () {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        final a = r.phone.link.bind(r.adv).toList();
        await pass(ms * 10);
        final b = await r.phone.link.bind(r.adv).toList();
        expect(b.single.text, contains('先等它办完'));
        expect((await a).last.stage, BindStage.done);
      });
    });
  });

  group('扫描和扫码', () {
    test('按信号排、去重、走了的去掉、不像样的不要；只开一路扫描，不看了就停', () {
      inFake((t) async {
        final r = Rig(t);
        final far = FakeClip(deviceId: 'PSN-AAAA-0001', now: () => r.clock);
        final bad = FakeClip(deviceId: 'PSN-zz-0001', now: () => r.clock);
        r.air
          ..['R9'] = far
          ..['R8'] = bad;
        r.rssi['R1'] = -80;
        final p = r.phone;
        await p.boot();
        var l = <ClipAdv>[];
        final s = p.link.scan().listen((v) => l = v);
        await pass(sec * 2);
        expect(l.map((a) => a.tail), ['AAAA', '4E1A']);
        expect(l.map((a) => a.rssi), [-50, -80]);
        expect(l.every((a) => a.pairing), isTrue);
        // 拿近了就排到前面
        r.rssi['R1'] = -35;
        await pass(sec * 3);
        expect(l.map((a) => a.tail), ['4E1A', 'AAAA']);
        r.air.remove('R9');
        await pass(kAdvKeep + sec * 2);
        expect(l.map((a) => a.tail), ['4E1A']);
        expect(p.host.scanning, 1);
        unawaited(s.cancel());
        await pass(sec);
        expect(p.host.scanning, 0);
        // 关了马上又开：等上一次停干净，不会两路同时开着
        for (var i = 0; i < 5; i++) {
          unawaited(p.link.scan().listen((_) {}).cancel());
          await pass(ms * 10);
        }
        final z = p.link.scan().listen((v) => l = v);
        await pass(sec);
        expect(p.host.scanning, 1);
        unawaited(z.cancel());
        await pass(sec);
        expect(p.host.scanning, 0);
      });
    });

    test('码里的网址、光编号都认；别的码说清楚', () {
      inFake((t) async {
        final r = Rig(t);
        final p = r.phone;
        await p.boot();
        for (final q in [
          'PSN-4E1A-07C2',
          ' psn-4e1a-07c2 ',
          'https://n.pisen.com/d/PSN-4E1A-07C2',
          'https://n.pisen.com/d/PSN-4E1A-07C2/?f=box#x',
        ]) {
          expect((await p.link.findByCode(q))?.remoteId, 'R1', reason: q);
        }
        for (final q in ['', 'https://weixin.qq.com/r/abc', 'PSN-4E1A', 'PSN-4E1A-07C2-99', 'x' * 5000]) {
          await expectLater(p.link.findByCode(q), throwsA(brainError('bad_qr')));
        }
        r.air.clear();
        final t0 = t.elapsed;
        expect(await p.link.findByCode('PSN-4E1A-07C2'), isNull);
        expect(t.elapsed - t0, greaterThanOrEqualTo(kFindByCode));
        p.host.radioTo(RadioState.off);
        await pass(ms * 10);
        await expectLater(p.link.findByCode('PSN-4E1A-07C2'), throwsA(brainError('bt_off')));
      });
    });

    test('扫码找到的、连上一看是尾号相同的另一台：不绑', () {
      inFake((t) async {
        final r = Rig(t);
        r.clip = FakeClip(deviceId: 'PSN-4E1A-9999', now: () => r.clock);
        r.come();
        await r.phone.boot();
        final a = await r.phone.link.findByCode('PSN-4E1A-07C2');
        final e = (await r.phone.link.bind(a!).toList()).last;
        expect(e.fail, BindFail.unknownDevice);
        expect(e.text, contains('不是你扫的那一台'));
        expect(r.clip.st, EBindSt.unbound);
      });
    });
  });

  group('用户走开', () {
    test('还在比数字：什么都不留，马上能重来', () {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        final got = <BindProgress>[];
        final hold = Completer<bool>();
        r.clip.onNumber = (_) => hold.future;
        final s = r.phone.link.bind(r.adv).listen(got.add);
        await pass(sec * 2);
        expect(got.last.stage, BindStage.code);
        unawaited(s.cancel());
        await pass(sec * 2);
        hold.complete(true);
        await pass(sec * 2);
        expect(r.phone.view.phase, ClipPhase.none);
        expect(r.phone.host.vault.m[kVaultBind], isNull);
        expect(r.clip.st, EBindSt.unbound);
        r.clip.onNumber = null;
        expect((await r.phone.link.bind(r.adv).toList()).last.stage, BindStage.done);
      });
    });

    test('还在连、连不上时走开：马上能加另一台，不用等它超时', () {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        final far = FakeClip(deviceId: 'PSN-AAAA-0001', now: () => r.clock);
        final s = r.phone.link.bind(Rig.advOf('R9', far)).listen((_) {});
        await pass(sec);
        unawaited(s.cancel());
        final t0 = t.elapsed;
        expect((await r.phone.link.bind(r.adv).toList()).last.stage, BindStage.done);
        expect(r.phone.link.view.value.deviceId, r.clip.deviceId);
        expect(r.phone.host.dials.map((d) => d.rid), ['R9', 'R1']);
        // 第二次连的是点了以后马上开始的
        expect(r.phone.host.dials.last.ms - t0.inMilliseconds, lessThan(200));
        // 不要了的那台这时才连上：当场断开
        r.air['R9'] = far;
        await pass(sec);
        expect(r.links, contains('R9'));
        expect(far.online, isFalse);
      });
    });

    test('背夹已经认了：后台办完，不留半截', () {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        late StreamSubscription<BindProgress> s;
        s = r.phone.link.bind(r.adv).listen((p) {
          if (p.stage == BindStage.commit) unawaited(s.cancel());
        });
        await r.phone.until(ClipPhase.ready);
        await expectSame(r);
      });
    });

    test('在等通知那一步走开：绑好的不受影响', () {
      inFake((t) async {
        final r = Rig(t);
        r.clip.caps.remove('ancs');
        await r.phone.boot();
        late StreamSubscription<BindProgress> s;
        s = r.phone.link.bind(r.adv).listen((p) {
          if (p.stage == BindStage.notify) unawaited(s.cancel());
        });
        await r.phone.until(ClipPhase.ready);
        await pass(sec * 3);
        expect(r.phone.view.phase, ClipPhase.ready);
        // 走开以后马上就能办别的
        expect((await r.phone.link.unbind().toList()).last.stage, UnbindStage.done);
      });
    });
  });

  test('只差最后一步时没网：说清楚会自己办完，有网以后真的办完', () {
    inFake((t) async {
      final r = Rig(t);
      r.issuer.always['bindConfirm'] = const BindError(BindError.netDown);
      await r.phone.boot();
      final e = (await r.phone.link.bind(r.adv).toList()).last;
      expect(e.fail, BindFail.net);
      expect(e.text, contains('会自己办完'));
      expect(r.clip.st, EBindSt.pending);
      expect(r.phone.view.phase, isNot(ClipPhase.ready));
      expect(r.phone.view.account.text, '还没绑完');
      await pass(sec * 30);
      r.issuer.always.clear();
      await r.phone.until(ClipPhase.ready, limit: const Duration(minutes: 2));
      await expectSame(r);
    });
  });

  test('拖过 10 分钟背夹自己清掉了：手机也清掉，说一声', () {
    inFake((t) async {
      final r = Rig(t);
      r.issuer.always['bindConfirm'] = const BindError(BindError.netDown);
      await r.phone.boot();
      await r.phone.link.bind(r.adv).toList();
      await pass(const Duration(minutes: 13));
      expect(r.clip.st, EBindSt.unbound);
      expect(r.phone.view.phase, ClipPhase.none);
      expect(r.phone.host.vault.m[kVaultBind], isNull);
      r.issuer.always.clear();
      expect((await r.phone.link.bind(r.adv).toList()).last.stage, BindStage.done);
    });
  });

  /// 出事以后：要么自己接着办完，要么重新点一次「添加设备」就好。
  Future<void> recover(Rig r, String at) async {
    await pass(const Duration(minutes: 1));
    if (r.phone.view.phase != ClipPhase.ready) {
      final again = (await r.phone.link.bind(r.adv).toList()).last;
      expect(again.stage, BindStage.done, reason: '$at 以后再点一次：${again.text}');
    }
    await r.phone.until(ClipPhase.ready);
    await pass(sec);
    await expectSame(r);
    expect((await r.phone.link.call(const StateGetReq())).batt, 80);
  }

  test('App 在每一个动作上被杀：重启后都能办完', () {
    var n = 0, more = true;
    for (; more; n++) {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        r.armAt(n);
        final end = r.phone.link.bind(r.adv).toList();
        await pass(sec * 10);
        more = r.died;
        if (!r.died) return expect((await end).last.stage, BindStage.done);
        await r.kill();
        await recover(r, '在第 $n 个动作上被杀');
      });
    }
    expect(n, greaterThan(30), reason: '至少数到了这么多个动作');
  });

  test('在每一个动作上断线：不留死路', () {
    var n = 0, more = true;
    for (; more; n++) {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        r.armAt(n, onDie: () => r.clip.cut('lost:8'));
        final got = await r.phone.link.bind(r.adv).toList();
        more = r.died;
        if (got.last.stage == BindStage.failed) {
          expect(got.last.text, endsWith('。'));
          expect(got.last.fix, isNot(Fix.none), reason: '断线总有下一步');
        }
        r.disarm();
        await recover(r, '在第 $n 个动作上断线');
      });
    }
    expect(n, greaterThan(30));
  });

  test('丢一帧：在每一帧上丢，都能绑好', () {
    var n = 0, more = true;
    for (; more; n++) {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        var i = 0, lost = false;
        List<Uint8List> drop(int _, Uint8List f) {
          if (i++ != n) return [f];
          lost = true;
          return const [];
        }

        r.clip
          ..onTx = drop
          ..onRx = drop;
        await r.phone.link.bind(r.adv).toList();
        more = lost;
        r.disarm();
        await recover(r, '丢了第 $n 帧');
      });
    }
    expect(n, greaterThan(15));
  });
}

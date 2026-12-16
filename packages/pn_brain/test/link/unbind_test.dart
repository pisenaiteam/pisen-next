/// 解绑、重新配对、换手机、恢复出厂以后。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/link/consts.dart';
import 'package:pn_brain/src/link/saved.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

const String kDev = '/v1/devices/PSN-4E1A-07C2';

/// 这台背夹留下的东西一样都不剩。
Future<void> expectGone(Rig r) async {
  final p = r.phone;
  expect(p.view.phase, ClipPhase.none);
  expect(p.view.deviceId, isNull);
  expect(p.host.vault.m.keys, isNot(anyElement(startsWith('pn.link'))));
  final j = await p.store.json(kClipFile);
  expect(j!.keys, containsAll(['phone', 'v']));
  for (final k in ['dev', 'rid', 'state', 'pending', 'reset', 'wifi', 'gone', 'strangers']) {
    expect(j, isNot(contains(k)));
  }
  expect(j['set'], isEmpty);
  expect(p.link.settings.value.bri, isNull);
  expect(p.link.state, isNull);
}

void main() {
  group('解绑', () {
    test('在身边：背夹清完才算，别的模块挨个清，iPhone 提醒忽略设备', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        final got = await p.link.unbind().toList();
        expect(got.map((s) => s.stage), [
          UnbindStage.check,
          UnbindStage.tell,
          UnbindStage.wipe,
          UnbindStage.done,
        ]);
        expect(got.last.needForget, isTrue);
        expect(got.last.text, allOf(contains('设置 › 蓝牙'), contains('忽略此设备')));
        expect(r.clip.st, EBindSt.unbound);
        expect(p.badSpy.unbounds, 1);
        expect(p.spy.unbounds, 1, reason: '前一个出错不耽误它');
        await pass(sec * 2);
        await expectGone(r);
        expect(r.issuer.log, containsAllInOrder(['unbind', 'unbindAck', 'endReport']));
        expect(r.issuer.log.where((s) => s == 'endReport'), hasLength(1));
        expect(r.issuer.ended.single.why, EEndedWhy.unbind);
        for (final s in [
          TraceName.unbindAsk,
          TraceName.unbindGrant,
          TraceName.unbindSend,
          TraceName.unbindGone,
        ]) {
          expect(p.traced(s).map((x) => x.ok), [true], reason: s);
        }
        // 没有背夹了，不再去连
        p.host.dials.clear();
        await pass(const Duration(hours: 1));
        expect(p.host.dials, isEmpty);
        // 马上能重新添加
        expect((await p.link.bind(r.adv).toList()).last.stage, BindStage.done);
      });
    });

    test('安卓不用忽略设备', () {
      inFake((t) async {
        final r = Rig(t, platform: 'android');
        final p = await r.bound();
        final e = (await p.link.unbind().toList()).last;
        expect(e.stage, UnbindStage.done);
        expect(e.needForget, isFalse);
        expect(e.text, isEmpty);
      });
    });

    test('不在身边：先记下，重启也不忘；回来后先办解绑，不办别的', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.goAway();
        await pass(sec);
        final got = await p.link.unbind().toList();
        expect(got.last.stage, UnbindStage.pending);
        expect(got.last.text, contains('下次连上手机时'));
        expect(p.view.phase, ClipPhase.unbinding);
        expect(p.view.account.text, contains('等背夹确认'));
        await expectLater(p.link.setSettings(const ClipSettings(bri: 10)), completes);

        final q = await r.kill();
        expect(q.view.phase, ClipPhase.unbinding);
        r.clip.calls.clear();
        r.come();
        await q.until(ClipPhase.none);
        expect(r.clip.calls, isEmpty, reason: '没开会话，没发任何业务请求');
        expect(r.clip.st, EBindSt.unbound);
        expect(q.banners.last.title, '已经解绑');
        expect(q.spy.unbounds, 1);
        await pass(sec * 2);
        await expectGone(r);
      });
    });

    test('再点一次解绑：用原来那条命令，不重新要', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.goAway();
        await p.link.unbind().toList();
        final cmd = p.host.vault.m[kVaultUnbind];
        expect((await p.link.unbind().toList()).last.stage, UnbindStage.pending);
        expect(p.host.vault.m[kVaultUnbind], cmd);
        expect(r.issuer.log.where((s) => s == 'unbind'), hasLength(1));
      });
    });

    test('没网：一点没动，背夹照常用', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.issuer.always['unbind'] = const BindError(BindError.netDown);
        final e = (await p.link.unbind().toList()).last;
        expect(e.stage, UnbindStage.failed);
        expect(e.text, contains('要联网才能解绑'));
        expect(p.view.phase, ClipPhase.ready);
        expect((await p.link.call(const StateGetReq())).batt, 80);
      });
    });

    test('背夹不认这条命令：说清楚，背夹照常用', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        // 换了一把钥匙签，相当于手机上的签发钥匙丢了
        r.cloud.issuerNow = LocalIssuer(P256KeyPair.generate(), acctMask: '本机', now: () => r.now);
        final e = (await p.link.unbind().toList()).last;
        expect(e.stage, UnbindStage.failed);
        expect(e.text, contains('恢复出厂'));
        await p.until(ClipPhase.ready);
        expect(p.host.vault.m[kVaultUnbind], isNull);
        expect(p.spy.unbounds, 0);
      });
    });

    test('背夹说它绑的已经不是这一份了：算办完，不占着它', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.bindId = randomBytes(16);
        final e = (await p.link.unbind().toList()).last;
        expect(e.stage, UnbindStage.done);
        await pass(sec * 3);
        await expectGone(r);
        expect(r.clip.online, isFalse);
      });
    });

    test('背夹答应了、却迟迟不断开：等 20 秒，我们断开，照样办完', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        var said = false;
        r.clip.onRx = (chan, f) {
          if (chan != Chan.signedCmd) return [f];
          // 等命令整条收完再答
          if (!said) {
            Timer(ms * 50, () {
              final body = utf8.encode(jsonEncode({'op': 'unbind', 'code': 'OK'}));
              sliceCtl(body, id: 0, maxFrame: 244).forEach((x) => r.clip.inject(Chan.bindEvt, x));
            });
          }
          said = true;
          return const [];
        };
        final t0 = t.elapsed;
        final e = (await p.link.unbind().toList()).last;
        expect(e.stage, UnbindStage.done);
        expect((t.elapsed - t0).inSeconds, kWipeWait.inSeconds);
        await pass(sec * 3);
        await expectGone(r);
        expect(r.clip.online, isFalse);
      });
    });

    test('没有背夹、正在添加时点解绑', () {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        expect((await r.phone.link.unbind().toList()).last.stage, UnbindStage.failed);
        final b = r.phone.link.bind(r.adv).toList();
        await pass(ms * 10);
        expect((await r.phone.link.unbind().toList()).last.text, contains('等它办完'));
        expect((await b).last.stage, BindStage.done);
      });
    });

    test('还在等解绑时添加另一台：可以，旧的那台说清楚怎么办；别的模块先丢掉旧的那份再对账', () {
      inFake((t) async {
        final r = Rig(t);
        final told = <int>[];
        final p = await r.bound(setup: (l) => l.onReady(50, (_) async => told.add(r.phone.spy.unbounds)));
        r.goAway();
        await p.link.unbind().toList();
        final old = r.clip;
        r.clip = FakeClip(deviceId: 'PSN-AAAA-0001', now: () => r.clock);
        r.come('R2');
        final e = (await p.link.bind(r.adv).toList()).last;
        expect(e.stage, BindStage.done);
        expect(e.text, contains('恢复出厂'));
        await p.until(ClipPhase.ready);
        await pass(sec);
        expect(told, [0, 1]);
        expect(p.view.deviceId, 'PSN-AAAA-0001');
        // 只说一次
        r.clip.cut('lost:8');
        await p.until(ClipPhase.ready);
        await pass(sec);
        expect(told, [0, 1, 1]);
        // 旧的回来了也不去碰它
        r.air['R1'] = old;
        await pass(const Duration(minutes: 5));
        expect(old.st, EBindSt.bound);
        expect(p.view.phase, ClipPhase.ready);
      });
    });

    test('背夹没回话、连接却还在：先说记下了，断开重来，再送一次', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.onRx = (chan, f) => chan == Chan.signedCmd ? const [] : [f];
        final e = (await p.link.unbind().toList()).last;
        expect(e.stage, UnbindStage.pending);
        expect(e.text, contains('先记下了'));
        expect(r.clip.st, EBindSt.bound);
        r.clip.onRx = null;
        await p.until(ClipPhase.none);
        expect(r.clip.st, EBindSt.unbound);
        await pass(sec * 3);
        await expectGone(r);
      });
    });

    test('账号里点的解绑：一连上、别人还在补发时就来叫，照样办完', () {
      inFake((t) async {
        final r = Rig(t);
        r.cloud.on = true;
        var asked = false;
        UnbindProgress? end;
        final ran = <int>[];
        final p = await r.bound(
          setup: (l) => l
            // account 就是这么叫的：心跳里听说要解绑，不等它办完
            ..onReady(90, (_) async {
              if (asked) unawaited(l.unbind().last.then((e) => end = e));
            })
            ..onReady(95, (_) async {
              await pass(sec);
              ran.add(95);
            }),
        );
        await pass(sec * 2);
        expect(r.cloud.log, isEmpty, reason: '心跳归 account 发，这里一个请求都不发');
        asked = true;
        r.clip.cut('lost:8');
        await p.until(ClipPhase.none);
        expect(end?.stage, UnbindStage.done);
        expect(r.clip.st, EBindSt.unbound);
        await pass(sec * 3);
        await expectGone(r);
        expect(r.issuer.log, contains('unbindAck'));
        expect(p.spy.unbounds, 1);
      });
    });

    /// 出事以后：要么自己办完，要么还绑着、再点一次就好。
    Future<void> finish(Rig r, String at) async {
      await pass(const Duration(minutes: 2));
      if (r.phone.view.phase != ClipPhase.none) {
        final e = (await r.phone.link.unbind().toList()).last;
        expect(e.stage, UnbindStage.done, reason: '$at，再点一次：${e.text}');
      }
      await pass(sec * 3);
      expect(r.clip.st, EBindSt.unbound, reason: at);
      await expectGone(r);
    }

    test('App 在每一个动作上被杀：重启后都办得完', () {
      var n = 0, more = true;
      for (; more; n++) {
        inFake((t) async {
          final r = Rig(t);
          await r.bound();
          r.armAt(n);
          final end = r.phone.link.unbind().toList();
          await pass(sec * 25);
          more = r.died;
          if (!r.died) return expect((await end).last.stage, UnbindStage.done);
          await r.kill();
          await finish(r, '在第 $n 个动作上被杀');
        });
      }
      expect(n, greaterThan(15));
    });

    test('在每一个动作上断线：都办得完', () {
      var n = 0, more = true;
      for (; more; n++) {
        inFake((t) async {
          final r = Rig(t);
          await r.bound();
          r.armAt(n, onDie: () => r.clip.cut('lost:8'));
          final e = (await r.phone.link.unbind().toList()).last;
          expect(e.stage, anyOf(UnbindStage.done, UnbindStage.pending), reason: e.text);
          more = r.died;
          r.disarm();
          await finish(r, '在第 $n 个动作上断线');
        });
      }
      expect(n, greaterThan(15));
    });
  });

  group('重新配对', () {
    test('手机里的配对没了：重新配对一次，别的都还在', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        await p.link.setSettings(const ClipSettings(bri: 33));
        final was = hexEncode(r.clip.bindId!);
        p.host.bonds.clear();
        r.clip.cut('lost:22');
        await p.until(ClipPhase.unpaired);
        final got = await p.link.repair().toList();
        expect(got.last.stage, BindStage.done);
        expect(got.last.text, contains('账号和数据都还在'));
        expect(got.map((s) => s.stage), contains(BindStage.code));
        await p.until(ClipPhase.ready);
        expect(hexEncode(r.clip.bindId!), isNot(was));
        expect(p.link.settings.value.bri, 33);
        expect(p.spy.unbounds, 0);
        expect(r.issuer.log, contains('swap'));
      });
    });

    test('忽略设备以后换了编号：按尾号找到', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        p.host.bonds.clear();
        r.clip.cut('lost:22');
        await p.until(ClipPhase.unpaired);
        r.newAddress();
        expect((await p.link.repair().toList()).last.stage, BindStage.done);
        await p.until(ClipPhase.ready);
      });
    });

    test('在列表里点了自己那台：也当重新配对办，不报「绑在别的手机上」', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        p.host.bonds.clear();
        r.clip.cut('lost:22');
        await p.until(ClipPhase.unpaired);
        expect((await p.link.bind(r.adv).toList()).last.stage, BindStage.done);
        await p.until(ClipPhase.ready);
      });
    });

    test('跟云端登记那一步没成：背夹已经认了，算办成', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        p.host.bonds.clear();
        r.clip.cut('lost:22');
        await p.until(ClipPhase.unpaired);
        r.issuer.always['bindConfirm'] = const BindError(BindError.netDown);
        final e = (await p.link.repair().toList()).last;
        expect(e.stage, BindStage.done);
        await p.until(ClipPhase.ready);
      });
    });

    test('背夹已经恢复过出厂：说清楚，回到「是你本人吗」', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        p.host.bonds.clear();
        r.clip.cut('lost:22');
        await p.until(ClipPhase.unpaired);
        r.clip.wipe(EEndedWhy.reset);
        await pass(sec);
        final e = (await p.link.repair().toList()).last;
        expect(e.stage, BindStage.failed);
        expect(e.text, contains('清空过'));
        await p.until(ClipPhase.wasReset);
      });
    });

    /// 出事以后：自己接上，或者再点一次「重新配对」。
    Future<void> recover(Rig r, String at) async {
      await pass(const Duration(minutes: 1));
      if (r.phone.view.phase != ClipPhase.ready) {
        final e = (await r.phone.link.repair().toList()).last;
        expect(e.stage, BindStage.done, reason: '$at，再点一次：${e.text}');
      }
      await r.phone.until(ClipPhase.ready);
      await pass(sec);
      final b = LinkBook(r.phone.k);
      await b.load();
      expect(hexEncode(b.cur!.bindId), hexEncode(r.clip.bindId!), reason: at);
      expect(b.next, isNull);
    }

    for (final (name, kill) in [('被杀', true), ('断线', false)]) {
      test('重新配对时在每一个动作上$name：钥匙不会丢', () {
        var n = 0, more = true;
        for (; more; n++) {
          inFake((t) async {
            final r = Rig(t);
            final p = await r.bound();
            p.host.bonds.clear();
            r.clip.cut('lost:22');
            await p.until(ClipPhase.unpaired);
            r.armAt(n, onDie: kill ? null : () => r.clip.cut('lost:8'));
            final end = p.link.repair().toList();
            await pass(sec * 30);
            more = r.died;
            if (!r.died) return expect((await end).last.stage, BindStage.done);
            if (kill) await r.kill();
            r.disarm();
            await recover(r, '在第 $n 个动作上$name');
          });
        }
        expect(n, greaterThan(20));
      });
    }
  });

  group('换到这台手机', () {
    /// 换一部什么都没有的新手机。
    Future<Phone> newPhone(Rig r) async {
      r.phone.host.dead = true;
      r.clip.cut('lost:19');
      r.phone = Phone(r, PhoneHost(r, 'ios')..phoneModel = 'iPhone 17', MemStore());
      await r.phone.boot();
      return r.phone;
    }

    test('没有云端：做不成，说清楚该怎么办', () {
      inFake((t) async {
        final r = Rig(t);
        await r.bound();
        final p = await newPhone(r);
        final e = (await p.link.swapHere().toList()).last;
        expect(e.stage, BindStage.failed);
        expect(e.text, allOf(contains('先在旧手机上解绑'), contains('在背夹上恢复出厂')));
        expect(p.view.phase, ClipPhase.none);
      });
    });

    test('有云端：找到自己账号下的那台，换过来；别人的跳过', () {
      inFake((t) async {
        final r = Rig(t);
        await r.bound();
        final old = r.phone;
        r.cloud.on = true;
        // 别人的背夹信号更强，先试到它
        final other = FakeClip(deviceId: 'PSN-AAAA-0001', now: () => r.clock)..preBound();
        r.air = {'R0': other, ...r.air};
        r.cloud.issuerNow = _NotMine(r.issuer, 'PSN-AAAA-0001');
        final p = await newPhone(r);
        final e = (await p.link.swapHere().toList()).last;
        expect(e.stage, BindStage.done, reason: e.text);
        expect(e.text, contains('旧手机上'));
        await p.until(ClipPhase.ready);
        expect(r.clip.phoneName, 'iPhone 17');
        expect(other.phoneName, 'iPhone', reason: '别人那台没动');

        // 旧手机上
        final q = Phone(r, PhoneHost(r, 'ios'), old.store);
        q.host.vault.m.addAll(old.host.vault.m);
        q.host.bonds.addAll(old.host.bonds);
        p.host.dead = true;
        r.clip.cut('lost:19');
        r.phone = q;
        await q.boot();
        await q.until(ClipPhase.unpaired);
        expect(q.view.hint, contains('换到这台手机'));
      });
    });
  });

  group('恢复出厂', () {
    test('连着时按的：马上知道，问是不是本人；手机上的东西清掉背夹那部分', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.wipe(EEndedWhy.reset);
        await p.until(ClipPhase.wasReset);
        expect(p.banners.last.title, '你的背夹 4E1A 恢复了出厂');
        expect(p.banners.last.text, '是你本人操作的吗？');
        await pass(sec);
        expect(p.banners, hasLength(1), reason: '只问一次');
        expect(p.spy.unbounds, 1);
        expect(r.issuer.ended.single.why, EEndedWhy.reset);
        expect(p.view.deviceId, 'PSN-4E1A-07C2');
        expect(p.host.vault.m[kVaultBind], isNull);
        // 问题没答之前不去连，重启也还在问
        final q = await r.kill();
        expect(q.view.phase, ClipPhase.wasReset);
        await pass(const Duration(minutes: 10));
        expect(q.host.dials, isEmpty);
        expect(q.spy.unbounds, 0, reason: '清过了不再清');

        await q.link.answerReset(ResetAnswer.mine);
        expect(q.view.phase, ClipPhase.none);
        expect(q.k.banner.value!.title, '可以重新绑定了');
        expect((await q.link.bind(r.adv).toList()).last.stage, BindStage.done);
        await q.until(ClipPhase.ready);
      });
    });

    test('不在身边时按的：下次连上从 dev_info 看出来', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.goAway();
        r.clip.wipe(EEndedWhy.reset);
        await pass(sec);
        p.host.bonds.clear();
        r.come();
        await p.until(ClipPhase.wasReset);
        await pass(sec);
        expect(r.issuer.log.where((s) => s == 'endReport'), hasLength(1));
        // 释放：忘掉它
        await p.link.answerReset(ResetAnswer.release);
        expect(p.view.phase, ClipPhase.none);
        expect(p.k.banner.value!.title, '已经释放');
      });
    });

    test('不是我：锁着；有云端时告诉云端', () {
      inFake((t) async {
        final r = Rig(t);
        r.cloud.on = true;
        r.cloud.rsp['POST $kDev/reclaim'] = <String, dynamic>{'state': 'RECLAIM'};
        final p = await r.bound();
        r.clip.wipe(EEndedWhy.reset);
        await p.until(ClipPhase.wasReset);
        await pass(sec);
        await p.link.answerReset(ResetAnswer.notMe);
        expect(r.cloud.log.last.$1, 'POST $kDev/reclaim');
        expect(r.cloud.log.last.$2, {'answer': 'not_me'});
        expect(p.view.phase, ClipPhase.wasReset);
        expect(p.view.title, '背夹保持锁定');
        final q = await r.kill();
        expect(q.view.title, '背夹保持锁定');
        // 改主意了
        await q.link.answerReset(ResetAnswer.mine);
        expect(r.cloud.log.last.$2, {'answer': 'mine'});
        expect(q.view.phase, ClipPhase.none);
      });
    });

    test('告诉云端没成：问题留着，再答一次', () {
      inFake((t) async {
        final r = Rig(t);
        r.cloud.on = true;
        final p = await r.bound();
        r.clip.wipe(EEndedWhy.reset);
        await p.until(ClipPhase.wasReset);
        await pass(sec);
        await expectLater(p.link.answerReset(ResetAnswer.release), throwsA(isA<BrainError>()));
        expect(p.view.phase, ClipPhase.wasReset);
      });
    });

    test('恢复出厂以后点「解绑」等于释放', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.wipe(EEndedWhy.reset);
        await p.until(ClipPhase.wasReset);
        await pass(sec);
        expect((await p.link.unbind().toList()).last.stage, UnbindStage.done);
        await expectGone(r);
      });
    });

    test('在别处解的绑：不问是不是本人，直接清掉', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.goAway();
        r.clip.wipe(EEndedWhy.unbind);
        await pass(sec);
        r.come();
        await p.until(ClipPhase.none);
        await pass(sec);
        expect(p.banners.single.title, '背夹已经解绑');
        expect(p.spy.unbounds, 1);
        await expectGone(r);
      });
    });

    test('别的模块清得慢：这时候点「是我，重新绑定」，等清完再绑，新绑的不会被一起忘掉', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        p.spy.slow = sec * 5;
        r.clip.wipe(EEndedWhy.reset);
        await p.until(ClipPhase.wasReset);
        p.host.bonds.clear();
        await p.link.answerReset(ResetAnswer.mine);
        expect((await p.link.bind(r.adv).toList()).last.stage, BindStage.done);
        await pass(sec * 20);
        expect(p.view.phase, ClipPhase.ready);
        expect(p.host.vault.m[kVaultBind], contains(hexEncode(r.clip.bindId!)));
      });
      // 不回答、直接去添加，也一样
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        p.spy.slow = sec * 5;
        r.clip.wipe(EEndedWhy.reset);
        await p.until(ClipPhase.wasReset);
        p.host.bonds.clear();
        expect((await p.link.bind(r.adv).toList()).last.stage, BindStage.done);
        await pass(sec * 20);
        expect(p.view.phase, ClipPhase.ready);
        expect(p.host.vault.m[kVaultBind], contains(hexEncode(r.clip.bindId!)));
      });
    });

    test('解绑后正清着被杀、背夹也走了：重启后不等它回来，自己清完', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        p.spy.slow = sec * 5;
        p.link.unbind().listen((_) {});
        while (p.spy.unbounds == 0) {
          await pass(ms * 20);
        }
        r.goAway();
        final q = await r.kill();
        await q.until(ClipPhase.none);
        await pass(sec * 3);
        expect(q.spy.unbounds, 1, reason: '上一次没清完，重新说一遍');
        await expectGone(r);
      });
    });

    test('清到一半被杀：重启后接着清，清完为止', () {
      var n = 0, more = true;
      for (; more; n++) {
        inFake((t) async {
          final r = Rig(t);
          await r.bound();
          r.armAt(n);
          r.clip.wipe(EEndedWhy.reset);
          await pass(sec * 5);
          more = r.died;
          if (more) await r.kill();
          await r.phone.until(ClipPhase.wasReset, limit: const Duration(minutes: 3));
          await pass(sec * 5);
          expect(r.phone.host.vault.m[kVaultBind], isNull, reason: '第 $n 个动作');
          final j = await r.phone.store.json(kClipFile);
          expect(j, isNot(contains('gone')));
        });
      }
      expect(n, greaterThan(5));
    });
  });

  group('结束证明', () {
    test('报不掉就留着，报成了才删，不重复报', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.issuer.always['endReport'] = const BindError(BindError.netDown);
        r.clip.wipe(EEndedWhy.reset);
        await p.until(ClipPhase.wasReset);
        await pass(sec);
        expect(r.issuer.ended, isEmpty);
        final q = await r.kill();
        r.issuer.always.clear();
        await pass(kReportEvery + sec);
        expect(r.issuer.ended, hasLength(1));
        r.issuer.log.clear();
        await pass(kReportEvery * 3);
        expect(r.issuer.log, isEmpty);
        // 背夹一直带着它，直到重新绑定。看见同一份不再报
        await q.link.answerReset(ResetAnswer.mine);
        expect((await q.link.bind(r.adv).toList()).last.stage, BindStage.done);
        await pass(sec);
        expect(r.issuer.log, isNot(contains('endReport')));
      });
    });

    test('解绑的回执没报上：留着补报', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.issuer.once['unbindAck'] = const BindError(BindError.netDown);
        expect((await p.link.unbind().toList()).last.stage, UnbindStage.done);
        await pass(sec);
        expect((await p.store.json(kClipFile))!['acks'], hasLength(1));
        await pass(kReportEvery);
        expect(r.issuer.log.where((s) => s == 'unbindAck'), hasLength(2));
        expect((await p.store.json(kClipFile))!.containsKey('acks'), isFalse);
      });
    });
  });

  test('清空手机上的数据：什么都不剩，编号也换新的，还能接着用', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      final was = (await p.store.json(kClipFile))!['phone'];
      await p.link.wipe();
      await pass(sec);
      expect(p.view.phase, ClipPhase.none);
      expect(p.host.vault.m, isEmpty);
      expect(r.clip.online, isFalse);
      r.clip.wipe(EEndedWhy.reset);
      await pass(sec);
      p.host.bonds.clear();
      expect((await p.link.bind(r.adv).toList()).last.stage, BindStage.done);
      expect((await p.store.json(kClipFile))!['phone'], isNot(was));
    });
  });

  test('清空时还有一次添加在后台收尾：等它停下再清，不会又写回来', () {
    inFake((t) async {
      final r = Rig(t);
      r.issuer.slow['bindConfirm'] = sec * 5;
      final p = r.phone;
      await p.boot();
      final s = p.link.bind(r.adv).listen((_) {});
      while (!r.issuer.log.contains('bindToken') || r.clip.st != EBindSt.pending) {
        await pass(ms * 20);
      }
      unawaited(s.cancel());
      await p.link.wipe();
      await pass(const Duration(minutes: 1));
      expect(p.host.vault.m, isEmpty);
      expect(p.view.phase, ClipPhase.none);
    });
  });
}

/// 这几台不是这个账号的。
class _NotMine implements Issuer {
  _NotMine(this._in, this.id);
  final Issuer _in;
  final String id;
  @override
  Future<Precheck> precheck(DevInfo info) => _in.precheck(info);
  @override
  Future<SignedCmd> bindToken(DevInfo info, {required String phoneId}) =>
      _in.bindToken(info, phoneId: phoneId);
  @override
  Future<void> bindConfirm({
    required String deviceId,
    required Uint8List bindId,
    required Uint8List proof,
    required String fw,
  }) => _in.bindConfirm(deviceId: deviceId, bindId: bindId, proof: proof, fw: fw);
  @override
  Future<SignedCmd> unbind(String deviceId, Uint8List bindId) => _in.unbind(deviceId, bindId);
  @override
  Future<void> unbindAck(String deviceId, {required Uint8List cmdId, required Uint8List proof}) =>
      _in.unbindAck(deviceId, cmdId: cmdId, proof: proof);
  @override
  Future<SignedCmd> renew(DevInfo info, {required int typ, required String phoneId}) async =>
      info.deviceId == id ? throw const BindError('NOT_OWNER') : _in.renew(info, typ: typ, phoneId: phoneId);
  @override
  Future<void> endReport(String deviceId, EndedProof e) => _in.endReport(deviceId, e);
}

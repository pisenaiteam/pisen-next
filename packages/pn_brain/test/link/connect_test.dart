/// 连接状态机：照 words.dart 那张状态表走一遍。
library;

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/link/consts.dart';
import 'package:pn_brain/src/link/saved.dart';
import 'package:pn_brain/src/link/words.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  group('状态表', () {
    final usb = fakeState().copyWith(fs: fakeState().fs.copyWith(st: EFsState.usb));
    final rows = <(String, Facts, ClipPhase, String title, String? hint, Fix)>[
      ('没绑过', const Facts(), ClipPhase.none, '还没有背夹', '点「添加设备」', Fix.none),
      ('没绑过，蓝牙关着', const Facts(radio: RadioState.off), ClipPhase.none, '还没有背夹', '打开手机蓝牙', Fix.open),
      (
        '没绑过，没给权限',
        const Facts(radio: RadioState.unauthorized),
        ClipPhase.none,
        '还没有背夹',
        '允许 PISEN 使用蓝牙',
        Fix.permission,
      ),
      ('没绑过，安卓没开定位', const Facts(locationOff: true), ClipPhase.none, '还没有背夹', '定位服务', Fix.open),
      ('蓝牙关着', const Facts(bound: true, radio: RadioState.off), ClipPhase.btOff, '手机蓝牙没开', '自己连上', Fix.open),
      (
        '没给权限',
        const Facts(bound: true, radio: RadioState.unauthorized),
        ClipPhase.btDenied,
        '没有蓝牙权限',
        '手机设置里允许',
        Fix.permission,
      ),
      ('正在连', const Facts(bound: true, wire: Wire.connecting), ClipPhase.connecting, '正在连接', null, Fix.none),
      ('核对身份', const Facts(bound: true, wire: Wire.checking), ClipPhase.checking, '正在核对身份', null, Fix.none),
      (
        '连上了',
        Facts(bound: true, wire: Wire.ready, state: fakeState()),
        ClipPhase.ready,
        '已连接',
        null,
        Fix.none,
      ),
      (
        '电量低',
        Facts(bound: true, wire: Wire.ready, state: fakeState(batt: 8)),
        ClipPhase.ready,
        '已连接',
        '电量只剩 8%',
        Fix.none,
      ),
      ('借给电脑', Facts(bound: true, wire: Wire.ready, state: usb), ClipPhase.ready, '已连接', '借给电脑', Fix.none),
      ('不在身边', const Facts(bound: true, wire: Wire.away), ClipPhase.away, '没连上', '靠近手机', Fix.connect),
      (
        '在重启',
        const Facts(bound: true, wire: Wire.away, rebooting: true),
        ClipPhase.away,
        '正在重启',
        '几秒',
        Fix.none,
      ),
      (
        '关了机',
        const Facts(bound: true, wire: Wire.away, turnedOff: true),
        ClipPhase.away,
        '背夹关机了',
        '左键',
        Fix.connect,
      ),
      (
        '配对没了',
        const Facts(bound: true, stuck: Stuck.bond),
        ClipPhase.unpaired,
        '要重新配对',
        '数据都还在',
        Fix.connect,
      ),
      (
        '手机里是旧配对',
        const Facts(bound: true, stuck: Stuck.staleBond),
        ClipPhase.unpaired,
        '要重新配对',
        '忽略 PISEN 背夹',
        Fix.open,
      ),
      (
        '背夹认了别的手机，没有云端',
        const Facts(bound: true, stuck: Stuck.otherPhone),
        ClipPhase.unpaired,
        '背夹换了手机',
        '先在那部手机上解绑，或在背夹上恢复出厂',
        Fix.none,
      ),
      (
        '背夹认了别的手机，有云端',
        const Facts(bound: true, stuck: Stuck.otherPhone, cloud: true),
        ClipPhase.unpaired,
        '背夹换了手机',
        '换到这台手机',
        Fix.connect,
      ),
      ('恢复过出厂', const Facts(reset: true), ClipPhase.wasReset, '背夹恢复了出厂', '是你本人操作的吗', Fix.none),
      (
        '答了不是我',
        const Facts(reset: true, locked: true, cloud: true),
        ClipPhase.wasReset,
        '背夹保持锁定',
        '会被拦下',
        Fix.none,
      ),
      (
        '等它确认解绑',
        const Facts(unbinding: true, wire: Wire.away),
        ClipPhase.unbinding,
        '等背夹确认解绑',
        '不在身边',
        Fix.connect,
      ),
      ('背夹太旧', const Facts(bound: true, wire: Wire.old), ClipPhase.tooOld, '背夹版本太旧', '先升级背夹', Fix.upgrade),
      (
        'App 太旧',
        const Facts(bound: true, wire: Wire.old, appOld: true),
        ClipPhase.tooOld,
        '手机 App 版本太旧',
        '更新手机上的 PISEN',
        Fix.upgrade,
      ),
      ('添加到一半', const Facts(resuming: true, wire: Wire.away), ClipPhase.away, '没连上', '上次添加到一半', Fix.connect),
    ];
    for (final (name, f, phase, title, hint, fix) in rows) {
      test(name, () {
        expect(f.phase, phase);
        final (t, h, x) = f.words;
        expect(t, title);
        expect(h, hint == null ? isNull : contains(hint));
        expect(x, fix);
      });
    }
    test('每个状态都有一行', () => expect({for (final r in rows) r.$3}, ClipPhase.values.toSet()));
    test('用词守规矩', () {
      for (final (_, f, _, _, _, _) in rows) {
        final (t, h, _) = f.words;
        final all = '$t$h${f.accountLayer.text}${f.pairingLayer.text}${f.notifyLayer.text}';
        expect(all, isNot(matches('小光|工牌|约车|AI 代接')));
      }
    });
  });

  test('添加、连上、断开、自己连回来', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      expect(p.view.phase, ClipPhase.ready);
      expect(p.view.deviceId, 'PSN-4E1A-07C2');
      expect(p.view.line, LineKind.ble);
      expect(p.view.account.level, Level.ok);
      expect(p.view.pairing.text, 'iPhone 15 Pro · 加密');
      expect(p.link.ready.value, isTrue);

      r.goAway();
      await pass(ms * 100);
      expect(p.view.phase, ClipPhase.connecting);
      expect(p.link.ready.value, isFalse);
      await expectLater(p.link.call(const StateGetReq()), throwsA(same(BrainError.noClip)));

      await pass(kAwayAfter);
      expect(p.view.phase, ClipPhase.away);
      expect(p.view.state?.batt, 80, reason: '没连上时给上次的');
      expect(p.view.stateAt, isNotNull);

      r.come();
      await p.until(ClipPhase.ready);
      expect(p.phases.sublist(p.phases.length - 4), [
        ClipPhase.connecting,
        ClipPhase.away,
        ClipPhase.checking,
        ClipPhase.ready,
      ]);
      expect(p.traced(TraceName.relinkLost).single.a, 8, reason: '系统给的断开原因');
      expect(p.traced(TraceName.relinkOk).single.a, inInclusiveRange(15, 17), reason: '断了多少秒');
    });
  });

  test('安卓连不上按 1、2、5、10、30、60 秒退避，封顶 60 秒', () {
    inFake((t) async {
      final r = Rig(t, platform: 'android');
      final p = await r.bound();
      p.host.front = false;
      p.host.dials.clear();
      r.goAway();
      await pass(const Duration(minutes: 8));
      final at = [for (final d in p.host.dials) d.ms / 1000];
      final gaps = [for (var i = 1; i < at.length; i++) (at[i] - at[i - 1]).round()];
      // 每次连接本身占 15 秒
      expect(gaps.take(7), [16, 17, 20, 25, 45, 75, 75]);
      expect(p.host.dials.every((d) => d.limit == kConnectLimit), isTrue);
    });
  });

  test('iPhone 由系统一直等，不反复取消重连；回来就连上', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      p.host.front = false;
      p.host.dials.clear();
      r.goAway();
      await pass(const Duration(hours: 5));
      expect(p.host.dials, hasLength(1));
      expect(p.host.dials.single.limit, kSystemWait);
      expect(p.view.phase, ClipPhase.away);
      r.come();
      await p.until(ClipPhase.ready, limit: sec * 5);
    });
  });

  test('关了蓝牙就停，开了接着连', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      p.host.radioTo(RadioState.off);
      await pass(sec);
      expect(p.view.phase, ClipPhase.btOff);
      p.host.dials.clear();
      await pass(const Duration(minutes: 10));
      expect(p.host.dials, isEmpty);
      await expectLater(p.link.reconnect(), throwsA(brainError('bt_off', fix: Fix.open)));

      p.host.radioTo(RadioState.unauthorized);
      await pass(sec);
      expect(p.view.phase, ClipPhase.btDenied);
      await expectLater(p.link.reconnect(), throwsA(brainError('bt_denied', fix: Fix.permission)));

      p.host.radioTo(RadioState.on);
      await p.until(ClipPhase.ready, limit: sec * 10);
    });
  });

  test('一打开蓝牙就是关的：不去连，开了就连', () {
    inFake((t) async {
      final r = Rig(t);
      await r.bound();
      r.phone.host.radioTo(RadioState.off);
      final p = await r.kill();
      await pass(const Duration(minutes: 10));
      expect(p.view.phase, ClipPhase.btOff);
      expect(p.host.dials, isEmpty);
      p.host.radioTo(RadioState.on);
      await p.until(ClipPhase.ready);
    });
  });

  test('手机里的配对没了：说清楚，不再反复去连', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      p.host.bonds.clear();
      r.clip.cut('lost:22');
      await p.until(ClipPhase.unpaired);
      expect(p.view.fix, Fix.connect);
      expect(p.view.pairing.level, Level.bad);
      p.host.dials.clear();
      await pass(const Duration(minutes: 10));
      expect(p.host.dials, isEmpty);
      await expectLater(p.link.reconnect(), throwsA(brainError('unpaired')));
      expect(p.view.phase, ClipPhase.unpaired);
    });
  });

  test('系统说旧配对对不上（stale_bond）', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      p.host.failNext.add('stale_bond');
      r.clip.cut('lost:22');
      await p.until(ClipPhase.unpaired);
      expect(p.view.hint, contains('忽略 PISEN 背夹'));
      expect(p.view.fix, Fix.open);
      // 用户忽略以后开关一次蓝牙，又能连了
      p.host.radioTo(RadioState.off);
      p.host.radioTo(RadioState.on);
      await p.until(ClipPhase.ready, limit: sec * 10);
    });
  });

  test('背夹认了别的手机', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      r.clip.cut('lost:19');
      takenByOther(r.clip);
      await p.until(ClipPhase.unpaired);
      expect(p.view.title, '背夹换了手机');
      expect(p.view.hint, contains('在背夹上恢复出厂'));
      expect(p.view.account.level, Level.warn);
    });
  });

  test('会话校验不对：前两次当信号不好，第三次才说配对没了', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      r.clip.lieAboutAuth = true;
      p.host.dials.clear();
      r.clip.cut('lost:8');
      await p.until(ClipPhase.unpaired);
      expect(p.host.dials, hasLength(3));
      expect(
        p.traced(TraceName.sessAuth).where((s) => !s.ok).map((s) => s.s),
        everyElement(ClipError.badClip),
      );
      expect(p.link.ready.value, isFalse);
    });
  });

  test('背夹版本太旧：只放行升级和问状态', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      speakProto(r.clip, 0, deny: true);
      r.clip.cut('lost:8');
      await p.until(ClipPhase.tooOld);
      expect(p.view.fix, Fix.upgrade);
      expect(p.view.title, '背夹版本太旧');
      expect(p.link.ready.value, isFalse);
      expect((await p.link.call(const StateGetReq())).batt, 80);
      await p.link.call(const OtaAbortReq());
      await expectLater(
        p.link.call(const TimeSetReq(epochMs: 1, tzMin: 0)),
        throwsA(same(BrainError.noClip)),
      );
      await expectLater(p.link.locate(true), throwsA(brainError('too_old', fix: Fix.upgrade)));
      // 升级完重启回来就好了
      r.clip
        ..onTx = null
        ..onRx = null
        ..reboot();
      await p.until(ClipPhase.ready);
    });
  });

  test('手机 App 太旧', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      speakProto(r.clip, 2, deny: true);
      r.clip.cut('lost:8');
      await p.until(ClipPhase.tooOld);
      expect(p.view.title, '手机 App 版本太旧');
      // 背夹更新一些、但还肯和我们谈，就照常用
      speakProto(r.clip, 2);
      r.clip
        ..onRx = null
        ..cut('lost:8');
      await p.until(ClipPhase.ready);
    });
  });

  test('旧连接晚到的应答不混进新会话', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      r.clip.delay = sec * 2;
      final old = p.link.call(const StateGetReq());
      final oldFails = expectLater(
        old,
        throwsA(brainError(ClipError.linkLost, maybeDone: true, fix: Fix.connect)),
      );
      await pass(sec);
      r.clip.cut('lost:8');
      await oldFails;
      r.clip
        ..delay = Duration.zero
        ..batt = 33;
      await p.until(ClipPhase.ready);
      expect((await p.link.call(const StateGetReq())).batt, 33);
    });
  });

  test('背夹不应 hello：一会儿一试，好了自己连上', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      r.clip.mute.add('hello');
      r.clip.cut('lost:8');
      await p.until(ClipPhase.away);
      expect(p.link.ready.value, isFalse);
      r.clip.mute.clear();
      await p.until(ClipPhase.ready);
      expect(p.traced(TraceName.sessHello).where((s) => !s.ok).first.s, ClipErr.timeout);
    });
  });

  test('背夹刚开机让等一下', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      r.clip
        ..notReady = 4
        ..reboot();
      await p.until(ClipPhase.ready, limit: sec * 5);
      expect(p.link.state?.bootId, 2);
    });
  });

  group('用户点「连接」', () {
    test('iPhone 上也直接连一次；连不上说清楚', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.goAway();
        await pass(const Duration(minutes: 3));
        p.host.dials.clear();
        final t0 = t.elapsed;
        await expectLater(p.link.reconnect(), throwsA(same(BrainError.noClip)));
        expect(p.host.dials.first.limit, kConnectLimit);
        expect(t.elapsed - t0, lessThanOrEqualTo(kReconnectLimit));
        // 之后又交给系统等
        await pass(sec * 5);
        expect(p.host.dials.last.limit, kSystemWait);
        r.come();
        await p.link.reconnect();
        expect(p.view.phase, ClipPhase.ready);
        // 已经连着再点没有副作用
        p.host.dials.clear();
        await p.link.reconnect();
        expect(p.host.dials, isEmpty);
      });
    });

    test('还没有背夹', () {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        await expectLater(r.phone.link.reconnect(), throwsA(brainError('no_device')));
      });
    });
  });

  group('App 被杀', () {
    test('重启后照着存盘的去连，连上之前先给上次的样子', () {
      inFake((t) async {
        final r = Rig(t);
        await r.bound();
        r.goAway();
        final p = await r.kill();
        expect(p.view.phase, ClipPhase.connecting);
        expect(p.view.deviceId, 'PSN-4E1A-07C2');
        expect(p.view.state?.batt, 80);
        expect(p.link.state?.batt, 80);
        expect(p.link.has('lan'), isTrue);
        r.come();
        await p.until(ClipPhase.ready, limit: sec * 5);
      });
    });

    test('钥匙只在密钥库里，文件和埋点里都没有', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        final rec = LinkBook(p.k);
        await rec.load();
        final key = hexEncode(rec.cur!.bindKey);
        expect(p.host.vault.m[kVaultBind], contains(key));
        for (final f in p.store.files.values) {
          expect(String.fromCharCodes(f), isNot(contains(key)));
        }
        expect(p.trace.steps.map((s) => '${s.s}').join(), isNot(contains(key)));
      });
    });

    test('文件没了、钥匙还在（重装过 App）：按设备编号认回来', () {
      inFake((t) async {
        final r = Rig(t);
        await r.bound();
        r.phone.store.files.clear();
        // 尾号一样的别人那台先出现，不能认错
        final other = FakeClipTwin.make(r);
        r.air['Z9'] = other;
        final p = await r.kill();
        expect(p.view.deviceId, 'PSN-4E1A-07C2');
        await p.until(ClipPhase.ready);
        expect(r.clip.online, isTrue);
        expect(other.online, isFalse);
      });
    });

    test('存盘的东西坏了也能起来', () {
      inFake((t) async {
        final r = Rig(t);
        await r.bound();
        await r.phone.store.putJson('clip.json', {
          'dev': 7,
          'state': {'batt': 'x'},
          'caps': 'x',
          'set': [1],
          'ended': [
            {'dev': 'a'},
            3,
          ],
          'wifi': [null, 1],
          'reset': 'x',
          'pending': 4,
        });
        final p = await r.kill();
        await p.until(ClipPhase.ready);
      });
    });
  });

  test('换了连接编号：扫到以后按设备编号认回来，记住新的', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      r.air.clear();
      r.clip.cut('lost:8');
      p.host.bonds['R2'] = p.host.bonds['R1']!;
      r.come('R2');
      await p.until(ClipPhase.ready);
      expect(p.traced(TraceName.relinkSeen).single.a, -50);
      r.clip.cut('lost:8');
      p.host.dials.clear();
      await p.until(ClipPhase.ready);
      expect(p.host.dials.map((d) => d.rid), ['R2']);
    });
  });

  test('老地址上现在是另一台：不跟它说话，按尾号把自己那台找回来', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      r.goAway();
      final twin = FakeClipTwin.make(r);
      r.air['R1'] = twin;
      p.phases.clear();
      await pass(const Duration(minutes: 10));
      expect(twin.calls, isEmpty, reason: '一句会话都不跟它开');
      expect(p.phases, isNot(contains(ClipPhase.unpaired)), reason: '不是配对没了，只是没找到');
      expect(p.host.dials.where((d) => d.rid == 'R1'), hasLength(lessThanOrEqualTo(2)), reason: '看过一次就不再连它');

      r.come('R2');
      p.host.bonds['R2'] = p.host.bonds['R1']!;
      await p.until(ClipPhase.ready);
      expect(r.clip.online, isTrue);
      expect(twin.calls, isEmpty);
      expect((await p.store.json(kClipFile))!['rid'], 'R2');
    });
  });

  test('手机重启后还没解锁过：不说「还没有背夹」，什么都不改；解锁以后自己连上', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      final keys = {...p.host.vault.m};
      r.locked = true;
      final q = await r.kill();
      await pass(const Duration(minutes: 5));
      expect(q.view.phase, ClipPhase.connecting);
      expect(q.view.hint, contains('解锁'));
      expect(q.host.dials, isEmpty);
      for (final f in <Future<void> Function()>[
        q.link.reconnect,
        () => q.link.setSettings(const ClipSettings(bri: 1)),
      ]) {
        await expectLater(f(), throwsA(brainError('locked', fix: Fix.retry)));
      }
      expect((await q.link.bind(r.adv).toList()).last.text, contains('解锁'));
      expect((await q.link.unbind().toList()).last.text, contains('解锁'));
      expect(q.host.vault.m, keys);

      q.host.vault.locked = false;
      await q.until(ClipPhase.ready, limit: kLoadAgain + sec * 3);
      expect(q.view.deviceId, r.clip.deviceId);
    });
  });

  test('办长活时：退避不超过 5 秒，半死的连接自己断开重连', () {
    inFake((t) async {
      final r = Rig(t, platform: 'android');
      final p = await r.bound();
      p.link.busy('rec', true);
      p.host.front = false;
      r.goAway();
      await pass(const Duration(minutes: 5));
      p.host.dials.clear();
      await pass(const Duration(minutes: 2));
      expect(p.host.dials.length, greaterThanOrEqualTo(5));
      r.come();
      await p.until(ClipPhase.ready);
      // 背夹那边死了，系统还以为连着
      r.clip.onRx = (_, _) => const [];
      await pass(kBusyBeat + sec * 12);
      expect(p.link.ready.value, isFalse);
      r.clip.onRx = null;
      await p.until(ClipPhase.ready);
      p.link.busy('rec', false);
    });
  });

  test('重启、关机的提示不一样', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      await p.link.power(reboot: true);
      r.air.clear();
      await p.until(ClipPhase.away);
      expect(p.view.title, '正在重启');
      await pass(kRebootSpan);
      expect(p.view.title, '没连上', reason: '一分钟还没回来，就不是重启的事了');
      r.come();
      await p.until(ClipPhase.ready);

      r.clip.on['power'] = (_) => null;
      await p.link.power(reboot: false);
      expect(r.clip.calls.last.req['do'], 'off');
      r.goAway();
      await p.until(ClipPhase.away);
      expect(p.view.title, '背夹关机了');
    });
  });

  test('背夹一会儿在一会儿不在，始终只有一条连接', () {
    inFake((t) async {
      final r = Rig(t);
      final p = await r.bound();
      for (var i = 0; i < 12; i++) {
        r.goAway();
        await pass(ms * (130 * i));
        r.come();
        await pass(ms * (90 * (i % 4)));
        p.host.frontTo(i.isEven);
      }
      await p.until(ClipPhase.ready);
      await pass(const Duration(minutes: 1));
      expect(p.view.phase, ClipPhase.ready);
      expect((await p.link.call(const StateGetReq())).batt, 80);
      p.host.dials.clear();
      await pass(const Duration(minutes: 10));
      expect(p.host.dials, isEmpty);
    });
  });

  test('没绑过就不连、不扫', () {
    inFake((t) async {
      final r = Rig(t);
      await r.phone.boot();
      await pass(const Duration(minutes: 10));
      expect(r.phone.host.dials, isEmpty);
      expect(r.phone.host.scans, 0);
      expect(r.phone.view.phase, ClipPhase.none);
      expect(r.phone.view.deviceId, isNull);
    });
  });
}

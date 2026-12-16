/// 真的 link、真的绑定流程、协议包的假背夹，从头走到尾。云端是假的（cloud_sim.dart）。
library;

import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

const String kDev = '/v1/devices/$kId';

/// 出厂登记过的一台，放在手机旁边。
FakeClip near(World w, [String id = kId]) {
  final c = w.cloud.make(id);
  w.come(c);
  return c;
}

/// 登录、绑好、连着。
Future<FakeClip> cloudBound(World w) async {
  final c = near(w);
  await w.app.boot();
  await w.app.signIn();
  await w.app.bind(c);
  return c;
}

String bidOf(FakeClip c) => hexEncode(c.bindId!);

/// 手机、背夹、云端三处记的是同一次绑定。
void sameEverywhere(World w, FakeClip c) {
  expect(c.st, EBindSt.bound);
  expect(w.app.me?['held'], isA<Json>().having((h) => h['dev'], 'dev', c.deviceId), reason: '手机没记住');
  expect((w.app.me!['held'] as Json)['bid'], bidOf(c), reason: '手机记的和背夹身上的不一样');
  expect(w.cloud.bindings[c.deviceId]?.bid, bidOf(c), reason: '云端记的和背夹身上的不一样');
  expect(w.cloud.bindings[c.deviceId]?.state, 'BOUND');
}

void main() {
  group('用云端', () {
    play('登录、添加：背夹上写的是账号，云端登记好，重开以后照样连得上', (w) async {
      final c = await cloudBound(w);
      expect(c.acct, kMask);
      sameEverywhere(w, c);
      expect(w.cloud.bindings[kId]!.seen, isTrue, reason: '绑好以后要马上报一次心跳，不然云端当它没绑成');
      expect(w.app.me!['held'], {
        'dev': kId, 'bid': bidOf(c), 'by': 'cloud', 'signer': w.cloud.accounts[kPhone], 'who': kMask, //
      });
      // 登录、领令牌、登记用的是同一个手机编号，云端才对得上是哪部手机
      final ids = {
        for (final h in w.cloud.log) ?h.body['phone_id'],
        w.app.me!['phone'],
        w.cloud.bindings[kId]!.phoneId,
      };
      expect(ids, hasLength(1));
      expect(w.app.view.signedIn, isTrue);
      expect(w.app.view.text, '已登录');
      final d = w.app.view.devices.single;
      expect((d.id, d.here, d.phone, d.text), (kId, true, 'iPhone 15 Pro', '配对的是这部手机'));

      w.cloud.log.clear();
      await w.reopen().boot();
      await w.app.phase(ClipPhase.ready);
      await pass(sec * 5);
      expect(w.app.view.who, kMask);
      final beat = w.cloud.hits('POST $kDev/heartbeat').first;
      expect(beat.body, {'st': 'bound', 'bind_id': bidOf(c), 'fw': '0.1.0', 'batt': 80});
      expect(w.cloud.hits('POST /v1/auth/login'), isEmpty, reason: '重开不用重新登录');
      sameEverywhere(w, c);
    });

    play('没登录就添加：请用户先登录，背夹没有动', (w) async {
      final c = near(w);
      await w.app.boot();
      final end = (await w.app.link.bind(w.adv(c)).toList()).last;
      expect(end.stage, BindStage.failed);
      expect(end.text, '先登录账号，再来添加背夹。不想登录，就到「账号」里改成只用本机。');
      expect(end.fix, Fix.configure);
      expect(c.st, EBindSt.unbound);
      expect(w.cloud.log, isEmpty);
    });

    play('背夹是别人的：说清楚是谁的、怎么办', (w) async {
      final c = near(w);
      await w.app.boot();
      await w.app.signIn();
      w.cloud.bindings[kId] = Bound('ab' * 16, '别人', 'ph-x');
      final end = (await w.app.link.bind(w.adv(c)).toList()).last;
      expect(end.stage, BindStage.failed);
      expect(end.fail, BindFail.taken);
      expect(c.st, EBindSt.unbound);
      expect(w.app.me!['held'], isNull);
    });

    play('添加到最后一步断网：云端没登记上就不提交；网回来以后自己办完', (w) async {
      final c = near(w);
      await w.app.boot();
      await w.app.signIn();
      w.cloud.fail('POST $kDev/bind-confirm', CloudSim.unsent, times: 2);
      w.cloud.fail('POST $kDev/bind-confirm', 'internal');
      final end = (await w.app.link.bind(w.adv(c)).toList()).last;
      expect(end.stage, BindStage.failed);
      expect(end.text, contains('只差最后一步'));
      expect(c.st, EBindSt.pending, reason: '云端不认的绑定不许提交，不然以后解绑都办不了');
      await w.app.phase(ClipPhase.ready);
      await pass(sec * 2);
      sameEverywhere(w, c);
    });

    play('云端登记了、回话丢了：再报一次是同一份，绑好', (w) async {
      final c = near(w);
      await w.app.boot();
      await w.app.signIn();
      w.cloud.fail('POST $kDev/bind-confirm', CloudSim.lost);
      await w.app.link.bind(w.adv(c)).toList();
      await w.app.phase(ClipPhase.ready);
      await pass(sec * 2);
      sameEverywhere(w, c);
      expect({for (final h in w.cloud.hits('POST $kDev/bind-confirm')) '${h.body}'}, hasLength(1));
    });

    play('解绑：云端签、背夹清空、回执报上去，手机上的记录也没了', (w) async {
      final c = await cloudBound(w);
      final steps = await w.app.link.unbind().toList();
      expect(steps.last.stage, UnbindStage.done);
      await pass(sec * 3);
      expect(c.st, EBindSt.unbound);
      expect(w.cloud.bindings, isEmpty);
      expect(w.app.me!['held'], isNull);
      expect(w.app.view.devices, isEmpty);
      expect(w.app.view.text, '已登录', reason: '解绑不等于退出登录');
      expect(w.cloud.hits('POST $kDev/unbind').single.body, {'bind_id': isA<String>()});
      // 解完马上能再加
      await w.app.bind(c);
      sameEverywhere(w, c);
    });

    play('背夹不在身边时解绑，App 又被杀了：它回来时才清，回执照样报上去', (w) async {
      final c = await cloudBound(w);
      w.goAway(c);
      await w.app.phase(ClipPhase.away);
      expect((await w.app.link.unbind().toList()).last.stage, UnbindStage.pending);
      expect(w.cloud.bindings[kId]!.state, 'UNBIND_PENDING');
      await w.reopen().boot();
      await pass(min * 20);
      w.come(c);
      await w.app.until(() => w.cloud.bindings.isEmpty, what: '云端收到回执');
      await pass(sec);
      expect(c.st, EBindSt.unbound);
      expect(w.app.me!['held'], isNull);
    });

    play('在别处点了解绑：下次连上就转交，背夹清空，说清楚发生了什么', (w) async {
      final c = await cloudBound(w);
      w.goAway(c);
      await w.app.phase(ClipPhase.away);
      w.cloud.bindings[kId]!.state = 'UNBIND_PENDING';
      w.app.banners.clear();
      w.come(c);
      await w.app.phase(ClipPhase.none);
      await pass(sec * 3);
      expect(c.st, EBindSt.unbound);
      expect(w.cloud.bindings, isEmpty, reason: '回执要报上去');
      expect(w.app.me!['held'], isNull);
      expect(w.cloud.hits('POST $kDev/unbind'), isEmpty, reason: '用户没有在这里点解绑，不许替他要一条新的');
      expect(w.app.banners.map((b) => b.title).last, anyOf('背夹已经解绑', '已经解绑'));
    });

    play('云端早就放开了，背夹上还留着我的绑定：照样清掉', (w) async {
      final c = await cloudBound(w);
      w.goAway(c);
      await w.app.phase(ClipPhase.away);
      w.cloud.bindings.clear();
      w.come(c);
      await w.app.phase(ClipPhase.none);
      await pass(sec * 3);
      expect(c.st, EBindSt.unbound);
      expect(w.app.me!['held'], isNull);
    });

    play('背夹不在身边，问名下背夹时发现别处点过解绑：记下命令，等它回来再清', (w) async {
      final c = await cloudBound(w);
      w.goAway(c);
      await w.app.phase(ClipPhase.away);
      w.cloud.bindings[kId]!.state = 'UNBIND_PENDING';
      await pass(min * 11);
      w.app.banners.clear();
      w.app.host.frontTo(true);
      await w.app.phase(ClipPhase.unbinding);
      await pass(sec);
      expect(w.app.banners.single.title, '背夹等着解绑');
      expect(w.app.banners.single.route, '/device/pending');
      // 再怎么回到前台都只说一次
      await pass(min * 11);
      w.app.host.frontTo(true);
      await pass(min);
      expect(w.app.banners, hasLength(1));
      w.come(c);
      await w.app.until(() => w.cloud.bindings.isEmpty, what: '云端收到回执');
      expect(c.st, EBindSt.unbound);
    });

    play('在背夹上恢复出厂：云端听到证明以后锁住；确认是本人，放开，能重新添加', (w) async {
      final c = await cloudBound(w);
      c.wipe(EEndedWhy.reset);
      await w.app.phase(ClipPhase.wasReset);
      await pass(sec * 2);
      expect(w.cloud.bindings[kId]!.state, 'RECLAIM');
      expect(w.app.me!['held'], isNull);
      expect(w.app.view.devices.single.text, '恢复过出厂，等你确认是不是本人操作的');
      await w.app.link.answerReset(ResetAnswer.mine);
      await pass(sec);
      expect(w.cloud.bindings, isEmpty);
      await w.app.bind(c);
      sameEverywhere(w, c);
    });

    play('手机系统里点了「忽略此设备」：重新配对，云端跟着换编号', (w) async {
      final c = await cloudBound(w);
      final old = bidOf(c);
      w.app.host.bonds.clear();
      c.cut('lost:8');
      await w.app.phase(ClipPhase.unpaired);
      expect((await w.app.link.repair().toList()).last.stage, BindStage.done);
      await w.app.phase(ClipPhase.ready);
      await pass(sec * 3);
      expect(bidOf(c), isNot(old));
      expect(w.cloud.hits('POST $kDev/swap').single.body['bind_id'], old);
      sameEverywhere(w, c);
    });
  });

  group('随时被杀', () {
    play('添加到任何一步被杀：重开以后自己办完，或者再点一次就成，三处对得上', (w) async {
      final left = <ClipPhase>{};
      for (var d = 0; d < 3000; d += 100) {
        w.cloud.bindings.clear();
        w.air.clear();
        final c = near(w);
        await w.another().boot();
        await w.app.signIn();
        final done = w.app.link.bind(w.adv(c)).toList();
        await Future.any([done, pass(ms * d)]);
        await w.reopen().boot();
        left.add(w.app.link.view.value.phase);
        await pass(min * 12);
        if (w.app.link.view.value.phase == ClipPhase.none) {
          final end = (await w.app.link.bind(w.adv(c)).toList()).last;
          expect(end.stage, BindStage.done, reason: '$d 毫秒时被杀，再添加没成：${end.text}');
        }
        await w.app.phase(ClipPhase.ready);
        await pass(sec * 5);
        sameEverywhere(w, c);
        w.app.host.dead = true;
        c.cut('lost:8');
      }
      expect(left, containsAll([ClipPhase.none, ClipPhase.checking]), reason: '没杀在半路上，测了个空');
    });

    play('解绑到任何一步被杀：最后要么三处都还绑着，要么三处都没了', (w) async {
      var kept = 0, gone = 0;
      for (var d = 0; d < 1500; d += 50) {
        w.cloud.bindings.clear();
        w.air.clear();
        final c = near(w);
        await w.another().boot();
        await w.app.signIn();
        await w.app.bind(c);
        final done = w.app.link.unbind().toList();
        await Future.any([done, pass(ms * d)]);
        await w.reopen().boot();
        await pass(min * 32);
        if (c.st == EBindSt.bound) {
          kept++;
          sameEverywhere(w, c);
        } else {
          gone++;
          expect(w.app.link.view.value.phase, ClipPhase.none, reason: '$d 毫秒时被杀');
          expect(w.app.me!['held'], isNull, reason: '$d 毫秒时被杀');
          expect(w.cloud.bindings, isEmpty, reason: '$d 毫秒时被杀，云端没收到回执');
        }
        w.app.host.dead = true;
        c.cut('lost:8');
      }
      expect((kept > 0, gone > 0), (true, true));
    });
  });

  group('换手机', () {
    /// 原来那部手机绑着；新手机登录同一个账号，点「换到这台手机」。
    Future<(App, App)> swapped(World w, FakeClip c) async {
      final old = w.app..host.near = false;
      c.cut('lost:8');
      final next = w.another();
      await next.boot();
      await next.signIn();
      await old.phase(ClipPhase.away);
      expect((await next.link.swapHere().toList()).last.stage, BindStage.done);
      await next.phase(ClipPhase.ready);
      await pass(sec * 3);
      return (old, next);
    }

    play('新手机登录后换过来：云端换成新编号，背夹里的东西还在；旧手机上看得出来换走了', (w) async {
      final c = await cloudBound(w);
      c.settings['vol'] = 33;
      final was = bidOf(c);
      final (old, next) = await swapped(w, c);
      expect(bidOf(c), isNot(was));
      expect(c.settings['vol'], 33);
      sameEverywhere(w, c);
      expect(w.cloud.bindings[kId]!.phoneId, next.me!['phone']);
      expect(next.view.devices.single.here, isTrue);

      await pass(min * 11);
      old.banners.clear();
      old.host.frontTo(true);
      await pass(sec * 2);
      expect(old.banners.single.title, '背夹换到「Mate 70」上用了');
      expect(old.banners.single.route, '/device/swap');
      expect(old.view.devices.single.text, '配对的是「Mate 70」');
      // 在旧手机上点解绑，不能把正在用的背夹清空
      final no = (await old.link.unbind().toList()).last;
      expect(no.stage, UnbindStage.failed);
      expect(no.text, '这台背夹已经换到「Mate 70」上用了，要解绑去那部手机上点。想在这部手机上办，先点「换到这台手机」。');
      expect(w.cloud.bindings[kId]!.state, 'BOUND');
      expect(c.st, EBindSt.bound);
      // link 按这个码就知道：这部手机自己忘掉它就行
      await expectLater((await old.acc.issuer()).unbind(kId, c.bindId!), bindError('MOVED'));
    });

    play('再换回旧手机', (w) async {
      final c = await cloudBound(w);
      final (old, next) = await swapped(w, c);
      next.host.near = false;
      c.cut('lost:8');
      w.app = old..host.near = true;
      expect((await old.link.swapHere().toList()).last.stage, BindStage.done);
      await old.phase(ClipPhase.ready);
      await pass(sec * 3);
      sameEverywhere(w, c);
      expect(w.cloud.bindings[kId]!.phoneId, old.me!['phone']);
    });

    play('换过来了、登记那一步没网，App 又被杀：存着，网回来再报，幂等键还是那个', (w) async {
      final c = await cloudBound(w);
      w.app.host.near = false;
      c.cut('lost:8');
      final next = w.another();
      await next.boot();
      await next.signIn();
      w.cloud.fail('POST $kDev/bind-confirm', CloudSim.unsent, times: 2);
      expect((await next.link.swapHere().toList()).last.stage, BindStage.done, reason: '背夹已经认了这部手机，没登记上也算办成');
      await pass(sec);
      final tried = w.cloud.hits('POST $kDev/bind-confirm').last.key;
      expect((next.file!['owed'] as List).single, {
        'path': '$kDev/bind-confirm',
        'body': {'bind_id': bidOf(c), 'mac': isA<String>(), 'fw': '0.1.0'},
        'key': tried,
        'account': isA<String>(),
      });
      w.cloud.log.clear();
      await w.reopen().boot();
      await w.app.phase(ClipPhase.ready);
      await pass(sec * 5);
      expect(w.cloud.hits('POST $kDev/bind-confirm').single.key, tried);
      expect(w.app.file!['owed'], isNull);
      sameEverywhere(w, c);
    });

    play('换的时候随时被杀都不会丢：重开以后，手机、背夹、云端三处对得上', (w) async {
      var kills = 0;
      for (var d = 0; d < 3600; d += 150) {
        w.cloud.bindings.clear();
        w.air.clear();
        final a = w.another(model: 'A');
        final c = near(w);
        await a.boot();
        await a.signIn();
        await a.bind(c);
        a.host.dead = true;
        c.cut('lost:8');
        final b = w.another(model: 'B');
        await b.boot();
        await b.signIn();
        final done = b.link.swapHere().toList();
        await Future.any([done, pass(ms * d)]);
        if (b.link.view.value.phase != ClipPhase.ready) kills++;
        await w.reopen().boot();
        await pass(min);
        if (w.app.link.view.value.phase == ClipPhase.none) {
          // 还没换成就被杀了：再点一次
          final again = (await w.app.link.swapHere().toList()).last;
          expect(again.stage, BindStage.done, reason: '$d 毫秒时被杀，再换一次没换成：${again.text}');
        }
        await w.app.phase(ClipPhase.ready);
        await pass(sec * 5);
        sameEverywhere(w, c);
        expect(w.cloud.bindings[kId]!.phoneId, w.app.me!['phone'], reason: '$d 毫秒时被杀');
        w.app.host.dead = true;
        c.cut('lost:8');
      }
      expect(kills, greaterThan(5), reason: '这一遍没杀在半路上，测了个空');
    });
  });

  group('只用本机', () {
    const none = '';
    play('没有云端也能添加：背夹上写「本机」，私钥只在密钥库；重开以后能解绑', (w) async {
      final c = FakeClip(now: () => w.clock);
      w.come(c);
      await w.app.boot();
      expect(w.app.keys['pn.account.key'], isNull, reason: '第一次用到时才生成');
      await w.app.bind(c);
      expect(c.acct, '本机');
      expect(w.app.keys['pn.account.key'], matches(RegExp(r'^[0-9a-f]{64}$')));
      final key = w.app.keys['pn.account.key'];
      expect(w.app.view.mode, AccountMode.local);
      expect(w.app.view.text, '没有登录，绑定信息只存在这部手机上。');
      expect(w.cloud.log, isEmpty, reason: '没有云端就一个请求都不许发');

      await w.reopen().boot();
      await w.app.phase(ClipPhase.ready);
      expect((await w.app.link.unbind().toList()).last.stage, UnbindStage.done);
      await pass(sec * 2);
      expect(c.st, EBindSt.unbound);
      expect(w.app.me!['held'], isNull);
      await w.app.bind(c);
      expect(w.app.keys['pn.account.key'], key, reason: '钥匙一直是那一把');
    }, cloudUrl: none);

    play('手机系统里点了「忽略此设备」：本机也能重新配对', (w) async {
      final c = FakeClip(now: () => w.clock);
      w.come(c);
      await w.app.boot();
      await w.app.bind(c);
      w.app.host.bonds.clear();
      c.cut('lost:8');
      await w.app.phase(ClipPhase.unpaired);
      expect((await w.app.link.repair().toList()).last.stage, BindStage.done);
      await w.app.phase(ClipPhase.ready);
      await pass(sec * 2);
      expect((w.app.me!['held'] as Json)['bid'], bidOf(c));
      expect((await w.app.link.unbind().toList()).last.stage, UnbindStage.done);
    }, cloudUrl: none);

    play('安卓重装（钥匙跟着没了）：说清楚要恢复出厂；恢复完能重新添加', (w) async {
      final c = FakeClip(now: () => w.clock);
      w.come(c);
      await w.app.boot();
      await w.app.bind(c);
      await w.reinstall(keys: false).boot();
      final no = (await w.app.link.bind(w.adv(c)).toList()).last;
      expect(no.stage, BindStage.failed);
      expect(
        no.text,
        '这台背夹还认着原来的手机，重装过 App、换过手机也算。在原来的手机上解绑就行；'
        '手机不在了，就到背夹的「设置 › 设备与账号」里恢复出厂，再来添加。恢复出厂会清掉背夹上的录音。',
      );
      c.wipe(EEndedWhy.reset);
      await pass(sec);
      await w.app.bind(c);
      expect(c.acct, '本机');
    }, cloudUrl: none);

    play('iPhone 重装（钥匙还在）：接着用，照样能解绑', (w) async {
      final c = FakeClip(now: () => w.clock);
      w.come(c);
      await w.app.boot();
      await w.app.bind(c);
      await w.reinstall(keys: true).boot();
      await pass(min);
      if (w.app.link.view.value.phase == ClipPhase.ready) {
        expect((await w.app.link.unbind().toList()).last.stage, UnbindStage.done);
        expect(c.st, EBindSt.unbound);
      } else {
        fail('link 没把绑定找回来：${w.app.link.view.value.phase}');
      }
    }, cloudUrl: none);

    play('只丢了私钥：照样能用，解绑时说清楚怎么办，没有偷偷换一把新的', (w) async {
      final c = FakeClip(now: () => w.clock);
      w.come(c);
      await w.app.boot();
      await w.app.bind(c);
      w.app.keys.remove('pn.account.key');
      final no = (await w.app.link.unbind().toList()).last;
      expect(no.stage, UnbindStage.failed);
      expect(
        no.text,
        '这台背夹认的钥匙不在这部手机里了，重装 App、换手机都会这样。'
        '到背夹的「设置 › 设备与账号」里恢复出厂，再重新添加。恢复出厂会清掉背夹上的录音，要留的先传到手机。',
      );
      expect(w.app.keys['pn.account.key'], isNull);
      expect(w.app.link.view.value.phase, ClipPhase.ready);
      // 换成了别的钥匙也看得出来
      w.app.keys['pn.account.key'] = hexEncode(P256KeyPair.generate().privateKey);
      expect((await w.app.link.unbind().toList()).last.text, startsWith('这台背夹认的钥匙不在'));
      c.wipe(EEndedWhy.reset);
      await w.app.phase(ClipPhase.wasReset);
      await w.app.link.answerReset(ResetAnswer.mine);
      await w.app.bind(c);
      expect((await w.app.link.unbind().toList()).last.stage, UnbindStage.done);
    }, cloudUrl: none);

    play('背夹只认云端签的：说清楚，不动它', (w) async {
      final c = FakeClip(localIssuer: false, now: () => w.clock);
      w.come(c);
      await w.app.boot();
      final no = (await w.app.link.bind(w.adv(c)).toList()).last;
      expect(no.stage, BindStage.failed);
      expect(no.text, '这台背夹要登录账号才能绑定，这个版本的 App 还不能登录。更新 App 再来添加。');
      expect(c.st, EBindSt.unbound);
    }, cloudUrl: none);

    play('没等上一台确认解绑就绑了新的：新的这台记得牢牢的', (w) async {
      final a = FakeClip(now: () => w.clock), b = FakeClip(deviceId: 'PSN-9B3F-00A1', now: () => w.clock);
      w.come(a);
      await w.app.boot();
      await w.app.bind(a);
      w.goAway(a);
      await w.app.phase(ClipPhase.away);
      expect((await w.app.link.unbind().toList()).last.stage, UnbindStage.pending);
      w.come(b);
      await w.app.bind(b);
      expect((w.app.me!['held'] as Json)['dev'], b.deviceId);
      await w.reopen().boot();
      await w.app.phase(ClipPhase.ready);
      expect((await w.app.link.unbind().toList()).last.stage, UnbindStage.done);
      expect(b.st, EBindSt.unbound);
    }, cloudUrl: none);
  });

  group('绑着的时候换账号', () {
    play('绑在本机上，App 后来接了云端：照样用；想登录，先说要解绑、会清掉什么', (w) async {
      final c = FakeClip(now: () => w.clock, kidKeys: {Kid.cloud1: w.cloud.sign.publicKey});
      w.cloud.devices[kId] = c;
      w.come(c);
      await w.app.boot();
      await w.app.bind(c);
      w.cloudUrl = 'https://cloud.test/api';
      await w.reopen().boot();
      await w.app.phase(ClipPhase.ready);
      const say = '背夹绑在这部手机上。想改用账号，先解绑，登录以后重新添加。解绑会清掉背夹上的录音，要留的先传到手机。';
      expect(w.app.view.mode, AccountMode.local);
      expect(w.app.view.server, Uri.parse('https://cloud.test/api'));
      expect(w.app.view.text, startsWith('背夹绑在这部手机上，没有登录账号。'));
      await expectLater(w.app.acc.sendCode(kPhone), brainError('bound', text: say));
      await expectLater(w.app.acc.signIn(kPhone, kCode), brainError('bound', text: say));
      await expectLater(w.app.acc.useCloud(Uri.parse('https://b.test')), brainError('bound', text: say));
      expect(w.cloud.log, isEmpty);
      expect((w.app.me!['held'] as Json)['bid'], bidOf(c), reason: '绑定没有悄悄丢掉');
      expect((await w.app.link.unbind().toList()).last.stage, UnbindStage.done);
      await pass(sec * 2);
      await w.app.signIn();
      await w.app.bind(c);
      expect(c.acct, kMask);
      sameEverywhere(w, c);
    }, cloudUrl: '');

    play('绑在云端：不许直接改成只用本机，也不许换服务器；解绑以后可以', (w) async {
      final c = await cloudBound(w);
      await expectLater(
        w.app.acc.useLocal(),
        brainError('bound', text: '背夹还登记在云端账号下。先解绑，再改成只用本机。解绑会清掉背夹上的录音，要留的先传到手机。'),
      );
      await expectLater(
        w.app.acc.useCloud(Uri.parse('https://b.test')),
        brainError('bound', text: '背夹还登记在原来那台服务器的账号下。先解绑，再换服务器。解绑会清掉背夹上的录音，要留的先传到手机。'),
      );
      await expectLater(
        w.app.acc.deleteAccount(),
        brainError('bound', text: '先解绑背夹，再注销账号。不然背夹会一直锁在这个账号下。解绑会清掉背夹上的录音，要留的先传到手机。'),
      );
      sameEverywhere(w, c);
      await w.app.link.unbind().toList();
      await pass(sec * 2);
      await w.app.acc.useLocal();
      expect(w.app.view.mode, AccountMode.local);
      expect(w.app.login, isNull);
      expect(w.app.view.text, '没有登录，绑定信息只存在这部手机上。');
    });

    play('退出登录：背夹照样连、照样用，要解绑时说清楚该用哪个号登录', (w) async {
      final c = await cloudBound(w);
      await w.app.acc.signOut();
      expect(w.app.view.text, '已经退出登录。背夹照样能用，升级和名片网页要登录后才有。');
      w.cloud.log.clear();
      c.cut('lost:8');
      await w.app.phase(ClipPhase.ready);
      await pass(min);
      expect(w.cloud.log, isEmpty);
      final no = (await w.app.link.unbind().toList()).last;
      expect(no.text, '背夹绑在 $kMask 名下。先用这个号登录，再来解绑、换手机。');
      await w.reopen().boot();
      await w.app.phase(ClipPhase.ready);
      expect(w.app.view.text, '还没登录。背夹绑在 $kMask 名下，照样能用；要解绑、换手机，先用这个号登录。');
      await w.app.signIn();
      expect((await w.app.link.unbind().toList()).last.stage, UnbindStage.done);
      expect(c.st, EBindSt.unbound);
    });

    play('用另一个号登录：不能拿他的账号去解我的背夹', (w) async {
      final c = await cloudBound(w);
      await w.app.acc.signOut();
      await w.app.signIn(kOther);
      expect(w.app.view.text, '背夹绑在 $kMask 名下，不是现在这个号。要解绑、换手机，先换回那个号登录。');
      final no = (await w.app.link.unbind().toList()).last;
      expect(no.text, '这台背夹绑在 $kMask 名下。换这个号登录，再来解绑。');
      expect(c.st, EBindSt.bound);
      expect(w.cloud.bindings[kId]!.state, 'BOUND');
    });

    play('装回没有云端的版本：背夹照样用；要解绑，先说更新 App', (w) async {
      final c = await cloudBound(w);
      w.cloudUrl = '';
      w.cloud.log.clear();
      await w.reopen().boot();
      await w.app.phase(ClipPhase.ready);
      await pass(min);
      expect(w.cloud.log, isEmpty);
      expect(w.app.view.text, '背夹绑在云端账号下，这个版本的 App 却没有云端。背夹照样能用；要解绑、换手机，先把 App 更新到最新。');
      expect((await w.app.link.unbind().toList()).last.text, '背夹绑在云端账号下，这个版本的 App 却没有云端。把 App 更新到最新再来。');
      sameEverywhere(w, c);
      // 换回有云端的版本，登录还在，接着用
      w.cloudUrl = 'https://cloud.test/api';
      await w.reopen().boot();
      await w.app.phase(ClipPhase.ready);
      await pass(sec * 5);
      expect(w.app.view.text, '已登录');
    });
  });
}

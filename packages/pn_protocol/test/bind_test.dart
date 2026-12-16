/// 绑定、换手机、换密钥、解绑。背夹那一半由 FakeClip 照协议演。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 一部手机：签发钥匙、存下来的记录、和背夹的配对。
class Phone {
  Phone(this.clip, {P256KeyPair? key, this.t, this.name = 'iPhone'}) : key = key ?? P256KeyPair.generate();
  final FakeClip clip;
  final P256KeyPair key;
  final FakeAsync? t;
  final String name;

  Issuer? issuer;
  final List<BindRecord> saves = [];
  final List<BindStep> steps = [];
  final List<int> numbers = [];
  String? ltk;
  bool sayYes = true;
  late ClipClient client;

  BindRecord get last => saves.last;

  /// 每次动作都是一条新连接，和真的一样。
  BindFlow flow() {
    final link = clip.connect(ltk: ltk, confirmNumber: (_) async => sayYes);
    client = ClipClient(link, nowMs: t == null ? null : () => t!.elapsed.inMilliseconds);
    steps.clear();
    return BindFlow(
      client: client,
      issuer: issuer ?? LocalIssuer(key, acctMask: '138****0000', now: clip.now),
      phoneId: 'phone-$name',
      phoneName: name,
      save: (r) async {
        ltk = link.ltk;
        saves.add(r);
      },
      onStep: steps.add,
      onNumber: numbers.add,
    );
  }

  Future<ClipSession> session([BindRecord? r]) => client.openSession(
    deviceId: clip.deviceId,
    bindId: (r ?? last).bindId,
    bindKey: (r ?? last).bindKey,
    appVer: '3.0.0',
    platform: EPlatform.ios,
  );
}

Matcher bindError(String code, [BindStep? step]) => throwsA(
  isA<BindError>().having((e) => e.code, 'code', code).having((e) => e.step, 'step', step ?? anything),
);

/// 记下签发方被问了什么，也能让某一步失败。
class SpyIssuer implements Issuer {
  SpyIssuer(this.inner);
  final LocalIssuer inner;
  final List<String> log = [];
  final Map<String, Object> fail = {};
  Precheck? verdict;
  SignedCmd? token;
  Uint8List? proof;

  T _did<T>(String what, T v) {
    log.add(what);
    if (fail[what] case final Object e) throw e;
    return v;
  }

  @override
  Future<Precheck> precheck(DevInfo info) async => _did('precheck', verdict ?? await inner.precheck(info));
  @override
  Future<SignedCmd> bindToken(DevInfo info, {required String phoneId}) async =>
      _did('bindToken', token ?? await inner.bindToken(info, phoneId: phoneId));
  @override
  Future<void> bindConfirm({
    required String deviceId,
    required Uint8List bindId,
    required Uint8List proof,
    required String fw,
  }) async {
    this.proof = proof;
    _did('bindConfirm', null);
  }

  @override
  Future<SignedCmd> unbind(String deviceId, Uint8List bindId) async =>
      _did('unbind', await inner.unbind(deviceId, bindId));
  @override
  Future<void> unbindAck(String deviceId, {required Uint8List cmdId, required Uint8List proof}) async {
    this.proof = proof;
    _did('unbindAck', null);
  }

  @override
  Future<SignedCmd> renew(DevInfo info, {required int typ, required String phoneId}) async =>
      _did('renew', await inner.renew(info, typ: typ, phoneId: phoneId));
  @override
  Future<void> endReport(String deviceId, EndedProof ended) async => _did('endReport', null);
}

void main() {
  group('首次绑定', () {
    test('从头到尾，步骤和存盘的先后都对', () => inFake((t) async {
      final clip = FakeClip(now: () => t.getClock(DateTime.utc(2026, 12, 16)).now());
      final p = Phone(clip, t: t);
      final spy = p.issuer = SpyIssuer(LocalIssuer(p.key, acctMask: '138****0000', now: clip.now));
      final rec = await p.flow().bind();

      expect(p.steps, BindStep.values);
      expect(p.numbers, hasLength(1));
      expect(spy.log, ['precheck', 'bindToken', 'bindConfirm']);
      // 写之前、拿到证明、提交完各存一次
      expect(p.saves.map((r) => (r.proof != null, r.committed)), [(false, false), (true, false), (true, true)]);
      expect(spy.proof, Proof.bind(clip.deviceKey, clip.deviceId, rec.bindId));
      expect([clip.st, clip.acct, clip.phoneName, clip.bindId], [EBindSt.bound, '138****0000', 'iPhone', rec.bindId]);

      expect((await p.session(rec)).hello.st, EBindSt.bound);
      final bs = await p.client.readBindState();
      expect((bs.st, bs.acct, bs.bonds), (EBindSt.bound, '138****0000', 1));
      final back = BindRecord.fromJson(jsonDecode(jsonEncode(rec.toJson())) as Map<String, dynamic>);
      expect(back.toJson(), rec.toJson());
      expect('$rec', isNot(contains(hexEncode(rec.bindKey))), reason: '打印出来不能带密钥');
    }));

    test('已经绑了别人', () => inFake((t) async {
      final clip = FakeClip()..preBound();
      final p = Phone(clip);
      await expectLater(p.flow().bind(), bindError('BUSY_BOUND', BindStep.check));
      expect(p.saves, isEmpty);
      expect(p.numbers, isEmpty, reason: '没让用户白比一次数字');
    }));

    test('签发方说不行：每种都有自己的话，不往下走', () => inFake((t) async {
      final clip = FakeClip();
      final p = Phone(clip);
      final spy = p.issuer = SpyIssuer(LocalIssuer(p.key, acctMask: 'x'));
      final texts = <String>{};
      for (final (v, code) in [
        (BindVerdict.taken, BindError.taken),
        (BindVerdict.reclaimOther, 'RECLAIM_OTHER'),
        (BindVerdict.unknown, 'UNKNOWN_DEVICE'),
        (BindVerdict.blocked, 'BLOCKED'),
      ]) {
        spy.verdict = Precheck(v);
        try {
          await p.flow().bind();
          fail('该失败');
        } on BindError catch (e) {
          expect((e.code, e.step), (code, BindStep.check));
          texts.add(e.userText);
        }
      }
      expect(texts, hasLength(4));
      expect(texts, isNot(contains('没绑成，再试一次')));

      spy
        ..verdict = null
        ..fail['bindToken'] = const BindError(BindError.netDown);
      await expectLater(p.flow().bind(), bindError(BindError.netDown, BindStep.token));
      spy
        ..fail.clear()
        ..fail['precheck'] = const BindError('RATE_LIMIT', text: '云端自己写的话');
      await expectLater(
        p.flow().bind(),
        throwsA(isA<BindError>().having((e) => e.userText, 'text', '云端自己写的话')),
      );
      expect(p.saves, isEmpty);
    }));

    test('背夹关掉了本机签发', () => inFake((t) async {
      final p = Phone(FakeClip(localIssuer: false));
      await expectLater(p.flow().bind(), bindError(BindError.noLocal, BindStep.check));
    }));

    test('手机这边点了不一样；背夹那边按了 ✕；没人按', () => inFake((t) async {
      final clip = FakeClip();
      final p = Phone(clip)..sayYes = false;
      await expectLater(p.flow().bind(), bindError(BindError.pairNo, BindStep.pair));
      p.sayYes = true;
      clip.onNumber = (_) async => false;
      await expectLater(p.flow().bind(), bindError('USER_NO', BindStep.pair));
      clip.onNumber = (_) => Completer<bool>().future;
      await expectLater(p.flow().bind(), bindError('PAIR_TIMEOUT', BindStep.pair));
      expect([clip.st, p.saves], [EBindSt.unbound, isEmpty]);
    }));

    test('背夹的每一种拒绝都传得回来', () => inFake((t) async {
      DateTime now() => t.getClock(DateTime.utc(2026, 12, 16)).now();
      final clip = FakeClip(now: now), other = FakeClip(deviceId: 'PSN-1111-2222', now: now);
      final p = Phone(clip);
      final spy = p.issuer = SpyIssuer(LocalIssuer(p.key, acctMask: 'x', now: now));

      clip.batt = 5;
      await expectLater(p.flow().bind(), bindError('LOW_BATT', BindStep.write));
      clip.extPower = true;

      // 上一条连接用过的令牌：随机数对不上
      final f = p.flow();
      spy.token = await spy.inner.bindToken(await p.client.readDevInfo(), phoneId: 'x');
      await p.client.close();
      await expectLater(p.flow().bind(), bindError('TOKEN_REPLAY', BindStep.write));
      expect(f, isNotNull);

      // 给另一台背夹的令牌：手机自己就能看出来
      final q = Phone(other)..flow();
      spy.token = await spy.inner.bindToken(await q.client.readDevInfo(), phoneId: 'x');
      await expectLater(p.flow().bind(), bindError('SIG_BAD', BindStep.token));

      // 签名被改过
      final g = p.flow();
      final tok = await spy.inner.bindToken(await p.client.readDevInfo(), phoneId: 'x');
      spy.token = SignedCmd(tok.bytes, Uint8List.fromList(tok.sig)..[9] ^= 1, pub: tok.pub);
      await expectLater(g.bind(), bindError('SIG_BAD', BindStep.write));

      // 连上以后晾了六分钟才配对
      spy.token = null;
      clip.onNumber = null;
      final h = p.flow();
      await p.client.readDevInfo();
      await Future<void>.delayed(const Duration(minutes: 6));
      await expectLater(h.bind(), bindError('TOKEN_EXPIRED', BindStep.write));
      expect(clip.st, EBindSt.unbound);
      await p.flow().bind();
      expect(clip.st, EBindSt.bound);
    }));

    test('写过去了回话丢了：靠先存下的记录认出来，重新绑也能成', () => inFake((t) async {
      final clip = FakeClip();
      final p = Phone(clip);
      clip.onTx = (chan, f) => [if (chan != Chan.bindEvt) f];
      await expectLater(p.flow().bind(), bindError(BindError.noReply, BindStep.write));
      expect((clip.st, p.last.proof, p.last.committed), (EBindSt.pending, null, false));
      expect(clip.bindId, p.last.bindId);
      clip.onTx = null;
      // 没拿到证明，签发方没法登记，只能重新领一张；待提交的会被盖掉
      final rec = await p.flow().bind(unfinished: p.last);
      expect([clip.st, clip.bindId], [EBindSt.bound, rec.bindId]);
      expect((await p.session(rec)).hello.st, EBindSt.bound);
    }));

    test('登记时断网：下次接着办，不再比数字', () => inFake((t) async {
      final clip = FakeClip();
      final p = Phone(clip);
      final spy = p.issuer = SpyIssuer(LocalIssuer(p.key, acctMask: 'x'));
      spy.fail['bindConfirm'] = const BindError(BindError.netDown);
      await expectLater(p.flow().bind(), bindError(BindError.netDown, BindStep.confirm));
      expect((clip.st, p.last.proof != null, p.last.committed), (EBindSt.pending, true, false));
      spy.fail.clear();
      spy.log.clear();
      final before = p.numbers.length, unfinished = p.last;
      final rec = await p.flow().bind(unfinished: unfinished);
      expect(p.steps, [BindStep.info, BindStep.confirm, BindStep.pair, BindStep.commit, BindStep.done]);
      expect((spy.log.join(), p.numbers.length, rec.bindId), ('bindConfirm', before, unfinished.bindId));
      expect(clip.st, EBindSt.bound);
    }));

    test('提交的回话丢了：背夹其实算数了', () => inFake((t) async {
      final clip = FakeClip();
      final p = Phone(clip);
      clip.onTx = (chan, f) => [if (chan != Chan.bindEvt || clip.st != EBindSt.bound) f];
      await expectLater(p.flow().bind(), bindError(BindError.noReply, BindStep.commit));
      clip.onTx = null;
      expect(clip.st, EBindSt.bound);
      final rec = await p.flow().bind(unfinished: p.last);
      expect((rec.committed, p.steps.last), (true, BindStep.done));
    }));

    test('十分钟没提交，背夹自己清掉；拿着旧记录来也能重新绑', () => inFake((t) async {
      final clip = FakeClip();
      final p = Phone(clip);
      final spy = p.issuer = SpyIssuer(LocalIssuer(p.key, acctMask: 'x'));
      spy.fail['bindConfirm'] = const BindError(BindError.netDown);
      await expectLater(p.flow().bind(), bindError(BindError.netDown));
      await Future<void>.delayed(const Duration(minutes: 11));
      expect(clip.st, EBindSt.unbound);
      spy.fail.clear();
      final rec = await p.flow().bind(unfinished: p.last);
      expect([clip.bindId, rec.committed], [rec.bindId, true]);
    }));

    for (final (what, chan, step) in [
      ('读信息', Chan.devInfo, BindStep.info),
      ('比数字', Chan.link, BindStep.pair),
      ('写令牌', Chan.bindEvt, BindStep.write),
    ]) {
      test('$what时断线', () => inFake((t) async {
        final clip = FakeClip();
        clip.onTx = (c, f) {
          if (c != chan) return [f];
          scheduleMicrotask(clip.cut);
          return const [];
        };
        final at = t.elapsed;
        await expectLater(Phone(clip).flow().bind(), bindError(BindError.linkLost, step));
        expect((t.elapsed - at).inMilliseconds, lessThan(50), reason: '断线要马上知道，不等超时');
      }));
    }

    test('旧配对对不上，提示去系统里忽略', () => inFake((t) async {
      final clip = FakeClip();
      clip.onTx = (c, f) {
        if (c == Chan.link) scheduleMicrotask(() => clip.cut('stale_bond'));
        return [if (c != Chan.link) f];
      };
      await expectLater(
        Phone(clip).flow().bind(),
        throwsA(isA<BindError>().having((e) => e.userText, 'text', contains('忽略这台背夹'))),
      );
    }));

    test('上一位主人的解绑还没送到：顺手转交，让用户清好再来', () => inFake((t) async {
      final clip = FakeClip();
      final old = Phone(clip);
      await old.flow().bind();
      clip.cut();

      final p = Phone(clip, name: '新手机');
      final cmd = await LocalIssuer(old.key, acctMask: 'x').unbind(clip.deviceId, clip.bindId!);
      final spy = p.issuer = SpyIssuer(LocalIssuer(p.key, acctMask: 'y'));
      spy.verdict = Precheck(BindVerdict.unbindPending, cmd: cmd);
      await expectLater(p.flow().bind(), bindError(BindError.cleaning));
      expect(spy.log, ['precheck', 'unbindAck']);
      await Future<void>.delayed(const Duration(seconds: 1));
      expect((clip.st, clip.ended?.why), (EBindSt.unbound, EEndedWhy.unbind));
      spy.verdict = null;
      await p.flow().bind();
      expect(clip.phoneName, '新手机');
      expect(clip.ended, isNull, reason: '新的绑定生效，旧证明不用再留');
    }));
  });

  group('绑好以后', () {
    late FakeClip clip;
    late Phone a;

    Future<void> bound(FakeAsync t) async {
      clip = FakeClip(now: () => t.getClock(DateTime.utc(2026, 12, 16)).now());
      a = Phone(clip, t: t);
      await a.flow().bind();
      clip.todos['keep'] = const Todo(id: 'keep', title: '留着', state: ETodoState.open, createdAt: 1, updatedAt: 1);
      clip.cut();
    }

    test('同一个账号换手机：内容还在，旧手机进不来了', () => inFake((t) async {
      await bound(t);
      final b = Phone(clip, key: a.key, t: t, name: '新手机');
      final rec = await b.flow().swap();
      expect(b.steps, [
        BindStep.info,
        BindStep.token,
        BindStep.pair,
        BindStep.write,
        BindStep.confirm,
        BindStep.done,
      ]);
      expect([rec.committed, clip.bindId, clip.phoneName], [true, rec.bindId, '新手机']);
      expect(clip.todos.keys, ['keep']);
      expect((await b.session(rec)).hello.st, EBindSt.bound);
      clip.cut();

      a.flow();
      expect(await a.client.link.secure(), isFalse, reason: '旧手机的配对作废了');
      final again = a.client.link as MemoryLink;
      expect(again.state.reason, 'BUSY_BOUND');
    }));

    test('别的账号签不出换手机的命令', () => inFake((t) async {
      await bound(t);
      final evil = Phone(clip, t: t, name: '路人');
      await expectLater(evil.flow().swap(), bindError('SIG_BAD', BindStep.token));
      expect(clip.phoneName, 'iPhone');
    }));

    test('验过命令后 60 秒没配对，窗口就关了', () => inFake((t) async {
      await bound(t);
      final b = Phone(clip, key: a.key, t: t);
      final link = clip.connect(
        confirmNumber: (_) async {
          await Future<void>.delayed(const Duration(seconds: 20));
          return true;
        },
      );
      final f = BindFlow(
        client: ClipClient(link),
        issuer: LocalIssuer(a.key, acctMask: 'x', now: clip.now),
        phoneId: 'b',
        phoneName: 'b',
        save: (r) async {
          // 存盘卡住了，拖过了窗口
          await Future<void>.delayed(const Duration(seconds: 45));
          b.saves.add(r);
        },
      );
      await expectLater(f.swap(), bindError('TOKEN_EXPIRED', BindStep.write));
      expect(clip.bindId, a.last.bindId);
      // 原来的手机不受影响
      a.flow();
      expect(await a.client.link.secure(), isTrue);
      expect((await a.session()).hello.st, EBindSt.bound);
    }));

    test('换手机的回话丢了：下次认出来，直接算数', () => inFake((t) async {
      await bound(t);
      final b = Phone(clip, key: a.key, t: t);
      var evts = 0;
      clip.onTx = (chan, f) => [if (chan != Chan.bindEvt || ++evts < 2) f];
      await expectLater(b.flow().swap(), bindError(BindError.noReply, BindStep.write));
      clip.onTx = null;
      expect([b.last.committed, clip.bindId], [false, b.last.bindId]);
      final rec = await b.flow().swap(unfinished: b.last);
      expect((rec.committed, b.steps.contains(BindStep.pair)), (true, false));
      await b.client.link.secure();
      expect((await b.session(rec)).hello.st, EBindSt.bound);
    }));

    test('换会话密钥：配对不变，旧密钥作废', () => inFake((t) async {
      await bound(t);
      final old = a.last;
      final rec = await a.flow().rekey();
      expect([a.numbers.length, rec.bindKey], [1, isNot(old.bindKey)]);
      await expectLater(a.session(old), clipError(ClipErrKind.refused, ClipErr.badSig));
      expect((await a.session(rec)).hello.st, EBindSt.bound);
      // 旧绑定号的解绑命令跟着失效
      await expectLater(a.flow().unbind(old), bindError('NOT_BOUND'));
      expect(clip.st, EBindSt.bound);
    }));

    test('解绑：拿到证明，背夹清空、断开，留下结束证明', () => inFake((t) async {
      await bound(t);
      final spy = a.issuer = SpyIssuer(LocalIssuer(a.key, acctMask: 'x'));
      await a.flow().unbind(a.last);
      expect(spy.log, ['unbind', 'unbindAck']);
      expect(a.steps, [BindStep.token, BindStep.write, BindStep.confirm, BindStep.done]);
      await a.client.closed;
      expect([clip.st, clip.todos, clip.bindId], [EBindSt.unbound, isEmpty, null]);

      a.flow();
      final info = await a.client.readDevInfo();
      expect((info.st, info.bindId), (EBindSt.unbound, null));
      final e = info.ended!;
      expect(
        e.mac,
        hexEncode(Proof.ended(clip.deviceKey, clip.deviceId, a.last.bindId, EEndedWhy.unbind, e.ctr)),
      );
      await expectLater(a.flow().unbind(a.last), bindError('NOT_BOUND'));
    }));

    test('解绑时断线：告诉用户等背夹确认', () => inFake((t) async {
      await bound(t);
      clip.onRx = (chan, f) {
        if (chan == Chan.signedCmd) scheduleMicrotask(clip.cut);
        return const [];
      };
      // 断线要能和「没绑成」分开，界面写「已标记解绑」
      await expectLater(a.flow().unbind(a.last), bindError(BindError.unbindNoAck, BindStep.write));
      expect(clip.st, EBindSt.bound);
    }));

    test('在背夹上恢复出厂：手机收到通知，证明对得上', () => inFake((t) async {
      await bound(t);
      a.flow();
      await a.client.link.secure();
      await a.session();
      final got = a.client.pushes.firstWhere((p) => p is PushResetNotify);
      clip.wipe(EEndedWhy.reset);
      final n = await got as PushResetNotify;
      expect(n.ended.bindId, hexEncode(a.last.bindId));
      expect(
        n.ended.mac,
        hexEncode(Proof.ended(clip.deviceKey, clip.deviceId, a.last.bindId, n.ended.why, n.ended.ctr)),
      );
      await a.client.closed;
      // 手里的旧配对背夹不认了，重新绑时会自动走配对
      final rec = await a.flow().bind(unfinished: a.last);
      expect((rec.committed, a.numbers.length), (true, 2));
    }));
  });

  test('错误码都有话说，且没有漏网的英文', () {
    for (final code in [
      'TOKEN_EXPIRED', 'TOKEN_REPLAY', 'SIG_BAD', 'BUSY_BOUND', 'LOW_BATT', 'NOT_BOUND', 'STORE_FAIL', 'USER_NO', //
      'PAIR_TIMEOUT', BindError.linkLost, BindError.staleBond, BindError.noReply, BindError.pairNo, BindError.netDown,
      BindError.taken, BindError.cleaning, BindError.unbindNoAck, BindError.noLocal,
    ]) {
      final s = BindError(code).userText;
      expect(s, isNot('没绑成，再试一次'), reason: code);
      expect(s, isNot(contains(RegExp('[A-Z]{3,}'))));
    }
    expect(const BindError('SOMETHING_NEW').userText, '没绑成，再试一次');
  });
}

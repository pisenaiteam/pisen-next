import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

const s1 = Duration(seconds: 1);

/// 一条 keep 类的推送。
PushCardAck cardAck(String id) => PushCardAck(id: id, rev: 1, key: ECardKey.yes, at: 1765900800, via: EVia.key);

Todo todo(String id, {String title = '发报价'}) =>
    Todo(id: id, title: title, state: ETodoState.open, createdAt: 1765900800, updatedAt: 1765900800);

void main() {
  group('请求应答', () {
    test('一来一回，带类型', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final s = await c.request(const StateGetReq());
      expect((s.bootId, s.batt, s.fw.p4), (1, 80, '0.1.0'));
      final rev = (await c.request(const SettingsSetReq(set: ClipSettings(bri: 30)))).rev;
      final got = await c.request(const SettingsGetReq());
      expect((rev, got.set.bri, got.set.rev), (1, 30, 1));
    }));

    for (final mtu in [9, 20, 182, 244]) {
      test('大消息切片走一圈，每帧 $mtu 字节', () => inFake((t) async {
        final r = Rig(t), c = await r.up(maxFrame: mtu);
        final items = [for (var i = 0; i < 12; i++) todo('t$i', title: '给客户发报价$i' * 8)];
        final rsp = await c.request(TodoSyncReq(rev: 5, full: true, first: true, more: false, items: items));
        expect((rsp.rev, rsp.n), (5, 12));
        expect(r.clip.todos['t11']!.toJson(), items[11].toJson());
        expect(c.badFrames, 0);
      }));
    }

    test('应答丢了：3 秒后用同一个号重发，背夹不重复执行', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.onTx = dropFirst(Chan.ctlTx, test: isAck);
      final at = t.elapsed;
      await c.request(const CardDelReq(id: 'a'));
      expect((t.elapsed - at).inSeconds, 3);
      expect(r.clip.calls.where((x) => x.op == 'card_del'), hasLength(1));
      expect((r.clip.dupRequests, c.stats.retries), (1, 1));
    }));

    test('请求丢了：重发后只执行一次', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.onRx = dropFirst(Chan.ctlRx, times: 2);
      await c.request(const CardDelReq(id: 'a'));
      expect(t.elapsed.inSeconds, 6);
      expect(r.clip.calls.where((x) => x.op == 'card_del'), hasLength(1));
      expect(r.clip.dupRequests, 0);
    }));

    test('一直没应答：9 秒后报超时，晚到的应答只记个数', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.mute.add('card_del');
      await expectLater(c.request(const CardDelReq(id: 'a')), clipError(ClipErrKind.timeout, ClipErr.timeout));
      expect(t.elapsed.inSeconds, 9);
      expect(r.clip.calls.where((x) => x.op == 'card_del'), hasLength(1), reason: '背夹其实办了');

      r.clip.delay = const Duration(seconds: 10);
      await expectLater(c.request(const CardListReq()), clipError(ClipErrKind.timeout));
      r.clip.delay = Duration.zero;
      await Future<void>.delayed(const Duration(seconds: 10));
      expect([c.stats.timeouts, c.stats.lateReplies], [2, greaterThan(0)]);
      expect(c.isUp, isTrue, reason: '一条没回应不等于断线');
    }));

    test('断线：等着的、排队的立刻失败，之后的也直接失败', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.mute.addAll(['card_del', 'card_list']);
      final waits = [for (var i = 0; i < 10; i++) c.request(CardDelReq(id: 'c$i'))];
      final all = Future.wait([for (final w in waits) expectLater(w, clipError(ClipErrKind.closed))]);
      await Future<void>.delayed(s1);
      final at = t.elapsed;
      r.clip.cut();
      await all;
      expect((t.elapsed - at).inMilliseconds, lessThan(20));
      expect(await c.closed, '信号没了');
      await expectLater(c.request(const CardListReq()), clipError(ClipErrKind.closed));
      await expectLater(c.readDevInfo(), clipError(ClipErrKind.closed));
    }));

    test('背夹拒绝：错误名、字段名、给用户的话', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.on['rec_list'] = (_) => throw const FakeErr('bad_field:limit');
      r.clip.on['rec_get'] = (_) => throw const FakeErr(ClipErr.notFound);
      r.clip.on['locate'] = (_) => throw const FakeErr('err_from_future');
      final [a, b, d] = [
        for (final q in <ClipRequest<Object?>>[
          const RecListReq(limit: 99),
          const RecGetReq(id: 'x'),
          const LocateReq(on: true),
        ])
          await c.request(q).then<ClipError>((_) => fail('该失败'), onError: (Object e) => e as ClipError),
      ];
      expect((a.kind, a.code, a.field, a.op), (ClipErrKind.refused, 'bad_field', 'limit', 'rec_list'));
      expect(b.userText, '背夹上已经没有这条了');
      expect((d.code, d.userText), ('err_from_future', '背夹没办成，请重试'));
    }));

    test('每个错误名都有一句话', () {
      final p = jsonDecode(File('../../protocol/protocol.json').readAsStringSync()) as Map<String, dynamic>;
      for (final code in (p['errors'] as Map<String, dynamic>).keys) {
        expect(ClipError(ClipErrKind.refused, code).userText, isNot('背夹没办成，请重试'), reason: code);
      }
    });

    test('太长的不发出去', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final n = r.clip.calls.length;
      final big = TextPutReq(id: 'r', page: 0, pages: 1, rev: 1, items: [
        Utterance(i: 0, spk: 1, t0Ms: 0, text: '字' * 3000),
      ]);
      await expectLater(c.request(big), clipError(ClipErrKind.refused, ClipErr.tooBig));
      expect(r.clip.calls, hasLength(n));
    }));

    test('应答乱序也对得上', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.on['card_list'] = (_) async {
        await Future<void>.delayed(s1);
        return {'ids': <String>['慢的']};
      };
      r.clip.on['fs_restore'] = (_) => {'n': 7};
      final order = <String>[];
      final a = c.request(const CardListReq()).then((r) {
        order.add('a');
        return r.ids;
      });
      final b = c.request(const FsRestoreReq(ids: ['x'])).then((r) {
        order.add('b');
        return r.n;
      });
      expect([await a, await b, order], [['慢的'], 7, ['b', 'a']]);
    }));

    test('同时最多 4 条在路上；urgent 插队', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.delay = const Duration(milliseconds: 100);
      var now = 0, most = 0;
      r.clip.on['card_del'] = (_) async {
        most = max(most, ++now);
        await Future<void>.delayed(const Duration(milliseconds: 50));
        now--;
        return null;
      };
      final waits = [for (var i = 0; i < 20; i++) c.request(CardDelReq(id: '$i'))];
      final u = c.request(const PlayStopReq(), urgent: true);
      await Future.wait([...waits, u]);
      expect(most, 4);
      final ops = r.clip.calls.map((x) => x.op).toList();
      expect(ops.indexOf('play_stop') - ops.indexOf('card_del'), 4, reason: '排在 4 条在路上的后面、其余 16 条前面');
    }));

    test('最老的一条没答完，新号不会把它挤出背夹的去重记录', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.mute.add('locate');
      final old = c.request(const LocateReq(on: true));
      old.ignore();
      final rest = Future.wait([for (var i = 0; i < 100; i++) c.request(CardDelReq(id: '$i'))]);
      await Future<void>.delayed(const Duration(seconds: 8));
      expect(r.clip.calls.where((x) => x.op == 'locate'), hasLength(1));
      expect(r.clip.dupRequests, 2, reason: '重发了两次，都被认出来');
      expect(r.clip.calls.where((x) => x.op == 'card_del').length, lessThan(Lim.dedupeRing));
      await rest;
      expect(r.clip.calls.where((x) => x.op == 'card_del'), hasLength(100));
    }));

    test('消息号转一圈，跳过 0', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final ids = <int>{};
      r.clip.onRx = (chan, f) {
        if (chan == Chan.ctlRx) ids.add(f[4] | f[5] << 8);
        return [f];
      };
      for (var i = 0; i < 0x10000 ~/ 64 + 2; i++) {
        await Future.wait([for (var k = 0; k < 64; k++) c.request(const CardListReq())]);
      }
      expect(ids, hasLength(0xFFFF));
      expect(ids.contains(0), isFalse);
      expect(r.clip.dupRequests, 0);
    }));
  });

  group('推送', () {
    test('要应答的收到就应答；不要应答的直接到', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final got = <String>[];
      c.pushes.listen((p) => got.add(p.type));
      expect(await r.clip.push(cardAck('c')), isTrue);
      await r.clip.push(const PushRecLevel(id: 'r', ms: 1, db: -30));
      await Future<void>.delayed(s1);
      expect(got, ['state', 'card_ack', 'rec_level']);
    }));

    test('应答丢了背夹会重发，业务只看到一次', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.onRx = dropFirst(Chan.ctlRx, times: 2, test: isAck);
      final got = <ClipPush>[];
      c.pushes.listen(got.add);
      expect(await r.clip.push(cardAck('c')), isTrue);
      expect(got.whereType<PushCardAck>(), hasLength(1));
      expect(c.stats.dupPushes, 2);
    }));

    test('beforeAck 存好才应答；抛错就不应答，等重发再来一次', () => inFake((t) async {
      final r = Rig(t);
      var tries = 0;
      await r.up(
        beforeAck: (p) async {
          if (p is! PushTodoOp) return;
          await Future<void>.delayed(const Duration(milliseconds: 500));
          if (++tries == 1) throw StateError('磁盘满了');
        },
      );
      final at = t.elapsed;
      final sent = await r.clip.push(PushTodoOp(opId: 'op-1-1', todo: todo('t1'), what: 'done'));
      expect((sent, tries), (true, 2));
      expect((t.elapsed - at).inMilliseconds, closeTo(3500, 30), reason: '第一次没答，3 秒后重发，再存 0.5 秒');
    }));

    test('存盘慢于重发间隔：不会存两遍', () => inFake((t) async {
      final r = Rig(t);
      var saves = 0;
      await r.up(
        beforeAck: (p) async {
          if (p is! PushCardAck) return;
          saves++;
          await Future<void>.delayed(const Duration(seconds: 5));
        },
      );
      expect(await r.clip.push(cardAck('c')), isTrue);
      expect(saves, 1);
    }));

    test('断线时没送到的 keep 类，连上以后按顺序补', () => inFake((t) async {
      final r = Rig(t);
      for (var i = 0; i < 3; i++) {
        unawaited(r.clip.push(cardAck('c$i')));
      }
      final got = <String>[];
      final c = r.raw()..pushes.listen((p) => p is PushCardAck ? got.add(p.id) : null);
      await c.link.secure();
      await r.session(c);
      await Future<void>.delayed(s1);
      expect(got, ['c0', 'c1', 'c2']);
      expect(r.clip.outbox, isEmpty);
    }));

    test('看不懂的推送也要应答，不然会堵住背夹的发件箱', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final got = <ClipPush>[];
      c.pushes.listen(got.add);
      expect(await r.clip.pushRaw({'type': 'hologram', 'x': 1}, needAck: true), isTrue);
      expect(await r.clip.pushRaw({'x': 1}, needAck: true), isTrue);
      expect([c.stats.unknownPushes, c.stats.badPushes], [1, 1]);
      expect(got.whereType<PushState>(), hasLength(got.length));
    }));

    test('标题里有半个汉字，整条照样收下', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final half = [...utf8.encode('{"type":"card_ack","id":"买'), 0xE8, 0x8B, ...utf8.encode('","rev":1,"key":"yes","at":1,"via":"key"}')];
      final got = c.pushes.firstWhere((p) => p is PushCardAck);
      r.clip.inject(Chan.ctlTx, sliceCtl(Uint8List.fromList(half), id: 0, maxFrame: 244).first);
      expect((await got as PushCardAck).id, startsWith('买'));
    }));

    test('绑定状态变了会主动说', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final got = c.bindStates.first;
      r.clip.notifyBindState();
      expect((await got).acct, '138****0000');
      expect((await c.readBindState()).bonds, 1);
    }));
  });

  group('坏帧', () {
    test('帧头坏、中间缺片：数得出来，靠重发补上', () => inFake((t) async {
      final r = Rig(t), c = await r.up(maxFrame: 60);
      var n = 0;
      r.clip.onTx = (chan, f) {
        if (chan != Chan.ctlTx || !isAck(f)) return [f];
        return switch (n++) {
          0 => [mangle(f, 0)], // 首片的魔数坏了
          _ => [f],
        };
      };
      final s = await c.request(const StateGetReq());
      expect(s.batt, 80);
      expect([c.badFrames, c.stats.retries], [greaterThan(0), 1]);
    }));

    test('内容被改成不是 JSON：当看不懂报错，不崩', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.onTx = (chan, f) => [chan == Chan.ctlTx && isAck(f) ? mangle(f, 8) : f];
      await expectLater(c.request(const CardListReq()), clipError(ClipErrKind.badReply, ClipError.badReply));
      expect(c.isUp, isTrue);
    }));

    for (final seed in [1, 2, 3, 4, 5]) {
      test('随机丢、重、坏，请求和推送照样各办一次（$seed）', () => inFake((t) async {
        final r = Rig(t);
        final rnd = Random(seed);
        final c = await r.up(maxFrame: 64);
        List<Uint8List> noise(int chan, Uint8List f) => switch (rnd.nextInt(40)) {
          0 => const [],
          1 => [f, f],
          2 => [mangle(f, rnd.nextInt(4))],
          _ => [f],
        };
        final got = <String>[];
        c.pushes.listen((p) => p is PushCardAck ? got.add(p.id) : null);
        r.clip
          ..onTx = noise
          ..onRx = noise;
        var failed = 0;
        for (var i = 0; i < 120; i++) {
          unawaited(r.clip.push(cardAck('p$i')));
          try {
            await c.request(CardDelReq(id: 'r$i'));
          } on ClipError catch (e) {
            expect(e.kind, anyOf(ClipErrKind.timeout, ClipErrKind.badReply));
            failed++;
          }
        }
        r.clip
          ..onTx = null
          ..onRx = null;
        await Future<void>.delayed(const Duration(seconds: 30));
        final ran = [for (final x in r.clip.calls) if (x.op == 'card_del') x.req['id']];
        expect(ran.toSet(), hasLength(ran.length), reason: '没有执行两遍的');
        expect(ran.length, greaterThanOrEqualTo(120 - failed));
        expect(failed, lessThan(5));
        expect(got.toSet(), hasLength(got.length), reason: '没有看到两遍的');
        // 三次都没送到的会留在发件箱，等下一条推送或重连再补
        expect(got.length + r.clip.outbox.length, greaterThanOrEqualTo(120));
      }));
    }
  });

  group('会话', () {
    test('两边都对得上', () => inFake((t) async {
      final r = Rig(t), c = r.raw();
      expect(await c.link.secure(), isTrue);
      expect(c.session, isNull);
      final s = await r.session(c);
      expect((s.hello.deviceId, s.auth.bootId, s.caps.contains('screen')), (r.clip.deviceId, 1, true));
      expect(c.session, same(s));
    }));

    test('没过会话的请求被拒', () => inFake((t) async {
      final r = Rig(t), c = r.raw();
      await c.link.secure();
      await expectLater(c.request(const StateGetReq()), clipError(ClipErrKind.refused, ClipErr.noSession));
    }));

    test('钥匙不对：背夹说 bad_sig，连错三次断开', () => inFake((t) async {
      final r = Rig(t), c = r.raw();
      await c.link.secure();
      for (var i = 0; i < 3; i++) {
        await expectLater(r.session(c, bindKey: Uint8List(32)), clipError(ClipErrKind.refused, ClipErr.badSig));
      }
      expect(await c.closed, 'auth_fail');
    }));

    test('背夹证明不了自己，或者不是那一台：断开', () => inFake((t) async {
      final r = Rig(t)..clip.lieAboutAuth = true;
      final c = r.raw();
      await c.link.secure();
      await expectLater(r.session(c), clipError(ClipErrKind.auth, ClipError.badClip));
      expect([c.isUp, c.session], [false, isNull]);

      r.clip.lieAboutAuth = false;
      final d = r.raw();
      await d.link.secure();
      await expectLater(r.session(d, deviceId: 'PSN-0000-0000'), clipError(ClipErrKind.auth, ClipError.badClip));
      expect(d.isUp, isFalse);
    }));

    test('背夹已经解绑', () => inFake((t) async {
      final r = Rig(t), c = r.raw();
      await c.link.secure();
      r.clip.st = EBindSt.unbound;
      await expectLater(r.session(c), clipError(ClipErrKind.refused, ClipErr.notBound));
    }));

    test('刚开机的背夹让等一下', () => inFake((t) async {
      final r = Rig(t)..clip.notReady = 3;
      final c = r.raw();
      final d = await c.readDevInfo();
      expect((d.deviceId, d.st, d.localIssuer, d.dev), (r.clip.deviceId, EBindSt.bound, true, true));
      expect(t.elapsed.inMilliseconds, closeTo(600, 20));
      r.clip.notReady = 99;
      await expectLater(c.readDevInfo(), clipError(ClipErrKind.timeout));
    }));
  });

  group('心跳', () {
    test('有来往就不发；没动静才发；没回应就断开', () => inFake((t) async {
      final r = Rig(t), c = await r.up(heartbeat: const Duration(seconds: 15));
      int beats() => r.clip.calls.where((x) => x.op == 'state_get').length;
      for (var i = 0; i < 10; i++) {
        await Future<void>.delayed(const Duration(seconds: 10));
        await c.request(const CardListReq());
      }
      expect(beats(), 0);
      await Future<void>.delayed(const Duration(seconds: 50));
      expect(beats(), 3);
      r.clip.onTx = (_, _) => const [];
      final at = t.elapsed;
      await c.closed;
      expect((t.elapsed - at).inSeconds, lessThan(25));
    }));
  });

  group('背夹送来的说话', () {
    final rnd = Random(7);
    List<Uint8List> talk(int n) => [for (var i = 0; i < n; i++) FakeClip.fakeOpus(40 + rnd.nextInt(300), rnd)];

    Future<(PushAiBegin, List<VoicePacket>, VoiceEnd)> hear(ClipClient c) async {
      final b = await c.pushes.firstWhere((p) => p is PushAiBegin) as PushAiBegin;
      final v = c.voiceOf(b);
      return (b, await v.packets.toList(), await v.end);
    }

    test('完整的一段', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final said = talk(30);
      final h = hear(c);
      await r.clip.speak(said, kind: EVoiceKind.memo);
      final (b, got, end) = await h;
      expect(b.kind, EVoiceKind.memo);
      expect(got.map((p) => p.data), said);
      expect((end.packets, end.lost, end.cancelled, end.broken), (30, 0, false, false));
    }));

    test('中间丢的按序号数，开头结尾丢的按总长补', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final h = hear(c);
      await r.clip.speak(talk(20), lose: {0, 5, 6, 18, 19});
      final (_, got, end) = await h;
      expect(got.map((p) => (p.seq, p.lost)).where((x) => x.$2 > 0), [(7, 2)]);
      expect((end.packets, end.lost), (15, 5));
    }));

    test('ai_end 插到最后几包前面，不会截断', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final late = <Uint8List>[];
      r.clip.onTx = (chan, f) {
        if (chan != Chan.bulkTx || (f[4] | f[5] << 8) < 8) return [f];
        late.add(f);
        return const [];
      };
      final h = hear(c);
      await r.clip.speak(talk(10));
      r.clip.onTx = null;
      await Future<void>.delayed(const Duration(milliseconds: 200));
      for (final f in late) {
        r.clip.inject(Chan.bulkTx, f);
      }
      final (_, got, end) = await h;
      expect((got.length, end.lost), (10, 0));
    }));

    test('ai_begin 丢了在重发，先到的语音包留着', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.onTx = dropFirst(Chan.ctlTx, test: isPush);
      final said = talk(40), h = hear(c);
      await r.clip.speak(said);
      final (_, got, end) = await h;
      expect(got.map((p) => p.data), said);
      expect(end.lost, 0);
    }));

    test('流编号用回来了：上一段的尾巴不混进来', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      for (var i = 0; i < 260; i++) {
        final said = talk(3), h = hear(c);
        await r.clip.speak(said);
        // 上一段迟到的一包
        r.clip.inject(Chan.bulkTx, sliceVoice(Uint8List.fromList([0x58, 1]), stream: i % 255 + 1, seq: 9, maxFrame: 99).first);
        final (_, got, end) = await h;
        expect([got.map((p) => p.data).toList(), end.lost], [said, 0], reason: '第 $i 段');
        await Future<void>.delayed(const Duration(seconds: 9));
      }
    }));

    test('没人听的不会一直攒：只留头一分钟，后来再听会说明丢了多少', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final first = c.pushes.firstWhere((p) => p is PushAiBegin);
      r.clip.onTx = (chan, f) => [if (chan != Chan.ctlTx || !String.fromCharCodes(f).contains('ai_end')) f];
      unawaited(r.clip.speak(talk(1500), kind: EVoiceKind.caption));
      final v = c.voiceOf(await first as PushAiBegin);
      await Future<void>.delayed(s1);
      expect([v.received, v.lost], [VoiceIn.maxWaiting, 500]);
      final got = <VoicePacket>[];
      v.packets.listen(got.add);
      r.clip.inject(Chan.bulkTx, sliceVoice(Uint8List.fromList([0x58, 1]), stream: v.begin.stream, seq: 1500, maxFrame: 99).first);
      await Future<void>.delayed(s1);
      expect([got.length, got.last.seq, got.last.lost], [1001, 1500, 500]);
      r.clip.cut();
      expect((await v.end).broken, isTrue);
    }));

    test('取消和断线', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      var h = hear(c);
      await r.clip.speak(talk(2), cancelled: true);
      expect((await h).$3.cancelled, isTrue);

      h = hear(c);
      r.clip.onTx = (chan, f) => [if (chan != Chan.ctlTx || !String.fromCharCodes(f).contains('ai_end')) f];
      unawaited(r.clip.speak(talk(5)));
      await Future<void>.delayed(const Duration(milliseconds: 100));
      r.clip.cut();
      final (_, got, end) = await h;
      expect((got.length, end.broken), (5, true));
    }));

    test('beforeAck 里就能取到声音；拿别处的 ai_begin 来取会报错', () => inFake((t) async {
      final r = Rig(t);
      late ClipClient c;
      VoiceIn? v;
      c = await r.up(
        beforeAck: (p) async {
          if (p is PushAiBegin) v = c.voiceOf(p);
        },
      );
      await r.clip.speak(talk(4));
      expect((await v!.end).packets, 4);
      expect(() => c.voiceOf(const PushAiBegin(reqId: 'x', stream: 1, kind: EVoiceKind.ask, at: 0)), throwsArgumentError);
    }));
  });
}

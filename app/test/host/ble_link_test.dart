import 'dart:convert';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';
import 'package:flutter_blue_plus_platform_interface/flutter_blue_plus_platform_interface.dart'
    show FlutterBluePlusPlatform;
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/host/ble/ble_link.dart';
import 'package:pn_protocol/pn_protocol.dart';

import '../support/fake_ble.dart';

Uint8List _b(int n, [int fill = 1]) => Uint8List(n)..fillRange(0, n, fill);

/// 断了的线路应该报什么。
Matcher _closed(Object reason) => throwsA(isA<LinkClosed>().having((e) => e.reason, 'reason', reason));

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  var n = 0;

  /// 每个用例一台新背夹。
  late FakeClip clip;
  late BleLink link;

  setUpAll(() async {
    FlutterBluePlusPlatform.instance = FakeBle.it;
    // 插件第一次用时才挂监听，先在真实时间里挂好，免得落进某个用例的假时钟。
    await FlutterBluePlus.setLogLevel(LogLevel.none);
  });
  setUp(() {
    clip = FakeClip('CLIP-${n++}');
    link = BleLink(clip.id.str);
  });
  tearDown(() => link.close());

  Future<void> up({bool secure = true}) async {
    await link.connect(const Duration(seconds: 5));
    if (secure) expect(await link.secure(), isTrue);
  }

  group('连接', () {
    test('连上后先只订阅不加密的那一个，配对后才订阅其余的', () async {
      final seen = <LinkState>[];
      link.states.listen(seen.add);
      await up(secure: false);
      expect(link.state.phase, LinkPhase.up);
      expect(link.state.encrypted, isFalse);
      expect(clip.notifying, {Chan.bindEvt});

      expect(await link.secure(), isTrue);
      expect(link.state.encrypted, isTrue);
      expect(link.state.bonded, isTrue);
      expect(clip.notifying, {Chan.bindEvt, Chan.bindState, Chan.ctlTx, Chan.bulkTx});
      await pumpEventQueue();
      expect([for (final s in seen) (s.phase, s.encrypted)], [(LinkPhase.up, false), (LinkPhase.up, true)]);
    });

    test('一帧的上限跟着 MTU 走，但不超过 512', () async {
      clip.mtu = 247;
      await up(secure: false);
      expect(link.maxFrame, 244);
      final big = FakeClip('BIG')..mtu = 600;
      final other = BleLink(big.id.str);
      await other.connect(const Duration(seconds: 5));
      expect(other.maxFrame, 512);
      await other.close();
    });

    test('连上了但缺我们的特征：不是背夹，并且断开', () async {
      clip.missing = {Chan.ctlRx};
      await expectLater(link.connect(const Duration(seconds: 5)), _closed(BleWhy.notClip));
      expect(link.state.phase, LinkPhase.down);
      expect(clip.connected, isFalse);
    });

    test('不在身边：到点报超时，系统那边也撤掉', () {
      clip.near = false;
      fakeAsync((t) {
        Object? error;
        link.connect(const Duration(seconds: 15)).catchError((Object e) => error = e);
        t.elapse(const Duration(seconds: 14));
        expect(error, isNull);
        t.elapse(const Duration(seconds: 10));
        expect((error! as LinkClosed).reason, BleWhy.timeout);
        expect(clip.systemStillWaiting, isFalse);
      });
    });

    test('长时间等待：背夹几小时后回来照样连上', () {
      clip.near = false;
      fakeAsync((t) {
        var done = false;
        link.connect(const Duration(hours: 12)).then((_) => done = true);
        t.elapse(const Duration(hours: 5));
        expect(done, isFalse);
        expect(clip.systemStillWaiting, isTrue);
        clip.near = true;
        t.elapse(const Duration(seconds: 1));
        expect(done, isTrue);
        expect(link.state.phase, LinkPhase.up);
      });
    });

    test('等待时叫停：立刻结束，系统也不再等', () async {
      clip.near = false;
      final waiting = link.connect(const Duration(hours: 12));
      final check = expectLater(waiting, _closed(BleWhy.closed));
      await pumpEventQueue();
      await link.close();
      await check;
      expect(clip.systemStillWaiting, isFalse);
    });
  });

  group('配对', () {
    test('用户点了取消：返回 false，连接还在，能再试', () async {
      clip.acceptPair = false;
      await up(secure: false);
      expect(await link.secure(), isFalse);
      expect(link.state.phase, LinkPhase.up);
      clip.acceptPair = true;
      expect(await link.secure(), isTrue);
    });

    test('没配对就用要加密的通道：当场报错，一个字节也不发', () async {
      await up(secure: false);
      expect(() => link.send(Chan.ctlRx, _b(8)), throwsStateError);
      expect(clip.writes, isEmpty);
      // 重新绑定前的几条命令本来就不加密。
      await link.send(Chan.signedCmd, _b(8));
      expect(clip.writes.single.chan, Chan.signedCmd);
    });
  });

  group('收发', () {
    test('通知按到达顺序从 frames 出来，没人听之前也不丢', () async {
      await up();
      clip
        ..notify(Chan.bindEvt, [0x43, 1])
        ..notify(Chan.ctlTx, [0x43, 2])
        ..notify(Chan.bulkTx, [0x43, 3]);
      await pumpEventQueue();
      final got = <(int, int)>[];
      link.frames.listen((f) => got.add((f.chan, f.bytes[1])));
      await pumpEventQueue();
      expect(got, [(Chan.bindEvt, 1), (Chan.ctlTx, 2), (Chan.bulkTx, 3)]);
      expect(link.rxFrames, 3);
    });

    test('读的时候恰好来了一条通知：通知照常送出，读到的还是读的结果', () async {
      await up();
      final got = <LinkFrame>[];
      link.frames.listen(got.add);
      clip.noteBeforeRead = [0x43, 9];
      final v = await link.read(Chan.bindState);
      expect(jsonDecode(utf8.decode(v)), {'v': 1, 'chan': Chan.bindState});
      await pumpEventQueue();
      expect(got.single.bytes, [0x43, 9]);
    });

    test('大数据不要应答，其余都要应答，不管调用方怎么传', () async {
      await up();
      await link.send(Chan.bulkRx, _b(20), withResponse: true);
      await link.send(Chan.ctlRx, _b(20), withResponse: false);
      expect([for (final w in clip.writes) (w.chan, w.response)], [(Chan.bulkRx, false), (Chan.ctlRx, true)]);
    });

    test('超过一帧的上限：当场报错，不悄悄截断', () async {
      await up();
      expect(() => link.send(Chan.bulkRx, _b(link.maxFrame + 1)), throwsArgumentError);
    });

    test('只能写的通道不能读，只能收的通道不能写', () async {
      await up();
      expect(() => link.read(Chan.ctlRx), throwsArgumentError);
      expect(() => link.send(Chan.ctlTx, _b(1)), throwsArgumentError);
    });
  });

  group('背压', () {
    test('系统缓冲满：等一等再发，顺序不乱、一帧不少', () async {
      await up();
      clip.busy = 4;
      await Future.wait([for (var i = 0; i < 30; i++) link.send(Chan.bulkRx, _b(200, i))]);
      expect([for (final w in clip.writes) w.bytes.first], [for (var i = 0; i < 30; i++) i]);
      expect(link.retries, 4);
      expect(link.txFrames, 30);
    });

    test('同一时间只有一帧在系统手里', () async {
      await up();
      clip.hold = true;
      final all = [for (var i = 0; i < 3; i++) link.send(Chan.bulkRx, _b(100, i))];
      await pumpEventQueue();
      expect(clip.writes, hasLength(1));
      clip.ack();
      await pumpEventQueue();
      expect(clip.writes, hasLength(2));
      clip
        ..hold = false
        ..ack();
      await Future.wait(all);
      expect(clip.writes, hasLength(3));
    });

    test('正在传文件时来了控制消息：下一个就轮到它', () async {
      await up();
      clip.hold = true;
      final bulk = [for (var i = 0; i < 10; i++) link.send(Chan.bulkRx, _b(200, i))];
      await pumpEventQueue();
      final key = link.send(Chan.ctlRx, _b(12, 99));
      clip
        ..hold = false
        ..ack();
      await Future.wait([...bulk, key]);
      expect(clip.writes[0].chan, Chan.bulkRx);
      expect(clip.writes[1].chan, Chan.ctlRx);
      expect([for (final w in clip.writes.skip(2)) w.bytes.first], [for (var i = 1; i < 10; i++) i]);
    });

    test('一直写不动：报 stuck 并断开，不会没完没了地等', () {
      fakeAsync((t) {
        var ready = false;
        up().then((_) => ready = true);
        t.elapse(const Duration(seconds: 1));
        expect(ready, isTrue);
        clip.busy = 1 << 30;
        final errors = <Object>[];
        for (var i = 0; i < 2; i++) {
          link.send(Chan.bulkRx, _b(200)).catchError((Object e) {
            errors.add(e);
          });
        }
        t.elapse(const Duration(seconds: 4));
        expect(errors, isEmpty);
        t.elapse(const Duration(seconds: 3));
        expect([for (final e in errors) (e as LinkClosed).reason], [BleWhy.stuck, BleWhy.stuck]);
        expect(link.state.phase, LinkPhase.down);
        expect(clip.connected, isFalse);
      });
    });
  });

  group('断线', () {
    test('正在写和排着队的全部报断开，状态只变一次，frames 结束', () async {
      await up();
      clip.hold = true;
      final downs = <LinkState>[];
      link.states.listen((s) => downs.add(s));
      var framesDone = false;
      link.frames.listen(null, onDone: () => framesDone = true);
      final waiting = [
        for (var i = 0; i < 3; i++) expectLater(link.send(Chan.bulkRx, _b(50)), _closed('lost:6')),
        expectLater(link.send(Chan.ctlRx, _b(50)), _closed('lost:6')),
      ];
      await pumpEventQueue();
      clip.drop(6);
      await Future.wait(waiting);
      await pumpEventQueue();
      expect([for (final s in downs) (s.phase, s.reason)], [(LinkPhase.down, 'lost:6')]);
      expect(framesDone, isTrue);
      expect(() => link.send(Chan.ctlRx, _b(1)), _closed('lost:6'));
      expect(() => link.read(Chan.devInfo), _closed('lost:6'));
    });

    test('挂起式的连接断了以后，插件不会背着我们自己连回去', () async {
      clip.near = false;
      final waiting = link.connect(const Duration(hours: 1));
      await pumpEventQueue();
      clip.near = true;
      await waiting;
      clip
        ..near = false
        ..drop(6);
      await pumpEventQueue();
      expect(link.state.phase, LinkPhase.down);
      expect(clip.systemStillWaiting, isFalse);

      // 要重连得另外建一条。
      clip.near = true;
      await pumpEventQueue();
      expect(clip.connected, isFalse);
      final next = BleLink(clip.id.str);
      await next.connect(const Duration(seconds: 5));
      expect(next.state.phase, LinkPhase.up);
      await next.close();
    });

    test('背夹那边删了配对：给出能让用户处理的原因', () async {
      await up();
      clip.drop(14);
      await pumpEventQueue();
      expect(link.state.reason, BleWhy.staleBond);
    });

    test('自己关的：系统断开，关两次没事', () async {
      await up();
      await link.close();
      expect(clip.connected, isFalse);
      expect(link.state.reason, BleWhy.closed);
      await link.close();
    });
  });
}

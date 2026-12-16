/// 线路：配对、恢复、断开，真套接字上的 TcpLink 和 LanLink。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

Matcher linkClosed([Object? reason]) =>
    throwsA(isA<LinkClosed>().having((e) => e.reason, 'reason', reason ?? anything));

/// 串口的背夹那一头。[noise] 让每一帧前面都带点杂字节。
class UsbEnd implements ClipEnd {
  UsbEnd({this.noise = const []}) {
    toClip.stream.listen((d) => _codec.add(d).forEach(_rx.add));
  }
  final List<int> noise;
  final StreamController<List<int>> toClip = StreamController(), toPhone = StreamController();
  final StreamController<LinkFrame> _rx = StreamController();
  final UsbCodec _codec = UsbCodec();
  @override
  Stream<LinkFrame> get rx => _rx.stream;
  @override
  int get maxFrame => 1024;
  @override
  bool get isLan => false;
  @override
  void tx(int chan, Uint8List bytes) {
    if (toPhone.isClosed) return;
    final b = [...noise, ...UsbCodec.encode(chan, bytes)];
    // 串口读到的长短不一
    for (var i = 0; i < b.length; i += 300) {
      toPhone.add(b.sublist(i, min(i + 300, b.length)));
    }
  }

  @override
  void close([String? reason]) => unawaited(toPhone.close());
}

void main() {
  /// 内存线路和 TCP 线路走的是同一套配对流程，各跑一遍。
  final kinds = <String, Future<OpenLink> Function(FakeClip c, {String? ltk, Future<bool> Function(int)? confirm})>{
    '内存': (c, {ltk, confirm}) async => c.connect(ltk: ltk, confirmNumber: confirm),
    'TCP': (c, {ltk, confirm}) async {
      final s = await c.serve();
      addTearDown(s.close);
      return TcpLink.connect('127.0.0.1', s.port, ltk: ltk, confirmNumber: confirm);
    },
  };
  for (final MapEntry(key: name, value: open) in kinds.entries) {
    group('$name配对', () {
      test('两边看到同一个六位数，配好拿到链路密钥，下次不用再比', () async {
        final clip = FakeClip();
        final seen = <int>[];
        clip.onNumber = (n) async {
          seen.add(n);
          return true;
        };
        final l = await open(
          clip,
          confirm: (n) async {
            seen.add(n);
            return true;
          },
        );
        final states = l.states.toList();
        expect(await l.secure(onNumber: seen.add), isTrue);
        expect(seen, hasLength(3));
        expect(seen.toSet(), hasLength(1));
        expect(seen.first, inInclusiveRange(100000, 999999));
        expect((l.state.encrypted, l.state.bonded), (true, true));
        expect(await l.secure(), isTrue, reason: '已经加密了不再来一遍');
        await l.close();
        expect((await states).map((s) => s.phase), [LinkPhase.up, LinkPhase.down]);

        final again = await open(clip, ltk: l.ltk, confirm: (_) => fail('不该再比数字'));
        expect(await again.secure(), isTrue);
        expect(again.ltk, l.ltk);
        await again.close();
      });

      test('背夹不认识旧密钥：同一次里改走配对', () async {
        final clip = FakeClip();
        var asked = 0;
        final old = 'ab' * 16;
        final l = await open(
          clip,
          ltk: old,
          confirm: (_) async {
            asked++;
            return true;
          },
        );
        expect(await l.secure(), isTrue);
        expect((asked, l.ltk == old), (1, false));
        await l.close();
      });

      test('哪边说不一样都配不成，原因分得清', () async {
        final clip = FakeClip();
        var l = await open(clip, confirm: (_) async => false);
        expect(await l.secure(), isFalse);
        expect((l.state.phase, l.state.encrypted, l.state.reason), (LinkPhase.up, false, 'PAIR_NO'));
        await l.close();

        clip.onNumber = (_) async => false;
        l = await open(clip);
        expect(await l.secure(), isFalse);
        expect(l.state.reason, 'USER_NO');
        await l.close();
      });

      test('已经绑了别人：不给配，线路还在', () async {
        final clip = FakeClip()..preBound();
        final l = await open(clip);
        expect(await l.secure(), isFalse);
        expect((l.state.phase, l.state.reason), (LinkPhase.up, 'BUSY_BOUND'));
        expect((jsonDecode(utf8.decode(await l.read(Chan.devInfo))) as Map)['st'], 'bound');
        await l.close();
      });

      test('配到一半断线', () async {
        final clip = FakeClip()..onNumber = (_) => Completer<bool>().future;
        final l = await open(clip);
        final w = expectLater(l.secure(onNumber: (_) => clip.cut()), linkClosed());
        await w;
        await expectLater(l.send(Chan.ctlRx, Uint8List(9)), linkClosed());
        await expectLater(l.read(Chan.devInfo), linkClosed());
        await expectLater(l.secure(), linkClosed());
        await l.close();
      });

      test('只有两个通道能读；超过一帧的发不出去', () async {
        final clip = FakeClip();
        final l = await open(clip);
        expect(() => l.read(Chan.ctlTx), throwsArgumentError);
        await expectLater(l.send(Chan.ctlRx, Uint8List(l.maxFrame + 1)), throwsArgumentError);
        await l.close();
      });
    });
  }

  test('背夹那边一直没人按：手机自己报超时', () => inFake((t) async {
    final clip = FakeClip()..onNumber = (_) => Completer<bool>().future;
    final l = clip.connect();
    expect(await l.secure(), isFalse);
    expect((l.state.reason, t.elapsed.inSeconds), ('PAIR_TIMEOUT', 30));
    // 背夹连超时都不说
    clip.onTx = (chan, f) => [if (!utf8.decode(f, allowMalformed: true).contains('PAIR_TIMEOUT')) f];
    final at = t.elapsed;
    expect(await l.secure(), isFalse);
    expect(((t.elapsed - at).inSeconds, l.state.reason), (35, 'PAIR_TIMEOUT'));
    await expectLater(l.read(Chan.bindState), throwsA(isA<TimeoutException>()));
  }));

  group('TCP', () {
    test('连不上、对方断开、对方乱发', () async {
      final s = await ServerSocket.bind(InternetAddress.loopbackIPv4, 0);
      final port = s.port;
      final peers = StreamIterator(s);
      var l = await TcpLink.connect('127.0.0.1', port);
      await peers.moveNext();
      var c = ClipClient(l);
      unawaited(peers.current.close());
      expect(await c.closed, '对方断开');

      // 长度写成 5000，超过一帧的上限
      l = await TcpLink.connect('127.0.0.1', port);
      await peers.moveNext();
      c = ClipClient(l);
      peers.current.add([0x88, 0x13, 0x11]);
      expect(await c.closed, contains('长度'));

      await s.close();
      await expectLater(TcpLink.connect('127.0.0.1', port), linkClosed());
    });

    test('整套走通：读信息、配对、会话、请求、推送、断开', () async {
      final clip = FakeClip();
      final b = clip.preBound();
      final s = await clip.serve();
      addTearDown(s.close);
      final c = ClipClient(await TcpLink.connect('127.0.0.1', s.port, ltk: b.ltk, maxFrame: 100));
      expect((await c.readDevInfo()).bindId, b.rec.bindId);
      await c.link.secure();
      final first = c.pushes.first;
      await c.openSession(
        deviceId: b.rec.deviceId,
        bindId: b.rec.bindId,
        bindKey: b.rec.bindKey,
        appVer: '3.0.0',
        platform: EPlatform.android,
      );
      expect((await first as PushState).fs.st, EFsState.ok);
      clip.addRec(title: '周会', seconds: 10);
      expect((await c.request(const RecListReq(limit: 10))).items.single.title, '周会');
      clip.reboot();
      await c.closed.timeout(const Duration(seconds: 5));
      expect(clip.bootId, 2);
    });
  });

  group('局域网直连', () {
    Future<(FakeClip, ClipClient)> up() async {
      final clip = FakeClip();
      final b = clip.preBound();
      final c = ClipClient(clip.connect(ltk: b.ltk));
      await c.link.secure();
      await c.openSession(
        deviceId: b.rec.deviceId,
        bindId: b.rec.bindId,
        bindKey: b.rec.bindKey,
        appVer: '3.0.0',
        platform: EPlatform.macos,
      );
      return (clip, c);
    }

    test('背夹没连 Wi-Fi 就说没有；连上以后请求照样能用，大文件走这条', () async {
      final (clip, c) = await up();
      await expectLater(c.openLan(), clipError(ClipErrKind.refused, ClipErr.notSupported));
      await c.request(const WifiSetReq(ssid: 'Office', psk: 'test-only-pass'));

      final lan = await c.openLan();
      expect([lan.link.kind, lan.link.maxFrame, lan.session], [LineKind.lan, 16383, same(c.session)]);
      expect((await lan.request(const StateGetReq())).batt, 80);
      await expectLater(lan.readDevInfo(), clipError(ClipErrKind.refused));

      final big = Uint8List.fromList(List.generate(300000, (i) => i * 7 & 0xFF));
      clip.files['log/x/y'] = big;
      var overBle = 0;
      clip.onTx = (chan, f) {
        if (chan == Chan.bulkTx && f.length == 244) overBle++;
        return [f];
      };
      final out = BytesBuilder();
      // 请求从蓝牙走，数据从局域网来
      final r = await fetchFile(c, src: EXferSrc.log, id: 'x', file: 'y', write: (_, d) => out.add(d));
      expect((r.size, r.crc32, overBle), (big.length, crc32(big), 0));
      expect(out.takeBytes(), big);

      await lan.close();
      expect(c.isUp, isTrue);
      expect((await c.request(const StateGetReq())).batt, 80);
      await c.close();
    });

    test('局域网断了，正在传的文件从断点改走蓝牙', () async {
      final (clip, c) = await up();
      await c.request(const WifiSetReq(ssid: 'Office', psk: 'test-only-pass'));
      final lan = await c.openLan();
      final big = Uint8List.fromList(List.generate(400000, (i) => i * 13 & 0xFF));
      clip.files['log/x/y'] = big;
      final out = BytesBuilder();
      await fetchFile(
        c,
        src: EXferSrc.log,
        id: 'x',
        file: 'y',
        stall: const Duration(milliseconds: 300),
        maxRetry: 10,
        write: (off, d) {
          expect(off, out.length);
          out.add(d);
          if (off > 100000 && lan.isUp) unawaited(lan.close());
        },
      );
      expect(out.takeBytes(), big);
      await c.close();
    });

    test('钥匙不对的连上来，背夹直接断开', () async {
      final (_, c) = await up();
      await c.request(const WifiSetReq(ssid: 'Office', psk: 'test-only-pass'));
      final r = await c.request(const LanOpenReq(ttlS: 30));
      final l = await LanLink.connect(r.ip!, r.port!, kA2c: Uint8List(32), kC2a: Uint8List(32));
      expect(await ClipClient(l).closed.timeout(const Duration(seconds: 5)), isNotNull);
      expect(c.isUp, isTrue);
      await c.close();
    });

    test('没过会话不给开', () async {
      final clip = FakeClip();
      final c = ClipClient(clip.connect());
      await expectLater(c.openLan(), clipError(ClipErrKind.refused, ClipErr.noSession));
    });
  });

  group('USB 命令串口', () {
    (FakeClip, ClipClient, UsbEnd) up({List<int> noise = const []}) {
      final clip = FakeClip(), end = UsbEnd(noise: noise);
      clip.attach(end);
      final c = ClipClient(UsbLink(end.toPhone.stream, (b) async => end.toClip.add(b)));
      return (clip, c, end);
    }

    test('不配对、不用 hello，声明产线会话就能用；锁定以后不行', () async {
      final (clip, c, _) = up(noise: ascii.encode('I (123) boot: ~~\r\n'));
      expect((await c.readDevInfo()).deviceId, clip.deviceId);
      expect(await c.link.secure(), isTrue);
      expect((await c.request(const FacInfoReq())).deviceId, clip.deviceId);
      await c.request(const FacKeyReq(key: 'ai', ms: 60));
      expect(clip.calls.last.op, 'fac_key');
      await c.request(const FacLockReq());
      await expectLater(c.request(const FacKeyReq(key: 'ai', ms: 60)), clipError(ClipErrKind.refused, ClipErr.denied));
      await c.close();
    });

    test('取画面；丢了一块就重新取一张', () async {
      final (clip, c, _) = up();
      await c.link.secure();
      clip.shot.setAll(0, List.generate(200000, (i) => i * 31 & 0xFF));
      var s = await fetchShot(c);
      expect((s.w, s.h), (480, 600));
      expect(s.rgb565, clip.shot);

      clip.onTx = dropFirst(Chan.bulkTx, test: (f) => f[6] == 2);
      s = await fetchShot(c);
      expect(s.rgb565, clip.shot);
      expect(clip.calls.where((x) => x.op == 'fac_shot'), hasLength(3));
      await c.close();
    });

    test('线拔了', () async {
      final (clip, c, _) = up();
      await c.link.secure();
      clip.mute.add('diag_stop');
      final w = expectLater(c.request(const DiagStopReq()), clipError(ClipErrKind.closed));
      clip.cut();
      await w;
      expect(await c.closed, '串口断开');
    });
  });

  group('乱来的字节', () {
    final rnd = Random(20261216);
    Uint8List junk(int n) => Uint8List.fromList(List.generate(n, (_) => rnd.nextInt(256)));

    test('拆帧器、TCP、USB 都不崩，也不会攒爆内存', () {
      final p = FrameParser();
      for (var i = 0; i < 20000; i++) {
        final f = junk(rnd.nextInt(40));
        // 让一部分帧头是对的，才能走到里面去
        if (f.length >= 8 && rnd.nextBool()) {
          f[0] = [Magic.ctl, Magic.voice, Magic.file][rnd.nextInt(3)];
          f[1] = kFrameVersion;
          f[7] = 0;
        }
        p.add(f);
      }
      expect(p.badFrames, greaterThan(1000));

      final u = UsbCodec();
      var n = 0;
      for (var i = 0; i < 2000; i++) {
        n += u.add(junk(rnd.nextInt(300))).length;
        if (i % 50 == 0) n += u.idle().length;
      }
      expect(n, lessThan(20), reason: '16 位校验挡得住绝大多数');
      final good = UsbCodec.encode(Chan.ctlTx, Uint8List.fromList([1, 2, 3]));
      expect([...u.idle(), ...u.add(good)].last.bytes, [1, 2, 3], reason: '乱完了还能认出好的');
    });

    test('切好的帧随便丢、重、换顺序：不崩，拼出来的长度一定对', () {
      for (var round = 0; round < 200; round++) {
        final bodies = [for (var i = 0; i < 8; i++) junk(1 + rnd.nextInt(600))];
        final frames = [
          for (final (i, b) in bodies.indexed) ...sliceCtl(b, id: i + 1, maxFrame: 9 + rnd.nextInt(200)),
        ];
        for (var k = 0; k < 6; k++) {
          final i = rnd.nextInt(frames.length);
          switch (rnd.nextInt(3)) {
            case 0:
              frames.removeAt(i);
            case 1:
              frames.insert(i, frames[i]);
            default:
              final f = frames.removeAt(i);
              frames.insert(rnd.nextInt(frames.length + 1), f);
          }
          if (frames.isEmpty) break;
        }
        for (final m in parseFrames(frames).cast<CtlMessage>()) {
          expect(m.body, hasLength(bodies[m.id - 1].length));
        }
      }
    });
  });
}

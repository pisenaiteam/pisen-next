/// 传文件两个方向，放音。
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

Uint8List blob(int n, [int seed = 1]) {
  final r = Random(seed);
  return Uint8List.fromList(List.generate(n, (_) => r.nextInt(256)));
}

/// 调用方的文件：只许从末尾接着写。
class Sink {
  final BytesBuilder b = BytesBuilder();
  int writes = 0;
  void call(int off, Uint8List d) {
    expect(off, b.length, reason: '不能跳着写');
    b.add(d);
    writes++;
  }
}

void main() {
  group('收文件', () {
    Future<({int size, int crc32})> get(
      ClipClient c,
      FutureOr<void> Function(int, Uint8List) write, {
      FileCursor? cursor,
      void Function(int, int)? onProgress,
      Future<void>? cancel,
    }) => fetchFile(
      c,
      src: EXferSrc.log,
      id: 'a',
      file: 'f',
      write: write,
      cursor: cursor,
      onProgress: onProgress,
      cancel: cancel,
    );

    for (final n in [0, 1, 235, 236, 237, 32768, 65535, 65536, 65537, 200000]) {
      test('$n 字节', () => inFake((t) async {
        final r = Rig(t), c = await r.up();
        final data = r.clip.files['log/a/f'] = blob(n);
        final s = Sink(), seen = <int>[];
        final got = await get(c, s.call, onProgress: (d, size) => seen.add(d));
        expect((got.size, got.crc32), (n, crc32(data)));
        expect(s.b.takeBytes(), data);
        expect(seen, [...seen.toSet().toList()..sort()], reason: '进度只增不减');
        expect(seen.lastOrNull, n == 0 ? null : n);
        await Future<void>.delayed(const Duration(seconds: 1));
        expect(r.clip.transfersOpen, 0, reason: '背夹那边也收工了');
        // 空文件不用等那一块空的
        expect(c.stats.strayBulk, n == 0 ? 1 : 0);
      }));
    }

    test('写得慢：没确认的不超过一个窗口', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.files['log/a/f'] = blob(400000);
      var sent = 0, written = 0, most = 0;
      r.clip.onTx = (chan, f) {
        if (chan == Chan.bulkTx) most = max(most, (sent += f.length - kFrameHead) - written);
        return [f];
      };
      await get(c, (off, d) async {
        await Future<void>.delayed(const Duration(milliseconds: 1));
        written += d.length;
      });
      expect((written, most <= Lim.xferWindow, most > Lim.xferWindow ~/ 2), (400000, true, true));
    }));

    test('丢一块、重一块、控制消息先到，都不影响内容', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final data = r.clip.files['log/a/f'] = blob(150000);
      var n = 0;
      r.clip.onTx = (chan, f) {
        if (chan != Chan.bulkTx) return [f];
        return switch (++n) {
          50 || 300 => const [],
          70 => [f, f],
          _ => [f],
        };
      };
      final s = Sink(), got = await get(c, s.call);
      expect(s.b.takeBytes(), data);
      expect(got.crc32, crc32(data));
      // 背夹一口气先送出 278 帧，第 300 帧是重开后的第 22 帧
      expect(
        r.clip.calls.where((x) => x.op == 'file_open').map((x) => x.req['off']),
        [null, 49 * 236, (49 + 21) * 236],
      );
    }));

    test('最后一块丢了：停滞后从断点再来', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final data = r.clip.files['log/a/f'] = blob(1000);
      r.clip.onTx = dropFirst(Chan.bulkTx, test: (f) => f[2] & FrameFlag.last != 0);
      final s = Sink();
      await get(c, s.call);
      expect(s.b.takeBytes(), data);
      expect(t.elapsed.inSeconds, 10);
    }));

    test('一直不来：三次没进展就放弃，错误是传输失败', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.files['log/a/f'] = blob(1000);
      r.clip.onTx = (chan, f) => [if (chan != Chan.bulkTx) f];
      await expectLater(get(c, (_, _) {}), clipError(ClipErrKind.transfer, ClipErr.timeout));
      await Future<void>.delayed(const Duration(seconds: 1));
      expect(r.clip.calls.where((x) => x.op == 'file_open'), hasLength(4));
      expect(r.clip.calls.where((x) => x.op == 'xfer_abort'), hasLength(4), reason: '每次都告诉背夹别发了');
    }));

    test('有一个字节在路上变了：对不上就从头来，最后内容是对的', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final data = r.clip.files['log/a/f'] = blob(5000);
      var n = 0;
      r.clip.onTx = (chan, f) => [chan == Chan.bulkTx && ++n == 3 ? mangle(f, 20) : f];
      final out = Uint8List(5000);
      final got = await get(c, (off, d) => out.setAll(off, d));
      expect(got.crc32, crc32(data));
      expect(out, data);
    }));

    test('背夹上没有这个文件', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      await expectLater(get(c, (_, _) {}), clipError(ClipErrKind.refused, ClipErr.notFound));
    }));

    test('写盘失败：原样抛给调用方，背夹停下', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.files['log/a/f'] = blob(100000);
      await expectLater(get(c, (off, _) => off > 5000 ? throw StateError('磁盘满了') : null), throwsStateError);
      await Future<void>.delayed(const Duration(seconds: 1));
      expect(r.clip.transfersOpen, 0);
      expect(c.isUp, isTrue);
    }));

    test('中途取消', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.files['log/a/f'] = blob(300000);
      final stop = Completer<void>();
      final s = Sink();
      await expectLater(
        get(c, s.call, cancel: stop.future, onProgress: (d, _) => d > 80000 && !stop.isCompleted ? stop.complete() : null),
        clipError(ClipErrKind.transfer, ClipErr.cancelled),
      );
      expect(s.b.length, lessThan(300000));
      await Future<void>.delayed(const Duration(seconds: 1));
      expect(r.clip.transfersOpen, 0);
    }));

    test('断线重连，从断点续传；中间那段不重传', () => inFake((t) async {
      final r = Rig(t);
      final data = r.clip.files['log/a/f'] = blob(500000);
      final cur = FileCursor(), s = Sink();
      var cuts = 0;
      for (;;) {
        final c = await r.up();
        final stopAt = cur.off + 130000;
        try {
          final got = await get(c, s.call, cursor: cur, onProgress: (d, _) => d > stopAt ? r.clip.cut() : null);
          expect(got.crc32, crc32(data));
          break;
        } on ClipError catch (e) {
          expect(e.kind, ClipErrKind.closed);
          cuts++;
        }
      }
      expect(s.b.takeBytes(), data);
      expect(cuts, 3);
      final offs = [for (final x in r.clip.calls) if (x.op == 'file_open') x.req['off'] as int? ?? 0];
      expect(offs, hasLength(4));
      expect(offs[1], greaterThan(130000));
    }));

    test('续传时文件已经换了：从头来', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final data = r.clip.files['log/a/f'] = blob(20000, 2);
      final out = Uint8List(20000);
      // 记得的是另一份内容
      final cur = FileCursor(off: 8000, crc: 12345);
      final got = await get(c, (off, d) => out.setAll(off, d), cursor: cur);
      expect(got.crc32, crc32(data));
      expect(out, data);
      final longer = FileCursor(off: 90000, crc: 1);
      r.clip.on['file_open'] = (q) => q['off'] == 90000 ? throw const FakeErr('bad_field:off') : null;
      await expectLater(get(c, (_, _) {}, cursor: longer), clipError(ClipErrKind.refused, ClipErr.badField));
    }));

    test('两个文件同时收，互不串', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      final a = r.clip.files['log/a/f'] = blob(90000, 3), b = r.clip.files['log/b/f'] = blob(120000, 4);
      final sa = Sink(), sb = Sink();
      await Future.wait([
        get(c, sa.call),
        fetchFile(c, src: EXferSrc.log, id: 'b', file: 'f', write: sb.call),
      ]);
      expect(sa.b.takeBytes(), a);
      expect(sb.b.takeBytes(), b);
    }));

    test('收录音：每段核对、确认，全收齐后背夹知道手机有了', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.addRec(id: 'r1', seconds: 130);
      final info = await c.request(const RecGetReq(id: 'r1'));
      expect(info.segs.map((s) => s.durMs), [60000, 60000, 10000]);
      for (final seg in info.segs) {
        final s = Sink();
        final got = await fetchFile(
          c,
          src: EXferSrc.rec,
          id: 'r1',
          file: FakeClip.segName(seg.n),
          write: s.call,
        );
        expect((got.size, got.crc32), (seg.bytes, seg.crc32));
        final ogg = demuxOggOpus(s.b.takeBytes());
        expect((ogg.complete, ogg.packets.length), (true, seg.durMs ~/ Lim.opusFrameMs));
        await expectLater(
          c.request(RecAckReq(id: 'r1', seg: seg.n, crc32: got.crc32 ^ 1)),
          clipError(ClipErrKind.refused, ClipErr.badHash),
        );
        await c.request(RecAckReq(id: 'r1', seg: seg.n, crc32: got.crc32));
      }
      final again = (await c.request(const RecGetReq(id: 'r1'))).rec;
      expect((again.audio, again.acked), (EAudioWhere.both, 3));
      expect((await c.request(const FsStatReq())).info.unsynced, 0);
    }));
  });

  group('发升级包', () {
    OtaBeginReq pack(Uint8List d, P256KeyPair key, {int? off}) {
      final h = sha256(d);
      final sig = key.sign(
        SignBytes.ota(kid: Kid.ota, target: EOtaTarget.p4, version: '1.2.3', size: d.length, sha256: h),
      );
      return OtaBeginReq(
        target: EOtaTarget.p4,
        ver: '1.2.3',
        size: d.length,
        sha256: hexEncode(h),
        sig: hexEncode(sig),
        kid: Kid.ota,
        off: off,
      );
    }

    final key = P256KeyPair.generate();

    (FakeClip, Future<ClipClient> Function()) make(FakeAsync t) {
      final clip = FakeClip(kidKeys: {Kid.ota: key.publicKey});
      final b = clip.preBound();
      return (
        clip,
        () async {
          final c = ClipClient(clip.connect(ltk: b.ltk));
          await c.link.secure();
          await c.openSession(
            deviceId: b.rec.deviceId,
            bindId: b.rec.bindId,
            bindKey: b.rec.bindKey,
            appVer: '3.0.0',
            platform: EPlatform.ios,
          );
          return c;
        },
      );
    }

    for (final n in [1, 236, 65536, 200001]) {
      test('$n 字节：送到、验过、换上', () => inFake((t) async {
        final (clip, up) = make(t);
        final c = await up(), d = blob(n);
        final o = await c.request(pack(d, key));
        final seen = <int>[];
        await putFile(c, xfer: o.xfer, off: o.off, data: d, onProgress: (x, _) => seen.add(x));
        expect(seen.last, n);
        final ready = c.pushes.firstWhere((p) => p is PushOtaEvt);
        final done = c.pushes.firstWhere((p) => p is PushOpDone);
        final end = await c.request(const OtaEndReq(target: EOtaTarget.p4));
        expect((await ready as PushOtaEvt).st, EOtaSt.ready);
        expect((await done as PushOpDone).opId, end.opId);
        expect(clip.otaReady[EOtaTarget.p4], d);
        await c.request(const OtaApplyReq());
        await c.closed;
        expect(clip.fw, '1.2.3');
      }));
    }

    test('签名不对、电量低、正在录音，一开始就拒绝', () => inFake((t) async {
      final (clip, up) = make(t);
      final c = await up(), d = blob(100);
      await expectLater(c.request(pack(d, P256KeyPair.generate())), clipError(ClipErrKind.refused, ClipErr.badSig));
      clip.batt = 20;
      await expectLater(c.request(pack(d, key)), clipError(ClipErrKind.refused, ClipErr.lowBatt));
      clip
        ..extPower = true
        ..startRec();
      await expectLater(c.request(pack(d, key)), clipError(ClipErrKind.refused, ClipErr.recording));
    }));

    test('没确认的不超过一个窗口', () => inFake((t) async {
      final (clip, up) = make(t);
      final c = await up(), d = blob(300000);
      var sent = 0, acked = 0, most = 0;
      clip.onRx = (chan, f) {
        if (chan == Chan.bulkRx) most = max(most, (sent += f.length - kFrameHead) - acked);
        return [f];
      };
      // 背夹写闪存慢，确认来得晚
      clip.onTx = (chan, f) {
        if (!String.fromCharCodes(f).contains('xfer_ack')) return [f];
        Timer(const Duration(milliseconds: 200), () => clip.inject(chan, f));
        return const [];
      };
      final o = await c.request(pack(d, key));
      await putFile(c, xfer: o.xfer, off: o.off, data: d, onProgress: (x, _) => acked = x);
      expect([sent, most], [d.length, inInclusiveRange(Lim.xferWindow ~/ 2, Lim.xferWindow)]);
    }));

    test('断线后从背夹说的位置接着送', () => inFake((t) async {
      final (clip, up) = make(t);
      final d = blob(300000);
      var c = await up();
      var o = await c.request(pack(d, key));
      await expectLater(
        putFile(c, xfer: o.xfer, off: o.off, data: d, onProgress: (x, _) => x > 150000 ? clip.cut() : null),
        clipError(ClipErrKind.closed),
      );
      c = await up();
      o = await c.request(pack(d, key));
      expect(o.off, greaterThan(150000));
      await putFile(c, xfer: o.xfer, off: o.off, data: d);
      await c.request(const OtaEndReq(target: EOtaTarget.p4));
      expect(clip.otaReady[EOtaTarget.p4], d);
    }));

    test('路上丢了一块：报失败，重新 ota_begin 就接上', () => inFake((t) async {
      final (clip, up) = make(t);
      final c = await up(), d = blob(100000);
      clip.onRx = dropFirst(Chan.bulkRx, test: (f) => f[4] | f[5] << 8 | f[6] << 16 > 40000);
      var o = await c.request(pack(d, key));
      await expectLater(
        putFile(c, xfer: o.xfer, off: o.off, data: d),
        clipError(ClipErrKind.transfer, ClipErr.io),
      );
      o = await c.request(pack(d, key));
      expect(o.off, inInclusiveRange(40000, 41000));
      await putFile(c, xfer: o.xfer, off: o.off, data: d);
      await c.request(const OtaEndReq(target: EOtaTarget.p4));
      expect(clip.otaReady[EOtaTarget.p4], d);
    }));

    test('送过去的变了样：确认时就发现；退回指定位置重送', () => inFake((t) async {
      final (clip, up) = make(t);
      final c = await up(), d = blob(100000);
      var n = 0;
      clip.onRx = (chan, f) => [chan == Chan.bulkRx && ++n == 5 ? mangle(f, 50) : f];
      var o = await c.request(pack(d, key));
      await expectLater(
        putFile(c, xfer: o.xfer, off: o.off, data: d),
        clipError(ClipErrKind.transfer, ClipErr.badHash),
      );
      o = await c.request(pack(d, key, off: 0));
      expect(o.off, 0);
      await putFile(c, xfer: o.xfer, off: o.off, data: d);
      await c.request(const OtaEndReq(target: EOtaTarget.p4));
      expect(clip.otaReady[EOtaTarget.p4], d);
    }));

    test('等不到确认；中途取消', () => inFake((t) async {
      final (clip, up) = make(t);
      final c = await up(), d = blob(200000);
      clip.onTx = (chan, f) => [if (chan != Chan.ctlTx || !String.fromCharCodes(f).contains('xfer_ack')) f];
      var o = await c.request(pack(d, key));
      final at = t.elapsed;
      await expectLater(
        putFile(c, xfer: o.xfer, off: o.off, data: d),
        clipError(ClipErrKind.transfer, ClipErr.timeout),
      );
      expect((t.elapsed - at).inSeconds, 20);

      clip.onTx = null;
      o = await c.request(pack(d, key, off: 0));
      final stop = Completer<void>();
      await expectLater(
        putFile(
          c,
          xfer: o.xfer,
          off: o.off,
          data: d,
          cancel: stop.future,
          onProgress: (_, _) => stop.isCompleted ? null : stop.complete(),
        ),
        clipError(ClipErrKind.transfer, ClipErr.cancelled),
      );
      await Future<void>.delayed(const Duration(seconds: 1));
      expect(clip.calls.last.op, 'xfer_abort');
    }));

    test('整包校验不过', () => inFake((t) async {
      final (clip, up) = make(t);
      final c = await up(), d = blob(1000);
      final o = await c.request(pack(blob(1000, 9), key));
      await putFile(c, xfer: o.xfer, off: o.off, data: d);
      final done = c.pushes.firstWhere((p) => p is PushOpDone);
      await c.request(const OtaEndReq(target: EOtaTarget.p4));
      final e = await done as PushOpDone;
      expect((e.ok, e.err), (false, ClipErr.badHash));
      await expectLater(c.request(const OtaApplyReq()), clipError(ClipErrKind.refused, ClipErr.notFound));
    }));
  });

  group('在背夹上放音', () {
    List<Uint8List> talk(int n) => [for (var i = 0; i < n; i++) FakeClip.fakeOpus(60 + i % 100)];

    Future<(Rig, ClipPlayer)> up(FakeAsync t) async {
      final r = Rig(t);
      return (r, ClipPlayer(await r.up()));
    }

    test('一包不少、顺序对；最多比实时早 1.5 秒；放完才返回', () => inFake((t) async {
      final (r, p) = await up(t);
      final voice = talk(200), at = t.elapsed;
      final e = await p.play(Stream.fromIterable(voice), kind: EPlayKind.reply, text: '好的，三点开会');
      final got = r.clip.plays.single;
      expect(got.packets, voice);
      expect((got.text, got.lost, e.st, e.lost), ('好的，三点开会', 0, EPlaySt.done, 0));
      expect(got.maxAheadMs, inInclusiveRange(1000, 1600));
      expect((t.elapsed - at).inMilliseconds, closeTo(12000, 100));
    }));

    test('边合成边给：开头慢、中间断顿，都不会一下子灌过去', () => inFake((t) async {
      final (r, p) = await up(t);
      Stream<Uint8List> slow() async* {
        for (final (i, x) in talk(150).indexed) {
          if (i == 0) await Future<void>.delayed(const Duration(seconds: 2));
          if (i == 50) await Future<void>.delayed(const Duration(seconds: 8));
          yield x;
        }
      }

      final e = await p.play(slow(), kind: EPlayKind.reply);
      expect((e.st, r.clip.plays.single.packets.length), (EPlaySt.done, 150));
      expect(r.clip.plays.single.maxAheadMs, lessThanOrEqualTo(1600));
    }));

    test('放新的会先停旧的；停掉以后不再往下送', () => inFake((t) async {
      final (r, p) = await up(t);
      final a = p.play(Stream.fromIterable(talk(500)), kind: EPlayKind.reply);
      await Future<void>.delayed(const Duration(seconds: 3));
      final b = p.play(Stream.fromIterable(talk(10)), kind: EPlayKind.tone);
      expect((await a).st, EPlaySt.stopped);
      expect((await b).st, EPlaySt.done);
      final [x, y] = r.clip.plays;
      expect((x.end, y.end, y.packets.length, x.id == y.id), (EPlaySt.stopped, EPlaySt.done, 10, false));
      final n = x.packets.length;
      expect(n, lessThan(100));
      await Future<void>.delayed(const Duration(seconds: 5));
      expect(x.packets.length, n);
      await p.stop();
      expect(r.clip.calls.where((c) => c.op == 'play_stop'), hasLength(1));
    }));

    test('背夹正在录音就不放；声音来源出错会让背夹停下', () => inFake((t) async {
      final (r, p) = await up(t);
      r.clip.startRec();
      await expectLater(
        p.play(Stream.fromIterable(talk(3)), kind: EPlayKind.reply),
        clipError(ClipErrKind.refused, ClipErr.recording),
      );
      r.clip.stopRec();
      Stream<Uint8List> broken() async* {
        yield* Stream.fromIterable(talk(5));
        throw StateError('合成断了');
      }

      await expectLater(p.play(broken(), kind: EPlayKind.reply), throwsStateError);
      await Future<void>.delayed(const Duration(seconds: 1));
      expect(r.clip.plays.single.end, EPlaySt.stopped);
    }));

    test('放到一半断线', () => inFake((t) async {
      final (r, p) = await up(t);
      final a = p.play(Stream.fromIterable(talk(500)), kind: EPlayKind.reply);
      final w = expectLater(a, clipError(ClipErrKind.closed));
      await Future<void>.delayed(const Duration(seconds: 2));
      r.clip.cut();
      await w;
    }));

    test('路上丢了几包，背夹报得出来', () => inFake((t) async {
      final (r, p) = await up(t);
      var n = 0;
      r.clip.onRx = (chan, f) => [if (chan != Chan.bulkRx || ++n % 10 != 0) f];
      final e = await p.play(Stream.fromIterable(talk(99)), kind: EPlayKind.reply);
      expect((e.st, e.lost), (EPlaySt.done, 9));
    }));
  });
}

/// 传文件（走蓝牙的部分）：接着传、排队、取消、核对。局域网在 lan_test.dart。
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/link/consts.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;
import 'package:test/test.dart';

import 'rig.dart';

Uint8List noise(int n, [int seed = 3]) {
  final r = Random(seed);
  return Uint8List.fromList([for (var i = 0; i < n; i++) r.nextInt(256)]);
}

/// 打开过哪些文件、从哪开始：「log/a/x@0」。
List<String> opens(Rig r) => [
  for (final c in r.clip.calls)
    if (c.op == 'file_open') '${c.req['id']}@${c.req['off'] ?? 0}',
];

void main() {
  // 局域网要真套接字，假时钟里开不了；关掉它，全走蓝牙
  Future<Rig> ready(FakeAsync t) async {
    final r = Rig(t);
    r.clip.caps.remove('lan');
    await r.bound();
    r.clip.calls.clear();
    return r;
  }

  test('取一个：内容一样，进度只增不减', () {
    inFake((t) async {
      final r = await ready(t);
      final b = r.clip.files['log/a/x'] = noise(150000);
      final seen = <int>[];
      final got = await r.phone.link.fetch(
        EXferSrc.log,
        'a',
        'x',
        onProgress: (d, n) {
          expect(n, b.length);
          seen.add(d);
        },
      );
      expect(got, b);
      expect(seen, [...seen]..sort());
      expect(seen.last, b.length);
      for (final s in [TraceName.xferOpen, TraceName.xferFirst, TraceName.xferLast, TraceName.xferCrc]) {
        expect(r.phone.traced(s).map((x) => x.ok), [true], reason: s);
      }
      // 空文件也算一个
      r.clip.files['log/e/x'] = Uint8List(0);
      expect(await r.phone.link.fetch(EXferSrc.log, 'e', 'x'), isEmpty);
    });
  });

  test('传到一半断线：连上从断点接着，不从头来', () {
    inFake((t) async {
      final r = await ready(t);
      final b = r.clip.files['rec/a/x'] = noise(200000);
      var sent = 0;
      r.clip.onTx = (c, f) {
        if (c == Chan.bulkTx && (sent += f.length) > 90000) {
          sent = -1 << 40;
          scheduleMicrotask(() => r.clip.cut('lost:8'));
        }
        return [f];
      };
      expect(await r.phone.link.fetch(EXferSrc.rec, 'a', 'x'), b);
      expect(opens(r), hasLength(2));
      expect(int.parse(opens(r).last.split('@').last), greaterThan(60000));
      expect(r.phone.traced(TraceName.xferHalf).single.b, greaterThan(60));
      expect(r.phone.traced(TraceName.xferLast).single.c, 1);
    });
  });

  test('断了不回来：等一会儿，说清楚；一直断一直接，次数有限', () {
    inFake((t) async {
      final r = await ready(t);
      r.clip.files['rec/a/x'] = noise(200000);
      r.clip.onTx = (c, f) {
        if (c == Chan.bulkTx) scheduleMicrotask(r.goAway);
        return [f];
      };
      final t0 = t.elapsed;
      await expectLater(
        r.phone.link.fetch(EXferSrc.rec, 'a', 'x'),
        throwsA(brainError(ClipError.linkLost, fix: Fix.connect)),
      );
      expect(t.elapsed - t0, greaterThanOrEqualTo(kResumeWait));

      r.clip.onTx = null;
      r.come();
      await r.phone.until(ClipPhase.ready);
      r.clip.calls.clear();
      r.clip.onTx = (c, f) {
        if (c == Chan.bulkTx) scheduleMicrotask(() => r.clip.cut('lost:8'));
        return [f];
      };
      await expectLater(r.phone.link.fetch(EXferSrc.rec, 'a', 'x'), throwsA(brainError(ClipError.linkLost)));
      expect(opens(r), hasLength(kResumeMax + 1));
    });
  });

  test('丢块、内容坏了：自己补，最后核对得上', () {
    inFake((t) async {
      final r = await ready(t);
      final b = r.clip.files['rec/a/x'] = noise(120000);
      var n = 0;
      r.clip.onTx = (c, f) {
        if (c != Chan.bulkTx) return [f];
        n++;
        if (n == 50) return const [];
        if (n == 300) return [Uint8List.fromList(f)..[f.length - 1] ^= 1];
        return [f];
      };
      expect(await r.phone.link.fetch(EXferSrc.rec, 'a', 'x'), b);
    });
  });

  test('没有这个文件、大得不正常、怎么传都对不上：说清楚', () {
    inFake((t) async {
      final r = await ready(t);
      final l = r.phone.link;
      await expectLater(l.fetch(EXferSrc.log, 'no', 'x'), throwsA(brainError(ClipErr.notFound)));

      r.clip.files['rec/a/x'] = noise(50000);
      r.clip.onTx = (c, f) => [c == Chan.bulkTx ? (Uint8List.fromList(f)..[f.length - 1] ^= 1) : f];
      await expectLater(
        l.fetch(EXferSrc.rec, 'a', 'x'),
        throwsA(brainError(ClipErr.badHash, fix: Fix.retry)),
      );
      r.clip.onTx = null;

      r.clip.on['file_open'] = (_) {
        Timer(ms, () => r.clip.inject(Chan.bulkTx, fileFrame(9, 0, noise(100))));
        return {'xfer': 9, 'size': kFetchMax + 1, 'crc32': 1};
      };
      await expectLater(l.fetch(EXferSrc.rec, 'a', 'x'), throwsA(brainError(ClipErr.tooBig)));
    });
  });

  test('最多同时两个；用户点的排在自动拿的前面', () {
    inFake((t) async {
      final r = await ready(t);
      for (final id in ['a1', 'a2', 'a3', 'a4', 'u1', 'u2']) {
        r.clip.files['rec/$id/x'] = noise(40000);
      }
      // 这两个打开了却一直不来内容，占着位子
      r.clip.on['file_open'] = (req) => {'xfer': req['id'] == 'a1' ? 101 : 102, 'size': 10, 'crc32': 1};
      final l = r.phone.link;
      final a1 = CancelToken(), a2 = CancelToken();
      final done = [
        expectLater(
          l.fetch(EXferSrc.rec, 'a1', 'x', auto: true, cancel: a1),
          throwsA(brainError(ClipErr.cancelled)),
        ),
        expectLater(
          l.fetch(EXferSrc.rec, 'a2', 'x', auto: true, cancel: a2),
          throwsA(brainError(ClipErr.cancelled)),
        ),
      ];
      await pass(ms * 100);
      final rest = [
        l.fetch(EXferSrc.rec, 'a3', 'x', auto: true),
        l.fetch(EXferSrc.rec, 'a4', 'x', auto: true),
        l.fetch(EXferSrc.rec, 'u1', 'x'),
        l.fetch(EXferSrc.rec, 'u2', 'x'),
      ];
      await pass(sec);
      expect(opens(r), ['a1@0', 'a2@0'], reason: '满了两个，后面的等着');
      r.clip.on.clear();
      a1.cancel();
      await Future.wait(rest);
      expect(opens(r).skip(2), ['u1@0', 'u2@0', 'a3@0', 'a4@0']);
      a2.cancel();
      await Future.wait(done);
    });
  });

  test('背夹说忙：等一会儿再试；一直忙就说清楚', () {
    inFake((t) async {
      final r = await ready(t);
      final b = r.clip.files['rec/a/x'] = noise(1000);
      var busy = 2;
      r.clip.on['file_open'] = (_) {
        if (--busy == 0) r.clip.on.clear();
        throw const FakeErr(ClipErr.busy);
      };
      expect(await r.phone.link.fetch(EXferSrc.rec, 'a', 'x'), b);
      r.clip.on['file_open'] = (_) => throw const FakeErr(ClipErr.busy);
      await expectLater(
        r.phone.link.fetch(EXferSrc.rec, 'a', 'x'),
        throwsA(brainError(ClipErr.busy, fix: Fix.retry)),
      );
    });
  });

  test('取消：排着队的马上走，传着的停下并告诉背夹', () {
    inFake((t) async {
      final r = await ready(t);
      r.clip.files['rec/a/x'] = noise(100000);
      final l = r.phone.link;
      final c = CancelToken();
      final w = expectLater(
        l.fetch(EXferSrc.rec, 'a', 'x', cancel: c, onProgress: (d, _) => d > 30000 ? c.cancel() : null),
        throwsA(brainError(ClipErr.cancelled)),
      );
      await w;
      await pass(sec);
      expect(r.clip.calls.map((x) => x.op), contains('xfer_abort'));
      expect(r.clip.transfersOpen, 0);
      await expectLater(l.fetch(EXferSrc.rec, 'a', 'x', cancel: c), throwsA(brainError(ClipErr.cancelled)));
    });
  });

  test('没连着：直接说；正传着时解绑：停下', () {
    inFake((t) async {
      final r = await ready(t);
      r.clip.files['rec/a/x'] = noise(100000);
      final l = r.phone.link;
      r.clip.onTx = (c, f) => c == Chan.bulkTx ? const [] : [f];
      final w = expectLater(l.fetch(EXferSrc.rec, 'a', 'x'), throwsA(brainError(ClipErr.cancelled)));
      await pass(sec);
      expect((await l.unbind().toList()).last.stage, UnbindStage.done);
      await w;
      await expectLater(l.fetch(EXferSrc.rec, 'a', 'x'), throwsA(same(BrainError.noClip)));
    });
  });

  group('往背夹送', () {
    OtaBeginReq begin(Uint8List b, {int? off}) => OtaBeginReq(
      target: EOtaTarget.p4,
      ver: '0.2.0',
      size: b.length,
      sha256: hexEncode(sha256(b)),
      kid: 3,
      sig: '0' * 128,
      off: off,
    );

    test('送完整；断了从背夹说的地方接着', () {
      inFake((t) async {
        final r = await ready(t);
        final l = r.phone.link;
        final b = noise(160000);
        var got = 0;
        r.clip.onRx = (c, f) {
          if (c == Chan.bulkRx && (got += f.length) > 100000) {
            got = -1 << 40;
            scheduleMicrotask(() => r.clip.cut('lost:8'));
          }
          return [f];
        };
        final o = await l.call(begin(b));
        final seen = <int>[];
        await expectLater(
          l.sendFile(o.xfer, o.off, b, onProgress: seen.add),
          throwsA(brainError(ClipError.linkLost, maybeDone: true)),
        );
        expect(seen, isNotEmpty);
        await r.phone.until(ClipPhase.ready);
        final o2 = await l.call(begin(b));
        expect(o2.off, greaterThan(30000));
        await l.sendFile(o2.xfer, o2.off, b);
        final e = await l.call(const OtaEndReq(target: EOtaTarget.p4));
        await l.opDone(e.opId);
        expect(r.clip.otaReady[EOtaTarget.p4], b);
      });
    });

    test('取消、没连着', () {
      inFake((t) async {
        final r = await ready(t);
        final l = r.phone.link;
        final b = noise(160000);
        final o = await l.call(begin(b));
        final c = CancelToken();
        await expectLater(
          l.sendFile(o.xfer, o.off, b, cancel: c, onProgress: (d) => d > 40000 ? c.cancel() : null),
          throwsA(brainError(ClipErr.cancelled)),
        );
        r.goAway();
        await pass(ms * 100);
        await expectLater(l.sendFile(o.xfer, 0, b), throwsA(same(BrainError.noClip)));
      });
    });

    test('两边版本对不上时，升级包照样送得过去', () {
      inFake((t) async {
        final r = await ready(t);
        final l = r.phone.link;
        speakProto(r.clip, 0, deny: true);
        r.clip.cut('lost:8');
        await r.phone.until(ClipPhase.tooOld);
        final b = noise(90000);
        final o = await l.call(begin(b));
        final seen = <int>[];
        await l.sendFile(o.xfer, o.off, b, onProgress: seen.add);
        expect(seen.last, b.length);
        await expectLater(l.fetch(EXferSrc.rec, 'a', 'x'), throwsA(same(BrainError.noClip)));
      });
    });

    test('升级重启：界面说「正在重启」，回来是新版本', () {
      inFake((t) async {
        final r = await ready(t);
        final l = r.phone.link;
        final b = noise(1000);
        final o = await l.call(begin(b));
        await l.sendFile(o.xfer, o.off, b);
        await l.opDone((await l.call(const OtaEndReq(target: EOtaTarget.p4))).opId);
        await l.call(const OtaApplyReq());
        r.air.clear();
        await r.phone.until(ClipPhase.away);
        expect(r.phone.view.title, '正在重启');
        r.come();
        await r.phone.until(ClipPhase.ready);
        await pass(sec);
        expect(l.state!.fw.p4, '0.2.0');
      });
    });
  });
}

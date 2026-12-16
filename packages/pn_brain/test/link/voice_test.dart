/// 收背夹来的说话声，往背夹放声音。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/link/consts.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;
import 'package:test/test.dart';

import 'rig.dart';

List<Uint8List> words(int n) => [for (var i = 0; i < n; i++) FakeClip.fakeOpus(40 + i)];

void main() {
  group('听', () {
    /// 背夹一说话就去听，收成一份一份。
    Future<(Rig, List<Future<(List<Uint8List>, int)>>)> listening(FakeAsync t) async {
      final r = Rig(t);
      final heard = <Future<(List<Uint8List>, int)>>[];
      await r.bound(
        setup: (l) => l.on<PushAiBegin>((p) async {
          final h = l.hear(p.stream);
          heard.add(h.packets.toList().then((l) => (l, h.lost())));
          heard.last.ignore();
        }),
      );
      return (r, heard);
    }

    test('一个不少，正常结束；连着说几句互不串', () {
      inFake((t) async {
        final (r, heard) = await listening(t);
        for (final n in [1, 20, 7]) {
          await r.clip.speak(words(n));
        }
        await pass(sec);
        expect(heard, hasLength(3));
        for (final (i, n) in [1, 20, 7].indexed) {
          final (got, lost) = await heard[i];
          expect(got, words(n));
          expect(lost, 0);
        }
      });
    });

    test('半路丢的、结尾丢的，都补空包，总数不变', () {
      inFake((t) async {
        final (r, heard) = await listening(t);
        await r.clip.speak(words(20), lose: {3, 4, 18, 19});
        await pass(sec);
        final (got, lost) = await heard.single;
        expect(got, hasLength(20));
        expect(
          [
            for (final (i, p) in got.indexed)
              if (p.isEmpty) i,
          ],
          [3, 4, 18, 19],
        );
        expect(lost, 4);
        expect(got[5], words(20)[5]);
      });
    });

    test('一直没说完：到时候就算没听清，不拿半句话去办', () {
      inFake((t) async {
        final (r, heard) = await listening(t);
        r.clip.onTx = (c, f) =>
            c == Chan.ctlTx && utf8.decode(f, allowMalformed: true).contains('ai_end') ? const [] : [f];
        unawaited(r.clip.speak(words(5)));
        await pass(kVoiceIdle + sec);
        await expectLater(heard.single, throwsA(brainError(ClipErr.timeout, fix: Fix.retry)));
      });
    });

    test('说到一半断了', () {
      inFake((t) async {
        final (r, heard) = await listening(t);
        r.clip.onTx = (c, f) =>
            c == Chan.ctlTx && utf8.decode(f, allowMalformed: true).contains('ai_end') ? const [] : [f];
        unawaited(r.clip.speak(words(5)));
        await pass(sec);
        r.goAway();
        await expectLater(heard.single, throwsA(brainError(ClipError.linkLost, fix: Fix.connect)));
      });
    });

    test('没有的流、听第二遍、没连着：直接说没收到', () {
      inFake((t) async {
        final (r, heard) = await listening(t);
        await r.clip.speak(words(3));
        await heard.single;
        final l = r.phone.link;
        await expectLater(l.hear(1).packets.toList(), throwsA(brainError(ClipErr.notFound, fix: Fix.retry)));
        await expectLater(l.hear(200).packets.toList(), throwsA(brainError(ClipErr.notFound)));
        r.goAway();
        await pass(ms * 100);
        await expectLater(l.hear(1).packets.toList(), throwsA(brainError(ClipErr.notFound)));
      });
    });

    test('处理得慢也不丢开头的声音', () {
      inFake((t) async {
        final r = Rig(t);
        final got = <Uint8List>[];
        await r.bound(
          setup: (l) => l.on<PushAiBegin>((p) async {
            await pass(sec);
            got.addAll(await l.hear(p.stream).packets.toList());
          }),
        );
        await r.clip.speak(words(12));
        await pass(sec * 2);
        expect(got, words(12));
      });
    });
  });

  group('放', () {
    test('放完才返回；文字截到协议长度', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        final t0 = t.elapsed;
        await p.link.play(EPlayKind.reply, Stream.fromIterable(words(50)), text: '好' * 200);
        expect(t.elapsed - t0, greaterThanOrEqualTo(const Duration(milliseconds: 3000)), reason: '50 包是 3 秒');
        final f = r.clip.plays.single;
        expect(f.packets, words(50));
        expect(f.lost, 0);
        expect(f.end, EPlaySt.done);
        expect(utf8.encode(f.text!).length, lessThanOrEqualTo(240));
        expect(f.maxAheadMs, lessThan(2000), reason: '不会一口气塞满背夹的缓冲');
        expect(p.traced(TraceName.sayBegin).single.ok, isTrue);
      });
    });

    test('放到一半取消：背夹停下，抛已取消；放完以后再取消没有影响', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        final c = CancelToken();
        final done = expectLater(
          p.link.play(EPlayKind.reply, Stream.fromIterable(words(200)), cancel: c),
          throwsA(brainError(ClipErr.cancelled)),
        );
        await pass(sec * 2);
        c.cancel();
        await done;
        await pass(ms * 50);
        expect(r.clip.plays.single.end, EPlaySt.stopped);

        final c2 = CancelToken();
        await p.link.play(EPlayKind.tone, Stream.fromIterable(words(3)), cancel: c2);
        // 后来别人放的那一段，不受前一段的取消影响
        final next = p.link.play(EPlayKind.reply, Stream.fromIterable(words(50)));
        await pass(sec);
        c2.cancel();
        await next;
        expect(r.clip.plays.last.end, EPlaySt.done);
        expect(r.clip.plays.last.packets, hasLength(50));
        r.clip.calls.clear();
        // 还没开始就取消了的，不去打扰背夹
        await expectLater(
          p.link.play(EPlayKind.reply, Stream.fromIterable(words(3)), cancel: c2),
          throwsA(brainError(ClipErr.cancelled)),
        );
        expect(r.clip.calls, isEmpty);
      });
    });

    test('放新的，旧的停下', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        final a = expectLater(
          p.link.play(EPlayKind.reply, Stream.fromIterable(words(200))),
          throwsA(brainError(ClipErr.cancelled)),
        );
        await pass(sec);
        await p.link.play(EPlayKind.reply, Stream.fromIterable(words(5)));
        await a;
        expect(r.clip.plays.map((x) => x.end), [EPlaySt.stopped, EPlaySt.done]);
      });
    });

    test('断线、背夹正在录音、喇叭坏、没连着：各说各的', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        final a = expectLater(
          p.link.play(EPlayKind.reply, Stream.fromIterable(words(200))),
          throwsA(brainError(ClipError.linkLost, fix: Fix.connect)),
        );
        await pass(sec);
        r.clip.cut('lost:8');
        await a;
        await p.until(ClipPhase.ready);

        r.clip.startRec();
        await expectLater(
          p.link.play(EPlayKind.reply, Stream.fromIterable(words(2))),
          throwsA(brainError(ClipErr.recording)),
        );
        expect(p.traced(TraceName.sayBegin).last.s, ClipErr.recording);
        r.clip.stopRec(seconds: 1);

        r.clip.on['play_begin'] = (req) {
          Timer(
            ms * 100,
            () => r.clip.push(PushPlayEvt(playId: req['play_id'] as int, st: EPlaySt.failed)).ignore(),
          );
          return null;
        };
        await expectLater(
          p.link.play(EPlayKind.reply, Stream.fromIterable(words(50))),
          throwsA(brainError(ClipErr.io, fix: Fix.retry)),
        );

        r.goAway();
        await pass(ms * 100);
        await expectLater(
          p.link.play(EPlayKind.reply, Stream.fromIterable(words(2))),
          throwsA(same(BrainError.noClip)),
        );
      });
    });

    test('声音的来源自己出错：原样抛给调用的人，背夹停下', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        Stream<Uint8List> bad() async* {
          yield* Stream.fromIterable(words(3));
          throw const BrainError('合成断了。', code: 'tts');
        }

        await expectLater(p.link.play(EPlayKind.reply, bad()), throwsA(brainError('tts')));
        await pass(sec);
        expect(r.clip.plays.single.end, EPlaySt.stopped);
      });
    });
  });
}

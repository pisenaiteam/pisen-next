/// 在手机上听原声：接着放、拖动、跳到某句、边取边放、被打断。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 照手机真实的样子放：开始放就返回，每 200 毫秒报一次放到哪，最后报一次总长。
class Speaker {
  Speaker(this.r) {
    r.w.host.playFor = Duration.zero;
    Timer.periodic(const Duration(milliseconds: 200), (_) => _tick());
  }
  final Rig r;
  int _n = 0, _stops = 0;
  DateTime? _since;
  Duration _all = Duration.zero;

  /// 被电话、别的 App 打断：没声音了，也不再报。
  bool muted = false;

  List<Uint8List> get played => r.w.host.played;
  Duration len(int i) => demuxOggOpus(played[i]).duration;
  Uint8List first(int i) => demuxOggOpus(played[i]).packets.first;

  void _tick() {
    if (played.length > _n) {
      _n = played.length;
      _all = len(_n - 1);
      _since = r.w.now();
      _stops = r.w.host.stops;
    }
    final t = _since;
    if (t == null || muted || r.w.host.stops != _stops) return;
    final at = r.w.now().difference(t);
    r.w.host.posC.add(at < _all ? at : _all);
    if (at >= _all) _since = null;
  }
}

void main() {
  /// [segs] 段整理好、声音在手机上。
  (Rig, Speaker) ready(FakeAsync t, {int segs = 3, void Function(Rig r)? before}) {
    final r = Rig(t);
    r.clip.add(kId, segs: segs);
    before?.call(r);
    r
      ..up()
      ..wait(const Duration(seconds: 30));
    return (r, Speaker(r));
  }

  PlayView view(Rig r) => r.api.player.value!;

  go('几段接成一截放，位置跟着走；放完停在末尾，再点从头来', (t) {
    final (r, s) = ready(t);
    expect(r.api.player.value, isNull);
    r.run(() => r.api.play(kId));
    expect(s.len(0), const Duration(minutes: 3));
    expect(s.first(0), pkt(1, 0));
    r.wait(const Duration(seconds: 65));
    expect((view(r).id, view(r).playing, view(r).dur), (kId, true, const Duration(minutes: 3)));
    expect(view(r).pos.inSeconds, closeTo(65, 1));
    r.wait(const Duration(minutes: 2));
    expect((view(r).playing, view(r).pos), (false, const Duration(minutes: 3)));
    r.run(() => r.api.play(kId));
    expect(s.first(1), pkt(1, 0));
  });

  go('拖到任意位置、跳到某一句：从那个包开始，不从整段开头', (t) {
    final (r, s) = ready(t);
    r.run(() => r.api.play(kId, from: const Duration(milliseconds: 90300)));
    // 90.3 秒 = 第 2 段的第 505 个包。
    expect(s.first(0), pkt(2, 505));
    expect(s.len(0), const Duration(milliseconds: 180000 - 90300));
    r.wait(const Duration(seconds: 10));
    expect(view(r).pos.inSeconds, closeTo(100, 1));
    // 放着的时候往回拖：先停下再从新位置放；上一截迟到的位置不算数。
    final stops = r.w.host.stops;
    r.run(() => r.api.play(kId, from: r.detail().text.first.at));
    expect(r.w.host.stops, stops + 1);
    r.w.host.posC.add(const Duration(seconds: 80));
    r.wait(const Duration(milliseconds: 1));
    expect(view(r).pos.inSeconds, lessThan(2));
    expect(s.first(1), pkt(1, 0));
    // 乱给的位置当作从头。
    r.run(() => r.api.play(kId, from: const Duration(hours: -3)));
    expect(s.first(2), pkt(1, 0));
    r.run(() => r.api.play(kId, from: const Duration(hours: 3)));
    expect(s.first(3), pkt(1, 0));
  });

  go('暂停真的停了声音，再点接着放', (t) {
    final (r, s) = ready(t);
    r
      ..run(() => r.api.play(kId))
      ..wait(const Duration(seconds: 70));
    final stops = r.w.host.stops;
    r.run(r.api.pause);
    expect(r.w.host.stops, stops + 1);
    final at = view(r).pos;
    r.wait(const Duration(minutes: 5));
    expect((view(r).playing, view(r).pos), (false, at));
    r.run(() => r.api.play(kId));
    expect(s.first(1), pkt(2, (at.inMilliseconds - 60000) ~/ 60));
    r.wait(const Duration(seconds: 1));
    expect(view(r).playing, isTrue);
    r.run(r.api.pause);
    r.run(r.api.pause);
    expect(r.w.host.stops, stops + 2, reason: '已经停了就别再叫停');
  });

  go('长录音一截最多十分钟，一截放完自动接下一截，位置连着', (t) {
    final (r, s) = ready(t, segs: 25);
    r.run(() => r.api.play(kId));
    expect(s.len(0), const Duration(minutes: 10));
    r.wait(const Duration(minutes: 12));
    expect(s.played, hasLength(2));
    expect(s.first(1), pkt(11, 0));
    expect(view(r).playing, isTrue);
    expect(view(r).pos.inSeconds, closeTo(720, 2));
    r.wait(const Duration(minutes: 14));
    expect((s.played.length, view(r).playing, view(r).pos), (3, false, const Duration(minutes: 25)));
  });

  go('中间丢了一段：跳过去接着放，时间不乱', (t) {
    final (r, s) = ready(t, before: (r) => r.clip.files.remove('rec/$kId/seg_0002'));
    r.run(() => r.api.play(kId));
    expect(s.len(0), const Duration(minutes: 1));
    r.wait(const Duration(seconds: 70));
    expect(s.first(1), pkt(3, 0));
    expect(view(r).pos.inSeconds, closeTo(130, 2));
    r.run(() => r.api.play(kId, from: const Duration(seconds: 80)));
    expect(s.first(2), pkt(3, 0), reason: '拖到丢了的地方，从后面有声音的地方放');
  });

  go('声音还在背夹上：先取要听的那一段，取到就放；后面的边放边取', (t) {
    final r = Rig(t);
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    r.clip.add(kId, segs: 4);
    r.bus.onFetch = (src, id, file, on, cancel) async {
      await Future<void>.delayed(const Duration(seconds: 5));
      return r.clip.files['${src.wire}/$id/$file']!;
    };
    r
      ..up()
      ..wait();
    expect(r.fetched, isEmpty);
    final s = Speaker(r);
    unawaited(r.api.play(kId, from: const Duration(seconds: 125)));
    r.wait(const Duration(seconds: 1));
    expect((view(r).loading, view(r).playing), (true, false));
    expect(r.fetched, ['rec/$kId/seg_0003']);
    r.wait(const Duration(seconds: 6));
    expect((view(r).loading, view(r).playing), (false, true));
    expect(s.first(0), pkt(3, 83));
    r.wait(const Duration(minutes: 2));
    expect(r.fetched.toSet(), hasLength(4));
    expect(s.first(1), pkt(4, 0));
    expect(view(r).pos, const Duration(minutes: 4));
  });

  go('别的手机整理过的，也能点开听：先问有哪几段，再取、再放；不拿去转写', (t) {
    final r = Rig(t);
    r.clip.add(kId).state = ERecState.ready;
    r
      ..up()
      ..wait();
    expect(r.fetched, isEmpty);
    final s = Speaker(r);
    r.run(() => r.api.play(kId, from: const Duration(seconds: 90)));
    expect(s.first(0), pkt(2, 500));
    expect((view(r).playing, view(r).dur), (true, const Duration(minutes: 2)));
    r.wait(const Duration(minutes: 1));
    expect(r.ear.got, isEmpty);
    expect(r.row().status, '以前整理过，内容在背夹上');
  });

  go('等声音的时候在背夹上被删了：不留一个空的播放条', (t) {
    final r = Rig(t);
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    r.clip.add(kId);
    r
      ..up()
      ..wait();
    r.bus.onFetch = (_, _, _, _, _) => Completer<Uint8List>().future;
    unawaited(r.api.play(kId));
    r.wait(const Duration(seconds: 2));
    expect(view(r).loading, isTrue);
    r
      ..push(PushRecEvt(rec: r.clip[kId].item.copyWith(state: ERecState.trashed)))
      ..wait(const Duration(seconds: 2));
    expect(r.has(kId), isFalse);
    expect(r.api.player.value, isNull);
  });

  go('别的手机整理过的，点播放时正好在背夹上删了：不装作放完了，也不让人干等', (t) {
    for (final noted in [true, false]) {
      final r = Rig(t);
      r.clip.add(kId).state = ERecState.ready;
      r
        ..up()
        ..wait();
      // 手机上记过一条备注的，删了也还留在列表里。
      if (noted) r.run(() => r.m.port.note(kId, const Duration(seconds: 5), '回头确认报价'));
      r.clip.recs.remove(kId);
      if (noted) {
        expect(r.bad(() => r.api.play(kId)).text, '这条没有留下声音，只有文字。');
        expect((view(r).playing, view(r).loading), (false, false));
      } else {
        r.run(() => r.api.play(kId));
        expect(r.api.player.value, isNull);
        expect(r.has(kId), isFalse);
      }
      expect(r.w.host.played, isEmpty);
    }
  });

  go('声音在背夹上、背夹没连着：说清楚；一直传不过来也有个头', (t) {
    final r = Rig(t);
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    r.clip.add(kId);
    r
      ..up()
      ..wait();
    r.bus.down();
    final e = r.bad(() => r.api.play(kId));
    expect((e.code, e.fix), ('no_clip', Fix.connect));
    expect((view(r).playing, view(r).loading), (false, false));
    r.bus.onFetch = (_, _, _, _, _) => Completer<Uint8List>().future;
    r.up();
    expect(r.bad(() => r.api.play(kId)).code, ClipErr.timeout);
    expect(view(r).loading, isFalse);
  });

  go('被电话打断：几秒后显示停了，位置留着，再点接着放', (t) {
    final (r, s) = ready(t);
    r
      ..run(() => r.api.play(kId))
      ..wait(const Duration(seconds: 30));
    s.muted = true;
    r.wait(const Duration(seconds: 5));
    expect(view(r).playing, isFalse);
    expect(view(r).pos.inSeconds, closeTo(30, 1));
    s.muted = false;
    r
      ..run(() => r.api.play(kId))
      ..wait(const Duration(seconds: 2));
    expect(view(r).playing, isTrue);
    expect(view(r).pos.inSeconds, closeTo(32, 1));
  });

  go('放不出来：说一声，不装作在放', (t) {
    final r = Rig(t);
    r.clip.add(kId);
    r
      ..up()
      ..wait();
    r.w.host.playFor = const Duration(hours: 1);
    final e = r.bad(() => r.api.play(kId));
    expect((e.code, e.fix), ('audio', Fix.retry));
    expect(view(r).playing, isFalse);
  });

  go('换一条放、删掉正在放的：旧的停下', (t) {
    final (r, s) = ready(t, before: (r) => r.clip.add('r261125-0900-00a1', start: DateTime(2026, 11, 25, 9)));
    r
      ..run(() => r.api.play(kId))
      ..wait(const Duration(seconds: 5));
    final stops = r.w.host.stops;
    r
      ..run(() => r.api.play('r261125-0900-00a1'))
      ..wait(const Duration(seconds: 2));
    expect((view(r).id, r.w.host.stops), ('r261125-0900-00a1', stops + 1));
    expect(view(r).pos.inSeconds, closeTo(2, 1), reason: '换了一条从头放，不接上一条的位置');
    r.run(() => r.api.remove('r261125-0900-00a1'));
    expect(r.api.player.value, isNull);
    expect(r.w.host.stops, stops + 2);
    expect(s.played, hasLength(2));
  });

  go('没有声音可听：到期清掉的、本来就没留的，各有各的说法', (t) {
    final (r, _) = ready(t);
    r.run(
      () => r.m.port.save(
        const RecItem(
          id: 'p261126-1300-0001',
          kind: ERecKind.chat,
          title: '问天气',
          start: 1795669200,
          clock: true,
          durMs: 0,
          state: ERecState.ready,
        ),
        body: '今天晴',
      ),
    );
    final e = r.bad(() => r.api.play('p261126-1300-0001'));
    expect((e.code, e.text), ('no_audio', '这条没有留下声音，只有文字。'));
    expect(r.bad(() => r.api.play('r000000-0000-0000')).code, 'gone');
  });
}

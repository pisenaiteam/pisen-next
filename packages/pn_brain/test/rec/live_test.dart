/// 正在录：开始、停止、标记、音量、还能录多久；录音时的实时字幕。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 能边说边出字的识别：记下喂进来多少包，由测试决定出什么字。
class Words implements SttStream {
  Words(this.hotwords);
  final List<String> hotwords;
  final _c = StreamController<SttPartial>();
  int packets = 0;
  bool cancelled = false;
  @override
  void add(Uint8List opusPacket) => packets++;
  @override
  Stream<SttPartial> get results => _c.stream;
  @override
  Future<void> finish() async {}
  @override
  Future<void> cancel() async => cancelled = true;
  void say(String all) => _c.add(SttPartial(all));
  void fail(ServiceErr kind) {
    _c.addError(no(kind));
    unawaited(_c.close());
  }
}

void main() {
  const gid = 'r261126-1400-0001';

  /// 连上，正在录 [gid]，有人在看录音页。
  (Rig, List<LiveRec?>) onAir(FakeAsync t, {bool watch = true}) {
    final r = Rig(t)..up();
    final seen = <LiveRec?>[];
    if (watch) r.api.live.changes.listen(seen.add);
    final c = r.clip.recs[gid] = OnClip(gid, title: '', start: 1795672800)..state = ERecState.recording;
    r.push(PushRecEvt(rec: c.item));
    return (r, seen);
  }

  go('从手机开始录：带上日程的名字和编号，马上就知道在录哪一场；再点一次不行', (t) {
    final r = Rig(t)..up();
    r.w.agenda.events.value = [
      DayEvent(
        'ev-1',
        CalEvent(
          id: 'raw-1',
          source: 'dingtalk',
          title: '产品周会',
          start: DateTime(2026, 11, 26, 14),
          end: DateTime(2026, 11, 26, 15),
        ),
      ),
    ];
    r.run(r.api.start);
    final q = r.bus.sent<RecCtlReq>().single;
    expect((q.do_, q.title, q.eventId), (ERecDo.start, '产品周会', 'ev-1'));
    expect((r.m.port.live!.id, r.m.port.live!.title), (gid, '产品周会'));
    expect(r.row(gid).stage, RecStage.recording);
    expect(r.bad(r.api.start).code, ClipErr.busy);
    // 推送后到，还是同一条。
    r.push(
      PushRecEvt(rec: (OnClip(gid, title: '产品周会', start: 1795672800)..state = ERecState.recording).item),
    );
    expect(r.api.rows.value, hasLength(1));
    expect(r.run(() => r.m.port.start(title: '换一场').then((_) => 0, onError: (_) => 1)), 1);
  });

  go('录不了：没连上、盘借给电脑、没盘、满了，各说各的下一步', (t) {
    final r = Rig(t);
    expect(r.bad(r.api.start).code, 'no_clip');
    final st = fakeState();
    r.up(st.copyWith(fs: st.fs.copyWith(st: EFsState.usb)));
    r.bus.on_<RecCtlReq>((_) => throw clipNo(ClipErr.busy));
    final usb = r.bad(r.api.start);
    expect(usb.code, 'usb');
    expect(usb.text, contains('弹出'));
    r.push(st.copyWith(fs: st.fs.copyWith(st: EFsState.busy)));
    expect(r.bad(r.api.start).text, '背夹正在检查录音盘，等它好了再录。');
    r.bus.on_<RecCtlReq>((_) => throw clipNo(ClipErr.noMedia));
    expect(r.bad(r.api.start).text, contains('存储'));
    r.bus.on_<RecCtlReq>((_) => throw clipNo(ClipErr.noSpace));
    expect(r.bad(r.api.start).text, contains('满了'));
    expect(r.api.rows.value, isEmpty);
    expect(r.bad(r.api.stop).code, 'not_recording');
    expect(r.bad(r.api.mark).code, 'not_recording');
  });

  go('有人看着才要背夹报音量；切到后台、不看了就停；重连后重新要', (t) {
    final r = Rig(t)..up();
    final c = r.clip.recs[gid] = OnClip(gid, title: '', start: 1795672800)..state = ERecState.recording;
    r.push(PushRecEvt(rec: c.item));
    r.wait();
    List<bool> asked() => [for (final q in r.bus.sent<RecWatchReq>()) q.on];
    expect(asked(), isEmpty);
    final sub = r.api.live.changes.listen((_) {});
    r.wait(const Duration(seconds: 1));
    expect(asked(), [true]);
    r.w.host.front = false;
    r.w.host.frontC.add(false);
    r.wait(const Duration(seconds: 1));
    expect(asked(), [true, false]);
    r.w.host.front = true;
    r.w.host.frontC.add(true);
    r.wait(const Duration(seconds: 1));
    r.bus.down();
    r.wait(const Duration(seconds: 1));
    expect(r.api.live.value, isNull);
    r.up();
    expect(asked(), [true, false, true, true]);
    unawaited(sub.cancel());
    r.wait(const Duration(seconds: 1));
    expect(asked().last, isFalse);
  });

  go('计时自己走，报来的时长对一下表；音量、标记、还能录多久都跟着变', (t) {
    final (r, seen) = onAir(t);
    r.wait(const Duration(seconds: 5));
    expect(r.api.live.value!.dur.inSeconds, 5);
    expect(seen.whereType<LiveRec>().map((v) => v.dur.inSeconds).toSet(), containsAll([1, 2, 3, 4]));
    r.push(const PushRecLevel(id: gid, ms: 61000, db: -15));
    expect((r.api.live.value!.dur.inSeconds, r.api.live.value!.level), (61, 75));
    r.push(const PushRecLevel(id: gid, ms: 62000, db: 9));
    expect(r.api.live.value!.level, 100);
    r.push(const PushRecLevel(id: gid, ms: 62000, db: -500));
    expect(r.api.live.value!.level, 0);
    r.push(const PushRecLevel(id: 'r000000-0000-0000', ms: 1, db: -1));
    expect(r.api.live.value!.dur.inSeconds, 62);
    r.push(
      const PushRecMark(
        id: gid,
        mark: RecMark(ms: 60000, kind: EMarkKind.mark),
      ),
    );
    expect(r.api.live.value!.marks.single.ms, 60000);
    // 盘还能录 1860 分钟，先到的是 4 小时上限。
    expect(r.api.live.value!.left!.inSeconds, closeTo(4 * 3600 - 62, 1));
    final st = r.bus.state!;
    r.push(st.copyWith(fs: st.fs.copyWith(freeMin: 10)));
    expect(r.api.live.value!.left, const Duration(minutes: 10));
  });

  go('暂停时计时停住，继续再走', (t) {
    final (r, _) = onAir(t);
    r.wait(const Duration(seconds: 10));
    r.push(
      const PushRecMark(
        id: gid,
        mark: RecMark(ms: 10000, kind: EMarkKind.pause),
      ),
    );
    r.wait(const Duration(seconds: 30));
    expect(r.api.live.value!.dur.inSeconds, 10);
    expect(r.api.live.value!.marks, isEmpty, reason: '暂停不是用户打的标记');
    r.push(
      const PushRecMark(
        id: gid,
        mark: RecMark(ms: 10000, kind: EMarkKind.resume),
      ),
    );
    r.wait(const Duration(seconds: 5));
    expect(r.api.live.value!.dur.inSeconds, 15);
  });

  go('点了停：页面马上收起；5 秒内在背夹上点「继续录」又出来；真停了就不再出来', (t) {
    final (r, seen) = onAir(t);
    final c = r.clip.recs[gid]!;
    r.clip.nextId = gid;
    r.run(r.api.stop);
    expect(r.api.live.value, isNull);
    expect(seen.last, isNull);
    r.wait(const Duration(seconds: 3));
    r.push(const PushRecLevel(id: gid, ms: 13000, db: -20));
    expect(r.api.live.value!.id, gid, reason: '还在报音量，就是继续录了');
    r.run(r.api.stop);
    r.clip.seal(c);
    r
      ..sync()
      ..push(PushRecEvt(rec: (c..state = ERecState.saved).item))
      ..wait(const Duration(minutes: 1));
    expect(r.api.live.value, isNull);
    expect(r.row(gid).stage, RecStage.ready);
    // 停了以后迟到的「正在录」不算数：去问一遍背夹，以它现在说的为准。
    r
      ..push(PushRecEvt(rec: c.item.copyWith(state: ERecState.recording)))
      ..wait();
    expect(r.api.live.value, isNull);
    expect(r.row(gid).stage, RecStage.ready);
  });

  go('录得太短背夹不留：手机也不留，说一声', (t) {
    final (r, _) = onAir(t);
    r.clip
      ..nextId = gid
      ..stopped = ERecState.deleted;
    final e = r.bad(r.api.stop);
    expect(e.code, 'too_short');
    expect(e.text, contains('多录几秒'));
    expect(r.has(gid), isFalse);
  });

  go('标记发给背夹；录着的时候不许删、不许听、不许重新整理', (t) {
    final (r, _) = onAir(t);
    r.run(r.api.mark);
    expect(r.bus.sent<RecCtlReq>().single.do_, ERecDo.mark);
    expect(r.bad(() => r.api.remove(gid)).code, ClipErr.recording);
    expect(r.bad(() => r.api.play(gid)).code, ClipErr.recording);
    expect(r.bad(() => r.api.redo(gid)).code, ClipErr.recording);
  });

  go('说一句话加备注：记在那一刻；背夹也报同一条时不重复；手机还不认识的先去问', (t) {
    final (r, _) = onAir(t);
    r.run(() => r.m.port.note(gid, const Duration(seconds: 12), '样机要\n改颜色'));
    r.push(
      const PushRecMark(
        id: gid,
        mark: RecMark(ms: 12000, kind: EMarkKind.note, text: '样机要 改颜色'),
      ),
    );
    r.push(
      const PushRecMark(
        id: gid,
        mark: RecMark(ms: 12000, kind: EMarkKind.note),
      ),
    );
    expect(
      [for (final m in r.detail(gid).marks) (m.ms, m.kind, m.text)],
      [(12000, EMarkKind.note, '样机要 改颜色')],
    );
    expect(r.detail(gid).row.marks, 0, reason: '备注不算标记');
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    r.clip.add(kId);
    r.run(() => r.m.port.note(kId, const Duration(hours: 99), '后补的'));
    expect(r.detail().marks.single.ms, 2 * Lim.recLimitMs);
    expect(r.bad(() => r.m.port.note('r000000-0000-0000', Duration.zero, '没有的')).code, 'not_found');
  });

  group('字幕', () {
    const begin = PushAiBegin(reqId: 'rq-1', stream: 3, kind: EVoiceKind.caption, recId: gid, at: 0);

    /// 正在录，识别能边说边出字。
    (Rig, List<Words>) talk(FakeAsync t) {
      final (r, _) = onAir(t);
      final opened = <Words>[];
      r.ear.live = (w) {
        opened.add(Words(w));
        return opened.last;
      };
      return (r, opened);
    }

    List<(String, bool)> sent(Rig r) => [for (final q in r.bus.sent<CaptionPutReq>()) (q.text, q.final_)];

    go('背夹送声音来，边听边把字送回去；手机上也显示；不存盘', (t) {
      final (r, opened) = talk(t);
      expect(r.push(begin), isTrue);
      r.bus.voices[3]!
        ..add(Uint8List.fromList([0x58, 1]))
        ..add(Uint8List(0))
        ..add(Uint8List.fromList([0x58, 2]));
      r.wait(const Duration(milliseconds: 100));
      expect(opened.single.packets, 2, reason: '空包是路上丢的');
      opened.single.say('大家好');
      r.wait(const Duration(milliseconds: 10));
      expect(sent(r), [('大家好', false)]);
      expect(r.api.live.value!.caption, '大家好');
      expect(r.bus.sent<CaptionPutReq>().single.id, gid);
      expect(r.w.trace.steps.where((s) => s.step == TraceName.recCaption).single.s, gid);
      final saved = r.w.store.files.values.map(String.fromCharCodes).join();
      expect(saved, isNot(contains('大家好')));
      r.push(const PushAiEnd(reqId: 'rq-1', ms: 5000, cancelled: false));
      expect(opened.single.cancelled, isTrue);
      expect(r.api.live.value!.caption, '');
    });

    go('出字再快，400 毫秒也只送一次，送的是最新的；太长只留最后一截', (t) {
      final (r, opened) = talk(t);
      r.push(begin);
      for (var i = 1; i <= 20; i++) {
        opened.single.say('一' * i);
        r.wait(const Duration(milliseconds: 100));
      }
      r.wait(const Duration(seconds: 1));
      expect(sent(r).length, inInclusiveRange(5, 7));
      expect(sent(r).last.$1, '一' * 20);
      opened.single.say('${'前面说过的话，' * 30}最后这句');
      r.wait(const Duration(seconds: 1));
      expect(sent(r).last.$1, endsWith('最后这句'));
      expect(sent(r).last.$1.length, lessThanOrEqualTo(40));
      expect(sent(r).last.$1, startsWith('前面说过的话'), reason: '不从半个词起');
    });

    go('做不了就回一条空的、最后的，背夹不再送声音：没这个能力、没配、没同意、关了字幕', (t) {
      for (final set in <void Function(Rig)>[
        (r) => r.ear.live = null,
        (r) => r.w.hub.stt = null,
        (r) => r.bus.settings.value = const ClipSettings(cloudOk: false, caption: true),
        (r) => r.bus.settings.value = const ClipSettings(cloudOk: true, caption: false),
        (r) => r.ear.live = (_) => throw no(ServiceErr.auth),
      ]) {
        final (r, opened) = talk(t);
        set(r);
        r
          ..push(begin)
          ..wait(const Duration(seconds: 1));
        expect(sent(r), [('', true)]);
        expect(opened, isEmpty);
      }
    });

    go('录着的时候关了字幕或收回同意：当场断开', (t) {
      final (r, opened) = talk(t);
      r.push(begin);
      r.bus.settings.value = const ClipSettings(cloudOk: false, caption: true);
      r.wait(const Duration(milliseconds: 10));
      expect(opened.single.cancelled, isTrue);
    });

    go('同一条推送来两次只开一路；换了一场，旧的关掉', (t) {
      final (r, opened) = talk(t);
      r
        ..push(begin)
        ..push(begin);
      expect(opened, hasLength(1));
      r.push(begin.copyWith(reqId: 'rq-2', stream: 4));
      expect(opened, hasLength(2));
      expect([for (final w in opened) w.cancelled], [true, false]);
      r.push(const PushAiEnd(reqId: 'rq-1', ms: 1, cancelled: true));
      expect(opened.last.cancelled, isFalse, reason: '旧的那条说结束，不关新的');
      r.push(begin);
      expect(opened, hasLength(2), reason: '迟到的旧推送不能又开起来');
    });

    go('识别断了：等一下再开，最多三次；钥匙不对这种不再试', (t) {
      final (r, opened) = talk(t);
      r.push(begin);
      for (var i = 0; i < 4; i++) {
        expect(opened, hasLength(i + 1));
        opened.last.fail(ServiceErr.timeout);
        r.wait(const Duration(seconds: 7));
      }
      expect(opened, hasLength(4));
      expect(sent(r), [('', true)]);
      r.push(begin.copyWith(reqId: 'rq-2', stream: 4));
      opened.last.fail(ServiceErr.auth);
      r.wait(const Duration(minutes: 1));
      expect(opened, hasLength(5));
      expect(sent(r), [('', true), ('', true)]);
    });

    go('听久了换一路，挑一句说完的时候换，字不断', (t) {
      final (r, opened) = talk(t);
      r.push(begin);
      r.wait(const Duration(minutes: 6));
      opened.single.say('这句还没说完');
      r.wait(const Duration(seconds: 1));
      expect(opened, hasLength(1));
      opened.single.say('这句说完了。');
      r.wait(const Duration(seconds: 1));
      expect([for (final w in opened) w.cancelled], [true, false]);
      r.bus.voices[3]!.add(Uint8List.fromList([0x58, 9]));
      r.wait(const Duration(milliseconds: 10));
      expect(opened.last.packets, 1);
      opened.last.say('新的一句');
      r.wait(const Duration(seconds: 1));
      expect(sent(r).last, ('新的一句', false));
    });

    go('断线：关掉，不再发', (t) {
      final (r, opened) = talk(t);
      r.push(begin);
      r.bus.down();
      r.wait(const Duration(seconds: 1));
      expect(opened.single.cancelled, isTrue);
      expect(sent(r), isEmpty);
    });
  });
}

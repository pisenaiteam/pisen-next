/// 转文字：并行、退避、没网、没配好、没同意、被杀掉、坏的一段、整场转写、钉钉听记。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 整场转写：记下收到多长的声音，过一会儿给结果。
class Whole implements LongTranscriber {
  Whole(this.answer);
  Object answer;
  final got = <({Duration dur, int? speakers})>[];
  Duration took = const Duration(seconds: 30);
  @override
  Future<SttResult> transcribe(
    Uint8List oggOpus, {
    int? speakers,
    void Function(String stage)? onStage,
    CancelToken? cancel,
  }) async {
    got.add((dur: demuxOggOpus(oggOpus).duration, speakers: speakers));
    await Future<void>.delayed(took);
    return answer is SttResult ? answer as SttResult : throw answer;
  }
}

/// 钉钉听记。
class Ding implements MinutesService {
  final did = <String>[];
  Object? completeFails;
  CloudMinutes? ready;
  int _n = 0;
  @override
  Future<({DateTime expire, int minBytesPerSec, Uri putUrl, String session})> createUpload(
    String fileName,
    int size, {
    String? title,
  }) async {
    did.add('create $fileName $size $title');
    return (
      session: 's${++_n}',
      putUrl: Uri.parse('https://upload.invalid/$_n?sig=secret'),
      expire: DateTime(2030),
      minBytesPerSec: 100000,
    );
  }

  @override
  Future<String> complete(String session) async {
    did.add('complete $session');
    final f = completeFails;
    if (f != null) {
      completeFails = null;
      throw f;
    }
    return 'task-$session';
  }

  @override
  Future<CloudMinutes?> poll(String task) async {
    did.add('poll $task');
    return ready;
  }
}

const _two = SttResult(
  '',
  sentences: [
    SttSentence(0, 4000, '王敏说周五前把合同发给客户。', speaker: 0),
    SttSentence(5000, 9000, '好的我来跟进这件事情。', speaker: 1),
    SttSentence(61000, 70000, '预算先按三十万走。', speaker: 0),
  ],
);

void main() {
  /// 连上、取完两段，还没开始识别完。
  Rig ready(FakeAsync t, {int segs = 2, void Function(Rig r)? before}) {
    final r = Rig(t);
    r.clip.add(kId, segs: segs);
    before?.call(r);
    return r..up();
  }

  go('两段并行，按先后接起来；热词带上用户填的和日程标题里的专名', (t) {
    final r = ready(
      t,
      segs: 5,
      before: (r) {
        r.w.k.prefs.value = const Prefs(hotwords: ['品胜', '磁吸背夹']);
        r.clip[kId].eventId = 'ev1';
        r.w.agenda.events.value = [
          DayEvent(
            'ev1',
            CalEvent(
              id: 'ev1',
              source: 'dingtalk',
              title: '产品评审 · 云雀项目 2026',
              start: DateTime(2026, 11, 26, 13, 30),
              end: DateTime(2026, 11, 26, 14, 30),
              organizer: '林大建',
            ),
          ),
        ];
      },
    );
    r.wait(const Duration(milliseconds: 500));
    expect(r.row().status, '正在转写 1/5');
    r.wait(const Duration(seconds: 1));
    expect((r.row().status, r.row().pct), ('正在转写 3/5', 40));
    r.wait();
    expect(r.ear.got, [1, 2, 3, 4, 5]);
    expect(r.ear.most, 2);
    expect(r.ear.words.first, ['品胜', '磁吸背夹', '云雀项目', '林大建']);
    expect(r.text(), ['第 1 段。', '第 2 段。', '第 3 段。', '第 4 段。', '第 5 段。']);
    expect(r.row().title, '产品评审 · 云雀项目 2026', reason: '日程的名字就是标题');
    expect([for (final l in r.detail().text) l.at.inSeconds], [0, 60, 120, 180, 240]);
  });

  go('一句话被分段切断：接上；真说完了的不接', (t) {
    final r = ready(
      t,
      segs: 3,
      before: (r) {
        r.ear.says = {
          1: const SttResult('', sentences: [SttSentence(1000, 59900, '这个方案我们先按第二版。')]),
          2: const SttResult(
            '',
            sentences: [SttSentence(100, 5000, '来做下周再看。'), SttSentence(6000, 50000, '散会。')],
          ),
          3: const SttResult('', sentences: [SttSentence(100, 3000, '等一下还有一件事。')]),
        };
      },
    );
    r.wait();
    expect(r.text(), ['这个方案我们先按第二版来做下周再看。', '散会。', '等一下还有一件事。']);
  });

  go('转不成：隔 1、5、30 分钟再试，三次不行就停下；用户点了再试', (t) {
    final r = ready(t, segs: 1, before: (r) => r.ear.says = {1: no(ServiceErr.upstream)});
    r.wait(const Duration(seconds: 5));
    expect((r.row().stage, r.row().status), (RecStage.transcribing, '没转写成，14:01 再试'));
    expect(r.detail().fix, Fix.retry);
    final at = <int>[];
    var seen = 1;
    for (var min = 1; min <= 120; min++) {
      r.wait(const Duration(minutes: 1));
      if (r.ear.got.length > seen) at.add(min);
      seen = r.ear.got.length;
    }
    expect(r.ear.got, hasLength(4));
    expect(at, [1, 6, 36]);
    expect((r.row().stage, r.row().status), (RecStage.failed, '服务说不行：upstream。'));
    expect(r.clip[kId].st, 'failed upstream');
    r.ear.says = {};
    r
      ..run(() => r.api.retry(kId))
      ..wait();
    expect(r.row().stage, RecStage.ready);
    expect(r.fetched, hasLength(1), reason: '声音在手机上，不用重取');
  });

  go('停下来以后：回到前台再给一次机会，来回切也只算一次', (t) {
    final r = ready(t, segs: 1, before: (r) => r.ear.says = {1: no(ServiceErr.timeout)});
    r.wait(const Duration(hours: 1));
    final n = r.ear.got.length;
    for (var i = 0; i < 5; i++) {
      r.w.host.frontC.add(true);
      r.wait(const Duration(seconds: 20));
    }
    expect(r.ear.got, hasLength(n + 1));
    r.wait(const Duration(minutes: 6));
    r.w.host.frontC.add(true);
    r.wait(const Duration(seconds: 20));
    expect(r.ear.got, hasLength(n + 2));
  });

  go('没网不算失败：写明在等网，有网了接着转，前面转好的不重来', (t) {
    final r = ready(
      t,
      segs: 3,
      before: (r) => r.ear.says = {
        2: [no(ServiceErr.offline), '第 2 段。'],
      },
    );
    r.w.host.isOnline = false;
    r.wait(const Duration(seconds: 5));
    expect((r.row().stage, r.row().status), (RecStage.transcribing, '手机没网，连上后接着转写'));
    final n = r.ear.got.length;
    r.wait(const Duration(minutes: 40));
    expect(r.ear.got, hasLength(n), reason: '没网就别一直试');
    r.w.host.isOnline = true;
    r.wait(const Duration(minutes: 1));
    expect(r.row().stage, RecStage.ready);
    expect(r.ear.got.where((x) => x == 1), hasLength(1));
    expect(r.meta()['tries'], isNull);
  });

  go('没配语音服务：说清楚去哪填，原声在；填好以后自己接着做', (t) {
    final r = ready(
      t,
      before: (r) {
        r.w.hub
          ..stt = null
          ..states[ServiceId.bailian] = const ServiceState(ServicePhase.off);
      },
    );
    r.wait();
    expect((r.row().stage, r.row().status), (RecStage.failed, '还没接上语音服务，原声在'));
    expect((r.detail().fix, r.detail().fixArg), (Fix.configure, 'bailian'));
    expect(r.clip[kId].st, 'failed notConfigured');
    expect(r.clip[kId].acked, {1, 2}, reason: '声音照样先拿过来');
    r.w.hub
      ..stt = r.ear
      ..states[ServiceId.bailian] = const ServiceState(ServicePhase.ok)
      ..changed(ServiceId.bailian);
    r.wait();
    expect(r.row().stage, RecStage.ready);
  });

  go('钥匙是坏的：停下来等用户，服务报「出毛病了」也不会把自己叫醒', (t) {
    final r = ready(
      t,
      segs: 4,
      before: (r) => r.ear.says = {for (var i = 1; i <= 4; i++) i: no(ServiceErr.auth)},
    );
    // 真的服务包每次从好变坏都会报一声。
    void bad() => r.w.hub
      ..states[ServiceId.bailian] = const ServiceState(ServicePhase.problem, tail: 'aaaa')
      ..changed(ServiceId.bailian);
    r.wait(const Duration(milliseconds: 1500));
    bad();
    for (var i = 0; i < 60; i++) {
      r.wait(const Duration(minutes: 1));
      bad();
    }
    expect(r.ear.got.length, lessThanOrEqualTo(4));
    expect((r.row().stage, r.row().status), (RecStage.failed, '服务说不行：auth。'));
    expect((r.detail().fix, r.detail().fixArg), (Fix.configure, 'bailian'));
    // 换了一把好的。
    r.ear.says = {};
    r.w.hub
      ..states[ServiceId.bailian] = const ServiceState(ServicePhase.ok, tail: 'bbbb')
      ..changed(ServiceId.bailian);
    r.wait();
    expect(r.row().stage, RecStage.ready);
  });

  go('没同意上云：声音照样拿到手机，一个字节都不往外发；同意了自己接着做', (t) {
    final r = ready(t, before: (r) => r.bus.settings.value = const ClipSettings(cloudOk: false));
    r.wait(const Duration(hours: 2));
    expect(r.clip[kId].acked, {1, 2});
    expect(r.ear.got, isEmpty);
    expect(r.chat.got, isEmpty);
    expect((r.row().stage, r.row().status), (RecStage.transcribing, '等你同意把录音发去转写'));
    expect(r.detail().fixArg, 'cloud_ok');
    expect(r.clip[kId].st, 'saved');
    expect(r.bad(() => r.api.retry(kId)).code, 'cloud_ok');
    expect(r.bad(() => r.api.redo(kId)).code, 'cloud_ok');
    r.bus.settings.value = const ClipSettings(cloudOk: true);
    r.wait();
    expect(r.row().stage, RecStage.ready);
  });

  go('没同意、声音还在背夹上：点「再试」照样把声音传过来，传完再说要同意', (t) {
    final r = ready(
      t,
      before: (r) {
        r.bus.settings.value = const ClipSettings(cloudOk: false);
        r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
      },
    );
    r.wait();
    expect((r.row().status, r.detail().fix), ('还在背夹上，点一下再传', Fix.retry));
    r
      ..run(() => r.api.retry(kId))
      ..wait();
    expect(r.clip[kId].acked, {1, 2});
    expect(r.row().status, '等你同意把录音发去转写');
    expect(r.ear.got, isEmpty);
    expect(r.bad(() => r.api.retry(kId)).code, 'cloud_ok');
  });

  go('转到一半收回同意：手上的停下，回来的结果不要；再同意只转没转完的', (t) {
    final r = ready(t, segs: 4);
    r.wait(const Duration(milliseconds: 1500));
    expect(r.ear.got, [1, 2, 3, 4]);
    r.bus.settings.value = const ClipSettings(cloudOk: false);
    r.wait();
    expect(r.row().status, '等你同意把录音发去转写');
    expect([for (final s in r.meta()['segs'] as List) (s as List)[6]], [1, 1, 0, 0]);
    expect(r.ear.got, hasLength(4));
    r.bus.settings.value = const ClipSettings(cloudOk: true);
    r.wait();
    expect(r.ear.got, [1, 2, 3, 4, 3, 4]);
    expect(r.row().stage, RecStage.ready);
  });

  go('App 在转的时候被杀：转好的不重来', (t) {
    var r = ready(t, segs: 6);
    r.wait(const Duration(milliseconds: 2500));
    expect(r.ear.got, hasLength(6));
    r = r.restart();
    r.wait();
    expect(r.ear.got, [5, 6]);
    expect(r.row().stage, RecStage.ready);
    expect(r.text(), hasLength(6));
    expect(r.row().audio, EAudioWhere.both);
  });

  go('有一段怎么都转不成：跳过去，别的照常整理；点再试只补那一段', (t) {
    final r = ready(t, segs: 3, before: (r) => r.ear.says = {2: no(ServiceErr.badRequest)});
    r.wait();
    expect(r.row().stage, RecStage.ready);
    expect(r.text(), ['第 1 段。', '第 3 段。']);
    expect(r.detail().engine, '百炼 · 按段识别 · 有 1 段没转成文字');
    expect(r.ear.got, [1, 2, 3]);
    r.ear.says = {};
    r
      ..run(() => r.api.retry(kId))
      ..wait();
    expect(r.ear.got, [1, 2, 3, 2]);
    expect(r.text(), ['第 1 段。', '第 2 段。', '第 3 段。']);
    expect(r.detail().engine, '百炼 · 按段识别');
    expect(r.clip[kId].text, '第 1 段。|第 2 段。|第 3 段。', reason: '背夹上的全文也换成新的');
  });

  go('整场没人说话：直说，不拿去问大模型', (t) {
    final r = ready(t, before: (r) => r.ear.says = {1: '', 2: '  '});
    r.wait();
    expect((r.row().stage, r.row().line), (RecStage.ready, '没听到人说话'));
    expect(r.chat.got, isEmpty);
    expect(r.clip[kId].minutes!.lines, ['没听到人说话']);
    expect(r.clip[kId].st, 'ready');
    expect(r.detail().text, isEmpty);
  });

  go('一段声音都没录到：说清楚，不让用户干等', (t) {
    final r = ready(t, segs: 0);
    r.wait();
    expect((r.row().stage, r.row().status), (RecStage.failed, '这场没录到声音'));
    expect(r.clip[kId].st, 'failed no_audio');
  });

  go('同一段连着出错，别的段不受影响；识别给的怪结果先收拾过', (t) {
    final r = ready(
      t,
      segs: 2,
      before: (r) {
        r.ear.says = {
          1: SttResult(
            '',
            sentences: [
              const SttSentence(90000, 80000, '倒着的时间'),
              const SttSentence(-5, 1000, '负\u0000的\u0007'),
              SttSentence(2000, 3000, '太长' * 5000),
            ],
          ),
          2: [no(ServiceErr.upstream), '第 2 段。'],
        };
      },
    );
    r.wait(const Duration(minutes: 2));
    expect(r.row().stage, RecStage.ready);
    final text = r.detail().text;
    expect(text.first.text, '负 的');
    expect(text.first.at, Duration.zero);
    for (var i = 1; i < text.length; i++) {
      expect(text[i].at, greaterThanOrEqualTo(text[i - 1].at));
    }
    expect(text.fold(0, (a, l) => a + l.text.length), lessThan(2100));
  });

  group('做到一半声音变了', () {
    go('写总结的时候又补来一段：漏了它的那份不算数，拼好全文重写', (t) {
      const one = '这句话说得足够长，值得请大模型来写三句话。', two = '后面还有一句也不短，凑够三十个字。';
      final r = ready(
        t,
        before: (r) {
          r.ear.says = {1: one, 2: two};
          r.chat.took = const Duration(seconds: 20);
        },
      );
      r.wait(const Duration(seconds: 5));
      expect(r.row().stage, RecStage.summarizing);
      final s = r.clip.seal(r.clip[kId]);
      r
        ..sync()
        ..push(PushRecSeg(id: kId, seg: s))
        ..wait(const Duration(minutes: 2));
      expect(r.row().stage, RecStage.ready);
      expect(r.text(), [one, two, '第 3 段。']);
      expect(r.chat.got.last.messages.last.text, contains('第 3 段。'));
      expect(r.clip[kId].text, '$one|$two|第 3 段。');
    });

    go('整场转写的时候又补来一段：不全的不要，齐了重来', (t) {
      final whole = Whole(_two);
      final r = ready(
        t,
        before: (r) => r.w.hub
          ..stt = null
          ..longStt = whole,
      );
      r.wait(const Duration(seconds: 5));
      final s = r.clip.seal(r.clip[kId]);
      r
        ..sync()
        ..push(PushRecSeg(id: kId, seg: s))
        ..wait(const Duration(seconds: 28));
      expect(r.row().stage, RecStage.transcribing);
      r.wait(const Duration(minutes: 1));
      expect([for (final g in whole.got) g.dur.inMinutes], [2, 3]);
      expect(r.row().stage, RecStage.ready);
    });

    go('背夹断电恢复后重新封过口：在路上的那次识别不算，按新的声音来', (t) {
      final r = ready(t, before: (r) => r.ear.took = const Duration(seconds: 10));
      r.wait(const Duration(seconds: 2));
      expect(r.ear.got, unorderedEquals([1, 2]));
      final c = r.clip[kId], b = sound(9), old = c.segs.first;
      final s = RecSegment(n: 1, t0Ms: old.t0Ms, durMs: old.durMs, bytes: b.length, crc32: crc32(b));
      c.segs[0] = s;
      r.clip.files['rec/$kId/seg_0001'] = b;
      r
        ..sync()
        ..push(PushRecSeg(id: kId, seg: s))
        ..wait(const Duration(minutes: 1));
      expect(r.row().stage, RecStage.ready);
      expect(r.text(), ['第 9 段。', '第 2 段。']);
      expect(r.ear.got, [1, 2, 9], reason: '没变的那段不重转');
    });
  });

  group('整场转写', () {
    go('分说话人：声音接成一个、缺的补静音；名字能改，背夹也跟着改', (t) {
      final whole = Whole(_two);
      final r = ready(
        t,
        segs: 3,
        before: (r) {
          r.clip.files.remove('rec/$kId/seg_0002');
          r.w.hub.longStt = whole;
        },
      );
      r.wait();
      expect(r.ear.got, [1, 3], reason: '平时用按段识别');
      r
        ..run(() => r.api.redo(kId, speakers: 3))
        ..wait(const Duration(seconds: 10));
      expect(r.text(), ['第 1 段。', '第 3 段。'], reason: '新的没好之前旧的照样看');
      expect(r.row().status, '正在整场转写，要几分钟');
      r.wait(const Duration(seconds: 30));
      expect(whole.got, [(dur: const Duration(minutes: 3), speakers: 3)]);
      final d = r.detail();
      expect(
        [for (final l in d.text) (l.spk, l.text)],
        [(1, '王敏说周五前把合同发给客户。'), (2, '好的我来跟进这件事情。'), (1, '预算先按三十万走。')],
      );
      expect(d.speakers, {1: '说话人 1', 2: '说话人 2'});
      expect(d.engine, startsWith('百炼 · 整场转写，分说话人'));
      r
        ..run(() => r.api.renameSpeaker(kId, 1, '王敏'))
        ..wait();
      expect(r.detail().speakers[1], '王敏');
      expect([for (final s in r.clip[kId].minutes!.spks!) s.name], ['王敏', '说话人 2']);
      expect(r.bad(() => r.api.renameSpeaker(kId, 7, '谁')).code, 'gone');
      expect(r.bad(() => r.api.renameSpeaker(kId, 1, '  ')).code, 'empty_name');
    });

    go('只配了整场转写、没配按段的：就用整场的', (t) {
      final whole = Whole(_two);
      final r = ready(
        t,
        before: (r) => r.w.hub
          ..stt = null
          ..longStt = whole,
      );
      r.wait(const Duration(minutes: 1));
      expect(whole.got, hasLength(1));
      expect(r.row().stage, RecStage.ready);
      expect(r.detail().text, hasLength(3));
    });

    go('每一段都转好了才换的配置：接起来就行，不再花钱整场转一遍', (t) {
      final whole = Whole(_two);
      final r = Rig(t)..up();
      final c = r.clip.add(kId, segs: 0)..state = ERecState.recording;
      r.push(PushRecEvt(rec: c.item));
      for (var n = 1; n <= 2; n++) {
        final s = r.clip.seal(c);
        r
          ..sync()
          ..push(PushRecSeg(id: kId, seg: s))
          ..wait();
      }
      expect(r.ear.got, [1, 2]);
      r.w.hub
        ..stt = null
        ..longStt = whole;
      c.state = ERecState.saved;
      r
        ..push(PushRecEvt(rec: c.item))
        ..wait(const Duration(minutes: 1));
      expect(r.row().stage, RecStage.ready);
      expect(r.text(), ['第 1 段。', '第 2 段。']);
      expect(whole.got, isEmpty);
    });

    go('转到一半 App 被关：不马上重交，隔一会儿再来', (t) {
      final whole = Whole(_two);
      var r = ready(t, before: (r) => r.w.hub.longStt = whole);
      r
        ..wait()
        ..run(() => r.api.redo(kId, speakers: 2))
        ..wait(const Duration(seconds: 5));
      expect(whole.got, hasLength(1));
      r = r.restart(set: (w) => w.hub.longStt = whole);
      r.wait(const Duration(seconds: 30));
      expect(whole.got, hasLength(1));
      expect(r.row().status, startsWith('没转写成，'));
      r.wait(const Duration(minutes: 2));
      expect(whole.got, hasLength(2));
      expect(r.row().stage, RecStage.ready);
      expect(r.text(), hasLength(3));
    });

    go('没有能分说话人的服务：当场说，不动原来的', (t) {
      final r = ready(t)..wait();
      final e = r.bad(() => r.api.redo(kId, speakers: 2));
      expect((e.code, e.fix, e.arg), ('no_long', Fix.configure, 'bailian'));
      expect(r.row().stage, RecStage.ready);
    });
  });

  group('钉钉听记', () {
    go('要地址、传、说传完、隔 20 秒问一次；拿到就用', (t) {
      final ding = Ding(), sent = <(Uri, int, Duration)>[];
      final r = Rig(
        t,
        set: (w) => w.hub.minutes = ding,
        put: (url, data, {required timeout, required cancel}) async => sent.add((url, data.length, timeout)),
      );
      r.clip.add(kId);
      r
        ..up()
        ..wait()
        ..run(() => r.api.redo(kId, speakers: 2))
        ..wait(const Duration(seconds: 1));
      expect(ding.did.first, startsWith('create $kId.ogg '));
      expect(ding.did.skip(1), ['complete s1', 'poll task-s1']);
      expect(sent.single.$1.host, 'upload.invalid');
      expect(sent.single.$3, const Duration(seconds: 60));
      r.wait(const Duration(seconds: 61));
      expect(ding.did.where((d) => d.startsWith('poll')), hasLength(4));
      ding.ready = CloudMinutes('', _two.sentences, const []);
      r.wait(const Duration(seconds: 30));
      expect(r.detail().text, hasLength(3));
      expect(r.detail().engine, startsWith('钉钉听记，分说话人'));
      expect(r.w.trace.steps.map((s) => '${s.s}').join(), isNot(contains('secret')));
    });

    go('传完就被杀：重开接着问，不重传；上传作废了才从头传', (t) {
      final ding = Ding();
      var puts = 0;
      Future<void> put(Uri u, Uint8List d, {required Duration timeout, required CancelToken cancel}) async =>
          puts++;
      var r = Rig(t, set: (w) => w.hub.minutes = ding, put: put);
      r.clip.add(kId);
      r
        ..up()
        ..wait()
        ..run(() => r.api.redo(kId, speakers: 2))
        ..wait(const Duration(seconds: 1));
      r = r.restart(set: (w) => w.hub.minutes = ding);
      r.wait(const Duration(minutes: 1));
      expect(puts, 1);
      expect(ding.did.where((d) => d.startsWith('create')), hasLength(1));
      ding.ready = CloudMinutes('', _two.sentences, const []);
      r.wait(const Duration(minutes: 1));
      expect(r.detail().text, hasLength(3));

      ding
        ..ready = null
        ..completeFails = no(ServiceErr.expired, ServiceId.dingtalk);
      r
        ..run(() => r.api.redo(kId, speakers: 2))
        ..wait(const Duration(seconds: 5));
      expect(puts, 2);
      r.wait(const Duration(seconds: 70));
      expect(puts, 3);
      expect(ding.did.last, startsWith('poll'));
    });

    go('一直不好：越问越少，不重传；最后停下来说一声，原来那份照样能看', (t) {
      final ding = Ding();
      final r = Rig(
        t,
        set: (w) => w.hub.minutes = ding,
        put: (u, d, {required timeout, required cancel}) async {},
      );
      r.clip.add(kId);
      r
        ..up()
        ..wait()
        ..run(() => r.api.redo(kId, speakers: 2));
      r.wait(const Duration(hours: 2, minutes: 30));
      expect((r.meta()['trouble'] as Map)['t'], '钉钉一直没整理好');
      expect(ding.did.where((d) => d.startsWith('poll')).length, inInclusiveRange(30, 70));
      r.wait(const Duration(hours: 10));
      expect((r.row().stage, r.row().status), (RecStage.ready, '重新整理没成：钉钉一直没整理好'));
      expect(r.detail().fix, Fix.retry);
      expect(r.text(), ['第 1 段。', '第 2 段。']);
      expect(r.clip[kId].st, 'ready', reason: '背夹上那份也还是好的');
      expect(ding.did.where((d) => d.startsWith('create')), hasLength(1));
      // 点「再试」还是问同一份。
      ding.ready = CloudMinutes('', _two.sentences, const []);
      r
        ..run(() => r.api.retry(kId))
        ..wait();
      expect(ding.did.where((d) => d.startsWith('create')), hasLength(1));
      expect(r.detail().text, hasLength(3));
      expect(r.row().status, '');
    });
  });
}

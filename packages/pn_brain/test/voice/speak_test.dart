/// 念出来：该不该念、念什么、怎么打断。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/voice/speaker.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 第一包什么时候来、来不来，由测试说了算。
class Slow implements TextToSpeech {
  final said = <String>[];
  final cancels = <CancelToken>[];
  final out = <StreamController<Uint8List>>[];
  String? voice;

  @override
  List<TtsVoice> get voices => const [];

  @override
  Stream<Uint8List> speak(String text, {String? voice, double speed = 1, CancelToken? cancel}) {
    said.add(text);
    cancels.add(cancel!);
    this.voice = voice;
    out.add(StreamController<Uint8List>());
    return out.last.stream;
  }
}

const _on = ClipSettings(sayReply: true);

void speaking(void Function(Rig r, FakeTts tts) body) => rig((r) {
  final tts = r.w.hub.tts = FakeTts();
  r.w.bus.settings.value = _on;
  body(r, tts);
});

void main() {
  test(
    '开了朗读：结果到了就念，字一起给背夹',
    () => speaking((r, tts) {
      r.say('明天有什么会');
      const words = '10:00，客户拜访。明天就这一件。地点：南山智园。';
      expect(tts.said, [words]);
      expect(r.w.bus.plays.single, (kind: EPlayKind.reply, packets: 5, text: words));
      expect(r.traces(TraceName.sayAsk).single.a, words.length);
      final t = r.traces(TraceName.sayTts).single;
      expect((t.ok, t.s), (true, r.traces(TraceName.sayAsk).single.s), reason: '同一次朗读用同一个编号');
    }),
  );

  group('不该出声的时候不出声，也不白花合成的钱', () {
    final quiet = <String, void Function(Rig r)>{
      '没开朗读': (r) => r.w.bus.settings.value = const ClipSettings(),
      '勿扰': (r) => r.w.bus.settings.value = const ClipSettings(sayReply: true, dnd: true),
      '夜间，跨零点': (r) {
        r.w.bus.settings.value = const ClipSettings(
          sayReply: true,
          night: true,
          nightFrom: 22 * 60,
          nightTo: 7 * 60,
        );
        r.t.elapse(const Duration(hours: 9));
      },
      '夜间，不跨零点': (r) {
        r.w.bus.settings.value = const ClipSettings(
          sayReply: true,
          night: true,
          nightFrom: 13 * 60,
          nightTo: 15 * 60,
        );
      },
      '手机知道在录音': (r) => r.records.live = const LiveRec('r1'),
      '背夹说在录音': (r) => r.w.bus.state = fakeState(rec: 'r1'),
      '在通话': (r) => r.w.calls.busy = true,
      '没有合成服务': (r) => r.w.hub.tts = null,
      '背夹没有喇叭': (r) => r.w.bus.caps.remove('spk'),
      '没连着': (r) => r.down(),
    };
    for (final MapEntry(:key, :value) in quiet.entries) {
      test(
        key,
        () => speaking((r, tts) {
          value(r);
          r.run(() => r.m.speak('该出发了。'));
          expect(tts.said, isEmpty);
          expect(r.w.bus.plays, isEmpty);
          expect(r.w.trace.steps.where((s) => s.step.startsWith('say.')), isEmpty, reason: '没打算念，不算断在半路');
        }),
      );
    }
    test(
      '夜间以外照念',
      () => speaking((r, tts) {
        r.w.bus.settings.value = const ClipSettings(
          sayReply: true,
          night: true,
          nightFrom: 22 * 60,
          nightTo: 7 * 60,
        );
        r.run(() => r.m.speak('该出发了。'));
        expect(tts.said, ['该出发了。']);
      }),
    );
  });

  test(
    '名片亮给别人看的时候、什么都没听到的时候不念',
    () => speaking((r, tts) {
      r.w.bus.state = fakeState(revs: const ClipRevs(cal: 0, todo: 0, set: 0, badge: 3, call: 0));
      r
        ..say('亮出名片')
        ..say('');
      expect(tts.said, isEmpty);
    }),
  );

  group('打断', () {
    test(
      '新的一句打断旧的',
      () => speaking((r, _) {
        final tts = r.w.hub.tts = Slow();
        r.m.speak('第一句。');
        r.t.flushMicrotasks();
        tts.out[0].add(Uint8List(10));
        r.t.flushMicrotasks();
        r.m.speak('第二句。');
        r.t.flushMicrotasks();
        expect([for (final c in tts.cancels) c.cancelled], [true, false]);
        expect(tts.out[0].hasListener, isTrue, reason: '背夹那头还没收完，由它按 cancel 停');
        tts.out[1]
          ..add(Uint8List(10))
          ..close();
        tts.out[0].close();
        r.t.elapse(const Duration(seconds: 1));
        expect(r.w.bus.plays.map((p) => p.text), contains('第二句。'));
      }),
    );
    test(
      '又按住 AI 键说话：马上停，不然喇叭里的也录进去',
      () => speaking((r, _) {
        final tts = r.w.hub.tts = Slow();
        r.m.speak('第一句。');
        r.t.flushMicrotasks();
        r.hold();
        expect(tts.cancels.single.cancelled, isTrue);
      }),
    );
    test(
      '合成的这一两秒里开始录音了：不放',
      () => speaking((r, _) {
        final tts = r.w.hub.tts = Slow();
        r.m.speak('第一句。');
        r.t.flushMicrotasks();
        r.records.live = const LiveRec('r1');
        tts.out.single
          ..add(Uint8List(10))
          ..close();
        r.t.elapse(const Duration(seconds: 1));
        expect(r.w.bus.plays, isEmpty);
      }),
    );
  });

  test(
    '合成不了：不报错，字还在屏上',
    () => speaking((r, _) {
      final tts = r.w.hub.tts = Slow();
      r.hears('明天有什么会');
      final id = r.hold();
      r
        ..voice(id)
        ..letGo(id);
      r.t.elapse(const Duration(seconds: 1));
      tts.out.single.addError(svcErr(ServiceErr.quota, '合成的额度用完了。', who: ServiceId.bailian));
      r.t.elapse(const Duration(seconds: 1));
      expect(r.puts(id).last.phase, EAiPhase.result);
      expect(r.w.bus.plays, isEmpty);
      final t = r.traces(TraceName.sayTts).single;
      expect((t.ok, t.s), (false, 'quota'));
    }),
  );

  test(
    '用他选的声音',
    () => speaking((r, _) {
      final tts = r.w.hub.tts = Slow();
      r.w.k.prefs.value = const Prefs(voice: 'cherry');
      r.m.speak('好。');
      r.t.flushMicrotasks();
      expect(tts.voice, 'cherry');
    }),
  );

  test(
    '念出来要听得出办成了什么、还差他按一下',
    () => speaking((r, tts) {
      r
        ..trips.after = ride(ERideSt.estimate, direct: true)
        ..say('牛奶买了')
        ..say('明天三点交报告')
        ..say('记一下客户说合同下周给')
        ..say('帮我打个车去虹桥机场')
        ..say('没听清的一句，问大模型也不懂');
      expect(tts.said.take(4), [
        '已完成。买牛奶。',
        '已加待办。交报告。明天 15:00 提醒你。',
        '记好了。客户说合同下周给。',
        '快车，约 38 元。去虹桥机场，路上约 35 分钟，上车点：公司南门。等你确认。',
      ]);
    }),
  );
  test(
    '录音时的备注只给自己看，录完了才办好也不念',
    () => speaking((r, tts) {
      r.say('这里要补一张图', kind: EVoiceKind.note, recId: 'r261126-1400-0001', recMs: 5000);
      expect(r.top.head, '已挂到会议时间点');
      expect(tts.said, isEmpty);
    }),
  );

  test('屏上的写法换成能念的', () {
    expect(sayable('快车 · 约 ¥38。去虹桥机场 · 路上约 35 分钟'), '快车，约 38 元。去虹桥机场，路上约 35 分钟');
    expect(sayable('回复「参加」？'), '回复参加？');
    expect(sayable('最便宜 ￥1,280.5'), '最便宜 1,280.5 元');
    expect(sayable('  '), '');
    final long = sayable('这一句有十个字呢。' * 30);
    expect(long.length, lessThanOrEqualTo(120));
    expect(long, endsWith('。'), reason: '念到最后一个整句');
    expect(sayable('一' * 300), hasLength(120));
  });
}

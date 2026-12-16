/// 收声音这一段：边说边出字、缺包、太短、没声音、断线、重复、识别没成、等太久。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 能一步步操纵的识别服务：边说边出什么字、什么时候断，都由测试说了算。
class Live implements SpeechToText, SttStream {
  final out = StreamController<SttPartial>();
  final got = <Uint8List>[];
  final whole = <Uint8List>[];
  List<String> hotwords = const [];
  bool finished = false, cancelled = false;
  String answer = '整段识别的';

  @override
  SttStream openStream({List<String> hotwords = const []}) {
    this.hotwords = hotwords;
    return this;
  }

  @override
  Future<SttResult> recognize(
    Uint8List oggOpus, {
    List<String> hotwords = const [],
    CancelToken? cancel,
  }) async {
    whole.add(oggOpus);
    return SttResult(answer, audioMs: 1800, engine: 'whole');
  }

  @override
  void add(Uint8List opusPacket) => got.add(opusPacket);
  @override
  Stream<SttPartial> get results => out.stream;
  @override
  Future<void> finish() async => finished = true;
  @override
  Future<void> cancel() async => cancelled = true;
}

Uint8List _packet([int n = 1]) => Uint8List.fromList([0x58, n & 0xff]);
final _lost = Uint8List(0);

const _ms = Duration(milliseconds: 1);

void main() {
  group('边说边出字', () {
    test(
      '最多 400 毫秒一条，字越来越全；松手后不再发',
      () => rig((r) {
        final live = r.w.hub.stt = Live();
        final id = r.hold();
        final at = <int>[];
        final t0 = r.now;
        r.w.bus.on_<AiPutReq>((q) {
          at.add(r.now.difference(t0).inMilliseconds);
          return const Ack();
        });
        const words = '明天下午三点提醒我交产品评审的报告别忘了带上合同';
        // 每 100 毫秒多听出一个字，一共 2.4 秒。
        for (var i = 1; i <= words.length; i++) {
          r.w.bus.voices[1]!.add(_packet(i));
          live.out.add(SttPartial(words.substring(0, i)));
          r.t.elapse(_ms * 100);
        }
        final partial = r.puts(id);
        expect(partial.every((p) => p.phase == EAiPhase.partial), isTrue);
        expect(partial.length, inInclusiveRange(5, 7));
        for (var i = 1; i < at.length; i++) {
          expect(at[i] - at[i - 1], greaterThanOrEqualTo(400));
          expect(partial[i].say, startsWith(partial[i - 1].say!));
        }
        r.letGo(id, ms: 2400);
        r.w.bus.voices[1]!.close();
        r.t.flushMicrotasks();
        expect(live.finished, isTrue);
        live.out
          ..add(const SttPartial('明天三点交报告', isFinal: true))
          ..close();
        r.t.elapse(const Duration(seconds: 2));
        expect(live.whole, isEmpty, reason: '边说边识别成了，不用再识别一次');
        final last = r.puts(id).skip(partial.length).toList();
        expect([for (final p in last) p.phase], [EAiPhase.result]);
        expect(last.single.say, '明天三点交报告');
        expect(live.got, hasLength(words.length));
      }),
    );

    test(
      '太长的只留最新说的那几个字',
      () => rig((r) {
        final live = r.w.hub.stt = Live();
        r.hold();
        live.out.add(SttPartial('${'前' * 300}最后这句'));
        r.t.elapse(_ms * 10);
        final say = r.puts().single.say!;
        expect(say, startsWith('…'));
        expect(say, endsWith('最后这句'));
        expect(say.length, lessThanOrEqualTo(121));
      }),
    );

    test(
      '说到一半识别断了：声音都在，说完整段再识别一次',
      () => rig((r) {
        final live = r.w.hub.stt = Live()..answer = '明天三点交报告';
        final id = r.hold();
        live.out.add(const SttPartial('明天'));
        r.t.elapse(_ms * 10);
        live.out.addError(svcErr(ServiceErr.upstream, '识别断了', who: ServiceId.bailian));
        r.voice(id);
        r.letGo(id);
        r.t.elapse(const Duration(seconds: 2));
        expect(demuxOggOpus(live.whole.single).duration, const Duration(milliseconds: 1800));
        expect(r.puts(id).last.head, '交报告');
      }),
    );

    test(
      '收尾迟迟不来：等 4 秒就改成整段识别',
      () => rig((r) {
        final live = r.w.hub.stt = Live()..answer = '明天三点交报告';
        final id = r.hold();
        r.voice(id);
        r.letGo(id);
        r.t.elapse(const Duration(milliseconds: 3900));
        expect(live.whole, isEmpty);
        r.t.elapse(const Duration(seconds: 1));
        expect(live.whole, hasLength(1));
        expect(live.cancelled, isTrue);
        expect(r.puts(id).last.head, '交报告');
      }),
    );

    test(
      '热词带给识别服务',
      () => rig((r) {
        r.w.k.prefs.value = const Prefs(hotwords: ['品胜', '磁吸背夹']);
        final live = r.w.hub.stt = Live();
        r.hold();
        expect(live.hotwords, ['品胜', '磁吸背夹']);
      }),
    );
  });

  test(
    '没有边说边识别的：说完封成 Ogg 整段识别一次',
    () => rig((r) {
      final p = r.say('明天三点交报告');
      final ogg = demuxOggOpus(r.stt.got.single);
      expect(ogg.duration, const Duration(milliseconds: 1800));
      expect(ogg.packets, hasLength(30));
      expect((p.phase, p.say, p.kicker, p.head), (EAiPhase.result, '明天三点交报告', '已加待办', '交报告'));
    }),
  );

  test(
    '每一步都记了埋点，只有编号和数字，没有原话',
    () => rig((r) {
      r.say('明天三点交报告');
      expect(
        [for (final s in r.w.trace.steps) (s.step, s.ok, s.b, s.s)],
        [
          (TraceName.pttRecv, true, 0, 'rq-1'),
          (TraceName.pttStt, true, 7, 'rq-1'),
          (TraceName.pttThink, true, 0, 'rq-1'),
          (TraceName.pttReply, true, null, 'rq-1'),
        ],
      );
      expect(r.traces(TraceName.pttStt).single.a, 300);
    }),
  );

  group('没听清，各有各的说法', () {
    test(
      '缺包太多：不去识别，也不拿半句话去办',
      () => rig((r) {
        final id = r.hold();
        final c = r.w.bus.voices[1]!;
        for (var i = 0; i < 30; i++) {
          c.add(i % 3 == 0 || i < 5 ? _lost : _packet(i));
        }
        c.close();
        r.letGo(id);
        r.t.elapse(const Duration(seconds: 1));
        final p = r.puts(id).single;
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '声音断断续续', '离手机近一点，再说一遍。'));
        expect(r.stt.got, isEmpty);
        final s = r.traces(TraceName.pttRecv).single;
        expect((s.ok, s.b, s.s), (false, 13, ClipErr.badHash));
        expect(r.list, isEmpty, reason: '什么都没听清的不往对话里放');
      }),
    );

    test(
      '缺一两包照办，缺的地方跳过去',
      () => rig((r) {
        r.hears('明天三点交报告');
        final id = r.hold();
        final c = r.w.bus.voices[1]!;
        for (var i = 0; i < 30; i++) {
          c.add(i == 7 || i == 20 ? _lost : _packet(i));
        }
        c.close();
        r.letGo(id);
        r.t.elapse(const Duration(seconds: 1));
        expect(r.puts(id).last.phase, EAiPhase.result);
        expect(demuxOggOpus(r.stt.got.single).packets, hasLength(28));
        expect(r.traces(TraceName.pttRecv).single.b, 2);
      }),
    );

    test(
      '一包都没收到',
      () => rig((r) {
        final id = r.hold();
        r.voice(id, packets: 0);
        r.letGo(id);
        r.t.elapse(const Duration(seconds: 1));
        expect(r.puts(id).single.head, '声音断断续续');
      }),
    );

    test(
      '太短',
      () => rig((r) {
        final id = r.hold();
        r.voice(id, packets: 10);
        r.letGo(id, ms: 1100);
        r.t.elapse(const Duration(seconds: 1));
        final p = r.puts(id).single;
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '太短了', '没听清，没存。按住 AI 键再说一遍，说完再松开。'));
        expect(r.stt.got, isEmpty);
        expect(r.list, isEmpty);
      }),
    );

    test(
      '没人说话',
      () => rig((r) {
        final p = r.say('');
        expect((p.phase, p.head), (EAiPhase.fail, '没听到声音'));
        expect(r.list, isEmpty);
        expect(r.board, isEmpty);
        final s = r.traces(TraceName.pttStt).single;
        expect((s.ok, s.b), (true, 0), reason: '识别服务没出错，只是没有字');
        r.say('明天三点交报告');
        expect(r.disk, hasLength(1), reason: '没听到的那条不留在盘上');
      }),
    );

    test(
      '静音时识别服务把热词吐出来：不当真',
      () => rig((r) {
        r.w.k.prefs.value = const Prefs(hotwords: ['品胜', '叫车']);
        expect(r.say('叫车，品胜。').head, '没听到声音');
        expect(r.trips.rides, isEmpty);
      }),
    );

    test(
      '太短、缺包的，边说边识别那条线要挂掉',
      () => rig((r) {
        final a = r.w.hub.stt = Live();
        final id = r.hold();
        r.voice(id, packets: 10);
        r.letGo(id, ms: 900);
        r.t.elapse(_ms * 100);
        expect(a.cancelled, isTrue);
      }),
    );
  });

  group('断在半路', () {
    test(
      '说到一半断线：这句不要了，连上后告诉背夹',
      () => rig((r) {
        final live = r.w.hub.stt = Live();
        final id = r.hold();
        r.w.bus.voices[1]!.add(_packet());
        r.down();
        r.t.elapse(const Duration(seconds: 1));
        expect(live.cancelled, isTrue);
        expect(r.puts(id), isEmpty);
        final s = r.traces(TraceName.pttRecv).single;
        expect((s.ok, s.s), (false, ClipError.linkLost));
        r.up();
        final p = r.puts(id).single;
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '没听完整', '说到一半断开了。靠近手机，再说一遍。'));
        expect(r.todos.all, hasLength(3));
      }),
    );

    test(
      '断了又连上，背夹换个编号从头再说：照常办，前半句不留痕迹',
      () => rig((r) {
        final id = r.hold();
        r.w.bus.voices[1]!.add(_packet());
        r.down();
        r.t.elapse(_ms * 100);
        // 背夹已经换了编号，原来那个它不认得了。
        r.w.bus.on_<AiPutReq>(
          (q) => q.reqId == id ? throw const BrainError('没有这一句。', code: ClipErr.notFound) : const Ack(),
        );
        r.up();
        expect(r.say('明天三点交报告').head, '交报告');
        expect([for (final e in r.list) e.heard], ['明天三点交报告']);
        expect(r.todos.all, hasLength(4));
        r
          ..down()
          ..up();
        expect(r.puts(id), hasLength(1), reason: '背夹说不认得了就不再发');
      }),
    );

    test(
      '声音流自己报错，错误名原样进埋点',
      () => rig((r) {
        final id = r.hold();
        r.w.bus.voices[1]!.addError(const BrainError('没有这段声音。', code: ClipErr.notFound));
        r.t.elapse(_ms * 100);
        expect(r.puts(id).single.head, '没听完整');
        expect(r.traces(TraceName.pttRecv).single.s, ClipErr.notFound);
      }),
    );

    test(
      '声音停了却一直没有「说完了」：等 4 秒，不能当成说完了去办',
      () => rig((r) {
        r.hears('叫车去机场');
        final id = r.hold();
        r.voice(id);
        r.t.elapse(const Duration(milliseconds: 3900));
        expect(r.puts(id), isEmpty);
        r.t.elapse(_ms * 200);
        expect(r.puts(id).single.head, '没听完整');
        expect(r.trips.rides, isEmpty);
      }),
    );

    test(
      '「说完了」到了、声音流没关：再等 2 秒就办',
      () => rig((r) {
        r.hears('明天三点交报告');
        final id = r.hold();
        for (var i = 0; i < 30; i++) {
          r.w.bus.voices[1]!.add(_packet(i));
        }
        r.letGo(id);
        r.t.elapse(const Duration(seconds: 3));
        expect(r.puts(id).last.head, '交报告');
      }),
    );

    test(
      '中途不要了：什么都不留，也不回话',
      () => rig((r) {
        final live = r.w.hub.stt = Live();
        final id = r.hold();
        r.w.bus.voices[1]!.add(_packet());
        r.letGo(id, cancelled: true);
        r.t.elapse(const Duration(seconds: 1));
        expect(r.puts(id), isEmpty);
        expect(r.list, isEmpty);
        expect(r.disk, isEmpty);
        expect(live.cancelled, isTrue);
        final s = r.traces(TraceName.pttRecv).single;
        expect((s.ok, s.s), (false, ClipErr.cancelled));
        expect(r.w.bus.busyBy, isEmpty);
      }),
    );
  });

  group('顺序乱、重复', () {
    test(
      '「说完了」比「开始说」先到',
      () => rig((r) {
        r.hears('明天三点交报告');
        r.letGo('rq-x');
        r.hold(req: 'rq-x');
        r.voice('rq-x');
        r.t.elapse(const Duration(seconds: 2));
        expect(r.puts('rq-x').last.head, '交报告');
      }),
    );

    test(
      '先到的是「不要了」',
      () => rig((r) {
        r.letGo('rq-x', cancelled: true);
        r.hold(req: 'rq-x');
        r.t.elapse(const Duration(seconds: 2));
        expect(r.puts(), isEmpty);
        expect(r.list, isEmpty);
      }),
    );

    test(
      '同一句「开始说」来两次：只听一次、只办一次',
      () => rig((r) {
        r.hears('加个待办买鸡蛋');
        r.hold(req: 'rq-x');
        r.hold(req: 'rq-x');
        r.voice('rq-x');
        r.letGo('rq-x');
        r.letGo('rq-x');
        r.t.elapse(const Duration(seconds: 2));
        expect(r.stt.got, hasLength(1));
        expect(r.todos.all.where((t) => t.title == '买鸡蛋'), hasLength(1));
        expect(r.puts('rq-x').where((p) => p.phase == EAiPhase.result), hasLength(1));
      }),
    );

    test(
      '办完以后又来一次：把结果再说一遍，不重办、不重复留记录',
      () => rig((r) {
        r.say('明天有什么会');
        expect(r.puts('rq-1').last.record, ERecKind.chat);
        r.hold(req: 'rq-1');
        r.t.elapse(const Duration(seconds: 2));
        final all = r.puts('rq-1').where((p) => p.phase == EAiPhase.result).toList();
        expect(all, hasLength(2));
        expect((all[1].head, all[1].record), (all[0].head, null));
        expect(r.stt.got, hasLength(1));
        expect(r.list, hasLength(1));
      }),
    );

    test(
      '奇怪的编号换成固定算出来的，来两次还是同一条',
      () => rig((r) {
        const odd = '../../etc/passwd';
        r.hears('明天三点交报告');
        r.hold(req: odd);
        r.voice(odd);
        r.letGo(odd);
        r.t.elapse(const Duration(seconds: 2));
        expect(r.puts(odd).last.head, '交报告');
        expect(r.top.id, matches(RegExp(r'^rq-[0-9a-f]{16}$')));
        r.hold(req: odd);
        r.t.elapse(const Duration(seconds: 1));
        expect(r.list, hasLength(1));
      }),
    );
  });

  test(
    '听写、打给对方的话、录音字幕不归这里，看到就跳过',
    () => rig((r) {
      for (final kind in [EVoiceKind.listen, EVoiceKind.callNote, EVoiceKind.caption]) {
        r.hold(kind: kind);
      }
      r.t.elapse(const Duration(seconds: 30));
      expect(r.puts(), isEmpty);
      expect(r.list, isEmpty);
      expect(r.w.bus.voices, isEmpty, reason: '声音留给该听的人，取一次就没了');
      expect(r.w.bus.busyBy, isEmpty);
    }),
  );

  test(
    '正在听、正在办的时候占着连接，办完放开',
    () => rig((r) {
      r.hears('明天三点交报告');
      final id = r.hold();
      expect(r.w.bus.busyBy, {'voice'});
      r.voice(id);
      r.letGo(id);
      expect(r.w.bus.busyBy, {'voice'});
      r.t.elapse(const Duration(seconds: 2));
      expect(r.w.bus.busyBy, isEmpty);
    }),
  );

  group('识别没成', () {
    test(
      '没填语音服务：告诉他去填；填好以后在手机上再办一次',
      () => rig((r) {
        r.w.hub.stt = null;
        final p = r.say('明天三点交报告');
        expect((p.phase, p.head), (EAiPhase.fail, '先在手机上填语音服务的 key'));
        expect(p.btns!.single.toJson(), {'label': '去手机上填', 'run': 'open_phone', 'arg': 'setup:bailian'});
        final s = r.traces(TraceName.pttStt).single;
        expect((s.ok, s.s), (false, 'notConfigured'));

        expect((r.top.st, r.top.heard, r.top.canAgain), (TalkSt.failed, '', true));
        expect(r.w.store.files.keys, contains('talk/rq-1.ogg'));
        expect(r.board, isEmpty, reason: '没听清的不放到背夹的对话里');

        r.w.hub.stt = r.stt;
        r.hears('明天三点交报告');
        r.run(() => r.m.again('rq-1'));
        r.t.elapse(const Duration(seconds: 2));
        expect((r.top.id, r.top.st, r.top.head), ('rq-1', TalkSt.done, '交报告'));
        expect(r.w.store.files.keys, isNot(contains('talk/rq-1.ogg')), reason: '听成了就不留声音');
      }),
    );

    test(
      '识别服务报错',
      () => rig((r) {
        final id = r.hold();
        r.hears(svcErr(ServiceErr.auth, '语音服务的 key 不对。去手机上重新填一下。', who: ServiceId.bailian));
        r.voice(id);
        r.letGo(id);
        r.t.elapse(const Duration(seconds: 2));
        final p = r.puts(id).last;
        expect((p.phase, p.head, p.body), (EAiPhase.fail, '语音服务的 key 不对', '去手机上重新填一下。'));
        expect(p.btns!.single.arg, 'setup:bailian');
      }),
    );

    test(
      '识别慢：8 秒说还在想，15 秒放弃，一共不到 20 秒给出结果',
      () => rig((r) {
        final at = <(int, EAiPhase, String?)>[];
        final id = r.hold();
        r.hears('明天三点交报告');
        r.stt.took = const Duration(seconds: 40);
        r.voice(id);
        final t0 = r.now;
        r.w.bus.on_<AiPutReq>((q) {
          at.add((r.now.difference(t0).inSeconds, q.phase, q.head));
          return const Ack();
        });
        r.letGo(id);
        r.t.elapse(const Duration(seconds: 60));
        expect(at, [(8, EAiPhase.thinking, '还在想，再等一下'), (15, EAiPhase.fail, '这次没成，再说一遍')]);
        expect(r.puts(id).last.body, contains('再办一次'));
        expect(r.todos.all, hasLength(3), reason: '迟到的识别结果不作数');
        expect(r.top.canAgain, isTrue);
      }),
    );

    test(
      '等的时候手机时间被拨走一小时，照样准时',
      () => rig((r) {
        final id = r.hold();
        r.hears('明天三点交报告');
        r.stt.took = const Duration(seconds: 3);
        r.voice(id);
        r.letGo(id);
        r.t.elapse(const Duration(seconds: 1));
        r.w.skew = const Duration(hours: -1);
        r.t.elapse(const Duration(seconds: 3));
        expect(r.puts(id).last.head, '交报告');
        for (final s in r.w.trace.steps) {
          expect(s.a ?? 0, inInclusiveRange(-3600000, 60000));
        }
      }),
    );
  });

  group('结果没送到', () {
    test(
      '办完了才断线：两分钟内连上补发，留进记录的标记也带着',
      () => rig((r) {
        r.hears('明天有什么会');
        final id = r.hold();
        r.voice(id);
        r.letGo(id);
        r.down();
        r.t.elapse(const Duration(seconds: 30));
        expect(r.puts(id), isEmpty);
        expect((r.top.st, r.top.heard), (TalkSt.done, '明天有什么会'));
        r.up();
        final p = r.puts(id).single;
        expect((p.phase, p.head, p.record), (EAiPhase.result, '10:00 · 客户拜访', ERecKind.chat));
        expect([for (final s in r.traces(TraceName.pttReply)) s.ok], [false, true]);
        r
          ..down()
          ..up();
        expect(r.puts(id), hasLength(1), reason: '送到过的不再送');
      }),
    );

    test(
      '隔久了不再弹到背夹上，只留在对话里',
      () => rig((r) {
        r.hears('明天有什么会');
        final id = r.hold();
        r.voice(id);
        r.letGo(id);
        r.down();
        r.t.elapse(const Duration(minutes: 3));
        r.up();
        expect(r.puts(id), isEmpty);
        expect(r.board.keys, {id, '${id}q'});
      }),
    );

    test(
      '背夹说不认得这句了：不再发',
      () => rig((r) {
        r.w.bus.on_<AiPutReq>((_) => throw const BrainError('没有这一句。', code: ClipErr.notFound));
        r.say('明天三点交报告');
        final n = r.puts().length;
        r
          ..down()
          ..up();
        expect(r.puts(), hasLength(n));
      }),
    );
  });
}

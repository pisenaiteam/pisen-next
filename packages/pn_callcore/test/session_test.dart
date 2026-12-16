import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:fake_async/fake_async.dart';
import 'package:pn_callcore/pn_callcore.dart';
import 'package:test/test.dart';

import 'util/mem_store.dart';

const _cfg = {'answer_when': 'always', 'answer_sec': 6, 'disclose': false};

/// `SHOW=1` 时把量出来的数也打出来。
final _show = Platform.environment.containsKey('SHOW') ? print : printOnFailure;

Matcher _code(Object code) => throwsA(isA<CoreError>().having((e) => e.code, 'code', code));

CallStart _ring({String id = 'c1', String number = '13912345678', Map<String, Object?> cfg = _cfg}) =>
    CallStart(callId: id, backend: 'phone', number: number, can: 1023, cfg: cfg);
CallStart _picked({String id = 'c1', String number = '13912345678'}) =>
    CallStart(callId: id, backend: 'relay', number: number, can: 1023, cfg: _cfg, answered: true);

String _reply(String say, {String act = 'continue', String intent = '其他', double conf = 0.9}) => jsonEncode({
  'say': say,
  'action': act,
  'intent': intent,
  'confidence': conf,
  'caller_mood': '平静',
  'next': 'none',
  'notes': {'caller': '', 'purpose': '', 'urgency': '低'},
  'risk': false,
});

void main() {
  late CallBook book;
  late MemStore store;
  setUp(() async => book = await CallBook.open(store = MemStore()));
  tearDown(() => book.dispose());

  test('晚一点再听，开头的输出也不丢', () async {
    final s = CallSession(book, _ring());
    await Future<void>.delayed(const Duration(milliseconds: 30));
    final got = <OutEvent>[];
    s.out.listen(got.add);
    await pumpEventQueue();
    final st = got.first as OutState;
    expect((st.phase, st.number, st.tier, st.demo), ('ringing', '13912345678', 'stranger', false));
    expect(st.handoffIn, const Duration(seconds: 6));
    s.dispose();
  });

  test('倒数由它自己计时，用真的时钟', () async {
    final s = CallSession(book, _ring(cfg: {..._cfg, 'answer_sec': 1}));
    final w = Stopwatch()..start();
    final op = await s.out.where((e) => e is OutPhone).first as OutPhone;
    expect(op.op, PhoneOp.handoff);
    expect(w.elapsedMilliseconds, inInclusiveRange(950, 3000));
    s.dispose();
  });

  test('接起来直接说第一句；回答、念完、挂断、纪要走一遍', () {
    fakeAsync((clock) {
      final got = <OutEvent>[];
      final s = CallSession(book, _picked(), clock: () => clock.elapsed.inMilliseconds)..out.listen(got.add);
      T next<T>() {
        clock.flushMicrotasks();
        final i = got.lastIndexWhere((e) => e is T);
        expect(i, isNonNegative, reason: '没有 $T');
        return got.removeAt(i) as T;
      }

      var say = next<OutSay>();
      expect((say.who, say.kind), ('ai', 'greeting'));
      s.said(say.id);
      s.hear('你好，美团外卖，放哪儿');
      final ask = next<OutAsk>();
      expect((ask.kind, ask.smart, ask.backup), ('reply', false, false));
      expect(ask.messages.first.role, 'system');
      expect(ask.messages.last, (role: 'user', text: '你好，美团外卖，放哪儿'));
      s.modelReply(ask.id, _reply('放门口就行，辛苦了，再见。', act: 'end', intent: '快递外卖', conf: 0.95));
      say = next<OutSay>();
      expect((say.text, say.kind), ('放门口就行，辛苦了，再见。', 'bye'));
      s.said(say.id);
      expect(next<OutPhone>().op, PhoneOp.hangup);
      s.phoneDone(PhoneOp.hangup, ok: true);
      s.ended('local');
      final first = next<OutSummary>();
      expect((first.isFinal, first.outcome), (false, 'AI 挂断'));
      expect(first.ops.first['op'], 'call_done');
      final ex = next<OutAsk>();
      expect((ex.kind, ex.smart), ('extract', true));
      s.modelReply(ex.id, '{"summary":["外卖放门口了"],"todos":[]}');
      final last = next<OutSummary>();
      expect(last.isFinal, isTrue);
      expect(last.lines, ['外卖放门口了']);
      expect([for (final l in last.transcript) l.who], ['ai', 'peer', 'ai']);
      next<OutOver>();
      s.dispose();
      clock.flushMicrotasks();
      expect(clock.pendingTimers, isEmpty, reason: '收掉以后不该还留着计时');
    });
  });

  test('收掉以后再喂什么都不理，流也结束了', () async {
    final s = CallSession(book, _picked());
    final all = s.out.toList();
    s.dispose();
    s
      ..dispose()
      ..info(number: '1')
      ..active('owner')
      ..ended('remote')
      ..hear('喂')
      ..hearFailed()
      ..talking(true)
      ..modelReply(1, 'x')
      ..modelFailed(1)
      ..said(1)
      ..phoneDone(PhoneOp.answer, ok: true)
      ..command('hangup')
      ..typing()
      ..link(false)
      ..note('补一句');
    expect((await all).whereType<OutSay>(), hasLength(1));
  });

  test('晚到的、认不得的回音不起作用', () async {
    final s = CallSession(book, _picked());
    final got = <OutEvent>[];
    s.out.listen(got.add);
    await pumpEventQueue();
    got.clear();
    s
      ..modelReply(999, _reply('不该说这句'))
      ..modelFailed(999)
      ..said(999)
      ..phoneDone(PhoneOp.takeover, ok: true);
    await pumpEventQueue();
    expect(got, isEmpty);
    s.dispose();
  });

  test('开始时交代得不对：说清是哪个字段', () {
    CallSession make({String id = 'c1', String backend = 'phone'}) =>
        CallSession(book, CallStart(callId: id, backend: backend));
    expect(() => make(id: ''), _code('bad_field:call_id'));
    expect(() => make(id: '有空 格'), _code('bad_field:call_id'));
    expect(() => make(id: 'a' * 33), _code('bad_field:call_id'));
    expect(() => make(backend: 'sip'), _code('bad_field:backend'));
  });

  test('事件不对抛错，这一通照常；结束的原因不认识，也是结束了', () async {
    final s = CallSession(book, _ring());
    final got = <OutEvent>[];
    s.out.listen(got.add);
    expect(() => s.active('nobody'), _code('bad_field:by'));
    expect(() => s.said(0), _code('bad_field:id'));
    s.active('ai');
    await pumpEventQueue();
    expect(got.whereType<OutSay>(), hasLength(1));
    expect(() => s.ended('随便'), _code('bad_field:reason'));
    await pumpEventQueue();
    expect(got.whereType<OutState>().last.phase, 'ended');
    s.dispose();
  });

  test('半个表情、空字符也喂得进去，不抛', () async {
    final s = CallSession(book, _picked());
    final got = <OutEvent>[];
    s.out.listen(got.add);
    await pumpEventQueue();
    s
      ..said(got.whereType<OutSay>().last.id)
      ..hear('你好\ud83d，顺丰 😀 \\ud83d \u0001')
      ..info(name: '老\udc00王', contact: true);
    await pumpEventQueue();
    expect(got.whereType<OutLine>().last.text, '你好\ufffd，顺丰 😀 \\ud83d \u0001');
    expect(got.whereType<OutState>().last.name, '老\ufffd王');
    s.dispose();
    await book.edit((e) => e.setHotwords(['半\ud83d个']));
    expect(book.data.hotwords, ['半\ufffd个']);
  });

  test('模拟来电一律是演示，什么都不往配置簿里记', () async {
    final s = CallSession(
      book,
      const CallStart(callId: 'sim1', backend: 'sim', number: '13912345678', can: 1023, cfg: _cfg),
    );
    final got = <OutEvent>[];
    s.out.listen(got.add);
    s.ended('remote');
    await pumpEventQueue();
    expect(got.whereType<OutState>().every((e) => e.demo), isTrue);
    expect(got.whereType<OutSummary>().map((e) => e.ops), everyElement(isEmpty));
    s.dispose();
  });

  test('通话中改配置、收掉配置簿，这一通还用开始时的那份', () async {
    final s = CallSession(book, _picked());
    final got = <OutEvent>[];
    s.out.listen(got.add);
    await book.edit((e) => e.removeScene(book.data.scenes.firstWhere((x) => x.intent == 'delivery').id));
    expect(store.text, isNot(contains('外卖放门口')));
    book.dispose();
    await pumpEventQueue();
    s.said(got.whereType<OutSay>().last.id);
    s.hear('美团外卖，放哪');
    await pumpEventQueue();
    expect(got.whereType<OutAsk>().last.messages.first.text, contains('外卖（放门口就行，不用敲门。）'));
    s.dispose();
  });

  test('上百通同时进行，各说各的', () async {
    const n = 200;
    final all = [
      for (var i = 0; i < n; i++) CallSession(book, _picked(id: 'c$i', number: '139${'$i'.padLeft(8, '0')}')),
    ];
    final got = [for (final _ in all) <OutEvent>[]];
    for (final (i, s) in all.indexed) {
      s.out.listen(got[i].add);
    }
    await pumpEventQueue();
    for (final (i, s) in all.indexed) {
      s.said(got[i].whereType<OutSay>().last.id);
      s.hear('我是第 $i 个');
    }
    await pumpEventQueue();
    for (final (i, s) in all.indexed.toList().reversed) {
      final ask = got[i].whereType<OutAsk>().single;
      expect(ask.messages.last.text, '我是第 $i 个');
      s.modelReply(ask.id, _reply('第 $i 个您说。'));
    }
    await pumpEventQueue();
    for (final (i, s) in all.indexed) {
      expect(got[i].whereType<OutSay>().last.text, '第 $i 个您说。');
      s.dispose();
    }
  });

  test('带进来的内容不会从 toString 漏到日志里', () async {
    final s = CallSession(book, _picked());
    final got = <OutEvent>[];
    s.out.listen(got.add);
    await pumpEventQueue();
    s.said(got.whereType<OutSay>().last.id);
    s.hear('我是张建强，尾号6688');
    s.ended('remote');
    await pumpEventQueue();
    expect(got.whereType<OutSummary>(), isNotEmpty);
    for (final e in got) {
      expect('$e', isNot(matches('张建强|6688|139|喂')));
    }
    s.dispose();
  });

  test('忘了收的也会被回收：内存不会一直涨', () async {
    // 一通连带配置约 30 KB（C 里分配的）。不回收的话两万通要多占 600 MB 以上
    Future<void> round(int n) async {
      for (var i = 0; i < n; i++) {
        CallSession(book, _picked(id: 'g$i')).ended('remote');
        if (i % 200 == 0) await Future<void>.delayed(Duration.zero);
      }
    }

    await round(2000);
    final before = ProcessInfo.currentRss;
    await round(20000);
    final grown = (ProcessInfo.currentRss - before) ~/ (1 << 20);
    _show('多占了 $grown MB');
    expect(grown, lessThan(200));
  }, timeout: const Timeout(Duration(minutes: 3)));

  test('喂一次不超过几毫秒，不卡界面', () async {
    // 最坏的情形：聊了很多轮、对方每句都很长、常备指令和名单都装满
    final had = book.data.scenes.length;
    await book.edit((e) {
      for (var i = had; i < 32; i++) {
        e.putScene(BookScene(name: '指令$i', instruction: '第$i类来电照这个办，说清楚再挂。', keywords: ['词$i']));
      }
      for (var i = 0; i < 450; i++) {
        e.putPerson(BookPerson(number: '137${'$i'.padLeft(8, '0')}', name: '某人$i', tier: 'known'));
      }
    });
    final s = CallSession(book, _picked());
    final got = <OutEvent>[];
    s.out.listen(got.add);
    final us = <int>[];
    void timed(void Function() f) {
      final w = Stopwatch()..start();
      f();
      us.add(w.elapsedMicroseconds);
    }

    await pumpEventQueue();
    for (var i = 0; i < 60; i++) {
      for (final say in got.whereType<OutSay>().toList()) {
        timed(() => s.said(say.id));
      }
      got.clear();
      timed(() => s.hear('第$i句，${'我跟你说这个事情其实挺复杂的，你听我慢慢讲。' * 40}'));
      await pumpEventQueue();
      for (final a in got.whereType<OutAsk>().toList()) {
        timed(() => s.modelReply(a.id, _reply('嗯，第$i件事我记下了，您接着说。', intent: '工作')));
      }
      await pumpEventQueue();
      if (got.any((e) => e is OutPhone)) break;
    }
    timed(() => s.ended('remote'));
    us.sort();
    _show('${us.length} 次，最慢 ${us.last} 微秒，中位 ${us[us.length ~/ 2]} 微秒');
    expect(us[us.length ~/ 2], lessThan(4000));
    s.dispose();
  });
}

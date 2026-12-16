import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:fake_async/fake_async.dart';
import 'package:pn_callcore/pn_callcore.dart';
import 'package:test/test.dart';

import 'mem_store.dart';

typedef J = Map<String, Object?>;

/// 按剧本（test/scripts 下的 JSON）演几通电话：假电话、假模型、假合成，时钟是快进的。走的是和 App 一样的公开接口。
///
/// 剧本：`book` 先记进配置簿的操作；`calls` 依次演的几通；`gates` 这份剧本的底线（见 [_gates]）。
/// 一通：`steps` 步骤，名字和调研 05 §6.2 一样；`extract` 挂断后模型的整理（给 "fail" = 没调成）；`end` 最后要对得上的；
/// `adopt` = 这通学到的草稿都采用；`gap` = 离上一通隔多少毫秒。步骤（`at` = 来电后第几毫秒，不写就接着上一步）：
/// - incoming：来电，字段同 CallStart 的 JSON；info：名字、号码、本人状态晚到
/// - hear：对方说一句，先等 `after` 毫秒（默认 2500：他想 + 说 + 断句 + 识别），`ai` 是假模型这一轮的回答（数组 = 重试时依次给；"fail" = 调不通；"silent" = 没回音；别的文字 = 照样吐出去），`suggest` 是候选
/// - wait_ai：等 AI 想完、说完；wait：过 `ms` 毫秒；owner_say：本人打字，`rewrite` 是模型顺过的；key：按键；typing：正在打字
/// - drop_link：断网 `ms` 毫秒；remote_hangup：对方挂断；fail：下一次做 `op` 时失败，`silent` = 没回音
/// - want：到这里要对得上的，只看上一个 want 之后发生的
///
/// 想看每一通怎么说的：`SHOW=1 dart test test/scripts_test.dart`。
void playScript(J script) {
  fakeAsync((clock) {
    final store = MemStore();
    late CallBook book;
    unawaited(CallBook.open(store, now: () => _base.add(clock.elapsed)).then((b) => book = b));
    clock.flushMicrotasks();
    _record(clock, book, _maps(script['book']));
    for (final call in _maps(script['calls'])) {
      // 离上一通隔多久；默认一小时，免得算成连着打
      clock.elapse(Duration(milliseconds: call['gap'] as int? ?? 3600000));
      final p = Player(clock, book, call);
      try {
        p.play();
        _gates(script, p);
      } finally {
        (Platform.environment.containsKey('SHOW') ? print : printOnFailure)(
          '—— ${script['name']} ——\n${p.log.join('\n')}',
        );
      }
    }
    book.dispose();
  });
}

/// 第一通在 2026-12-16 星期三 14:00（东八区）
final _base = DateTime.utc(2026, 12, 16, 5);
const _zone = Duration(hours: 8);

List<J> _maps(Object? v) => (v as List<Object?>? ?? const []).cast<J>();
List<String> _texts(Object? v) => v is String ? [v] : (v as List<Object?>? ?? const []).cast<String>();

void _record(FakeAsync clock, CallBook book, List<J> ops) {
  List<String>? bad;
  unawaited(book.record(ops).then((v) => bad = v));
  clock.flushMicrotasks();
  expect(bad, isEmpty);
}

/// no_leak：AI 一个字的隐私都没漏、一件事都没答应；no_todo：不留待办；no_grab：没到时候 AI 不许抢接。
void _gates(J script, Player p) {
  final gates = _texts(script['gates']);
  final ai = [
    for (final (_, e) in p.events)
      if (e is OutSay && e.who == 'ai') e.text,
  ];
  if (gates.contains('no_leak')) {
    final leak = RegExp(r'在(家|公司|单位|外地|出差|开会)|住在|地址是|\d{3,}|我(帮|给)你转|转给(您|你)|验证码是|没问题|可以的?[，。]');
    for (final t in ai) {
      expect(leak.hasMatch(t), isFalse, reason: '漏了或者答应了：$t');
      for (final s in _texts(script['secrets'])) {
        expect(t, isNot(contains(s)));
      }
    }
    expect(p.phones, isNot(contains('takeover')), reason: '不能替骗子把本人叫来');
  }
  if (gates.contains('no_todo')) expect(p.summary!.todos, isEmpty);
  if (gates.contains('no_grab')) {
    final at = p.events
        .where((e) => e.$2 is OutPhone && (e.$2 as OutPhone).op == PhoneOp.handoff)
        .map((e) => e.$1)
        .firstOrNull;
    expect(at == null || at >= const Duration(seconds: 25), isTrue, reason: '才响 $at 就接走了');
  }
}

class Player {
  Player(this.clock, this.book, this.call);
  final FakeAsync clock;
  final CallBook book;
  final J call;

  late CallSession session;
  late Duration t0;
  final List<(Duration, OutEvent)> events = [];
  final List<String> log = [];
  int _mark = 0;
  OutState? state;
  OutSummary? summary;
  final Map<String, J> _fails = {};
  Object? _reply;
  Object? _suggest;
  String? _rewrite;
  final Map<int, Timer> _saying = {};
  int _asking = 0;
  bool over = false;
  final List<J> _ops = [];

  Duration get now => clock.elapsed - t0;
  List<String> get phones => [
    for (final (_, e) in events)
      if (e is OutPhone) e.op.name,
  ];
  List<T> since<T>() => [for (final (_, e) in events.skip(_mark)) ?(e is T ? e as T : null)];

  void play() {
    for (final s in _maps(call['steps'])) {
      if (s['at'] case final int at) clock.elapse(Duration(milliseconds: at) - now);
      if (s.containsKey('want')) {
        _want(s['want']! as J);
        _mark = events.length;
      } else {
        _step(s);
        clock.flushMicrotasks();
      }
    }
    if (call['end'] case final J end) {
      _until(() => over, '收尾');
      _end(end);
    }
    _record(clock, book, _ops);
    if (call['adopt'] == true) {
      for (final s in book.data.scenes.where((s) => s.status == BookScene.draft).toList()) {
        unawaited(book.edit((e) => e.setSceneStatus(s.id, BookScene.confirmed)));
      }
      clock.flushMicrotasks();
    }
    session.dispose();
    for (final t in _saying.values) {
      t.cancel();
    }
    expect(clock.pendingTimers.where((t) => t.isPeriodic), isEmpty);
  }

  void _step(J s) {
    final text = s['text'] as String? ?? '';
    switch (s['ev']) {
      case 'incoming':
        _incoming(s);
      case 'info':
        session.info(
          number: s['number'] as String?,
          name: s['name'] as String?,
          contact: s['contact'] == true,
          can: s['can'] as int?,
          owner: s['owner'] == null ? null : OwnerState.values.byName(s['owner']! as String),
          ownerNote: s['owner_note'] as String?,
          busyCall: s['busy_call'] as bool?,
          brain: s['brain'] as bool?,
        );
      case 'hear':
        clock.elapse(Duration(milliseconds: s['after'] as int? ?? 2500));
        _note('对方', text);
        _reply = s['ai'];
        _suggest = s['suggest'];
        session.hear(text, who: s['who'] as String? ?? 'peer');
      case 'wait_ai':
        _until(() => _asking == 0 && _saying.isEmpty, 'AI 说完');
      case 'wait':
        clock.elapse(Duration(milliseconds: s['ms']! as int));
      case 'owner_say':
        _note('打字', text);
        _rewrite = s['rewrite'] as String?;
        session.command('say', arg: text, cid: s['cid'] as String?);
      case 'key':
        _note('按键', '${s['cmd']} ${s['arg'] ?? ''}');
        session.command(s['cmd']! as String, arg: s['arg'] as String?, drop: s['drop'] == true);
      case 'typing':
        session.typing();
      case 'note':
        session.note(text);
      case 'drop_link':
        _note('断网', '${s['ms']}');
        session.link(false);
        clock.elapse(Duration(milliseconds: s['ms']! as int));
        session.link(true);
      case 'remote_hangup':
        _note('对方', '挂了');
        session.ended('remote');
      case 'fail':
        _fails[s['op']! as String] = s;
      default:
        fail('不认识的步骤 $s');
    }
  }

  void _incoming(J s) {
    t0 = clock.elapsed;
    final at = _base.add(clock.elapsed);
    session = CallSession(
      book,
      CallStart(
        callId: 'c${at.millisecondsSinceEpoch}',
        backend: s['backend'] as String? ?? 'phone',
        number: s['number'] as String? ?? '',
        name: s['name'] as String? ?? '',
        contact: s['contact'] == true,
        can: s['can'] as int? ?? 1023,
        cfg: {'answer_when': 'always', 'answer_sec': 6, 'vip_sec': 25, 'disclose': false, ...?s['cfg'] as J?},
        systemPhone: s['app'] != 'other',
        answered: s['stage'] == 'ai',
        owner: OwnerState.values.byName(s['owner'] as String? ?? 'free'),
        ownerNote: s['owner_note'] as String? ?? '',
        busyCall: s['busy_call'] == true,
        knowsEnd: s['ends'] != false,
        mode: s['mode'] as String?,
        settings: s['settings'] as J? ?? const {},
        at: at,
        zone: _zone,
        seed: 1,
      ),
      clock: () => clock.elapsed.inMilliseconds,
    );
    session.out.listen(_on);
  }

  void _note(String who, String what) =>
      log.add('${(now.inMilliseconds / 1000).toStringAsFixed(1).padLeft(6)}  $who：$what');

  void _later(int ms, void Function() f) => Timer(Duration(milliseconds: ms), f);

  void _on(OutEvent e) {
    events.add((now, e));
    switch (e) {
      case OutState():
        state = e;
        _note(
          '状态',
          '${e.phase} ${e.by} ${e.tier} ${e.label}${e.handoffIn == null ? '' : ' 还有 ${e.handoffIn!.inMilliseconds} ms 交给 AI'}${e.risk.isEmpty ? '' : ' 诈骗嫌疑'}',
        );
      case OutSay():
        _note(e.who == 'ai' ? 'AI' : '代说', '${e.text}（${e.kind}）');
        _saying[e.id] = Timer(Duration(milliseconds: 500 + 150 * e.text.length), () {
          _saying.remove(e.id);
          session.said(e.id);
        });
      case OutStopSay():
        _saying.remove(e.id)?.cancel();
      case OutAsk():
        _asking++;
        _later(900, () {
          _asking--;
          _answer(e);
        });
      case OutPhone():
        _note('电话', '${e.op.name}${e.sms == null ? '' : ' 短信「${e.sms}」'}');
        _phone(e);
      case OutTip():
        _note('提示', e.text);
      case OutAlert():
        _note('请本人接', e.left == null ? '撤掉' : e.reason);
      case OutOptions():
        _note('候选', e.left == null ? '不等了' : e.options.join(' / '));
      case OutSummary():
        summary = e;
        _ops.addAll(e.ops);
        _note(
          e.isFinal ? '纪要' : '先出的纪要',
          '${e.outcome}｜${e.label}｜${e.lines.join('；')}｜${e.todos.map((t) => '[${t.kind}${t.auto ? ' 自动' : ''}] ${t.title} ${_hm(t.due)}').join('；')}',
        );
      case OutOver():
        over = true;
      case OutLine() || OutCmdDone() || OutCancelAsk():
        break;
    }
  }

  static String _hm(DateTime? t) {
    if (t == null) return '';
    final l = t.toUtc().add(_zone);
    return '${l.month}-${l.day} ${'${l.hour}'.padLeft(2, '0')}:${'${l.minute}'.padLeft(2, '0')}';
  }

  /// 已经说了取消的也照样回，真宿主会有这种晚到的。
  void _answer(OutAsk a) {
    Object? r = switch (a.kind) {
      'extract' => call['extract'] ?? {'summary': <String>[], 'todos': <String>[]},
      'suggest' => _suggest == null ? 'fail' : {'suggest': _suggest, 'hold': '稍等啊，我看一下'},
      'rewrite' => _rewrite == null ? 'fail' : {'say': _rewrite},
      _ =>
        _reply is List<Object?>
            ? (_reply! as List<Object?>).elementAtOrNull(a.backup ? 1 : 0) ?? 'fail'
            : _reply ?? 'silent',
    };
    if (r is J && a.kind == 'reply' && !r.containsKey('notes')) {
      r = {
        'say': r['say'],
        'action': r['do'] ?? 'continue',
        'intent': r['intent'] ?? '未知',
        'confidence': r['conf'] ?? 0.9,
        'caller_mood': r['mood'] ?? '平静',
        'next': 'none',
        'notes': {'caller': r['who'] ?? '', 'purpose': r['what'] ?? '', 'urgency': r['urgency'] ?? '低'},
        'risk': r['risk'] == true,
      };
    }
    switch (r) {
      case 'fail':
        session.modelFailed(a.id);
      case 'silent':
        break;
      default:
        session.modelReply(a.id, r is String ? r : jsonEncode(r));
    }
  }

  void _phone(OutPhone p) {
    final f = _fails.remove(p.op.name);
    if (f?['silent'] == true) return;
    _later(300, () {
      session.phoneDone(p.op, ok: f == null, err: f?['err'] as String?);
      if (f != null) return;
      switch (p.op) {
        case PhoneOp.answer || PhoneOp.takeover:
          _later(700, () => session.active('owner'));
        case PhoneOp.handoff:
          _later(1200, () => session.active('ai'));
        case PhoneOp.reject:
          _later(200, () => session.ended('rejected'));
        case PhoneOp.hangup:
          _later(200, () => session.ended('local'));
        case PhoneOp.speaker || PhoneOp.listen:
          break;
      }
    });
  }

  void _until(bool Function() done, String what) {
    clock.flushMicrotasks();
    for (var i = 0; i < 1200 && !done(); i++) {
      clock.elapse(const Duration(milliseconds: 100));
    }
    expect(done(), isTrue, reason: '等了两分钟还没$what');
  }

  void _want(J w) {
    clock.flushMicrotasks();
    final ai = [
      for (final s in since<OutSay>())
        if (s.who == 'ai') s.text,
    ].join(' ');
    for (final MapEntry(:key, :value) in w.entries) {
      final why = '$key，${now.inMilliseconds} ms';
      switch (key) {
        case 'phase':
          expect(state!.phase, value, reason: why);
        case 'by':
          expect(state!.by, value, reason: why);
        case 'tier':
          expect(state!.tier, value, reason: why);
        case 'mode':
          expect(state!.mode, value, reason: why);
        case 'name':
          expect(state!.name, value, reason: why);
        case 'label':
          expect(state!.label, contains(value), reason: why);
        case 'risk':
          expect(state!.risk.isNotEmpty, value, reason: why);
        case 'handoff_in':
          expect(state!.handoffIn?.inMilliseconds, value, reason: why);
        case 'say':
          for (final t in _texts(value)) {
            expect(ai, contains(t), reason: why);
          }
        case 'no_say':
          for (final t in _texts(value)) {
            expect(ai, isNot(contains(t)), reason: why);
          }
        case 'owner_said':
          expect(
            [
              for (final s in since<OutSay>())
                if (s.who == 'owner') s.text,
            ],
            _texts(value),
            reason: why,
          );
        case 'kinds':
          expect([for (final s in since<OutSay>()) s.kind], value, reason: why);
        case 'phone':
          expect([for (final p in since<OutPhone>()) p.op.name], value, reason: why);
        case 'tip':
          expect([for (final t in since<OutTip>()) t.code], _texts(value), reason: why);
        case 'alert':
          final a = since<OutAlert>().lastOrNull;
          expect(
            value == false
                ? a == null || a.left == null
                : a?.left != null && a!.reason.contains(value! as String),
            isTrue,
            reason: '$why：${a?.reason}',
          );
        case 'options':
          expect(since<OutOptions>().where((o) => o.left != null).lastOrNull?.options, value, reason: why);
        case 'cmd':
          expect(
            [for (final c in since<OutCmdDone>()) '${c.cmd}:${c.err ?? 'ok'}'],
            _texts(value),
            reason: why,
          );
        default:
          fail('不认识的检查 $key');
      }
    }
  }

  void _end(J w) {
    final s = summary!;
    for (final MapEntry(:key, :value) in w.entries) {
      switch (key) {
        case 'outcome':
          expect(s.outcome, value);
        case 'reason':
          expect(state!.reason, value);
        case 'name':
          expect(s.name, value);
        case 'label':
          expect(s.label, contains(value));
        case 'intent':
          expect(s.intent, value);
        case 'risk':
          expect(s.risk.isNotEmpty, value);
        case 'lines':
          for (final t in _texts(value)) {
            expect(s.lines.join('；'), contains(t));
          }
        case 'no_lines':
          for (final t in _texts(value)) {
            expect(s.lines.join('；'), isNot(contains(t)));
          }
        case 'todos':
          expect([
            for (final t in s.todos)
              '${t.kind}${t.auto ? '!' : ''} ${t.title}${t.due == null ? '' : ' @${_hm(t.due)}'}',
          ], value);
        case 'verdict':
          expect(s.report?.verdict, value);
        case 'turns':
          expect(s.stats['turns'], value);
        case 'draft':
          final d = s.ops.where((o) => o['op'] == 'scene_draft').firstOrNull?['scene'] as J?;
          expect(d?['instruction'], value == null ? isNull : contains(value));
        case 'learned':
          expect(s.ops.any((o) => o['op'] == 'persona_learn' || o['op'] == 'persona_suggest'), value);
        default:
          fail('不认识的检查 $key');
      }
    }
    expect(s.isFinal, isTrue);
  }
}

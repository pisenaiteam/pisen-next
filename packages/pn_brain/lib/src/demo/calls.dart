/// 演示的来电助理：这台手机能做到哪些、来电设置、模拟来电。
/// 模拟来电照剧本走，字幕先半句后整句；能我来接、能打字让 AI 说、有急事会请你接。
library;

import 'dart:async';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import 'calls_data.dart';
import 'prefs.dart';
import 'records_data.dart';
import 'world.dart';

/// iPhone 上名字比来电晚到这么久（调研 05 第 6.2 节）。
const int _kNameMs = 1800;

/// 交给 AI 的那一下。
const int _kHandoffMs = 800;

/* 说话的节奏：旧 App 的演示是一两秒一句。 */
const int _kPeerMs = 1200;
const int _kHalfMs = 900;
const int _kAiMs = 1400;

/// 「我来打字」时等多久，不打就由 AI 自己答（旧固件的 typed_wait_s）。
const int _kTypedS = 15;

/// 有急事请你接，等多久（docs/03 的 K12）。
const int _kAlertS = 15;

/// 没人接、也不交给 AI 时，响多久算没接到（陈经理那通响了 25 秒）。
const int _kRingS = 25;

/// 讲完以后，「已结束」在屏上留多久。
const int _kEndedMs = 4000;

/// 挂断后多久整理好。
const int _kSumMs = 1800;

/// 协议里一通最多给 60 句（02a 的 call_lines_max）。
const int _kMaxLines = 60;
const int _kSayBytes = 240;

/// 名字、说明、拒接短信的字节数，拒接短信最多几条（02a 的 who.name、call_cfg.sms）。
const int _kNameBytes = 48;
const int _kNoteBytes = 120;
const int _kSmsBytes = 96;
const int _kMaxSms = 3;

/* 能力位，含义见 docs/02 第 10 节。 */
const int _ring = 1 << 0 | 1 << 1 | 1 << 3;
const int _withAi = 1 << 4 | 1 << 5 | 1 << 6 | 1 << 7 | 1 << 8;
const int _withMe = 1 << 4 | 1 << 8 | 1 << 9;

/// 一个人的特殊对待、常备指令各最多这么多条，再多列表放不下，待样机定。
const int _kMaxRules = 20;
const int _kMaxContacts = 50;

final class DemoCalls implements CallApi {
  DemoCalls(this.w) : config = Cell(kCallConfig) {
    if (w.seeded) setup.value = _seedSetup;
    abilities = Cell(_abilities());
  }

  final DemoWorld w;

  @override
  final Cell<LiveCall?> live = Cell(null);
  @override
  late final Cell<List<CallAbility>> abilities;
  @override
  final Cell<CallConfig> config;
  @override
  final Cell<CallSetup> setup = Cell(const CallSetup(persona: 'neutral'));
  @override
  final Cell<RelayView> relay = Cell(const RelayView());
  @override
  List<CallPersona> get personas => kPersonas;
  @override
  List<CallScript> get scripts => [for (final p in kCallPlays) p.script];

  static const CallSetup _seedSetup = CallSetup(
    owner: '林先生',
    persona: 'neutral',
    voice: kDemoVoice,
    rules: [
      CallRule('外卖', '放门口就行，不用敲门'),
      CallRule('快递', '放楼下门卫的货架上，别放快递柜'),
      CallRule('推销', '问清楚多少钱、签多久，再说不需要'),
      CallRule('面试', '请对方发邮件到 hr@pisen.example', on: false),
    ],
    contacts: [
      CallContact('妈妈', name: '妈妈', vip: true, note: '多响一会儿，有急事一定叫我'),
      CallContact('老张', name: '老张', note: '我来打字'),
      CallContact('170****4431', name: '冒充表弟的', block: true),
    ],
    hotwords: ['星河智能', '云帆包装', '物料清单'],
  );

  /// 没接到的那通，「今天」和记录里都有它。
  ({String id, String name, String number, DateTime at, String line}) get missed => missedCall(w.plan);

  /* 苹果只给「接」和「拒」两个动作（docs/03 第 3 节第 2 条），演示按 iPhone 写。 */
  List<CallAbility> _abilities() {
    // 来电是 iPhone 通过配对好的蓝牙告诉背夹的：配对没了，通知共享开着也没用。
    final lost = w.clip.phase == ClipPhase.unpaired;
    final seen = !lost && w.clip.view.value.notify.level == Level.ok;
    final need = lost ? '要先重新配对一次' : '要先绑好背夹';
    CallAbility voice(String key, String name, String text) => !w.connect.filled(ServiceId.bailian)
        ? CallAbility(key, name, false, '要先接上语音服务', fix: Fix.configure, arg: 'bailian')
        : !w.online
        ? CallAbility(key, name, false, '手机没网，连上后就能用')
        : CallAbility(key, name, true, text);
    return [
      seen
          ? const CallAbility('see', '看到谁打来', true, '通知共享打开着')
          : CallAbility('see', '看到谁打来', false, lost ? need : '绑好背夹，再允许通知共享就有', fix: Fix.connect),
      CallAbility('answer', '在背夹上接听', seen, seen ? '' : need, fix: seen ? Fix.none : Fix.connect),
      CallAbility('reject', '在背夹上拒接', seen, seen ? '' : need, fix: seen ? Fix.none : Fix.connect),
      const CallAbility('sms', '拒接并回短信', false, 'iPhone 不让别的 App 发短信，安卓手机上可以'),
      const CallAbility('hangup', '在背夹上挂断', false, 'iPhone 接通以后只能在手机上挂'),
      const CallAbility('dial', '回拨', true, '会打开拨号盘，由你自己拨出去'),
      voice('listen', '免提旁听，出字幕和纪要', '手机开免提，把背夹吸好'),
      voice('simulate', '模拟来电', '电话是假的，看看 AI 怎么接'),
      const CallAbility('relay', '云端代接', false, '还没开通。要一个转接号码和服务器'),
    ];
  }

  /// 绑上、解绑、填了 key 以后，能做的事会变。
  void publish() => abilities.value = _abilities();

  /* ---------------- 设置 ---------------- */

  @override
  Future<void> setConfig(CallConfig patch) async {
    final old = config.value;
    final j = {...old.toJson(), ...patch.toJson(), 'rev': (old.rev ?? 0) + 1};
    final sms = patch.sms;
    if (sms != null) {
      j['sms'] = [
        for (final s in sms.take(_kMaxSms))
          if (cut(s, _kSmsBytes).isNotEmpty) cut(s, _kSmsBytes),
      ];
    }
    config.value = CallConfig.fromJson(j);
  }

  @override
  Future<void> saveSetup(CallSetup s) async {
    if (!kPersonas.any((p) => p.id == s.persona)) {
      throw const BrainError('先选一个人设。', code: 'bad_persona');
    }
    setup.value = CallSetup(
      owner: cut(s.owner, _kNameBytes),
      persona: s.persona,
      voice: s.voice,
      opening: cut(s.opening, _kSayBytes),
      rules: [
        for (final r in s.rules.take(_kMaxRules))
          if (cut(r.when, _kNameBytes).isNotEmpty && cut(r.say, _kSayBytes).isNotEmpty)
            CallRule(cut(r.when, _kNameBytes), cut(r.say, _kSayBytes), on: r.on),
      ],
      contacts: [
        for (final c in s.contacts.take(_kMaxContacts))
          if (cut(c.match, _kNameBytes).isNotEmpty)
            CallContact(
              cut(c.match, _kNameBytes),
              name: cut(c.name, _kNameBytes),
              vip: c.vip && !c.block,
              block: c.block,
              note: cut(c.note, _kNoteBytes),
            ),
      ],
      hotwords: [
        for (final h in s.hotwords)
          if (cut(h, _kNameBytes).isNotEmpty) cut(h, _kNameBytes),
      ],
    );
  }

  static const BrainError _noKey = BrainError(
    '模拟来电要用语音服务。先去「连接与授权」填上百炼的 key。',
    fix: Fix.configure,
    arg: 'bailian',
    code: 'no_key',
  );

  @override
  Future<void> tryVoice(String voice, String text) async {
    if (cut(text, _kSayBytes).isEmpty) throw const BrainError('先写一句开场白，再试听。', code: 'empty');
    w.needNet();
    if (!w.connect.ok(ServiceId.bailian)) {
      throw const BrainError(
        '试听要用语音服务。先去「连接与授权」填上百炼的 key。',
        fix: Fix.configure,
        arg: 'bailian',
        code: 'no_key',
      );
    }
    await w.pause(kOverNet);
    w.say('演示里没有真的声音', '真的用起来，这里会用选好的声音念一遍。');
  }

  @override
  Future<void> setRelay(bool on) async {
    if (!on) return;
    throw const BrainError('云端代接还没开通，要先有转接号码和服务器。现在可以用「模拟来电」看看 AI 怎么接。', code: 'no_relay');
  }

  /* ---------------- 模拟来电 ---------------- */

  bool get busy => live.value != null && live.value!.phase != ECallPhase.ended;

  CallPlay? _play;
  bool _typed = false;

  /// 说到第几轮。
  int _turn = 0;
  int _seq = 0;
  bool _quiet = false;
  Timer? _next;
  Timer? _nameLate;
  Timer? _clock;
  int _talkS = 0;

  /// 已经有几通，编号里用。
  int _made = 0;

  /// 刚结束那通的记录，挂断后的几个按钮要找它。
  String? _lastId;

  void _put(
    LiveCall c, {
    ECallPhase? phase,
    String? name,
    String? label,
    ECallBy? by,
    int? can,
    List<CallLine>? lines,
    List<String> options = const [],
    DateTime? until,
    String? alert,
    bool? listening,
  }) => live.value = LiveCall(
    id: c.id,
    backend: ECallBackend.sim,
    phase: phase ?? c.phase,
    name: name ?? c.name,
    number: c.number,
    label: label ?? c.label,
    by: by ?? c.by,
    can: can ?? c.can,
    lines: lines ?? c.lines,
    options: options,
    optionsUntil: until,
    alert: alert,
    since: c.since,
    demo: true,
    listening: listening ?? c.listening,
  );

  void _then(int wait, void Function() f) {
    w.cancel(_next);
    _next = w.after(ms(wait), f);
  }

  @override
  Future<void> simulate({String? script}) async {
    if (busy) {
      throw const BrainError('正在演示一通电话。先挂断，再来一通。', code: 'busy');
    }
    final play = script == null ? kFreePlay : kCallPlays.where((p) => p.script.id == script).firstOrNull;
    if (play == null) throw const BrainError('这段来电已经没有了，换一段试试。', code: 'gone');
    if (!w.connect.filled(ServiceId.bailian)) throw _noKey;
    w.needNet();
    _clear();
    _play = play;
    _typed = play.typed;
    _turn = _seq = _talkS = 0;
    _quiet = false;
    final now = w.now();
    live.value = LiveCall(
      id: recId('p', now, (0xc001 + _made++).toRadixString(16)),
      backend: ECallBackend.sim,
      phase: ECallPhase.ringing,
      number: play.number,
      can: _ring,
      since: now,
      demo: true,
    );
    if (play.name.isNotEmpty) {
      _nameLate = w.after(ms(_kNameMs), () {
        final c = live.value;
        if (c != null && c.phase == ECallPhase.ringing) _put(c, name: play.name);
      });
    }
    final cfg = config.value;
    // 关了「让 AI 接」的，就一直响到没人接。
    if (cfg.answerWhen == ECallWhen.never) {
      _then(_kRingS * 1000, () => _end(ECallReason.missed));
    } else {
      final wait = play.vip ? cfg.vipSec ?? _kRingS : cfg.answerSec ?? _kRingS;
      _then(wait * 1000, _handoff);
    }
  }

  void _clear() {
    w.cancel(_next);
    w.cancel(_nameLate);
    w.cancel(_clock);
    _next = _nameLate = _clock = null;
  }

  void _handoff() {
    final c = live.value!;
    _put(c, phase: ECallPhase.handoff, name: _play!.name, by: ECallBy.ai, can: 0);
    _then(_kHandoffMs, () {
      _startClock();
      _put(live.value!, phase: ECallPhase.ai, can: _withAi);
      _line(ECallWho.ai, _opening());
      _then(_kPeerMs, _peerTurn);
    });
  }

  void _startClock() {
    w.cancel(_clock);
    _clock = w.every(const Duration(seconds: 1), () {
      _talkS++;
      return true;
    });
  }

  String _opening() {
    final own = setup.value.opening;
    if (own.isNotEmpty) return own;
    if (_play!.opening.isNotEmpty) return _play!.opening;
    final who = setup.value.owner.isEmpty ? '机主' : setup.value.owner;
    final me = config.value.disclose == false ? '助理' : ' AI 助理';
    return '你好，我是$who的$me，他这会儿不方便接。有什么事我帮你转告。';
  }

  void _line(ECallWho who, String text) {
    final c = live.value!;
    final all = [...c.lines.where((l) => !l.partial), CallLine(++_seq, who, text)];
    _put(c, lines: all.length > _kMaxLines ? all.sublist(all.length - _kMaxLines) : all);
  }

  /// 轮到对方说。剧本说完了，对方道别挂断。
  void _peerTurn() {
    final play = _play!;
    if (_turn >= play.turns.length) {
      // 自己当对方时没有剧本，等下一句。
      if (play.script.id.isEmpty) return;
      if (play.bye.isEmpty) return _end(ECallReason.local);
      return _speak(play.bye, () => _then(_kPeerMs, () => _end(ECallReason.remote)));
    }
    final t = play.turns[_turn];
    _speak(t.peer, () {
      if (_turn == 0) _put(live.value!, label: play.label);
      if (t.alert != null) return _urgent(t);
      _answerTurn(t);
    });
  }

  /// 对方说一句：先出前半句，再出整句。
  void _speak(String text, void Function() then) {
    final c = live.value!;
    // 按整个字切：表情在 Dart 里占两格，从中间切开就成了坏字，界面一画就崩。
    final all = text.runes.toList(), half = String.fromCharCodes(all.take(max(1, all.length ~/ 2)));
    _put(
      c,
      lines: [...c.lines.where((l) => !l.partial), CallLine(_seq + 1, ECallWho.peer, half, partial: true)],
    );
    _then(_kHalfMs, () {
      _line(ECallWho.peer, text);
      then();
    });
  }

  void _answerTurn(CallTurn t) {
    if (_typed && t.options.isNotEmpty) {
      _put(
        live.value!,
        options: t.options,
        until: w.now().add(const Duration(seconds: _kTypedS)),
      );
      // 到时间没人打字，AI 自己答，不让对方干等。
      _then(_kTypedS * 1000, () => _reply(t.ai));
    } else {
      _put(live.value!);
      _then(_kAiMs, () => _reply(t.ai));
    }
  }

  /// AI 说一句，接着轮到对方。
  void _reply(String text) {
    _line(ECallWho.ai, text);
    _turn++;
    _then(_kPeerMs, _peerTurn);
  }

  void _urgent(CallTurn t) {
    _put(
      live.value!,
      alert: t.alert,
      options: t.options,
      until: w.now().add(const Duration(seconds: _kAlertS)),
    );
    _then(_kAlertS * 1000, () => _reply(t.ai));
  }

  @override
  Future<void> peerSay(String text) async {
    final c = live.value;
    final said = cut(text, _kSayBytes);
    if (said.isEmpty) return;
    if (c == null || (c.phase != ECallPhase.ai && c.phase != ECallPhase.owner)) {
      throw const BrainError('电话还没接通。接通以后再替对方说话。', code: 'not_live');
    }
    if (c.phase == ECallPhase.owner) return _line(ECallWho.peer, said);
    // 剧本里那句已经说出来了，插完这一句接着往下走，不再说一遍。
    if (_turn < _play!.turns.length && _answered) _turn++;
    _speak(said, () {
      final hit = kFreeReplies.where((r) => RegExp(r.$1).hasMatch(said)).firstOrNull;
      if (hit != null && hit.$2.isNotEmpty) _put(live.value!, label: hit.$2);
      final reply = hit?.$3 ?? kFreeElse;
      _put(
        live.value!,
        options: _typed ? [reply, '稍等，我问一下他', '他晚点回你'] : const [],
        until: _typed ? w.now().add(const Duration(seconds: _kTypedS)) : null,
      );
      _then(_typed ? _kTypedS * 1000 : _kAiMs, () {
        _line(ECallWho.ai, reply);
        _then(_kPeerMs, _peerTurn);
      });
    });
  }

  @override
  Future<void> cmd(ECallCmd c, {String? text, List<int>? idx}) async {
    final now = live.value;
    switch (c) {
      case ECallCmd.todoAccept:
        final id = _lastId;
        if (id != null) await w.records.acceptTodos(id, idx ?? const [0]);
        return;
      case ECallCmd.dismiss:
        if (now?.phase == ECallPhase.ended) live.value = null;
        return;
      case ECallCmd.callback:
        return w.say('这是演示', '真的用起来，这里会打开拨号盘，由你自己拨出去。');
      case ECallCmd.note:
        final id = _lastId;
        final said = cut(text ?? '', _kSayBytes);
        if (id == null || said.isEmpty) return;
        return w.records.addNote(id, said);
      default:
        break;
    }
    if (now == null || now.phase == ECallPhase.ended) {
      throw const BrainError('这通电话已经结束了。', code: 'no_call');
    }
    final ringing = now.phase == ECallPhase.ringing;
    switch (c) {
      case ECallCmd.answer when ringing:
        _mine(now);
      case ECallCmd.takeover when now.phase == ECallPhase.ai || now.phase == ECallPhase.handoff:
        _mine(now);
      case ECallCmd.reject when ringing:
        _end(ECallReason.rejected);
      case ECallCmd.handoff when ringing:
        _handoff();
      case ECallCmd.silence when ringing:
        if (!_quiet) w.say('不响了', '对方听不出来，你可以接着决定接不接。');
        _quiet = true;
      case ECallCmd.hangup when !ringing:
        _end(ECallReason.local);
      case ECallCmd.say when now.phase == ECallPhase.ai:
        final said = cut(text ?? '', _kSayBytes);
        if (said.isEmpty) throw const BrainError('先写一句要说的话。', code: 'empty');
        // 照原话说，不改意思；这一轮就算答过了。
        _line(ECallWho.ai, said);
        if (_turn < _play!.turns.length && _answered) _turn++;
        _then(_kPeerMs, _peerTurn);
      case ECallCmd.mode when now.phase == ECallPhase.ai:
        _typed = !_typed;
        w.say(_typed ? '你来打字' : 'AI 自己答', _typed ? '点候选或打字，AI 用你的话说。' : '它会照你的常备指令回答。');
        // 对方那句还等着回，换成新的办法接着答。
        if (now.alert == null && _turn < _play!.turns.length && _answered) _answerTurn(_play!.turns[_turn]);
      case ECallCmd.listen when now.phase == ECallPhase.owner:
        _put(now, listening: !now.listening);
      case ECallCmd.speaker when !ringing:
        w.say('这是演示', '真的用起来，这里会切换手机的免提。');
      default:
        throw const BrainError('现在还不能这么做。', code: 'bad_state');
    }
  }

  /// 对方这一轮已经说出来了。还没说就抢着打字的，不算答过。
  bool get _answered {
    final last = live.value!.lines.where((l) => l.who == ECallWho.peer).lastOrNull;
    return last != null && last.text == _play!.turns[_turn].peer;
  }

  /// 本人接过去。接通以后说了什么，没有旁听就不知道。
  void _mine(LiveCall c) {
    _clear();
    _startClock();
    _put(c, phase: ECallPhase.owner, name: _play!.name, by: ECallBy.owner, can: _withMe);
  }

  void _end(ECallReason why) {
    final c = live.value!;
    final play = _play!;
    final byAi = c.by == ECallBy.ai;
    _clear();
    _put(c, phase: ECallPhase.ended, name: play.name, can: 0, listening: false);
    _next = w.after(ms(_kEndedMs), () {
      if (live.value?.phase == ECallPhase.ended) live.value = null;
    });
    _keep(live.value!, play, why, byAi);
  }

  /// 留一条通话记录，整理好以后「今天」里多一张卡。
  void _keep(LiveCall c, CallPlay play, ECallReason why, bool byAi) {
    _lastId = c.id;
    final said = [
      for (final l in c.lines)
        if (!l.partial) l,
    ];
    final who = play.name.isNotEmpty
        ? play.name
        : play.script.id.isEmpty
        ? '你扮演的对方'
        : c.number;
    final how = switch (why) {
      ECallReason.missed => '没接到',
      ECallReason.rejected => '你拒接了',
      _ when byAi => 'AI 接的，$_talkS 秒',
      _ => '你接的，$_talkS 秒',
    };
    // 说到一半就挂断的，不硬编摘要。
    final whole = byAi && play.turns.isNotEmpty && _turn >= play.turns.length;
    final todo = play.todo;
    final at = play.todoAt;
    RecordDetail make({required bool done}) => RecordDetail(
      row: RecordRow(
        id: c.id,
        kind: ERecKind.call,
        title: '$who · 模拟来电',
        start: c.since,
        dur: Duration(seconds: _talkS),
        stage: done ? RecStage.ready : RecStage.summarizing,
        level: done ? Level.plain : Level.busy,
        status: done ? '' : '正在整理这通电话',
        line: done ? (whole ? play.report.first : how) : '',
        todosLeft: done && whole && todo != null ? 1 : 0,
      ),
      lines: done && whole ? play.report : const [],
      todos: [
        if (done && whole && todo != null)
          MinuteItem(0, todo, due: at == null ? null : w.plan.soon(at.$1, at.$2)),
      ],
      body: [
        for (final l in said)
          '${switch (l.who) {
            ECallWho.peer => '对方',
            ECallWho.ai => '助理',
            _ => '我',
          }}：${l.text}',
      ].join('\n'),
      facts: ['这是演示，电话是假的', how, c.number, if (byAi) '声音没有留'],
      engine: byAi ? kEngine : '',
    );
    final short = why == ECallReason.missed || why == ECallReason.rejected;
    w.records.putCall(make(done: short));
    if (why == ECallReason.missed && config.value.missedTodo != false) _missedTodo(c.id, who);
    if (short) return w.today.putCall(c.id, who, c.number, c.since!, how, demo: true);
    w.after(ms(_kSumMs), () {
      final now = w.records.detail(c.id).value;
      // 整理的时候被删掉或清空了。
      if (now == null) return;
      final d = make(done: true), r = d.row;
      // 只填整理出来的几样：这一会儿里补的口述、改的标题都留着。
      w.records.putCall(
        now.edit(
          row: now.row.edit(
            stage: r.stage,
            level: r.level,
            status: r.status,
            line: r.line,
            todosLeft: r.todosLeft,
          ),
          lines: d.lines,
          todos: d.todos,
        ),
      );
      w.today.putCall(c.id, who, c.number, c.since!, r.line, demo: true);
    });
  }

  /// 没接到的自动记一条回电，能在设置里关。
  void _missedTodo(String id, String who) => w.todos.addFrom(
    TodoDraft('给$who回电话'),
    id: 'ct-${id.substring(1)}-0',
    src: TodoSrc(type: ESrcType.call, ref: 'call:$id'),
    from: '没接到的来电 ${fmtClock(w.now())}',
  );

  /// 导出用：来电怎么接、常备指令、特殊对待的人。来电记录在「记录」里。
  Map<String, Object?> exportJson() {
    final s = setup.value;
    return {
      'config': config.value.toJson(),
      'owner': s.owner,
      'persona': s.persona,
      'voice': s.voice,
      'opening': s.opening,
      'rules': [
        for (final r in s.rules) {'when': r.when, 'say': r.say, 'on': r.on},
      ],
      'contacts': [
        for (final c in s.contacts)
          {'match': c.match, 'name': c.name, 'vip': c.vip, 'block': c.block, 'note': c.note},
      ],
      'hotwords': s.hotwords,
    };
  }

  void wipe() {
    _clear();
    live.value = null;
    _play = null;
    _lastId = null;
    config.value = kCallConfig;
    setup.value = const CallSetup(persona: 'neutral');
    publish();
  }
}

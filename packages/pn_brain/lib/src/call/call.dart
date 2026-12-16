import 'dart:async';
import 'dart:convert';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:pn_callcore/pn_callcore.dart';
import '../api.dart';
import 'captions.dart';
import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';

final class _BookStore implements CallBookStore {
  _BookStore(this.k);
  final Kernel k;
  @override
  Future<String?> read() async {
    final v = await k.store.bytes('calls.json');
    return v == null ? null : utf8.decode(v);
  }

  @override
  Future<void> write(String json) => k.store.putBytes('calls.json', utf8.encode(json));
  @override
  Future<void> keepBroken(String json) => k.store.putBytes('calls.broken.json', utf8.encode(json));
}

final class CallModule extends BrainModule implements CallApi, CallPort, RelayVerification {
  CallModule(super.k);
  @override
  final Cell<LiveCall?> live = Cell<LiveCall?>(null);
  @override
  final Cell<List<CallAbility>> abilities = Cell<List<CallAbility>>([]);
  @override
  final Cell<CallConfig> config = Cell(const CallConfig());
  @override
  final Cell<CallSetup> setup = Cell(const CallSetup());
  @override
  final Cell<RelayView> relay = Cell(const RelayView());
  @override
  bool get busy => live.value != null && live.value!.phase != ECallPhase.ended;
  @override
  List<CallScript> get scripts => const [CallScript('parcel', '快递来电', '确认包裹放在哪里')];
  @override
  List<CallPersona> get personas => [
    for (final p in CallBook.builtinPersonas) CallPersona(p.id, p.name, p.tone),
  ];
  CallBook? _book;
  CallSession? _session;
  StreamSubscription<PhoneEvent>? _sub;
  StreamSubscription<bool>? _fg;
  Future<void> _writes = Future.value();
  final _lines = <CallLine>[];
  bool _closed = false;
  String? _armed;
  int _seq = 1;
  StreamSubscription<ClipSettings>? _consent;
  StreamSubscription<bool>? _connection;
  bool _allowed(String id) =>
      !_closed &&
      id == _armed &&
      k.clip.ready.value &&
      k.clip.settings.value.cloudOk == true &&
      live.value?.id == id &&
      live.value?.phase == ECallPhase.owner;
  late final _captions = CallCaptions(k, _allowed, (id, text, partial) {
    final a = live.value;
    if (a == null || text.trim().isEmpty) return;
    final line = CallLine(_seq, ECallWho.peer, cut(text, Lim.lineMax), partial: partial);
    if (!partial) _seq++;
    final lines = [...a.lines.where((x) => x.seq != line.seq), line];
    live.value = LiveCall(
      id: a.id,
      backend: a.backend,
      phase: a.phase,
      name: a.name,
      number: a.number,
      can: a.can,
      since: a.since,
      listening: true,
      lines: lines.length > 50 ? lines.sublist(lines.length - 50) : lines,
    );
    unawaited(
      _send(CallLineReq(callId: id, seq: line.seq, who: line.who, text: line.text, partial: partial)),
    );
  });
  void _stopCaptions() {
    _armed = null;
    _captions.cancel();
  }

  Future<void> _arm(LiveCall a, bool on) async {
    if (on && (!k.clip.ready.value || k.clip.settings.value.cloudOk != true || k.hub.stt == null)) {
      throw const BrainError('请连接背夹、配置语音识别，并单独同意录音上云。');
    }
    if (!on) _stopCaptions();
    final can = on ? a.can | 512 : a.can & ~512;
    live.value = LiveCall(
      id: a.id,
      backend: a.backend,
      phase: a.phase,
      name: a.name,
      number: a.number,
      can: can,
      since: a.since,
      listening: on,
      lines: a.lines,
    );
    if (on) _armed = a.id;
    await _send(CallPutReq(callId: a.id, backend: a.backend, phase: a.phase, name: a.name, can: can));
  }

  int _generation = 0;

  void _caps() {
    final p = k.host.phone.caps;
    abilities.value = [
      for (final entry in {
        'see': ('显示来电', p.see),
        'answer': ('接听', p.answer),
        'reject': ('拒接', p.reject),
        'sms': ('短信拒接', p.sms),
        'hangup': ('挂断', p.hangup),
        'dial': ('回拨', p.dial),
        'simulate': ('模拟来电', true),
        'relay': ('云端代接', k.cloud.on),
      }.entries)
        CallAbility(
          entry.key,
          entry.value.$1,
          entry.value.$2,
          entry.value.$2
              ? '可用'
              : entry.key == 'relay'
              ? '请先登录云端账号'
              : '请检查系统支持和电话权限',
        ),
    ];
  }

  @override
  Future<void> start() async {
    _book = await CallBook.open(_BookStore(k), now: k.now);
    _readBook();
    _caps();
    _fg = k.host.opener.foregroundChanges.listen((front) {
      if (front) _caps();
    });
    _captions.register();
    void revoke() {
      final a = live.value;
      if (a != null && a.listening) unawaited(_arm(a, false));
    }

    _consent = k.clip.settings.changes.listen((x) {
      if (x.cloudOk != true) revoke();
    });
    _connection = k.clip.ready.changes.listen((on) {
      if (!on) revoke();
    });
    _sub = k.host.phone.events.listen(
      _phone,
      onError: (Object e) {
        _caps();
      },
    );
    k.clip.on<PushCallCmd>((p) async {
      final c = live.value;
      if (c == null || p.callId != c.id || c.backend == ECallBackend.ancs) return;
      var ok = false;
      try {
        await cmd(p.cmd, text: p.arg, idx: p.idx);
        ok = true;
      } on BrainError {
        ok = false;
      }
      await _send(CallCmdDoneReq(callId: p.callId, cmd: p.cmd, ok: ok, err: ok ? null : 'unsupported'));
    });
    k.clip.on<PushCallEvt>((p) async {
      if (p.backend != ECallBackend.ancs || (busy && live.value?.id != p.callId)) return;
      live.value = LiveCall(
        id: p.callId,
        backend: p.backend,
        phase: p.phase,
        name: p.name ?? '',
        since: fromSecOrNull(p.at),
      );
    });
    k.clip.on<PushSettingsChg>((p) async {
      if (p.call != null) config.value = p.call!;
    });
    k.clip.onReady(21, (_) async {
      config.value = (await k.clip.call(const SettingsGetReq())).call;
    });
  }

  void _readBook() {
    final d = _book!.data, s = d.settings;
    setup.value = CallSetup(
      owner: s.ownerName,
      persona: s.persona,
      voice: s.voice,
      opening: s.opener,
      hotwords: d.hotwords,
      contacts: [
        for (final p in d.people)
          CallContact(p.number, name: p.name, note: p.note, vip: p.tier == 'vip', block: p.tier == 'block'),
      ],
      rules: [for (final r in d.scenes) CallRule(r.name, r.instruction, on: r.status == BookScene.confirmed)],
    );
  }

  @override
  Future<void> saveSetup(CallSetup s) async {
    final b = _book!, original = b.data;
    try {
      await b.edit((e) {
        e.setSettings(ownerName: s.owner, persona: s.persona, voice: s.voice, opener: s.opening);
        e.setHotwords(s.hotwords);
        for (final p in original.people) {
          if (!s.contacts.any((c) => c.match == p.number && c.name == p.name)) {
            e.removePerson(number: p.number, name: p.name);
          }
        }
        for (final c in s.contacts) {
          e.putPerson(
            BookPerson(
              number: c.match,
              name: c.name,
              note: c.note,
              tier: c.vip
                  ? 'vip'
                  : c.block
                  ? 'block'
                  : 'known',
            ),
          );
        }
        for (int i = 0; i < s.rules.length; i++) {
          final r = s.rules[i];
          if (i < original.scenes.length) {
            final old = original.scenes[i];
            if (old.name == r.when &&
                old.instruction == r.say &&
                r.on == (old.status == BookScene.confirmed)) {
              continue;
            }
          }
          e.putScene(
            BookScene(
              id: i < original.scenes.length ? original.scenes[i].id : '',
              name: r.when,
              instruction: r.say,
              status: r.on ? BookScene.confirmed : 'disabled',
            ),
          );
        }
        for (final old in original.scenes.skip(s.rules.length)) {
          e.removeScene(old.id);
        }
      });
      _readBook();
    } on CoreError {
      throw const BrainError('电话规则未保存，请检查号码和文字长度。');
    }
  }

  @override
  Future<void> setConfig(CallConfig patch) async {
    if (!k.clip.ready.value) throw BrainError.noClip;
    await k.clip.call(SettingsSetReq(call: patch));
    config.value = (await k.clip.call(const SettingsGetReq())).call;
  }

  Future<void> _send(ClipRequest<Ack> request) {
    final generation = _generation;
    return _writes = _writes.then((_) async {
      if (_closed || generation != _generation || !k.clip.ready.value) return;
      try {
        await k.clip.call(request);
      } catch (_) {
        k.banner.value = const AppBanner('通话同步中断', '请在手机上查看通话状态。', level: Level.warn);
      }
    });
  }

  void _phone(PhoneEvent e) {
    if (_closed) return;
    final p = k.host.phone.caps, prev = live.value;
    if (prev?.demo == true) _endDemo();
    final id = prev?.backend == ECallBackend.phone && prev?.phase != ECallPhase.ended ? prev!.id : newId('p');
    final phase = switch (e.phase) {
      PhonePhase.ringing => ECallPhase.ringing,
      PhonePhase.active => ECallPhase.owner,
      _ => ECallPhase.ended,
    };
    if (phase != ECallPhase.owner || _armed != id) _stopCaptions();
    if (id != prev?.id) _seq = 1;
    final can = phase == ECallPhase.ringing
        ? (p.answer ? 1 : 0) | (p.reject ? 2 : 0) | (p.sms ? 4 : 0)
        : phase == ECallPhase.owner
        ? (p.hangup ? 16 : 0) | (_armed == id ? 512 : 0)
        : 0;
    final name = cut(e.name ?? (prev?.id == id ? prev!.name : ''), 48),
        number = cut(e.number ?? (prev?.id == id ? prev!.number : ''), 32);
    live.value = LiveCall(
      id: id,
      backend: ECallBackend.phone,
      phase: phase,
      name: name,
      number: number,
      can: can,
      since: e.at ?? k.now(),
      listening: _armed == id,
      lines: prev?.id == id ? prev!.lines : const [],
    );
    unawaited(
      _send(
        CallPutReq(
          callId: id,
          backend: ECallBackend.phone,
          phase: phase,
          can: can,
          name: name,
          number: number,
          reason: e.phase == PhonePhase.missed ? ECallReason.missed : null,
        ),
      ),
    );
  }

  void _endDemo() {
    _generation++;
    _session?.dispose();
    _session = null;
    _lines.clear();
  }

  @override
  Future<void> simulate({String? script}) async {
    if (busy) throw const BrainError('请先结束当前通话。');
    _endDemo();
    final id = newId('p');
    live.value = LiveCall(id: id, backend: ECallBackend.sim, phase: ECallPhase.ai, demo: true, name: '演示来电');
    final session = _session = CallSession(
      _book!,
      CallStart(
        callId: id,
        backend: 'sim',
        name: '演示来电',
        answered: true,
        demo: true,
        can: 1023,
        cfg: config.value.toJson(),
      ),
    );
    session.out.listen((event) {
      if (session == _session) unawaited(_handle(session, id, event));
    });
    if (script == 'parcel') session.hear('你好，我是快递员，包裹放在哪里？');
  }

  Future<void> _handle(CallSession s, String id, OutEvent event) async {
    if (_closed || _session != s) return;
    switch (event) {
      case final OutState e:
        final phase = ECallPhase.parse(e.phase);
        live.value = LiveCall(
          id: id,
          backend: ECallBackend.sim,
          phase: phase,
          can: e.can,
          name: e.name,
          label: e.label,
          demo: true,
          lines: List.unmodifiable(_lines),
        );
        await _send(
          CallPutReq(
            callId: id,
            backend: ECallBackend.sim,
            phase: phase,
            can: e.can,
            demo: true,
            name: e.name,
            label: e.label,
            durMs: e.dur?.inMilliseconds,
          ),
        );
      case final OutLine e:
        final who = ECallWho.parse(e.who);
        _lines.removeWhere((l) => l.seq == e.seq);
        _lines.add(CallLine(e.seq, who, e.text, partial: e.partial));
        final old = live.value!;
        live.value = LiveCall(
          id: id,
          backend: old.backend,
          phase: old.phase,
          name: old.name,
          can: old.can,
          demo: true,
          lines: List.unmodifiable(_lines),
        );
        await _send(
          CallLineReq(callId: id, seq: e.seq, who: who, text: cut(e.text, 240), partial: e.partial),
        );
      case final OutAsk e:
        try {
          final model = k.hub.chat;
          if (model == null) {
            s.modelFailed(e.id);
            return;
          }
          final reply = await model
              .complete(
                ChatRequest(
                  [for (final m in e.messages) ChatMessage(ChatRole.values.byName(m.role), m.text)],
                  json: true,
                  maxTokens: e.maxTokens,
                ),
              )
              .timeout(e.timeout);
          if (s == _session) s.modelReply(e.id, reply.text);
        } catch (_) {
          if (s == _session) s.modelFailed(e.id);
        }
      case final OutSay e:
        // Simulated sessions also support a text-only peer. A real phone
        // or relay must never acknowledge audio this way.
        if (live.value?.demo == true && (k.hub.tts == null || !k.clip.ready.value)) {
          await _writes;
          // Allow time to read the caption before advancing the scripted peer.
          await Future<void>.delayed(Duration(milliseconds: (e.text.runes.length * 220).clamp(1600, 6500)));
          if (s == _session && busy) s.said(e.id);
          return;
        }
        var ok = false;
        try {
          await tryVoice(e.voice, e.text);
          ok = true;
        } catch (_) {
          ok = false;
        }
        if (s == _session) s.said(e.id, ok: ok);
      case final OutPhone e:
        if (live.value?.demo == true) {
          s.phoneDone(e.op, ok: true);
          if (e.op == PhoneOp.hangup && busy) s.ended('local');
        }
      case final OutAlert e:
        await _send(CallAlertReq(callId: id, reason: e.reason, deadlineMs: e.left?.inMilliseconds ?? 0));
      case final OutOptions e:
        await _send(
          CallOptionsReq(
            callId: id,
            turn: e.turn,
            options: e.options,
            deadlineMs: e.left?.inMilliseconds ?? 0,
          ),
        );
      case final OutSummary e:
        if (e.isFinal) {
          await _send(
            CallSummaryReq(
              callId: id,
              recId: id,
              lines: e.lines,
              durMs: e.dur.inMilliseconds,
              todos: [
                for (final t in e.todos.take(3))
                  CallTodo(
                    idx: t.idx,
                    title: t.title,
                    detail: t.detail,
                    due: t.due == null ? null : toSec(t.due!),
                  ),
              ],
            ),
          );
        }
      case OutOver _:
        live.value = LiveCall(
          id: id,
          backend: ECallBackend.sim,
          phase: ECallPhase.ended,
          demo: true,
          lines: List.unmodifiable(_lines),
        );
      default:
        break;
    }
  }

  @override
  Future<void> peerSay(String text) async {
    if (_session == null || !busy) throw const BrainError('请先开始模拟来电。');
    _session!.hear(cut(text, 240));
  }

  @override
  Future<void> tryVoice(String voice, String text) async {
    final t = k.hub.tts;
    if (t == null) throw const BrainError('请先配置语音合成。', fix: Fix.configure);
    if (!k.clip.ready.value) throw BrainError.noClip;
    await k.clip.play(EPlayKind.call, t.speak(text, voice: voice.isEmpty ? null : voice), text: text);
  }

  @override
  Future<void> cmd(ECallCmd c, {String? text, List<int>? idx}) async {
    final a = live.value;
    if (a == null || !busy) throw const BrainError('通话已结束。');
    if (a.demo && _session != null) {
      if (c == ECallCmd.hangup) {
        _session!.ended('local');
      } else {
        _session!.command(c.wire, arg: text);
      }
      return;
    }
    if (a.backend != ECallBackend.phone) throw const BrainError('请在手机电话界面操作。');
    if (c == ECallCmd.listen && a.phase == ECallPhase.owner) return _arm(a, !a.listening);
    final p = k.host.phone;
    final ok = switch (c) {
      ECallCmd.answer when a.can & 1 != 0 => await p.answer(),
      ECallCmd.reject when a.can & 2 != 0 && (text == null || a.can & 4 != 0) => await p.reject(sms: text),
      ECallCmd.hangup when a.can & 16 != 0 => await p.hangup(),
      _ => false,
    };
    if (!ok) throw const BrainError('系统没有执行该操作，请在电话界面确认。');
  }

  @override
  Future<EActSt> callback(String ref) async {
    final a = live.value;
    if (a == null || a.id != ref || a.demo || a.number.isEmpty) return EActSt.failed;
    return await k.host.phone.dialPad(a.number) ? EActSt.handedOff : EActSt.failed;
  }

  static const _path = '/v1/calls/setup';

  void _relayState(Map<String, dynamic> j) {
    if (j['on'] is! bool) throw const BrainError('云端未返回代接状态。');
    final on = j['on'] == true, demo = j['demo'] == true, verified = j['fresh'] == true;
    final n = j['number'];
    if (on && (n is! String || n.isEmpty)) throw const BrainError('云端没有返回转接号码。');
    relay.value = RelayView(
      on: on,
      number: on ? n as String : null,
      level: !on
          ? Level.plain
          : demo || !verified
          ? Level.warn
          : Level.ok,
      text: !on
          ? '云端代接已关闭'
          : demo
          ? '服务器为模拟线路，不能验证真实来电'
          : verified
          ? '转移已验证'
          : '已启用，需在手机设置呼叫转移后验证',
    );
    _caps();
  }

  @override
  Future<void> readRelay() async {
    if (!k.cloud.on) {
      relay.value = const RelayView();
      _caps();
      throw const BrainError('请先登录已配置的云端账号。', fix: Fix.configure);
    }
    final state = await k.cloud.get(_path);
    if (!_closed && k.cloud.on) _relayState(state);
  }

  @override
  Future<void> setRelay(bool on) async {
    if (!k.cloud.on) throw const BrainError('请先登录已配置的云端账号。', fix: Fix.configure);
    if (busy) throw const BrainError('请先结束通话。');
    final result = await k.cloud.post(_path, {'on': on, if (on) 'book': jsonDecode(_book!.text)});
    if (result['on'] != on) throw const BrainError('代接设置未保存。');
    await readRelay();
    if (relay.value.on != on) throw const BrainError('回读的代接状态与设置不一致。');
  }

  @override
  Future<void> verifyRelay({required bool start}) async {
    if (!k.cloud.on || !relay.value.on) throw const BrainError('请先检查云端代接状态。');
    final result = await k.cloud.post('/v1/calls/verify', {'step': start ? 'start' : 'cancel'});
    if (!start) {
      await readRelay();
      return;
    }
    if (result['window_s'] is! int) throw const BrainError('没有收到验证时限。');
    relay.value = RelayView(
      on: true,
      number: relay.value.number,
      level: Level.busy,
      text: '请在 ${result['window_s']} 秒内用另一部手机拨打本机并拒接，然后刷新验证状态。',
    );
  }

  @override
  Future<void> unbound() async {
    _stopCaptions();
    _endDemo();
    live.value = null;
    config.value = const CallConfig();
    relay.value = const RelayView();
  }

  @override
  Future<void> wipe() async {
    await unbound();
    _book?.dispose();
    _book = null;
    await k.store.remove('calls.json');
    await k.store.remove('calls.broken.json');
    _book = await CallBook.open(_BookStore(k), now: k.now);
    _readBook();
  }

  @override
  Future<void> stop() async {
    _closed = true;
    _stopCaptions();
    await _consent?.cancel();
    await _connection?.cancel();
    await _sub?.cancel();
    await _fg?.cancel();
    _endDemo();
    _book?.dispose();
    _book = null;
    await Future.wait([live.close(), config.close(), abilities.close(), relay.close(), setup.close()]);
  }
}

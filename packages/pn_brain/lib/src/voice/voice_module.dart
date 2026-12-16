/// 说话：按住 AI 键说的一句、手机上打字问的一句，从听到办完。规矩见 docs/08 第 6 节。
///
/// 一句话是一个 [Entry]，每走一步先存盘再往下走；正在走的那一步叫 [_Turn]，只在内存里，App 被杀了照条目接着来。
/// 收声音在 listen.dart，听懂在 rules.dart 和 think.dart，去办在 doer.dart，告诉背夹在 teller.dart，
/// 存盘和主页对话的同步在 book.dart。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'deadline.dart';
import 'doer.dart';
import 'entry.dart';
import 'follow.dart';
import 'intent.dart';
import 'limits.dart';
import 'listen.dart';
import 'rules.dart';
import 'speaker.dart';
import 'teller.dart';
import 'think.dart';

/// 归这里管的几种说话。listen、call_note、caption 归 call 和 rec。
const _mine = {EVoiceKind.ask, EVoiceKind.note, EVoiceKind.edit, EVoiceKind.memo};

const _broken = Answer.fail('没听完整', '说到一半断开了。靠近手机，再说一遍。', err: 'cut_off');
const _gappy = Answer.fail('声音断断续续', '离手机近一点，再说一遍。', err: ClipErr.badHash);
const _short = Answer.fail('太短了', '没听清，没存。按住 AI 键再说一遍，说完再松开。', err: 'too_short');
const _silent = Answer.fail('没听到声音', '按住 AI 键，离嘴近一点再说一遍。', err: 'silent');
const _killed = Answer.fail('刚才没办完', '手机上的 App 被关掉过。再说一遍，或者在手机上点「再办一次」。', err: 'killed');
const _unsure = Answer.fail('说不准办成没有', '先到手机上看一眼，别急着再办一次。', err: 'timeout', unsure: true);

/// 怎么拿到这句话的文字：刚说完的等识别收尾，再办一次的拿存着的声音重新识别。
typedef _Hear = Future<String> Function(Deadline late);

/// 一句话正在走的那一段。
class _Turn {
  _Turn(this.e, {required this.toClip});
  final Entry e;

  /// 结果要不要给背夹。在手机上点「再办一次」的，只在手机上看。
  bool toClip;
  final cancel = CancelToken();
  final clocks = <Timer>[];

  /// 走完了，排在后面的那句可以动手了。
  final over = Completer<void>();
  Listener? ear;
  Deadline? late;

  /// 听懂了。后面办没办成是另一回事。
  bool got = false;

  /// 边说边出的字：最新的，和背夹上已经显示的。
  String words = '', shown = '';
  bool typing = false;

  /// 不用再到点说「还在想」了。
  void stopClocks() {
    for (final c in clocks) {
      c.cancel();
    }
  }
}

class VoiceModule extends BrainModule implements TalkApi, TalkPort {
  VoiceModule(super.k);

  late final TalkBook _book = TalkBook(k, giveUp: (e) => unawaited(_notConfirmed(e)));
  late final Doer _doer = Doer(k, _book);
  late final Teller _teller = Teller(k, _book);
  late final Speaker _speaker = Speaker(k);

  final _turns = <String, _Turn>{};

  /// 比 ai_begin 先到的 ai_end。
  final _earlyEnds = <String, PushAiEnd>{};

  /// 正在撤的。背夹和手机上各按一下，只撤一次。
  final _undoing = <String, Future<void>>{};

  /// 连着说两句时按先后办：「记个待办买牛奶」「改到五点」，第二句说的是第一句刚加的那条。
  Future<void> _lane = Future.value();

  StreamSubscription<bool>? _link;
  Timer? _pickUp;

  @override
  Live<List<TalkEntry>> get entries => _book.entries;

  /* ================= 启动、停、清空 ================= */

  @override
  Future<void> start() async {
    await _book.load();
    k.clip
      ..on<PushAiBegin>(_begin)
      ..on<PushAiEnd>(_end)
      ..on<PushAiUndo>(_clipUndo)
      ..on<PushActDo>(_clipConfirmed)
      ..onReady(90, (_) async {
        await _teller.catchUp(_book.all.where((e) => !_turns.containsKey(e.id)));
        await _book.sync();
      });
    _link = k.clip.ready.changes.listen((on) {
      if (!on) _dropEars();
    });
    _pickUp = Timer(kPickUpAfter, _resume);
  }

  @override
  Future<void> stop() async {
    _pickUp?.cancel();
    _halt();
    _book.stop();
    await _link?.cancel();
  }

  @override
  Future<void> unbound() async {
    // 正在想、正在办的让它办完，只是没有背夹可告诉了。
    for (final t in _turns.values) {
      t.toClip = false;
      t.stopClocks();
    }
    _dropEars();
    for (final e in _book.all) {
      e
        ..owed = false
        ..markOwed = false;
    }
    _earlyEnds.clear();
    _book.unpair();
    await _book.save();
  }

  @override
  Future<void> wipe() async {
    _pickUp?.cancel();
    _halt();
    _earlyEnds.clear();
    _book.clear();
  }

  /// 手里的活全停下，也不再出声。
  void _halt() {
    _speaker.hush();
    for (final t in [..._turns.values]) {
      _abandon(t);
    }
  }

  /// 断线了，听到一半的不要了。
  void _dropEars() {
    for (final t in [..._turns.values]) {
      t.ear?.drop(ClipError.linkLost);
    }
  }

  /// App 上次被杀掉时没走完的，接着走。
  void _resume() {
    final now = k.now();
    for (final e in [..._book.all]) {
      if (_turns.containsKey(e.id)) continue;
      // 时间可能往回拨过，只看差多远。
      final gone = now.difference(e.doneAt ?? e.at).abs();
      // 隔久了人早走开了：背夹上不弹、不出声，手机的对话里看得到。
      _Turn open() => _open(e, toClip: gone <= kLateReply);
      if (e.keepOwed) unawaited(_keepChat(e));
      if (e.undoDue) {
        // 撤不成，原因会写进这一条。
        unawaited(_undo(e).catchError((Object _) {}));
      } else if (e.st == TalkSt.hearing) {
        // 听到一半的声音只在内存里，没了。
        unawaited(_finish(open(), _broken));
      } else if (e.st == TalkSt.thinking) {
        _resumeOne(open(), gone);
      } else if (e.st == TalkSt.needConfirm) {
        gone < kConfirmFor ? _book.arm(e, gone: gone) : unawaited(_notConfirmed(e));
      } else if (e.undo.isNotEmpty) {
        _book.arm(e, gone: gone);
      }
    }
  }

  void _resumeOne(_Turn t, Duration gone) {
    final e = t.e;
    // 按了「确认叫车」以后被杀的：钱可能已经花了，绝不重来。
    if (e.unsure) return unawaited(_finish(t, _unsure));
    final did = e.undo.where(_doer.landed).toList();
    if (did.isNotEmpty) {
      final last = k.todos.byId(did.last.id);
      final a = Answer(kicker: '办好了', head: last?.title ?? '', undo: did, todoId: last?.id ?? '');
      return unawaited(_finish(t, a));
    }
    // 备注和闪记只是存下来，晚多久都该存。别的隔久了就不替他做主。
    final keep = e.kind == EVoiceKind.note || e.kind == EVoiceKind.memo;
    final stale = !keep && (e.acting || gone > kResumeFor);
    unawaited(stale ? _finish(t, _killed) : _again(t));
  }

  /* ================= 一段活的开始和结束 ================= */

  _Turn _open(Entry e, {bool toClip = true}) {
    k.clip.busy('voice', true);
    return _turns[e.id] = _Turn(e, toClip: toClip && e.fromClip);
  }

  void _close(_Turn t) {
    t.late?.stop();
    t.ear?.close();
    t.stopClocks();
    if (_alive(t)) _turns.remove(t.e.id);
    if (!t.over.isCompleted) t.over.complete();
    if (_turns.isEmpty) k.clip.busy('voice', false);
  }

  /// 不要了：还在路上的结果不作数。
  void _abandon(_Turn t) {
    t.cancel.cancel();
    t.ear?.drop(ClipErr.cancelled);
    _close(t);
  }

  bool _alive(_Turn t) => identical(_turns[t.e.id], t);

  /* ================= 听 ================= */

  Future<void> _begin(PushAiBegin p) async {
    if (!_mine.contains(p.kind)) return;
    final id = entryId(p.reqId), old = _book.byId(id);
    if (old != null) {
      // 我们回的「收到」丢了，它又推一次：在办的接着办，办完的把结果再说一遍，不重办。
      // 说到一半断了线的，背夹会换个编号从头再说，不会走到这里。
      if (!old.busy) unawaited(_teller.deliver(old));
      return;
    }
    _speaker.hush();
    final e = Entry.begin(p, _saidAt(p.at)), t = _open(e);
    final ear = t.ear = Listener(k, p.stream, onText: (s) => _typing(t, s));
    final end = _earlyEnds.remove(id);
    if (end != null) ear.end(end);
    unawaited(_hear(t, ear));
    // 先存盘再回「收到」：这时候 App 被杀，重启后知道有一句没听完，告诉背夹再说一遍。
    _book.add(e);
    await _book.save();
  }

  /// 没连手机时说的话，连上后才送来，时间按当时的算。差得离谱的是背夹的钟不准。
  DateTime _saidAt(int at) {
    final now = k.now(), said = fromSec(at), late = now.difference(said);
    return late > kSaidLate && late < kSaidOld ? said : now;
  }

  Future<void> _end(PushAiEnd p) async {
    final id = entryId(p.reqId), t = _turns[id];
    if (t != null) return t.ear?.end(p);
    if (_book.byId(id) != null) return;
    _earlyEnds[id] = p;
    if (_earlyEnds.length > kEarlyEnds) _earlyEnds.remove(_earlyEnds.keys.first);
  }

  /// 边说边出字：最多 [kPartialEvery] 一条，前一条没送到不发下一条。中间漏掉的不补，后一条本来就是全的。
  Future<void> _typing(_Turn t, String words) async {
    t.words = words;
    if (t.typing) return;
    t.typing = true;
    while (_alive(t) && t.e.st == TalkSt.hearing && t.shown != t.words) {
      t.shown = t.words;
      await Future.wait([_teller.partial(t.e, t.words), Future<void>.delayed(kPartialEvery)]);
    }
    t.typing = false;
  }

  Future<void> _hear(_Turn t, Listener ear) async {
    final e = t.e, from = k.now();
    final how = await ear.ended;
    if (!_alive(t)) return;
    final took = k.now().difference(from).inMilliseconds.clamp(0, kListenMax.inMilliseconds);
    final lost = ear.lost, total = ear.packets.length;
    void failed(String why) => k.trace(TraceName.pttRecv, ok: false, a: took, b: lost, s: why);
    switch (how) {
      case Ended.cancelled:
        failed(ClipErr.cancelled);
        _close(t);
        return _book.remove(e);
      case Ended.broken:
        failed(ear.why);
        return _finish(t, _broken);
      // 缺得太多和没收到一样：缺了字的话比没听清更危险。
      case Ended.done when total == 0 || lost * 100 > total * kLostPct:
        failed(ClipErr.badHash);
        return _finish(t, _gappy);
      case Ended.done:
        k.trace(TraceName.pttRecv, a: took, b: lost, s: e.id);
    }
    e
      ..ms = ear.ms
      ..st = TalkSt.thinking;
    if (ear.ms < kMinTalkMs) return _finish(t, _short);
    unawaited(_work(t, hear: await _keepVoice(t, ear), silent: looksSilent(ear.packets)));
  }

  /// 先把声音留下：识别没成，还能在手机上再办一次。
  Future<_Hear> _keepVoice(_Turn t, Listener ear) async {
    final ogg = oggOf(ear.packets);
    await _book.keepAudio(t.e, ogg);
    await _book.save();
    return (Deadline late) => ear.text(ogg, t.e.id, late, t.cancel);
  }

  /* ================= 想和办 ================= */

  /// 松手以后的全部。已经有文字的（打字、再办一次）不给 [hear]。
  Future<void> _work(_Turn t, {_Hear? hear, bool silent = false}) async {
    if (!_alive(t)) return;
    final e = t.e, before = _lane, late = t.late = Deadline();
    _lane = t.over.future;
    if (t.toClip) {
      t.clocks
        ..add(Timer(kStillThinking, () => _teller.thinking(e, e.acting ? '还在办，再等一下' : '还在想，再等一下')))
        ..add(Timer(kMustReply, () => _teller.stillDoing(e)));
    }
    Answer a;
    try {
      final act = await _grasp(t, late, hear, silent);
      t.got = true;
      late.stop();
      await before.timeout(kWaitBefore, onTimeout: () {});
      if (!_alive(t)) return;
      e.acting = true;
      await _book.save();
      if (!_alive(t)) return;
      a = await act().timeout(kActMax, onTimeout: () => _unsure);
    } on BrainError catch (err) {
      a = failOf(err);
    } on Object {
      a = kBroke;
    }
    await _finish(t, a);
  }

  /// 听懂要干什么，返回怎么办。没听到也返回一句要说的话。
  Future<Future<Answer> Function()> _grasp(_Turn t, Deadline late, _Hear? hear, bool silent) async {
    final e = t.e;
    if (hear != null) {
      final text = cut(await hear(late), kHeardMax);
      // 有了文字就用不着声音了；什么都没听到的，再识别一次也一样。
      await _book.dropAudio(e);
      if (text.isEmpty || (silent && onlyHotwords(text, k.prefs.value.hotwords))) return () async => _silent;
      e.heard = text;
      await _book.save();
    }
    _doer.lookBack(e);
    final s = _scene(e);
    final Future<Answer> Function()? easy = switch (e.kind) {
      EVoiceKind.note => () => _note(e),
      EVoiceKind.memo => () => _doer.memo(e, memoOf(e.heard)),
      EVoiceKind.edit when e.cardId != null => () => _edit(e, e.cardId!),
      _ => switch (_plain(e.heard, s)) {
        null => null,
        // 办的时候再看一眼眼前有什么：前一句刚加的待办也要算上。
        final list => () => _doer.run(e, list, _scene(e)),
      },
    };
    if (easy != null) {
      // 不用问大模型。也要记，不然会被说成断在「想」。
      if (e.fromClip) k.trace(TraceName.pttThink, a: 0, b: 0, s: e.id);
      return easy;
    }
    // 先把听到的字给他看，大模型还要想几秒。
    if (t.toClip) _teller.thinking(e);
    final got = await think(
      k,
      e.heard,
      s,
      late: late,
      cancel: t.cancel,
      step: e.fromClip ? TraceName.pttThink : TraceName.talkAsk,
      id: e.id,
      trace: e.fromClip,
    );
    return () => _doer.run(e, got, _scene(e));
  }

  /// 不用问大模型就听得懂的。
  List<Intent>? _plain(String heard, Scene s) =>
      _doer.otherCar(heard) ?? follow(heard, s) ?? byRule(heard, s);

  Scene _scene(Entry e) {
    final card = e.cardId == null ? null : k.cards.get(e.cardId!), ref = card?.ref ?? '';
    final car = k.ride.current, ride = car != null && car.actId == e.actId ? car : null;
    return Scene(
      now: k.now(),
      said: e.at,
      events: [
        for (final d in k.agenda.events.value)
          if (!d.raw.cancelled) d,
      ],
      todos: [
        for (final t in k.todos.all)
          if (t.state == ETodoState.open) t,
      ],
      page: e.page,
      card: card != null
          ? '${card.title}。${card.body ?? ''}'
          : ride == null
          ? ''
          : '打车：${ride.product ?? ''} ${ride.priceText ?? ''}，去${ride.dest ?? ''}',
      // 眼前是张推送卡时，「这场」「改到五点」说的就是卡上那件。
      eventId: e.eventId ?? k.agenda.byId(ref)?.id,
      todoId: e.todoId ?? k.todos.byId(ref)?.id,
      callId: e.callId,
      ride: ride,
      asking: _book.before(e)?.st == TalkSt.needConfirm,
      topic: e.topic,
    );
  }

  /// 录音时按住说的备注，挂到那个时间点。
  Future<Answer> _note(Entry e) async {
    final rec = e.recId;
    // 没说是哪场录音，当闪记存下来，总比丢了强。
    if (rec == null) return _doer.memo(e, e.heard);
    final live = k.records.live?.id == rec;
    try {
      await k.records.note(rec, Duration(milliseconds: e.recMs), e.heard);
    } on BrainError {
      // 没连手机时录的，手机上可能还没有这一场：先写回背夹，录音传过来时会带上。
      if (live) rethrow;
    }
    // 正录着的那场，背夹拿结果里的原话自己挂；别的要另外写回去。
    if (!live) {
      e.markOwed = true;
      await _book.save();
      await _teller.mark(e);
    }
    final stop = byRule(e.heard, _scene(e))?.any((i) => i is StopRec) ?? false;
    return Answer(kicker: '私人备注', head: '已挂到会议时间点', body: stop ? '${e.heard}。要停录音，按一下左键。' : e.heard);
  }

  /// 对着一张卡说的。卡改不了，再看看是不是在说别的事。
  Future<Answer> _edit(Entry e, String card) async {
    final s = _scene(e), car = aboutRide(e.heard, s);
    if (car != null) return _doer.run(e, [car], s);
    final r = await _doer.editCard(e, card);
    if (r.ok case final ok?) return ok;
    final list = _plain(e.heard, s);
    if (list == null || list.every((i) => i is Unclear)) return Answer.fail('这张卡没改', r.why, err: 'edit');
    // 「算了」「好的」：卡还在眼前，办不办按键说了算。
    if (list.every((i) => i is Nothing)) return const Answer(head: '好，先放着', body: '这张卡没动。');
    if (list.every((i) => i is Agree) && s.ride == null && !s.asking) {
      return const Answer.fail('还没办', '要办就按一下左键。', err: 'press');
    }
    return _doer.run(e, list, s);
  }

  /// 有结果了：存盘、告诉背夹、念出来、写进主页的对话。
  Future<void> _finish(_Turn t, Answer a) async {
    if (!_alive(t)) return;
    final e = t.e..take(a, k.now());
    // 先记着「没送到」：送之前 App 被杀，重启后还会补上。
    e
      ..owed = t.toClip
      ..keepOwed = e.record == ERecKind.chat;
    _close(t);
    await _book.save();
    if (_book.byId(e.id) == null) return;
    if (e.st == TalkSt.needConfirm) _doer.onlyLatest(e);
    _book.arm(e);
    if (t.toClip) {
      await _teller.deliver(e, first: true, auto: a.auto);
      // 名片亮给别人看的时候不念；什么都没听到也不念。录音时的备注只给自己看（G05），更不能念出来。
      if (e.heard.isNotEmpty && a.auto == null && e.kind != EVoiceKind.note) {
        unawaited(_speaker.speak(aloud(e)));
      }
    }
    // 没听懂是因为服务出了错的，问的时候已经记过了。
    if (!e.fromClip && t.got) {
      k.trace(TraceName.talkAsk, a: k.now().difference(e.at).inMilliseconds.clamp(0, 600000), s: e.id);
    }
    unawaited(_book.sync());
    if (e.keepOwed) await _keepChat(e);
  }

  Future<void> _keepChat(Entry e) async {
    try {
      await _doer.keepChat(e);
      e.keepOwed = false;
      await _book.save();
    } on BrainError {
      // 存不进「记录」也还在对话里，下次启动再试。
    }
  }

  /* ================= 确认 ================= */

  /// 在背夹上按了「确认叫车」这类按钮。事情由别的模块去办，这里只把那一条收起来，手机上不能再按第二次。
  Future<void> _clipConfirmed(PushActDo p) async {
    if (!p.confirmed) return;
    for (final e in _book.all) {
      if (e.st != TalkSt.needConfirm) continue;
      final b = e.buttons.where((b) => b.run == p.run && b.arg == (p.arg ?? p.ref)).firstOrNull;
      if (b == null) continue;
      e.pressed(b);
      _book.arm(e);
      await _book.save();
      unawaited(_book.sync());
      return;
    }
  }

  /// 到时间没人按、按了「先不叫」、说了「算了」，或者又问了一遍。
  Future<void> _notConfirmed(Entry e) async {
    if (e.st != TalkSt.needConfirm) return;
    e.passOver();
    await _book.save();
    unawaited(_book.sync());
    await _teller.refresh(e);
  }

  /* ================= 撤销 ================= */

  Future<void> _clipUndo(PushAiUndo p) async {
    final e = _book.byId(entryId(p.reqId));
    if (e == null) {
      return unawaited(_teller.notUndone(p.reqId, '手机上已经没有这件事了。去「待办」「记录」里看看。'));
    }
    if (_book.canUndo(e, fromClip: true)) {
      // 先存下「他要撤」再回「收到」，撤的时候再慢慢来。
      e.undoDue = true;
      await _book.save();
    }
    unawaited(_undoOnClip(e, p.reqId));
  }

  /// [reqId] 是背夹按撤销时报的编号。主页的对话里也有手机上打字问的，那些没有自己的 req_id，报的是行编号。
  Future<void> _undoOnClip(Entry e, String reqId) async {
    if (e.st != TalkSt.undone && !e.undoDue && !_book.canUndo(e, fromClip: true)) {
      return _teller.notUndone(reqId, _doer.undoLate(e));
    }
    try {
      if (e.st != TalkSt.undone) await _undo(e);
      await _teller.deliver(e);
    } on BrainError catch (err) {
      await _teller.notUndone(reqId, err.text);
    }
  }

  Future<void> _undo(Entry e) => _undoing[e.id] ??= _undoAll(e).whenComplete(() {
    // 不能把 remove 的返回值交回去：那正是这个 Future 自己，会等自己等到永远。
    _undoing.remove(e.id);
  });

  /// 后办的先撤。撤不成抛 [BrainError]，已经撤掉的那几步不会再撤一遍。
  Future<void> _undoAll(Entry e) async {
    e.undoDue = true;
    await _book.save();
    final said = <String>[];
    BrainError? stuck;
    for (final u in e.undo.reversed.toList()) {
      try {
        said.add(await _doer.undo(u));
      } on BrainError catch (err) {
        stuck = err;
        break;
      }
      e.undo = [
        for (final x in e.undo)
          if (!identical(x, u)) x,
      ];
      await _book.save();
    }
    stuck == null ? e.undone(said.join(), k.now()) : e.notUndone(stuck.text);
    if (stuck == null) _book.disarm(e);
    await _book.save();
    unawaited(_book.sync());
    if (stuck != null) throw stuck;
  }

  /* ================= 手机上的对话页 ================= */

  @override
  Future<String> ask(String text) async {
    final said = text.replaceAll(RegExp(r'[\x00-\x1f\x7f]+'), ' ').trim();
    if (said.isEmpty) throw const BrainError('写点什么再发。', code: 'empty');
    if (said.runes.length > kAskMax) throw const BrainError('太长了，分成几句发。最多 $kAskMax 个字。', code: 'too_long');
    return _type(Entry(id: newId('tk'), at: k.now())..heard = said);
  }

  /// 已经有文字的一句：打字问的，或者照原话再办一次。
  Future<String> _type(Entry e) async {
    final t = _open(e);
    _book.add(e);
    await _book.save();
    unawaited(_work(t));
    return e.id;
  }

  Entry _get(String id) => _book.byId(id) ?? (throw const BrainError('这一条已经删掉了。', code: 'gone'));

  @override
  Future<void> press(String id, int button) async {
    final e = _get(id), all = e.shown;
    if (e.busy || button < 0 || button >= all.length) {
      throw const BrainError('这一步已经过期了，再说一次就好。', code: 'stale');
    }
    final b = all[button];
    if (b.run == null && b.do_ == null) return _notConfirmed(e);
    final (run, arg) = _runOf(b) ?? (throw const BrainError('这一项要在背夹上按。', code: 'on_clip'));
    if (e.st == TalkSt.needConfirm && e.buttons.contains(b)) return _confirm(e, b, run, arg);
    final r = await k.acts.run(run, ref: arg, arg: arg, confirmed: true);
    if (r.st == EActSt.failed) throw BrainError(r.text, code: 'act_failed');
  }

  /// 手机上按了「确认叫车」。先存下「按过了，还不知道结果」再去办：这时 App 被杀，重启后只会叫他去看一眼，不会再办一次。
  Future<void> _confirm(Entry e, ClipButton b, ERun run, String? arg) async {
    final (kicker, buttons) = (e.kicker, e.buttons);
    e.pressed(b);
    final left = e.buttons;
    e
      ..st = TalkSt.thinking
      ..unsure = true;
    final t = _open(e, toClip: false);
    _book.disarm(e);
    await _book.save();
    final r = await k.acts.run(run, ref: arg, arg: arg, confirmed: true);
    if (!_alive(t)) return;
    _close(t);
    final bad = r.st == EActSt.failed || r.st == EActSt.unknown;
    // 价格变了一类的，要他再按一次。
    final again = r.st == EActSt.needConfirm;
    e
      ..unsure = r.st == EActSt.unknown
      ..kicker = again ? kicker : e.kicker
      ..buttons = again ? buttons : left
      ..st = e.buttons.isNotEmpty
          ? TalkSt.needConfirm
          : bad
          ? TalkSt.failed
          : TalkSt.done
      ..err = bad ? 'act_failed' : ''
      ..body = r.text.isEmpty ? e.body : r.text
      ..doneAt = k.now();
    _book.arm(e);
    await _book.save();
    unawaited(_book.sync());
    // 背夹上那张还等着人按，换成现在的样子，免得再按一次。
    await _teller.refresh(e);
  }

  /// 手机上按一颗按钮，去办哪件事。
  static (ERun, String?)? _runOf(ClipButton b) {
    final a = b.do_, arg = a?.arg;
    if (a == null) return b.run == null ? null : (b.run!, b.arg);
    return switch (a.type) {
      EActionType.join => (ERun.dingJoin, arg),
      EActionType.ride => (ERun.rideEstimate, arg),
      EActionType.navigate => (ERun.nav, arg),
      EActionType.callback => (ERun.callback, arg),
      EActionType.price => (ERun.priceQuery, arg),
      EActionType.openPhone => (ERun.openPhone, arg),
      EActionType.badge => (ERun.openPhone, 'badge'),
      EActionType.openRec => (ERun.openPhone, 'rec:${arg ?? ''}'),
      EActionType.openTodo => (ERun.openPhone, 'todo:${arg ?? ''}'),
      EActionType.wifi => (ERun.openPhone, 'wifi:${arg ?? ''}'),
      _ => null,
    };
  }

  @override
  Future<void> undo(String id) async {
    final e = _get(id);
    if (!_book.canUndo(e) && !_undoing.containsKey(id)) {
      throw BrainError(_doer.undoLate(e), code: ClipErr.expired);
    }
    await _undo(e);
  }

  @override
  Future<void> again(String id) async {
    final e = _get(id);
    if (!e.canAgain) throw const BrainError('这句话不能再办一次，直接再说一遍。', code: 'no_again');
    // 没办成的在原地重来；办成过、撤销过的另起一条，原来那条留着。
    if (e.st == TalkSt.failed) return _again(_open(e, toClip: false));
    await _type(e.copy(newId('tk'), k.now()));
  }

  /// 照条目再走一遍，从还缺的那一步开始。
  Future<void> _again(_Turn t) async {
    final e = t.e..again();
    final ogg = e.heard.isEmpty ? await _book.audioOf(e) : null;
    await _book.save();
    if (!_alive(t)) return;
    if (e.heard.isEmpty && ogg == null) {
      await _book.dropAudio(e);
      return _finish(t, const Answer.fail('声音已经不在了', '再说一遍。', err: 'no_audio'));
    }
    unawaited(_work(t, hear: ogg == null ? null : (late) => recognize(k, ogg, e.id, late, t.cancel)));
  }

  @override
  Future<void> remove(String id) async {
    final e = _book.byId(id);
    if (e == null) return;
    if (_turns[id] case final t?) _abandon(t);
    await _book.remove(e);
    unawaited(_book.sync());
    // 「说过的话」在「记录」里还有一份，一起删，不然等于没删。闪记是另一样东西，留着。
    if (e.record != ERecKind.chat || e.keepId.isEmpty) return;
    try {
      await k.records.remove(e.keepId);
    } on BrainError {
      // 那边已经没有了。
    }
  }

  /* ================= 给别的模块用的 ================= */

  @override
  Future<void> say(String text, {String head = '', ClipButton? link}) async {
    final e = Entry(id: newId('tk'), at: k.now(), st: TalkSt.done)
      ..head = cut(head, 96)
      ..body = cut(text, kHeardMax)
      ..link = link;
    if (e.head.isEmpty && e.body.isEmpty) return;
    _book.add(e);
    await _book.save();
    unawaited(_book.sync());
  }

  @override
  Future<void> speak(String text) => _speaker.speak(text);
}

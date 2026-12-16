/// 听记：录音从背夹到手机、转成文字、整理成三句话和待办，再送回背夹；也管通话、闪记、对话的存档。
///
/// 各管一段，都只认 [Rec] 里的事实，谁先谁后断了都能接上：
/// book 存盘；sync 对账、取声音；pipe 转写、总结；put 告诉背夹；view 推出给人看的样子；
/// onair 正在录；caption 字幕；player 播放；export 导出。
library;

import 'dart:async';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show ServiceId, ServicePhase;

import '../api.dart';
import '../fmt.dart';
import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'caption.dart';
import 'consts.dart';
import 'detail.dart';
import 'export.dart';
import 'model.dart';
import 'onair.dart';
import 'pipe.dart';
import 'player.dart';
import 'put.dart';
import 'sync.dart';
import 'text.dart';
import 'upload.dart';
import 'view.dart';

class RecModule extends BrainModule implements CardOwner {
  /// [put] 只有测试才换。
  RecModule(super.k, {PutFile put = httpPut}) {
    final now = Now();
    _view = View(k, now);
    _book = Book(k, _view.row);
    _pipe = Pipe(k, _book, _view, put, _finished);
    _sync = Sync(k, _book, _view, _pipe.pump);
    _teller = Teller(k, _book, _view, _pipe);
    _onair = OnAir(k, _book);
    _captions = Captions(k, _book, _view, _onair.caption);
    _player = Player(k, _book, _sync);
    _details = Details(_book, _view, _pipe);
    _exporter = Exporter(k, _view, _pipe);
  }
  late final View _view;
  late final Book _book;
  late final Pipe _pipe;
  late final Sync _sync;
  late final Teller _teller;
  late final OnAir _onair;
  late final Captions _captions;
  late final Player _player;
  late final Details _details;
  late final Exporter _exporter;
  Timer? _clean;

  /// 各项服务上次是好是坏、用的哪个账号。
  final _served = <ServiceId, (ServicePhase, String?)>{};

  /// 两个接口里有同名不同样的（`live`、`start`），一个类没法两边都实现，所以分成两个。
  late final RecordApi api = _Api(this);
  late final RecordPort port = _Port(this);

  @override
  Future<void> start() async {
    _sync.listen();
    _teller.listen();
    _onair.listen();
    _captions.listen();
    k.clip
      ..on<PushMtodoAdd>(_added)
      ..ready.changes.listen((on) {
        _book.touchAll();
        // 蓝牙会时断时续，不能每连一次就把停下来的全试一遍。
        if (on) _pipe.chance(sure: false);
      })
      ..settings.changes.listen((_) {
        // 收回同意当场生效：在路上的也停下，结果不要。
        if (!_view.consent) _pipe.cancelAll();
        _book.touchAll();
        _pipe.pump();
        _sync.kick();
      });
    k.hub.changes.listen(_service);
    k.prefs.changes.listen((_) {
      _book.touchAll();
      _sync.kick();
      unawaited(_cleanUp());
    });
    k.host.opener.foregroundChanges.listen((on) {
      if (!on) return;
      _pipe.chance(sure: false);
      _sync.kick();
    });
    _book.changed.listen((_) => _teller.kick());
    k.acts.on(ERun.recRetry, _again);

    await _book.loaded;
    await _sync.start();
    await _pipe.start();
    _teller.start();
    _clean = Timer.periodic(kCleanEvery, (_) => _cleanUp());
    for (final r in _book.all) {
      _today(r);
    }
    _onair.refresh();
    _pipe.chance();
    _sync.kick();
    unawaited(_cleanUp());
    k.cards.own(ECardKind.info, this);
  }

  /// 服务刚出毛病也会报一声「变了」，那不是机会；变好了、换了账号才是。
  void _service(ServiceId id) {
    final s = k.hub.stateOf(id), was = _served[id];
    _served[id] = (s.phase, s.tail);
    if (s.phase != ServicePhase.ok) {
      _book.touchAll();
      return _pipe.pump();
    }
    // 刚填好、测试通过、换了账号：用户等着看它动起来，马上试。同一个账号用着用着自己好了的，隔一会儿才算一次，
    // 不然一项时好时坏，另一项每成一次就把它叫醒一次，白费流量。
    _pipe.chance(sure: was?.$1 != ServicePhase.problem || was?.$2 != s.tail);
  }

  @override
  Future<void> stop() async {
    _clean?.cancel();
    _captions.end();
    _onair.stop();
    _sync.stop();
    _pipe.stop();
    _teller.stop();
    await _player.stop();
  }

  @override
  Future<void> unbound() => _sync.unbound();

  @override
  Future<void> wipe() async {
    _captions.end();
    await _player.stop();
    final ids = [for (final r in _book.all) r.id];
    _book.clear();
    await _pipe.wipe();
    await _sync.wipe();
    _teller.wipe();
    _details.clear();
    _onair.refresh();
    for (final id in ids) {
      k.today.del(_cardId(id));
    }
  }

  Rec _get(String id) => _book[id] ?? (throw const BrainError('这条记录已经不在了。', code: 'gone'));

  void _needClip() {
    if (!k.clip.ready.value) throw BrainError.noClip;
  }

  /* ---------------- 整理好了 ---------------- */

  static String _cardId(String id) => 'rec-$id';
  static String _route(String id) => '/records/minutes?id=$id';

  /// 「纪要好了」那张推送卡的编号。编号最长 32 字节。
  static String _infoId(String id) => 'ci-$id'.substring(0, min(Lim.idMax, id.length + 3));

  void _finished(Rec r) {
    _today(r);
    if (r.told || r.kind != ERecKind.meeting) return;
    r.told = true;
    final now = k.now(), from = r.askedAt ?? r.endedAt ?? now;
    final recorded = r.askedAt ?? r.start?.add(Duration(milliseconds: r.durMs)) ?? from;
    // 马上就好的，人还在看着；很久以前录的补传上来，也不用打扰。
    final quiet = now.difference(from) <= kSlow || now.difference(recorded) > kCardFresh;
    unawaited(_tellReady(r, now, quiet: quiet));
  }

  Future<void> _tellReady(Rec r, DateTime now, {required bool quiet}) async {
    final title = cut(r.showTitle, _kCardTitle);
    try {
      await _book.save(r);
      if (quiet) return;
      if (r.onClip) {
        await k.cards.put(
          PushCard(
            id: _infoId(r.id),
            kind: ECardKind.info,
            pri: 3,
            showAt: toSec(now),
            expireAt: toSec(now.add(kCardFresh)),
            pill: cut('纪要好了 · ${r.showTitle}', _kCardTitle),
            title: title,
            body: cut(r.line, Lim.bodyMax),
            src: '听记',
            yes: '看一眼',
            no: '知道了',
            ref: r.clipId,
            rev: 0,
          ),
        );
      }
      if (!k.host.opener.foreground) {
        await k.acts.notify(_cardId(r.id), NoteKind.result, '纪要好了', _noteOf(r, now), route: _route(r.id));
      }
    } on BrainError {
      // 提醒没送到不要紧，记录里已经有了。
    }
  }

  static const int _kCardTitle = 96;

  /// 锁着屏别人也看得见，所以不写标题；哪天几点录的、记了几条待办，够他认出是哪一场。
  static String _noteOf(Rec r, DateTime now) {
    final at = r.start, n = r.openTasks.length;
    return '${at == null ? '刚才' : '${fmtWhen(at, now)} '}录的那场${n == 0 ? '' : '，记下 $n 条待办'}。';
  }

  /// 这种卡只是告诉他一声：按左键背夹自己会打开那条记录（docs/02 第 13 节），这里没有要办的。
  @override
  Future<void> onKey(PushCard c, PushCardAck a) async {}

  @override
  Future<CardEdit> onEdit(PushCard c, {String? chip, String? words}) async =>
      const CardEdit(null, '这张卡没有能改的。');

  /// 「今天」页的卡。只放当天整理好的；重启后要重新挂上按钮。
  void _today(Rec r) {
    final at = r.readyAt, now = k.now();
    if (r.kind != ERecKind.meeting || at == null) return;
    if (at.year != now.year || at.month != now.month || at.day != now.day) return;
    final n = r.openTasks.length;
    k.today.put(
      TodayCard(
        id: _cardId(r.id),
        kind: TodayKind.minutes,
        kicker: '听记 · 整理好了',
        title: r.showTitle,
        lines: r.lines.isEmpty ? [r.line] : r.lines,
        at: at,
        actions: [if (n > 0) TodayAction('todos', '转成待办 · $n', primary: true)],
        route: _route(r.id),
      ),
      onAction: (_) => accept(r.id, [for (final t in r.openTasks) t.idx]),
    );
  }

  /* ---------------- 会后待办 ---------------- */

  /// 背夹上点了「转成待办」。背夹已经自己加好了，这里照同一个编号加，不会重复。
  Future<void> _added(PushMtodoAdd p) async {
    await _book.loaded;
    final r = _book.byClip(p.id);
    if (r == null || r.kind != ERecKind.meeting) return;
    await accept(r.id, p.idx);
  }

  Future<void> accept(String id, List<int> idx) async {
    final r = _get(id);
    var n = 0;
    for (final t in r.todos) {
      if (!idx.contains(t.idx) || t.added || t.dropped) continue;
      final todo = 'mt-${r.clipId.substring(1)}-${t.idx}', old = k.todos.byId(todo);
      if (old != null) {
        // 背夹先加好了。「只说了哪天」协议里没地方写，它那条没有日子，补上。
        if (t.allDay && old.due == null && old.state == ETodoState.open) {
          await k.todos.edit(
            todo,
            TodoDraft(
              old.title,
              note: old.note ?? '',
              due: t.due,
              allDay: true,
              important: old.pri == 1,
              repeat: old.repeat ?? ERepeat.none,
            ),
          );
        }
      } else if (!k.todos.all.any((x) => x.state == ETodoState.open && x.title == t.title)) {
        // 已经有一条同名的没做完，就不再加一条（原型也按标题去重）。
        await k.todos.add(
          TodoDraft(t.title, due: t.due, allDay: t.allDay),
          id: todo,
          src: TodoSrc(
            type: ESrcType.minutes,
            ref: 'meeting:${r.clipId}',
            atMs: t.at,
            who: t.who.isEmpty ? null : t.who,
          ),
          action: ClipAction(type: EActionType.openRec, arg: r.clipId),
          from: r.showTitle,
        );
      }
      t.added = true;
      n++;
    }
    if (n > 0) await _edited(r);
  }

  /// 三句话、待办、标题、说话人有变：存盘，背夹和「今天」页跟着变。
  Future<void> _edited(Rec r) async {
    r.rev++;
    await _book.save(r);
    _today(r);
  }

  Task _task(Rec r, int idx) {
    for (final t in r.todos) {
      if (t.idx == idx && !t.dropped) return t;
    }
    throw const BrainError('这条待办已经不在了。', code: 'gone');
  }

  /* ---------------- 再来一遍 ---------------- */

  Future<void> _again(Act a) async {
    await _book.loaded;
    final r = _book.byClip(a.req.ref ?? '');
    if (r == null) {
      return a.put(EActSt.failed, title: '没找到这条记录', text: '它可能已经删了。', err: ClipErr.notFound);
    }
    try {
      _needConsent();
      // 背夹上同一颗钮：没整理成的是「接着来」，整理好的是「重新来」。
      _whole(r) ? await api.redo(r.id) : await api.retry(r.id);
      await a.put(EActSt.success, title: '在重新整理', text: '好了会告诉你。');
    } on BrainError catch (e) {
      await a.put(EActSt.failed, title: '没法重新整理', text: e.text, err: e.code);
    }
  }

  /// 整理好了，没有缺的。
  bool _whole(Rec r) => r.ready && !r.plain && r.holes == 0;

  /// 没同意就一个字节都不往外发（docs/08 第 7 节）。
  void _needConsent() {
    if (_view.consent) return;
    throw const BrainError('还没同意把录音发去转写。去「隐私」里打开，就能整理。', arg: 'cloud_ok', code: 'cloud_ok');
  }

  /// 重新整理之前：声音要在，也要同意过发出去。[anew] = 从头再转一遍，转好的字不算数。
  void _ask(Rec r, {required bool anew}) {
    if (r.live) throw const BrainError('这场还在录。停了再整理。', code: ClipErr.recording);
    if (!(anew ? r.here.isNotEmpty : r.hasSound) && !r.clipAudio) {
      throw BrainError(r.cleaned ? '原声到期清掉了，没法再整理。' : '原声已经不在了，没法再整理。', code: 'no_audio');
    }
    final fetch = r.clipAudio && (r.cleaned || r.foreign || !r.synced || r.missing.isNotEmpty);
    // 声音还在背夹上，点「再试」是要先传过来。传到自己手机上不用等同意，发出去之前还会再看。
    if (anew || !fetch) _needConsent();
    r
      ..told = false
      ..askedAt = k.now();
    if (fetch) {
      r
        ..want = true
        ..cleaned = false;
    }
  }

  /* ---------------- 原声留几天 ---------------- */

  /// 只清已经整理好、而且没有缺口的：没转成文字的声音是唯一的一份。
  Future<void> _cleanUp() async {
    final days = k.prefs.value.keepAudioDays;
    if (days <= 0) return;
    for (final r in [..._book.all]) {
      final at = r.readyAt;
      if (!r.hasTalk || !r.ready || r.plain || r.holes > 0 || at == null || r.here.isEmpty) continue;
      if (k.now().difference(at) < Duration(days: days) || _player.shown.value?.id == r.id) continue;
      r.cleaned = true;
      for (final s in r.segs) {
        s.got = false;
      }
      try {
        await Book.noteThenDelete(() => _book.save(r), () async {
          for (final s in r.segs) {
            await k.store.remove(segFile(r.id, s.n));
          }
        });
      } on BrainError {
        // 没记住也不要紧：下次启动会再清一遍。
      }
    }
  }
}

/// 界面用的。
class _Api implements RecordApi {
  _Api(this.m);
  final RecModule m;
  Kernel get k => m.k;
  Book get _book => m._book;

  @override
  Live<List<RecordRow>> get rows => _book.rows;
  @override
  Live<LiveRec?> get live => m._onair;
  @override
  Live<PlayView?> get player => m._player.shown;
  @override
  Live<RecordDetail?> detail(String id) => m._details.of(id);

  /// 空格隔开的几个词都要有。找标题、三句话、待办、备注、正文，再翻全文；全文里找到的把那一句放在行里。
  @override
  Future<List<RecordRow>> search(String words) async {
    final want = words.toLowerCase().split(RegExp(r'\s+')).where((w) => w.isNotEmpty).toList();
    if (want.isEmpty) return rows.value;
    final out = <RecordRow>[];
    for (final r in _book.newest) {
      final head = [
        r.showTitle,
        ...r.lines,
        ...r.todos.map((t) => t.title),
        ...r.marks.map((m) => m.text ?? ''),
        ...r.facts,
        r.body,
        r.line,
      ].join('\n').toLowerCase();
      final row = m._view.row(r);
      final rest = want.where((w) => !head.contains(w)).toList();
      if (rest.isEmpty) {
        out.add(row);
        continue;
      }
      if (r.textRun == 0) continue;
      final lines = (await m._pipe.readText(r, r.textRun))?.lines ?? const <Line>[];
      final hit = [for (final w in rest) lines.indexWhere((l) => l.text.toLowerCase().contains(w))];
      if (hit.contains(-1)) continue;
      out.add(row.withLine(lines[hit.first].text));
    }
    return out;
  }

  @override
  Future<void> start({String? title}) => _start(title: title);

  Future<void> _start({String? title, String? eventId}) async {
    await _book.loaded;
    m._needClip();
    if (live.value != null) throw const BrainError('已经在录了。要录新的，先停下这一场。', code: ClipErr.busy);
    final now = k.now();
    final e = eventId == null ? k.agenda.around(now) : k.agenda.byId(eventId);
    final name = cut(title ?? e?.raw.title ?? '', Lim.titleMax);
    final RecCtlRsp rsp;
    try {
      rsp = await k.clip.call(
        RecCtlReq(do_: ERecDo.start, title: name.isEmpty ? null : name, eventId: eventId ?? e?.id),
      );
    } on BrainError catch (e) {
      throw _why(e);
    }
    final id = rsp.id ?? '';
    // 没给编号、或者推送先到了：rec_evt 会带来这一条。
    if (!recIdOk(id) || _book.byClip(id) != null) return;
    await _book.add(
      Rec(id, ERecKind.meeting, now)
        ..title = name
        ..by = name.isEmpty ? TitleBy.none : TitleBy.event
        ..eventId = eventId ?? e?.id
        ..start = now
        ..live = true
        ..onClip = true
        ..clipAudio = true,
    );
    // 叫的人接着就要问「正在录的是哪场」。
    m._onair.refresh();
  }

  /// 录音盘的事，背夹只回「忙」「用不了」，他不知道该做什么：说具体。
  BrainError _why(BrainError e) => switch (e.code) {
    ClipErr.busy when k.clip.state?.fs.st == EFsState.usb => const BrainError(
      '录音盘正借给电脑用。先在电脑上弹出，再开始录。',
      code: 'usb',
    ),
    ClipErr.busy when k.clip.state?.fs.st == EFsState.busy => const BrainError(
      '背夹正在检查录音盘，等它好了再录。',
      fix: Fix.retry,
      code: ClipErr.busy,
    ),
    ClipErr.noMedia => const BrainError('背夹的录音盘用不了。去「存储」看看是什么情况。', code: ClipErr.noMedia),
    ClipErr.noSpace => const BrainError('背夹的录音盘满了，录不了。先去「存储」清掉已经在手机里的声音。', code: ClipErr.noSpace),
    _ => e,
  };

  @override
  Future<void> stop() async {
    m._needClip();
    if (live.value == null) throw const BrainError('现在没在录。', code: 'not_recording');
    final rsp = await k.clip.call(const RecCtlReq(do_: ERecDo.stop));
    if (rsp.state != ERecState.deleted) return m._onair.stopped();
    // 不到 3 秒的背夹不留，也不会再提起它。
    if (_book.byClip(rsp.id ?? '') case final r?) await _book.drop(r);
    throw const BrainError('录得太短，没有存下来。要录的话，多录几秒再停。', code: 'too_short');
  }

  @override
  Future<void> mark() async {
    m._needClip();
    if (live.value == null) throw const BrainError('现在没在录。先开始录音，再标记。', code: 'not_recording');
    await k.clip.call(const RecCtlReq(do_: ERecDo.mark));
  }

  @override
  Future<void> rename(String id, String title) async {
    final t = cut(title, Lim.titleMax);
    if (t.isEmpty) throw const BrainError('标题不能空着，写几个字。', code: 'empty_title');
    final r = m._get(id)
      ..title = t
      ..by = TitleBy.user;
    r.nameDue = r.onClip;
    await m._edited(r);
  }

  @override
  Future<void> remove(String id) async {
    final r = m._get(id);
    if (r.live) throw const BrainError('这场还在录。先停下再删。', code: ClipErr.recording);
    await m._player.stop(id);
    k.today.del(RecModule._cardId(id));
    await _book.remove(r);
    unawaited(m._sync.flushRemovals());
    // 「纪要好了」还没点的也撤掉，免得点进去是空的。
    await k.acts.unnotify(RecModule._cardId(id));
    if (k.cards.get(RecModule._infoId(id)) != null) {
      await k.cards.del(RecModule._infoId(id), why: 'done_on_phone');
    }
  }

  @override
  Future<void> retry(String id) async {
    final r = m._get(id);
    if (m._whole(r)) return;
    m._ask(r, anew: false);
    if (r.foreign) r.synced = false;
    await m._pipe.retry(r);
    m._sync.push(r);
  }

  @override
  Future<void> redo(String id, {int? speakers}) async {
    final r = m._get(id);
    final Engine by;
    if ((speakers ?? 1) > 1) {
      // 钉钉听记会把录音存进用户的钉钉空间，所以有百炼就先用百炼（docs/01 D24 两样都可选）。
      by = k.hub.longStt != null
          ? Engine.long
          : k.hub.minutes != null
          ? Engine.ding
          : throw BrainError(
              '要分说话人，先接上能整场转写的服务。',
              fix: Fix.configure,
              arg: ServiceId.bailian.name,
              code: 'no_long',
            );
    } else if (k.hub.stt == null && k.hub.longStt == null) {
      throw BrainError('先接上语音服务，再重新整理。', fix: Fix.configure, arg: ServiceId.bailian.name, code: 'no_stt');
    } else {
      by = Engine.seg;
    }
    m._ask(r, anew: true);
    if (r.foreign) {
      r
        ..foreign = false
        ..synced = false;
    }
    await m._pipe.redo(r, by, people: speakers);
    m._sync.push(r);
  }

  @override
  Future<void> renameSpeaker(String id, int n, String name) async {
    final r = m._get(id), to = cut(name, kNameBytes);
    if (to.isEmpty) throw const BrainError('名字不能空着。', code: 'empty_name');
    if (!r.speakers.containsKey(n)) throw const BrainError('没有这个说话人了。', code: 'gone');
    r.speakers = {...r.speakers, n: to};
    await m._edited(r);
  }

  @override
  Future<void> editTodo(String id, int idx, {String? title, DateTime? due, bool clearDue = false}) async {
    final r = m._get(id), t = m._task(r, idx);
    if (t.added) throw const BrainError('这条已经在「待办」里了，去那里改。', code: 'added');
    final name = title == null ? t.title : cut(title, Lim.titleMax);
    if (name.isEmpty) throw const BrainError('写一句要做什么，再保存。', code: 'empty_title');
    t
      ..title = name
      ..edited = true;
    if (clearDue || due != null) {
      t
        ..due = clearDue ? null : due
        ..allDay = false;
    }
    await m._edited(r);
  }

  @override
  Future<void> acceptTodos(String id, List<int> idx) => m.accept(id, idx);

  @override
  Future<void> dropTodo(String id, int idx) async {
    final r = m._get(id), t = m._task(r, idx);
    if (t.added) throw const BrainError('这条已经在「待办」里了，去那里删。', code: 'added');
    t.dropped = true;
    await m._edited(r);
  }

  @override
  Future<void> fetchAudio(String id) async {
    final r = m._get(id);
    if (r.here.isNotEmpty && r.missing.isEmpty) return;
    if (!r.clipAudio) throw const BrainError('这条没有留下声音。', code: 'no_audio');
    r
      ..want = true
      ..cleaned = false;
    await _book.save(r);
    m._sync.push(r);
    if (!k.clip.ready.value) throw const BrainError('背夹没连上。连上以后会自动传过来。', fix: Fix.connect, code: 'no_clip');
  }

  @override
  Future<void> play(String id, {Duration? from}) => m._player.play(m._get(id), from: from);
  @override
  Future<void> pause() => m._player.pause();
  @override
  Future<String> export(String id, ExportKind kind) => m._exporter.export(m._get(id), kind);
}

/// 别的模块用的。
class _Port implements RecordPort {
  _Port(this.m);
  final RecModule m;
  Kernel get k => m.k;
  Book get _book => m._book;

  @override
  LiveRec? get live => m._onair.value;
  @override
  Future<void> start({String? title, String? eventId}) =>
      (m.api as _Api)._start(title: title, eventId: eventId);
  @override
  Future<void> stop() => m.api.stop();
  @override
  Future<void> remove(String id) async {
    await _book.loaded;
    await m.api.remove(id);
  }

  @override
  Future<void> note(String recId, Duration at, String text) async {
    await _book.loaded;
    final r = _book.byClip(recId) ?? (k.clip.ready.value ? await m._sync.pull(recId) : null);
    if (r == null) throw const BrainError('那场录音已经不在了，备注没存上。', code: 'gone');
    final ms = at.inMilliseconds.clamp(0, kRecMaxMs);
    if (r.addMark(RecMark(ms: ms, kind: EMarkKind.note, text: text))) await _book.save(r);
  }

  /// 同一个编号再存一次就是更新：对话越说越长，通话摘要后到。
  @override
  Future<void> save(RecItem it, {String body = '', List<String> facts = const []}) async {
    if (!recIdOk(it.id)) throw const BrainError('这条记录的编号不对，没存上。', code: 'bad_id');
    await _book.loaded;
    // 用户删掉的，别的模块补一刀也不再冒出来。
    if (_book.deletedHere(it.id)) return;
    await _book.reread(it.id);
    final now = k.now(), known = _book[it.id];
    final r = known ?? Rec(it.id, it.kind, now);
    final words = body.replaceAll(RegExp(r'[\x00-\x09\x0b-\x1f\x7f]+'), ' ').trim();
    r
      ..start = fromSecOrNull(it.start) ?? r.start ?? now
      ..durMs = it.durMs.clamp(0, kRecMaxMs)
      ..body = String.fromCharCodes(words.runes.take(kBodyChars))
      ..facts = [for (final f in facts.take(kFactsMax)) cut(f, Lim.lineMax)]
      ..line = cut(it.line ?? words.split('\n').first, Lim.lineMax)
      ..synced = true
      ..endedAt ??= now;
    if (r.by != TitleBy.user && it.title.trim().isNotEmpty) {
      r
        ..title = cut(it.title, Lim.titleMax)
        ..by = TitleBy.event;
    }
    if (it.eventId case final e?) r.eventId = e;
    if (it.audio == EAudioWhere.clip || it.audio == EAudioWhere.both) r.clipAudio = true;
    if (known != null) return _book.save(r);
    // 背夹自己存的那一份先到了：合成一条，用这里的编号，存的人还要拿它来改、来撤销。
    for (final x in [..._book.all]) {
      if (x.kind != r.kind || !x.onClip || x.segs.isNotEmpty || x.twin != null) continue;
      if (r.kind != ERecKind.memo && r.kind != ERecKind.chat) break;
      if (!Sync.sameNote(x, r.start, r.title, r.line)) continue;
      r
        ..twin = x.id
        ..onClip = true;
      await _book.drop(x);
      break;
    }
    await _book.add(r);
  }
}

extension on RecordRow {
  RecordRow withLine(String line) => RecordRow(
    id: id,
    kind: kind,
    title: title,
    start: start,
    dur: dur,
    stage: stage,
    pct: pct,
    level: level,
    status: status,
    line: line,
    audio: audio,
    marks: marks,
    todosLeft: todosLeft,
  );
}

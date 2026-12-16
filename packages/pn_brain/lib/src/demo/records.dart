/// 演示的记录：列表、详情、录音、转写整理的每一步、播放、导出、会后待办。
library;

import 'dart:async';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import 'files.dart';
import 'records_data.dart';
import 'world.dart';

/// 录不到这么久就不存（原型没写，调研 01 第 9.4 节说要有「太短，没存」），待样机定。
const int _kMinRecS = 3;

/* 整理一条要经过的几步。真实按录音长短要几十秒到几分钟，演示里压到几秒。 */
const int _kTick = 250;
const int _kFetchTicks = 8;
const int _kTextTicks = 12;
const int _kSumMs = 2500;

/// 提前这么久就按了录音，也算那一场会（和 plan.dart 的 around 一样）。
const Duration _kEarly = Duration(minutes: 10);

/// 字幕几秒换一句。
const int _kCaptionS = 4;

/// 会场里说话的起伏。写死，截图和测试每次一样。
const List<int> _kLevels = [18, 42, 67, 55, 30, 12, 48, 72, 61, 25];

/// 闪记整理出来的话。
const String _kMemoText = '外壳再看一版磨砂的。';

/// 一场最多分几个说话人，和真的一样（rec/consts.dart 的 kSpeakersMax，协议就给这么多个名字的位置）。
const int _kSpeakers = 8;

/// 人名、标题的字节数（02a 的 spk.name、rec.title）。
const int _kNameBytes = 48;
const int _kTitleBytes = 120;

/// 说话记的闪记没有标题，拿前 16 个字当标题。
const int _kMemoTitleBytes = 48;

/// 找回来的旧录音没有文字，隔这么久铺一句。
const int _kSayGapS = 41;

/// 一句字幕最多停多久，免得中间没人说话时一直挂着。
const Duration _kSubtitleMax = Duration(seconds: 5);

final class DemoRecords implements RecordApi {
  DemoRecords(this.w) {
    if (w.seeded) {
      for (final d in otherRecords(w.plan, w.scene)) {
        _all[d.row.id] = d.edit();
      }
    }
    _emit();
  }

  final DemoWorld w;
  final _all = <String, RecordDetail>{};
  final _cells = <String, Cell<RecordDetail?>>{};

  /// 正在整理的那几条各自排着的下一步。
  final _work = <String, Timer?>{};

  /// 他点过要传的。半路断开、录音盘借出去，回来以后接着传，不用再点一次。
  final _want = <String>{};

  @override
  final Cell<List<RecordRow>> rows = Cell(const []);
  @override
  final Cell<LiveRec?> live = Cell(null);
  @override
  final Cell<PlayView?> player = Cell(null);

  String get talkedId => recId('r', w.plan.talked, '7f3a');

  /* ---------------- 取 ---------------- */

  void _emit() {
    final now = w.now();
    rows.value = [for (final d in _all.values) d.row]
      ..sort((a, b) {
        // 没有时间的排最后。
        if (a.start == null || b.start == null) return a.start == b.start ? 0 : (a.start == null ? 1 : -1);
        return (b.start ?? now).compareTo(a.start ?? now);
      });
  }

  @override
  Live<RecordDetail?> detail(String id) => _cells[id] ??= Cell(_all[id]);

  RecordDetail _get(String id) => _all[id] ?? (throw const BrainError('这条记录已经不在了。', code: 'gone'));

  /// 录完了的才能听、能整理、能删。
  RecordDetail _whole(String id) {
    final d = _get(id);
    if (d.row.stage == RecStage.recording) throw const BrainError('这场还在录。先停下，再来一次。', code: 'recording');
    return d;
  }

  void _put(RecordDetail d) {
    _all[d.row.id] = d;
    _cells[d.row.id]?.value = d;
    _emit();
  }

  void _drop(String id) {
    w.cancel(_work.remove(id));
    _want.remove(id);
    _all.remove(id);
    _cells[id]?.value = null;
    _emit();
  }

  @override
  Future<List<RecordRow>> search(String words) async {
    final q = words.trim().toLowerCase();
    if (q.isEmpty) return const [];
    bool has(String s) => s.toLowerCase().contains(q);
    return [
      for (final r in rows.value)
        if (has(r.title) ||
            has(r.line) ||
            has(_all[r.id]!.body) ||
            _all[r.id]!.lines.any(has) ||
            _all[r.id]!.text.any((t) => has(t.text)) ||
            _all[r.id]!.todos.any((t) => has(t.title)))
          r,
    ];
  }

  /// 声音还在背夹上的：存储页要列、要算占多少。
  List<RecordRow> get onClip => [
    for (final r in rows.value)
      if (r.audio == EAudioWhere.clip || r.audio == EAudioWhere.both) r,
  ];

  /* ---------------- 录 ---------------- */

  Timer? _tick;
  DateTime? _startedAt;

  @override
  Future<void> start({String? title}) async {
    w.clip.needClip();
    if (live.value != null) throw const BrainError('已经在录了。要录新的，先停下这一场。', code: 'busy');
    final fs = w.files.info.value;
    if (fs == null || fs.st == EFsState.usb) {
      throw const BrainError('录音盘正借给电脑用。先在电脑上弹出，再开始录。', code: 'usb');
    }
    if (fs.freeMin < 1) {
      throw const BrainError('背夹的录音盘满了，录不了。先去「存储」清掉已经在手机里的声音。', code: 'storage_full');
    }
    final now = w.now();
    final name = cut(title ?? '', _kTitleBytes);
    final t = name.isNotEmpty ? name : _eventAt(now) ?? _plainTitle(now);
    final id = recId('r', now, _tail());
    _startedAt = now;
    live.value = LiveRec(
      id,
      title: t,
      level: _kLevels.first,
      left: Duration(minutes: fs.freeMin),
    );
    _put(
      RecordDetail(
        row: RecordRow(
          id: id,
          kind: ERecKind.meeting,
          title: t,
          start: now,
          stage: RecStage.recording,
          level: Level.busy,
          status: '正在录',
          audio: EAudioWhere.clip,
        ),
      ),
    );
    w.clip.setRecording(id);
    _tick = w.every(const Duration(seconds: 1), _oneSecond);
  }

  /// 这会儿在开哪个会。提前几分钟就按了录音的也算那一场。
  String? _eventAt(DateTime now) {
    final near = now.add(_kEarly);
    return w.agenda.events.value
        .map((e) => e.raw)
        .where((e) => !e.allDay && !e.cancelled && !near.isBefore(e.start) && now.isBefore(e.end))
        .lastOrNull
        ?.title;
  }

  /// 没有日程、也没起名字时的写法（docs/03 的 G13）：「录音 11-26 14:05」。
  static String _plainTitle(DateTime t) {
    String two(int v) => '$v'.padLeft(2, '0');
    return '录音 ${two(t.month)}-${two(t.day)} ${fmtClock(t)}';
  }

  int _made = 0;

  /// 同一分钟里录两场也不能重号，删过的号也不再用：背夹的回收站里可能还有它。
  String _tail() => (0xd001 + _made++).toRadixString(16);

  bool _oneSecond() {
    final r = live.value;
    if (r == null) return false;
    final s = r.dur.inSeconds + 1;
    final lines = liveLines(w.plan.tripDay);
    live.value = r.edit(
      dur: Duration(seconds: s),
      level: _kLevels[s % _kLevels.length],
      caption: s < _kCaptionS ? '' : lines[(s ~/ _kCaptionS - 1) % lines.length],
      left: Duration(seconds: max(0, (r.left?.inSeconds ?? 0) - 1)),
    );
    return true;
  }

  @override
  Future<void> mark() async {
    w.clip.needClip();
    final r = live.value;
    if (r == null) throw const BrainError('现在没在录。先开始录音，再标记。', code: 'not_recording');
    live.value = r.edit(
      marks: [
        ...r.marks,
        RecMark(ms: r.dur.inMilliseconds, kind: EMarkKind.mark),
      ],
    );
  }

  @override
  Future<void> stop() async {
    w.clip.needClip();
    if (live.value == null) throw const BrainError('现在没在录。', code: 'not_recording');
    stopNow();
  }

  /// 停下并存好。关机、解绑之前也走这里，没在录就什么都不做。
  void stopNow() {
    final r = live.value;
    if (r == null) return;
    w.cancel(_tick);
    live.value = null;
    w.clip.setRecording(null);
    if (r.dur.inSeconds < _kMinRecS) {
      _drop(r.id);
      w.say('太短，没存', '不到 $_kMinRecS 秒的录音不留。');
      return;
    }
    _put(_recorded(r));
    w.files.publish();
    _fetch(r.id);
  }

  /// 录到的字幕就是全文，标记落在哪句就标哪句。一句说 [_kCaptionS] 秒，没说完的那句也算。
  RecordDetail _recorded(LiveRec r) {
    final lines = liveLines(w.plan.tripDay);
    final n = min((r.dur.inSeconds / _kCaptionS).ceil(), lines.length);
    return RecordDetail(
      row: RecordRow(
        id: r.id,
        kind: ERecKind.meeting,
        title: r.title,
        start: _startedAt,
        dur: r.dur,
        audio: EAudioWhere.clip,
        marks: r.marks.length,
      ),
      text: [
        for (var i = 0; i < n; i++)
          SaidLine(
            i,
            Duration(seconds: i * _kCaptionS),
            lines[i],
            mark: r.marks.any((m) => m.ms ~/ 1000 ~/ _kCaptionS == i),
          ),
      ],
      marks: r.marks,
    );
  }

  /* ---------------- 整理：传到手机 → 转写 → 总结 ---------------- */

  void _stage(
    String id,
    RecStage stage,
    String status, {
    int? pct,
    Level level = Level.busy,
    Fix fix = Fix.none,
    String? arg,
  }) {
    final d = _all[id];
    if (d == null) return;
    _put(
      d.edit(
        row: d.row.edit(stage: stage, status: status, level: level, pct: () => pct),
        fix: fix,
        fixArg: () => arg,
      ),
    );
  }

  void _then(String id, int wait, void Function() f) {
    w.cancel(_work[id]);
    _work[id] = w.after(ms(wait), f);
  }

  /// 一格一格往前走，走满了接 [done]。
  void _ramp(String id, int ticks, void Function(int pct) show, void Function() done, [int at = 0]) {
    if (!_all.containsKey(id)) return;
    show(at * 100 ~/ ticks);
    _then(id, _kTick, () => at + 1 >= ticks ? done() : _ramp(id, ticks, show, done, at + 1));
  }

  /// 背夹和手机两边都没关掉，录完才自己传。演示当作手机一直连着 Wi-Fi。
  bool get _auto => w.clip.settings.value.recSync != false && w.prefs.value.value.fetch != FetchWhen.manual;

  /// [asked] 用户点了要传的，不管有没有开自动传。
  void _fetch(String id, {bool asked = false}) {
    if (asked) _want.add(id);
    if (!w.clip.connected) {
      return _stage(id, RecStage.onClip, '还在背夹上，连上后自动传', level: Level.plain, fix: Fix.connect);
    }
    if (w.files.lent) {
      return _stage(id, RecStage.onClip, '录音盘正借给电脑用，弹出后接着传', level: Level.warn, fix: Fix.retry);
    }
    if (!_want.contains(id) && !_auto) {
      return _stage(id, RecStage.onClip, '还在背夹上，点一下再传', level: Level.plain, fix: Fix.retry);
    }
    _ramp(id, _kFetchTicks, (p) => _stage(id, RecStage.fetching, '正在传到手机', pct: p), () {
      _audio(id, EAudioWhere.both);
      _transcribe(id);
      // 点了播放、等着声音传过来的，接着放。
      if (player.value case PlayView(loading: true, id: final waits) when waits == id) unawaited(play(id));
    });
  }

  bool get _agreed => w.clip.settings.value.cloudOk == true;

  /// 录音和文字能不能发出去。不能的停在 [stage] 这一步，写明在等什么。
  bool _canSend(String id, RecStage stage) {
    if (!_agreed) {
      _stage(id, stage, '等你同意把录音发去转写', level: Level.warn, arg: 'cloud_ok');
    } else if (!w.connect.filled(ServiceId.bailian)) {
      _stage(
        id,
        RecStage.failed,
        '还没接上语音服务，原声在',
        level: Level.warn,
        fix: Fix.configure,
        arg: ServiceId.bailian.name,
      );
    } else if (!w.online) {
      _stage(id, stage, '手机没网，连上后接着${stage == RecStage.summarizing ? '整理' : '转写'}', level: Level.warn);
    } else {
      return true;
    }
    return false;
  }

  void _transcribe(String id) {
    if (!_canSend(id, RecStage.transcribing)) return;
    _ramp(
      id,
      _kTextTicks,
      (p) => _stage(id, RecStage.transcribing, '正在转写 ${1 + p * 3 ~/ 100}/3', pct: p),
      () => _summarize(id),
    );
  }

  /// 背夹断开、连上，录音盘借出去、还回来，或者改了要不要自动传，重新看一遍：
  /// 传到一半的退回「还在背夹上」，在背夹上等着的接着传。
  void recheck() {
    final up = w.clip.connected && !w.files.lent;
    if (!up && (player.value?.loading ?? false)) _stopPlay();
    for (final r in rows.value) {
      if (r.stage == RecStage.onClip || (!up && r.stage == RecStage.fetching)) {
        w.cancel(_work.remove(r.id));
        _fetch(r.id);
      }
    }
  }

  /// 要发出去才做得成的那几步。来电是另外整理的（calls.dart），不归这里管。
  static bool _sending(RecordRow r) =>
      r.kind != ERecKind.call && (r.stage == RecStage.transcribing || r.stage == RecStage.summarizing);

  /// 收回同意、断开语音服务，当场生效：正在转写、整理的停下来等。
  void hold() {
    for (final r in rows.value) {
      if (_sending(r) && r.level == Level.busy && !_canSend(r.id, r.stage)) w.cancel(_work.remove(r.id));
    }
  }

  /// 同意上云、接上语音服务以后，停着等的那几条接着往下走。
  void resume() {
    for (final d in [..._all.values]) {
      final r = d.row, waiting = _sending(r) && r.level == Level.warn;
      if (waiting && r.stage == RecStage.summarizing) {
        _summarize(r.id);
      } else if (waiting || (r.stage == RecStage.failed && d.fix == Fix.configure)) {
        _transcribe(r.id);
      }
    }
  }

  void _summarize(String id) {
    if (!_canSend(id, RecStage.summarizing)) return;
    _stage(id, RecStage.summarizing, '正在整理三句话和待办');
    _then(id, _kSumMs, () => _finish(id));
  }

  void _finish(String id) {
    final d = _all[id];
    if (d == null) return;
    final day = w.plan.tripDay;
    // 以前整理过的留着原来的，只有头一回才写新的。
    final lines = d.lines.isNotEmpty ? d.lines : ['新方案这周定下来。', '物料清单今天下班前确认。', '方案$day下午三点前发出去。'];
    final todos = d.todos.isNotEmpty
        ? d.todos
        : [
            MinuteItem(0, '确认物料清单', due: w.plan.soon(18)),
            MinuteItem(1, '把方案发出去', due: DateTime(w.plan.trip.year, w.plan.trip.month, w.plan.trip.day, 15)),
          ];
    final memo = d.row.kind == ERecKind.memo;
    final said = d.body.isNotEmpty ? d.body : _kMemoText;
    _put(
      d.edit(
        row: d.row.edit(
          stage: RecStage.ready,
          status: '',
          level: Level.plain,
          pct: () => null,
          line: memo ? (d.row.line.isNotEmpty ? d.row.line : said) : lines.first,
          todosLeft: memo ? 0 : _left(todos),
        ),
        // 转出文字以后才写得出是用什么转的。
        engine: d.engine.isEmpty ? kEngine : null,
        body: memo ? said : null,
        lines: memo ? null : lines,
        todos: memo ? null : todos,
        text: d.text.isNotEmpty || memo
            ? null
            : [
                // 从回收站找回来的没有文字，按录音的长短铺几句。
                for (final (i, t) in liveLines(day).indexed)
                  if (_kSayGapS * i < d.row.dur.inSeconds) SaidLine(i, Duration(seconds: _kSayGapS * i), t),
              ],
      ),
    );
    if (memo) return;
    w.today.putMinutes(id);
    // 整理要一会儿，人多半已经走开了，好了要说一声（docs/03 的 G08）。
    w.say('纪要整理好了', d.row.title, level: Level.ok, route: '/records/minutes?id=$id');
  }

  static int _left(List<MinuteItem> todos) => todos.where((t) => !t.added && !t.dropped).length;

  @override
  Future<void> retry(String id) async {
    final d = _whole(id);
    if (d.row.audio == EAudioWhere.none) throw const BrainError('原声已经不在了，没法再整理。', code: 'no_audio');
    if (d.row.audio == EAudioWhere.clip) {
      w.clip.needClip();
      return _fetch(id, asked: true);
    }
    w.needNet();
    _transcribe(id);
  }

  @override
  Future<void> redo(String id, {int? speakers}) async {
    final d = _whole(id);
    if (d.row.audio == EAudioWhere.none) throw const BrainError('原声已经不在了，没法重新整理。', code: 'no_audio');
    // 没同意就一个字节都不往外发（docs/08 第 7 节）。
    if (!_agreed) {
      throw const BrainError('还没同意把录音发去转写。去「隐私」里打开，就能整理。', arg: 'cloud_ok', code: 'cloud_ok');
    }
    w.needNet();
    if (!w.connect.ok(ServiceId.bailian)) {
      throw const BrainError('先接上语音服务，再重新整理。', fix: Fix.configure, arg: 'bailian', code: 'no_stt');
    }
    final n = min(speakers ?? 0, _kSpeakers);
    if (n > 1) {
      // 演示不会真的听声音，轮着分给几个人，看得出分好以后的样子。
      _put(
        d.edit(
          text: [for (final t in d.text) SaidLine(t.i, t.at, t.text, spk: t.i % n + 1, mark: t.mark)],
          speakers: {for (var i = 1; i <= n; i++) i: d.speakers[i] ?? '说话人 $i'},
          engine: kWholeEngine,
        ),
      );
    }
    _summarize(id);
  }

  /* ---------------- 改 ---------------- */

  @override
  Future<void> rename(String id, String title) async {
    final t = cut(title, _kTitleBytes);
    if (t.isEmpty) throw const BrainError('标题不能空着，写几个字。', code: 'empty_title');
    final d = _get(id);
    _put(d.edit(row: d.row.edit(title: t)));
    // 正在录的那场，停下时按这里的标题存。
    if (live.value case final r? when r.id == id) live.value = r.edit(title: t);
    w.today.refreshMinutes(id);
  }

  @override
  Future<void> remove(String id) async {
    final d = _whole(id);
    if (player.value?.id == id) _stopPlay();
    if (w.clip.connected && onClip.any((r) => r.id == id)) w.files.trash(d.row);
    _drop(id);
    w.today.dropRecord(id);
    w.files.publish();
  }

  @override
  Future<void> renameSpeaker(String id, int n, String name) async {
    final d = _get(id);
    final to = cut(name, _kNameBytes);
    if (to.isEmpty) throw const BrainError('名字不能空着。', code: 'empty_name');
    if (!d.speakers.containsKey(n)) throw const BrainError('没有这个说话人了。', code: 'gone');
    _put(d.edit(speakers: {...d.speakers, n: to}));
  }

  void _setTodos(RecordDetail d, List<MinuteItem> todos) {
    _put(
      d.edit(
        row: d.row.edit(todosLeft: _left(todos)),
        todos: todos,
      ),
    );
    w.today.refreshMinutes(d.row.id);
  }

  @override
  Future<void> editTodo(String id, int idx, {String? title, DateTime? due, bool clearDue = false}) async {
    final d = _get(id);
    final t = title == null ? null : cut(title, _kTitleBytes);
    if (t != null && t.isEmpty) throw const BrainError('写一句要做什么，再保存。', code: 'empty_title');
    _setTodos(d, [
      for (final x in d.todos)
        x.idx == idx ? x.edit(title: t, due: clearDue ? () => null : (due == null ? null : () => due)) : x,
    ]);
  }

  @override
  Future<void> acceptTodos(String id, List<int> idx) async {
    final d = _get(id);
    final call = d.row.kind == ERecKind.call;
    final open = {
      for (final t in w.todos.items.value)
        if (t.todo.state == ETodoState.open) t.todo.title,
    };
    for (final t in d.todos) {
      // 已经有同名的没做完，就不再加一条（原型也按标题去重）。
      if (!idx.contains(t.idx) || t.added || t.dropped || open.contains(t.title)) continue;
      w.todos.addFrom(
        TodoDraft(t.title, due: t.due, allDay: t.allDay),
        id: '${call ? 'ct' : 'mt'}-${id.substring(1)}-${t.idx}',
        src: TodoSrc(type: call ? ESrcType.call : ESrcType.minutes, ref: '${call ? 'call' : 'meeting'}:$id'),
        from: d.row.title,
      );
    }
    _setTodos(d, [for (final t in d.todos) idx.contains(t.idx) && !t.dropped ? t.edit(added: true) : t]);
  }

  @override
  Future<void> dropTodo(String id, int idx) async {
    final d = _get(id);
    _setTodos(d, [for (final t in d.todos) t.idx == idx && !t.added ? t.edit(dropped: true) : t]);
  }

  /* ---------------- 声音 ---------------- */

  void _audio(String id, EAudioWhere where) {
    final d = _all[id];
    if (d == null) return;
    _want.remove(id);
    _put(d.edit(row: d.row.edit(audio: where)));
    w.files.publish();
  }

  /// 背夹上那一份没有了：清理、删除、格式化、解绑以后。
  void clipAudioGone(Iterable<String> ids) {
    for (final id in ids.toList()) {
      final d = _all[id];
      if (d == null) continue;
      switch (d.row.audio) {
        case EAudioWhere.both:
          _put(d.edit(row: d.row.edit(audio: EAudioWhere.phone)));
        case EAudioWhere.clip:
          // 正等着它传过来放的，等不到了。
          if (player.value?.id == id) _stopPlay();
          final lost = d.row.stage != RecStage.ready;
          if (lost) w.cancel(_work.remove(id));
          _put(
            d.edit(
              row: d.row.edit(
                audio: EAudioWhere.none,
                stage: lost ? RecStage.failed : null,
                level: lost ? Level.bad : null,
                status: lost ? '声音没传过来，背夹上也没有了' : null,
                pct: lost ? () => null : null,
              ),
            ),
          );
        default:
          break;
      }
    }
  }

  /// 在「存储」里下载的，声音已经拿到手机。还没整理的接着往下整理，不用再传一遍。
  void clipAudioBoth(String id) {
    _audio(id, EAudioWhere.both);
    final s = _all[id]?.row.stage;
    if (s == RecStage.onClip || s == RecStage.fetching) _transcribe(id);
  }

  /// 从背夹回收站找回来的。手机上也删掉了的，重新列出来，再传一遍、整理一遍。
  void clipAudioBack(FsItem f) {
    final d = _all[f.id];
    if (d == null) {
      _put(
        RecordDetail(
          row: RecordRow(
            id: f.id,
            kind: f.id.startsWith('m') ? ERecKind.memo : ERecKind.meeting,
            title: f.title,
            start: fromSecOrNull(f.at),
            dur: audioDur(f.bytes),
            audio: EAudioWhere.clip,
          ),
        ),
      );
      return _fetch(f.id);
    }
    final phone = d.row.audio == EAudioWhere.phone || d.row.audio == EAudioWhere.both;
    _put(d.edit(row: d.row.edit(audio: phone ? EAudioWhere.both : EAudioWhere.clip)));
    if (d.row.stage == RecStage.failed && !phone) _fetch(f.id);
  }

  @override
  Future<void> fetchAudio(String id) async {
    final d = _whole(id);
    if (d.row.audio == EAudioWhere.none) throw const BrainError('这条没有留下声音。', code: 'no_audio');
    if (d.row.audio != EAudioWhere.clip) return;
    w.clip.needClip();
    // 没整理的顺着往下整理，整理过的只取声音。
    if (d.row.stage != RecStage.ready) return _fetch(id, asked: true);
    w.files.need();
    await w.files.transfer('rec:$id', d.row.title, audioKb(d.row.dur) * 1024);
    _audio(id, EAudioWhere.both);
  }

  Timer? _playing;

  void _stopPlay() {
    w.cancel(_playing);
    _playing = null;
    player.value = null;
  }

  @override
  Future<void> play(String id, {Duration? from}) async {
    final d = _whole(id);
    if (d.row.audio == EAudioWhere.none) throw const BrainError('这条没有留下声音，只有文字。', code: 'no_audio');
    // 取不来的先拦下，正在放的那条不停。
    if (d.row.audio == EAudioWhere.clip) w.files.need();
    final old = player.value;
    w.cancel(_playing);
    _playing = null;
    var at = from ?? (old?.id == id ? old!.pos : Duration.zero);
    if (at >= d.row.dur || at.isNegative) at = Duration.zero;
    if (d.row.audio == EAudioWhere.clip) {
      player.value = PlayView(id, pos: at, dur: d.row.dur, loading: true);
      // 还没整理的：声音传完再接着放，见 [_fetch]。已经在传的不从头来。
      if (d.row.stage != RecStage.ready) {
        if (!(_work[id]?.isActive ?? false)) _fetch(id, asked: true);
        return;
      }
      try {
        await fetchAudio(id);
      } on BrainError {
        if (player.value?.id == id) _stopPlay();
        rethrow;
      }
      // 等的时候点了暂停，或者改听别的了。
      final p = player.value;
      if (p == null || p.id != id || !p.loading) return;
    }
    if (old?.id != id) w.say('演示里没有真的声音', '这里只走进度，文字会跟着亮。');
    player.value = PlayView(id, playing: true, pos: at, dur: d.row.dur);
    _playing = w.every(const Duration(seconds: 1), () {
      final p = player.value;
      if (p == null || !p.playing) return false;
      final next = p.pos + const Duration(seconds: 1);
      final end = next >= p.dur;
      player.value = PlayView(id, playing: !end, pos: end ? p.dur : next, dur: p.dur);
      return !end;
    });
  }

  @override
  Future<void> pause() async {
    final p = player.value;
    w.cancel(_playing);
    _playing = null;
    if (p != null && (p.playing || p.loading)) player.value = PlayView(p.id, pos: p.pos, dur: p.dur);
  }

  /* ---------------- 导出 ---------------- */

  @override
  Future<String> export(String id, ExportKind kind) async {
    final d = _get(id);
    if (kind == ExportKind.audio) {
      throw const BrainError('演示里没有真的声音，导不出音频。文字可以导出。', code: 'demo');
    }
    if (kind == ExportKind.srt && d.text.isEmpty) {
      throw const BrainError('这条没有逐句的文字，导不出字幕。换成文本试试。', code: 'no_text');
    }
    final (ext, body) = switch (kind) {
      ExportKind.markdown => ('md', _markdown(d)),
      ExportKind.srt => ('srt', _srt(d)),
      _ => ('txt', _plain(d)),
    };
    return w.write('${d.row.title} 演示', ext, body);
  }

  String _who(RecordDetail d, SaidLine t) => t.spk == 0 ? '' : '${d.speakers[t.spk] ?? '说话人 ${t.spk}'}：';

  /// 文件会留很久，写日子，不写「今天」「明天」。
  static String _day(DateTime t) => '${t.year}年${t.month}月${t.day}日';

  String _head(RecordDetail d) {
    final t = d.row.start;
    return [
      if (t != null) '${_day(t)} ${fmtWeekday(t)} ${fmtClock(t)}',
      if (d.row.dur > Duration.zero) '时长 ${fmtSpan(d.row.dur)}',
      '演示数据，不是真的',
    ].join(' · ');
  }

  static String _due(MinuteItem t) {
    final d = t.due;
    return d == null ? '' : '（${_day(d)}${t.allDay ? '' : ' ${fmtClock(d)}'}）';
  }

  /// 三句话、待办、对话回答是大模型写的，要标一行；转写的原话不算（docs/08 第 13 节）。
  List<String> _aiMark(RecordDetail d) => [
    if (d.lines.isNotEmpty || d.todos.isNotEmpty || d.row.kind == ERecKind.chat)
      d.row.audio == EAudioWhere.none ? kAiMark : kAiMarkRec,
  ];

  /// 藏在文件里的标记：哪个 App 的、哪一条（docs/12 的 L11）。
  static String _hidden(RecordDetail d) => 'AI 生成 · PISEN Next · ${d.row.id}';

  String _plain(RecordDetail d) => [
    d.row.title,
    _head(d),
    '',
    ...d.lines,
    for (final t in d.todos)
      if (!t.dropped) '· ${t.title}${_due(t)}',
    if (d.body.isNotEmpty) d.body,
    ..._aiMark(d),
    if (d.text.isNotEmpty) '',
    for (final t in d.text) '${fmtTimer(t.at)} ${_who(d, t)}${t.text}',
    '',
    '（${_hidden(d)}）',
    '',
  ].join('\n');

  String _markdown(RecordDetail d) => [
    '# ${d.row.title}',
    '',
    _head(d),
    if (d.lines.isNotEmpty) ...['', '## 三句话', '', for (final l in d.lines) '- $l'],
    if (d.todos.isNotEmpty) ...[
      '',
      '## 待办',
      '',
      for (final t in d.todos)
        if (!t.dropped) '- [ ] ${t.title}${_due(t)}',
    ],
    if (d.body.isNotEmpty) ...['', d.body],
    for (final m in _aiMark(d)) ...['', m],
    if (d.text.isNotEmpty) ...[
      '',
      '## 全文',
      '',
      for (final t in d.text) '- ${fmtTimer(t.at)} ${_who(d, t)}${t.text}${t.mark ? ' ★' : ''}',
    ],
    '',
    '<!-- ${_hidden(d)} -->',
    '',
  ].join('\n');

  String _srt(RecordDetail d) {
    String at(Duration t) {
      String two(int v) => '$v'.padLeft(2, '0');
      return '${two(t.inHours)}:${two(t.inMinutes % 60)}:${two(t.inSeconds % 60)},000';
    }

    final out = StringBuffer();
    for (var i = 0; i < d.text.length; i++) {
      final t = d.text[i];
      final next = i + 1 < d.text.length ? d.text[i + 1].at : d.row.dur;
      final end = next - t.at > _kSubtitleMax ? t.at + _kSubtitleMax : next;
      out.write('${i + 1}\n${at(t.at)} --> ${at(end)}\n${_who(d, t)}${t.text}\n\n');
    }
    // 字幕没有地方写注释，标记放在录音结束以后的一句里，不盖住原话。
    final over = d.row.dur;
    final gone = over + const Duration(seconds: 1);
    out.write('${d.text.length + 1}\n${at(over)} --> ${at(gone)}\n（${_hidden(d)}）\n');
    return out.toString();
  }

  Map<String, Object?> exportJson(String id) {
    final d = _all[id]!;
    return {
      'id': id,
      'title': d.row.title,
      'start': d.row.start?.toIso8601String(),
      'seconds': d.row.dur.inSeconds,
      'lines': d.lines,
      'todos': [for (final t in d.todos) t.title],
      'text': [for (final t in d.text) '${_who(d, t)}${t.text}'],
      'body': d.body,
    };
  }

  /* ---------------- 别的模块放进来的 ---------------- */

  /// 一通模拟来电讲完了。
  void putCall(RecordDetail d) => _put(d);

  bool has(String id) => _all.containsKey(id);

  /// 挂断以后补的一句口述。
  void addNote(String id, String text) {
    final d = _get(id);
    _put(d.edit(body: [if (d.body.isNotEmpty) d.body, '挂断后口述：$text'].join('\n')));
  }

  /// 说话记下的一条闪记。
  String addMemo(String text) {
    final now = w.now();
    final id = recId('m', now, _tail());
    _put(
      RecordDetail(
        row: RecordRow(
          id: id,
          kind: ERecKind.memo,
          title: cut(text, _kMemoTitleBytes),
          start: now,
          line: text,
        ),
        body: text,
      ),
    );
    return id;
  }

  void removeMemo(String id) => _drop(id);

  void wipe() {
    w.cancel(_tick);
    live.value = null;
    _stopPlay();
    for (final id in _all.keys.toList()) {
      _drop(id);
    }
  }
}

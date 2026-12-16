/// 一条记录在手机上的全部事实，存成 `rec/<编号>/meta.json`。
///
/// 「走到哪一步」不单独存，都从这些事实推出来（见 view.dart）。这样被系统杀掉以后，
/// 不会出现「写着正在转写，其实早就好了」。
library;

import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

import '../fmt.dart';
import '../ids.dart';
import '../live.dart';

/// 编号要拿来当目录名，只许字母、数字、减号。写法见 docs/07 第 16 节。
final _idOk = RegExp(r'^[rmcp][0-9A-Za-z-]{1,31}$');
bool recIdOk(String id) => _idOk.hasMatch(id);

const String kIndexFile = 'rec/index.json';
const String kGoneFile = 'rec/gone.json';
const String kSyncFile = 'rec/sync.json';
String recDir(String id) => 'rec/$id/';
String metaFile(String id) => 'rec/$id/meta.json';
String segFile(String id, int n) => 'rec/$id/${segName(n)}.opus';
String sttFile(String id, int run, int n) => 'rec/$id/stt_${run}_${n.toString().padLeft(4, '0')}.json';
String textFile(String id, int run) => 'rec/$id/text_$run.json';

/// 长会分块总结的半成品：被杀掉以后不用从头花钱再来。
String partFile(String id, int run) => 'rec/$id/part_$run.json';

/// 背夹上的文件名，`seg_0007`。
String segName(int n) => 'seg_${n.toString().padLeft(4, '0')}';

/// 标题是谁起的。排后面的不会被排前面的盖掉。
enum TitleBy {
  /// 背夹随手写的「录音 12-16 14:30」，或者没有。
  none,

  /// 大模型起的。
  ai,

  /// 日程的名字，或者开录时就给了。
  event,

  /// 用户改的。
  user,
}

/// 用什么转文字。
enum Engine {
  /// 60 秒一段识别，默认（docs/01 D24）。
  seg('百炼 · 按段识别'),

  /// 整场转写，能分说话人。
  long('百炼 · 整场转写，分说话人'),

  /// 钉钉听记，能分说话人。录音会存进用户的钉钉空间，所以只在他自己点「重新整理」时用。
  ding('钉钉听记，分说话人');

  const Engine(this.label);

  /// 写在页脚的。
  final String label;
}

/// 一段声音。
class Seg {
  Seg(this.n, {this.t0 = 0, this.dur = 0, this.bytes = 0, this.crc = 0});

  /// 从 1 开始。
  final int n;
  int t0;
  int dur;
  int bytes;
  int crc;

  /// 声音在手机上。
  bool got = false;

  /// 背夹知道手机收好了。没确认过的，背夹不许自动清理。
  bool acked = false;

  /// 两边都没有，再也拿不到。
  bool lost = false;

  /// 第几遍整理时转好的；0 = 还没转过。
  int run = 0;

  /// 第几遍整理时认定转不成，跳过去了。
  int badRun = 0;

  /// 连着几次没转成。
  int tries = 0;

  int get end => t0 + dur;

  bool same(RecSegment s) => s.t0Ms == t0 && s.durMs == dur && s.bytes == bytes && s.crc32 == crc;

  void take(RecSegment s) {
    // 内容变了（重新封过口），手上那份和转好的字都作废。
    if (!same(s)) {
      got = acked = false;
      run = badRun = tries = 0;
    }
    t0 = s.t0Ms;
    dur = s.durMs;
    bytes = s.bytes;
    crc = s.crc32;
    lost = false;
  }

  /// 一场最多几百段，写成一串数字，省得清单比内容还大。
  List<int> toJson() => [
    n,
    t0,
    dur,
    bytes,
    crc,
    (got ? 1 : 0) | (acked ? 2 : 0) | (lost ? 4 : 0),
    run,
    badRun,
    tries,
  ];

  static Seg? of(Object? j) {
    if (j is! List || j.length < 9 || j.any((e) => e is! int)) return null;
    final v = j.cast<int>();
    return Seg(v[0], t0: v[1], dur: v[2], bytes: v[3], crc: v[4])
      ..got = v[5] & 1 != 0
      ..acked = v[5] & 2 != 0
      ..lost = v[5] & 4 != 0
      ..run = v[6]
      ..badRun = v[7]
      ..tries = v[8];
  }
}

/// 一条会后待办。
class Task {
  Task(this.idx, this.title, {this.due, this.allDay = false, this.who = '', this.at});

  /// 编号只增不重用：它是待办编号 `mt-…-<idx>` 的一部分，重新整理以后不能让新的一条顶上旧编号。
  final int idx;
  String title;
  DateTime? due;

  /// 只说了哪天、没说几点。
  bool allDay;
  String who;

  /// 会上哪一刻说的，毫秒。
  final int? at;
  bool added = false;
  bool dropped = false;

  /// 用户改过。重新整理时留着。
  bool edited = false;

  Map<String, dynamic> toJson() => {
    'i': idx,
    't': title,
    'due': ?due?.millisecondsSinceEpoch,
    if (allDay) 'day': true,
    if (who.isNotEmpty) 'who': who,
    'at': ?at,
    if (added) 'add': true,
    if (dropped) 'drop': true,
    if (edited) 'edit': true,
  };

  static Task? of(Object? j) {
    if (j is! Map<String, dynamic> || j['i'] is! int || j['t'] is! String) return null;
    return Task(
        j['i'] as int,
        j['t'] as String,
        due: _time(j['due']),
        allDay: j['day'] == true,
        who: _str(j['who']),
        at: j['at'] is int ? j['at'] as int : null,
      )
      ..added = j['add'] == true
      ..dropped = j['drop'] == true
      ..edited = j['edit'] == true;
  }
}

/// 卡在哪了，给用户看的一句话和下一步。
class Trouble {
  const Trouble(this.text, {this.fix = Fix.retry, this.arg, this.code});
  final String text;
  final Fix fix;
  final String? arg;

  /// 原因名。背夹上有自己的说法，只要这个。
  final String? code;

  Map<String, dynamic> toJson() => {'t': text, 'fix': fix.name, 'arg': ?arg, 'code': ?code};

  static Trouble? of(Object? j) {
    if (j is! Map<String, dynamic> || j['t'] is! String) return null;
    return Trouble(
      j['t'] as String,
      fix: Fix.values.asNameMap()[j['fix']] ?? Fix.retry,
      arg: j['arg'] is String ? j['arg'] as String : null,
      code: j['code'] is String ? j['code'] as String : null,
    );
  }
}

class Rec {
  Rec(this.id, this.kind, this.seenAt);
  final String id;
  ERecKind kind;

  /// 手机第一次见到它的时候。没有开始时间的按这个排。
  final DateTime seenAt;

  /// 已经从册子里拿掉了（删除、清空）。等完一步再动它之前都要看一眼。
  bool dead = false;

  String title = '';
  TitleBy by = TitleBy.none;
  String? eventId;

  /// null = 录的时候背夹没对过时，也推不出来。
  DateTime? start;
  int durMs = 0;

  /// 背夹正在录。
  bool live = false;

  /// 手机知道它停了是什么时候。停了就不会再录起来（「继续录」的 5 秒里背夹不说停了），
  /// 之后再来的「正在录」都是旧消息。
  DateTime? endedAt;
  bool recovered = false;

  /* ---- 背夹那边 ---- */
  bool onClip = false;

  /// 背夹用的是另一个编号。闪记和对话两边各存一份、各起各的编号，认出是同一条就合成一条。
  String? twin;

  /// 背夹上还有它的声音。
  bool clipAudio = false;

  /// 在背夹上被删了。
  bool clipGone = false;

  /// 停了以后和背夹对过一次段表和标记。
  bool synced = false;

  /// 背夹说它早就整理好了，可这部手机没有：换过手机，或者重装过。不自动重取重转，等用户点。
  bool foreign = false;

  /* ---- 声音 ---- */
  List<Seg> segs = [];
  List<RecMark> marks = [];

  /// 用户点了「把声音拿过来」：不管 Wi-Fi、手动这些限制。
  bool want = false;

  /// 原声按「留几天」清掉了，别又自动取回来。
  bool cleaned = false;

  /// 声音收齐了，埋点只记一次。
  bool gotAll = false;

  /* ---- 整理 ---- */
  /// 第几遍。重新整理就加一，新的没好之前旧的照样能看。
  int run = 1;
  Engine engine = Engine.seg;

  /// 用户说有几个人说话。
  int? people;

  /// 哪一遍的全文写好了；界面上看到的是哪一遍的全文；三句话是哪一遍的。0 = 还没有。
  int builtRun = 0;
  int textRun = 0;
  int sumRun = 0;

  /// 全文拼过几次，只在内存里用：写总结的时候全文又换了，写好的那份就不算数。
  int builds = 0;

  /// 界面上的全文换过几次。补转几段以后还是同一遍，内容却变了，背夹要重新收。
  int textNo = 0;

  /// 全文的来历、一共几句、几段没转成文字。
  Engine textBy = Engine.seg;
  int nLines = 0;
  int holes = 0;

  /// 连着失败几次、什么时候再试、试够了停下来等机会。
  int tries = 0;
  DateTime? nextAt;
  bool stuck = false;
  Trouble? trouble;

  /// 整场转写不能半路接着来：开始前记下，重启后看到它还在，就知道上次被打断了。
  bool began = false;

  /// 钉钉听记：上传会话、传完了没有、任务号、从什么时候开始等。
  String? dingSession;
  bool dingPut = false;
  String? dingTask;
  DateTime? dingAt;

  /* ---- 结果 ---- */
  List<String> lines = [];
  List<Task> todos = [];
  int nextTask = 0;
  Map<int, String> speakers = {};

  /// 三句话是摘的原话，不是大模型写的；[again] = 有机会再请大模型写一遍。
  bool plain = false;
  bool again = false;
  DateTime? readyAt;

  /// 「纪要好了」提醒过了。
  bool told = false;

  /// 用户点「重新整理」「再试」的时候。等得久了，好了也要提醒。
  DateTime? askedAt;

  /// 闪记、对话、通话的正文和事实；列表里那一句。
  String body = '';
  List<String> facts = [];
  String line = '';

  /* ---- 告诉背夹了没有 ---- */
  /// 三句话、待办、标题、说话人名字每变一次加一；背夹收到的是哪一版。
  int rev = 0;
  int putRev = 0;

  /// 背夹收齐的是第几版全文；送到一半时送到第几页。
  int putText = 0;
  int putPage = 0;

  /// 背夹拿来分新旧的号，全文每换一次就变大：比它收过的小，背夹不收；存着的全文比它小，背夹当成旧的。
  /// 所以只改待办、标题时不动它，不然背夹上存好的全文就作废了；从当时的秒数起头，换了手机，新手机的也比旧手机的大。
  int wire = 0;

  /// 上次告诉背夹的进度。
  String putState = '';

  /// 新名字还没告诉背夹。
  bool nameDue = false;

  /* ---- 推出来的 ---- */

  /// 要这里来转成文字的：听记，和背夹上留了声音的闪记。别的由各自的模块整理好了存进来。
  bool get hasTalk => kind == ERecKind.meeting || (kind == ERecKind.memo && segs.isNotEmpty);

  /// 和背夹说起它时用的编号。
  String get clipId => twin ?? id;

  Iterable<Seg> get here => segs.where((s) => s.got);
  Iterable<Seg> get missing => cleaned ? const [] : segs.where((s) => !s.got && !s.lost);

  /// 录完了，该拿的声音都有着落了。
  bool get whole => !live && synced && missing.isEmpty;

  /// 按段识别时，这一段这一遍有结果了（包括认定转不成）。
  bool segDone(Seg s) => s.lost || s.run == run || s.badRun == run;

  /// 还有东西可转：手上有声音，或者已经转好了几段。
  bool get hasSound => segs.any((s) => s.got || s.run == run);

  bool get ready => sumRun == run;

  /// 手机上没有值得留的东西。背夹那份没了以后，这样的就不用再列着。备注是他自己说的话，有就留着。
  bool get empty =>
      !hasSound && textRun == 0 && lines.isEmpty && body.isEmpty && marks.every((m) => m.text == null);

  /// 标记，不算备注、缺口这些。
  Iterable<RecMark> get stars => marks.where((m) => m.kind == EMarkKind.mark);

  String get showTitle => title.isNotEmpty ? title : defaultTitle(start);

  String speaker(int n) => speakers[n] ?? '说话人 $n';

  Iterable<Task> get openTasks => todos.where((t) => !t.added && !t.dropped);

  /// 界面上的全文换了一版。
  void newText(DateTime now) {
    textNo++;
    putPage = 0;
    wire = max(wire + 1, toSec(now));
  }

  /// 又有声音要转：这一遍的全文和三句话重新拼，转好的段留着。
  void reopen() {
    builtRun = 0;
    if (sumRun == run) sumRun = 0;
  }

  /// 加一个标记。背夹和说话两边都会报同一个备注：同一时刻、同一种只留一个，有字的那份算数。
  bool addMark(RecMark m) {
    final i = marks.indexWhere((x) => x.ms == m.ms && x.kind == m.kind);
    final text = cut(m.text ?? '', Lim.lineMax);
    final clean = RecMark(ms: m.ms, kind: m.kind, text: text.isEmpty ? null : text);
    if (i < 0) {
      marks = [...marks, clean]..sort((a, b) => a.ms.compareTo(b.ms));
      return true;
    }
    if (text.isEmpty || text == marks[i].text) return false;
    marks = [...marks]..[i] = clean;
    return true;
  }

  Map<String, dynamic> toJson() => {
    'v': 1,
    'kind': kind.wire,
    'seen': seenAt.millisecondsSinceEpoch,
    'title': title,
    'by': by.name,
    'event': ?eventId,
    'start': ?start?.millisecondsSinceEpoch,
    'dur': durMs,
    if (live) 'live': true,
    'ended': ?endedAt?.millisecondsSinceEpoch,
    if (recovered) 'rescued': true,
    if (onClip) 'clip': true,
    'twin': ?twin,
    if (clipAudio) 'clip_audio': true,
    if (clipGone) 'clip_gone': true,
    if (synced) 'synced': true,
    if (foreign) 'foreign': true,
    if (segs.isNotEmpty) 'segs': [for (final s in segs) s.toJson()],
    if (marks.isNotEmpty) 'marks': [for (final m in marks) m.toJson()],
    if (want) 'want': true,
    if (cleaned) 'cleaned': true,
    if (gotAll) 'got': true,
    'run': run,
    'engine': engine.name,
    'people': ?people,
    'built': builtRun,
    'text': textRun,
    'text_no': textNo,
    'sum': sumRun,
    'text_by': textBy.name,
    'n': nLines,
    if (holes > 0) 'holes': holes,
    if (tries > 0) 'tries': tries,
    'next': ?nextAt?.millisecondsSinceEpoch,
    if (stuck) 'stuck': true,
    'trouble': ?trouble?.toJson(),
    if (began) 'began': true,
    'ding_s': ?dingSession,
    if (dingPut) 'ding_put': true,
    'ding_t': ?dingTask,
    'ding_at': ?dingAt?.millisecondsSinceEpoch,
    if (lines.isNotEmpty) 'lines': lines,
    if (todos.isNotEmpty) 'todos': [for (final t in todos) t.toJson()],
    'task': nextTask,
    if (speakers.isNotEmpty) 'spk': {for (final e in speakers.entries) '${e.key}': e.value},
    if (plain) 'plain': true,
    if (again) 'again': true,
    'ready': ?readyAt?.millisecondsSinceEpoch,
    if (told) 'told': true,
    'asked': ?askedAt?.millisecondsSinceEpoch,
    if (body.isNotEmpty) 'body': body,
    if (facts.isNotEmpty) 'facts': facts,
    if (line.isNotEmpty) 'line': line,
    'rev': rev,
    'put_rev': putRev,
    'put_text': putText,
    if (putPage > 0) 'put_page': putPage,
    'wire': wire,
    if (putState.isNotEmpty) 'put_state': putState,
    if (nameDue) 'name_due': true,
  };

  /// 文件可能是旧版写的、也可能坏了一半：认不出的字段用默认值，不抛错。
  static Rec of(String id, Map<String, dynamic> j) {
    int num_(String k) => j[k] is int ? j[k] as int : 0;
    bool yes(String k) => j[k] == true;
    List<String> texts(String k) => j[k] is List ? (j[k] as List).whereType<String>().toList() : [];
    final spk = j['spk'];
    return Rec(
        id,
        ERecKind.parse(_str(j['kind'])),
        _time(j['seen']) ?? DateTime.fromMillisecondsSinceEpoch(0),
      )
      ..title = _str(j['title'])
      ..by = TitleBy.values.asNameMap()[j['by']] ?? TitleBy.none
      ..eventId = j['event'] is String ? j['event'] as String : null
      ..start = _time(j['start'])
      ..durMs = num_('dur')
      ..live = yes('live')
      ..endedAt = _time(j['ended'])
      ..recovered = yes('rescued')
      ..onClip = yes('clip')
      ..twin = j['twin'] is String ? j['twin'] as String : null
      ..clipAudio = yes('clip_audio')
      ..clipGone = yes('clip_gone')
      ..synced = yes('synced')
      ..foreign = yes('foreign')
      ..segs = [for (final s in j['segs'] is List ? j['segs'] as List : const <Object?>[]) ?Seg.of(s)]
      ..marks = [
        for (final m in j['marks'] is List ? j['marks'] as List : const <Object?>[])
          if (m is Map<String, dynamic>) RecMark.fromJson(m),
      ]
      ..want = yes('want')
      ..cleaned = yes('cleaned')
      ..gotAll = yes('got')
      ..run = num_('run') < 1 ? 1 : num_('run')
      ..engine = Engine.values.asNameMap()[j['engine']] ?? Engine.seg
      ..people = j['people'] is int ? j['people'] as int : null
      ..builtRun = num_('built')
      ..textRun = num_('text')
      ..textNo = num_('text_no')
      ..sumRun = num_('sum')
      ..textBy = Engine.values.asNameMap()[j['text_by']] ?? Engine.seg
      ..nLines = num_('n')
      ..holes = num_('holes')
      ..tries = num_('tries')
      ..nextAt = _time(j['next'])
      ..stuck = yes('stuck')
      ..trouble = Trouble.of(j['trouble'])
      ..began = yes('began')
      ..dingSession = j['ding_s'] is String ? j['ding_s'] as String : null
      ..dingPut = yes('ding_put')
      ..dingTask = j['ding_t'] is String ? j['ding_t'] as String : null
      ..dingAt = _time(j['ding_at'])
      ..lines = texts('lines')
      ..todos = [for (final t in j['todos'] is List ? j['todos'] as List : const <Object?>[]) ?Task.of(t)]
      ..nextTask = num_('task')
      ..speakers = {
        if (spk is Map<String, dynamic>)
          for (final e in spk.entries)
            if (int.tryParse(e.key) case final n? when e.value is String) n: e.value as String,
      }
      ..plain = yes('plain')
      ..again = yes('again')
      ..readyAt = _time(j['ready'])
      ..told = yes('told')
      ..askedAt = _time(j['asked'])
      ..body = _str(j['body'])
      ..facts = texts('facts')
      ..line = _str(j['line'])
      ..rev = num_('rev')
      ..putRev = num_('put_rev')
      ..putText = num_('put_text')
      ..putPage = num_('put_page')
      ..wire = num_('wire')
      ..putState = _str(j['put_state'])
      ..nameDue = yes('name_due');
  }
}

/// 没有日程、也没起名字时写「录音 12-16 14:30」（docs/03 G13）。
String defaultTitle(DateTime? start) {
  if (start == null) return '录音';
  String two(int v) => v.toString().padLeft(2, '0');
  return '录音 ${two(start.month)}-${two(start.day)} ${fmtClock(start)}';
}

/// 背夹随手写的标题，大模型可以换掉。
bool isDefaultTitle(String t) => t.isEmpty || t == '录音' || t.startsWith('录音 ');

String _str(Object? v) => v is String ? v : '';
DateTime? _time(Object? v) => v is int ? DateTime.fromMillisecondsSinceEpoch(v) : null;

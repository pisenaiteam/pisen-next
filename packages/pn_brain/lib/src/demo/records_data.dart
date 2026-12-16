/// 演示的记录内容：一场有全文的会、几条短的、正在整理的、没整理成的。
/// 会议内容照原型（data.js 的 MINUTES、TRANSCRIPT），人名公司都是编的。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../fmt.dart';
import '../live.dart';
import 'plan.dart';
import 'scene.dart';

const String kTalkedTitle = '新方案评审';

/// 供应链周会那条录音编号的后四位，日程那一行要找它。
const String kSupplyTail = '8d10';

/// 「r261126-1000-7f3a」。编号规则见 docs/07 第 16 节；后四位写死，截图才稳定。
String recId(String letter, DateTime t, String tail) {
  String two(int v) => '$v'.padLeft(2, '0');
  return '$letter${two(t.year % 100)}${two(t.month)}${two(t.day)}-${two(t.hour)}${two(t.minute)}-$tail';
}

extension RowEdit on RecordRow {
  RecordRow edit({
    String? title,
    Duration? dur,
    RecStage? stage,
    int? Function()? pct,
    Level? level,
    String? status,
    String? line,
    EAudioWhere? audio,
    int? marks,
    int? todosLeft,
  }) => RecordRow(
    id: id,
    kind: kind,
    title: title ?? this.title,
    start: start,
    dur: dur ?? this.dur,
    stage: stage ?? this.stage,
    pct: pct == null ? this.pct : pct(),
    level: level ?? this.level,
    status: status ?? this.status,
    line: line ?? this.line,
    audio: audio ?? this.audio,
    marks: marks ?? this.marks,
    todosLeft: todosLeft ?? this.todosLeft,
  );
}

extension LiveEdit on LiveRec {
  LiveRec edit({
    String? title,
    Duration? dur,
    int? level,
    List<RecMark>? marks,
    String? caption,
    Duration? left,
  }) => LiveRec(
    id,
    title: title ?? this.title,
    dur: dur ?? this.dur,
    level: level ?? this.level,
    marks: marks ?? this.marks,
    caption: caption ?? this.caption,
    left: left ?? this.left,
  );
}

/// 有原声、又不在忙的才能重新整理。
bool _canRedo(RecordRow r) =>
    (r.kind == ERecKind.meeting || r.kind == ERecKind.memo) &&
    (r.stage == RecStage.ready || r.stage == RecStage.failed) &&
    r.audio != EAudioWhere.none;

extension DetailEdit on RecordDetail {
  RecordDetail edit({
    RecordRow? row,
    List<String>? lines,
    List<MinuteItem>? todos,
    List<SaidLine>? text,
    Map<int, String>? speakers,
    String? body,
    Fix? fix,
    String? Function()? fixArg,
    String? engine,
  }) => RecordDetail(
    row: row ?? this.row,
    lines: lines ?? this.lines,
    todos: todos ?? this.todos,
    text: text ?? this.text,
    speakers: speakers ?? this.speakers,
    marks: marks,
    body: body ?? this.body,
    facts: facts,
    fix: fix ?? this.fix,
    fixArg: fixArg == null ? this.fixArg : fixArg(),
    canRedo: _canRedo(row ?? this.row),
    engine: engine ?? this.engine,
  );
}

extension ItemEdit on MinuteItem {
  MinuteItem edit({String? title, DateTime? Function()? due, bool? added, bool? dropped}) => MinuteItem(
    idx,
    title ?? this.title,
    due: due == null ? this.due : due(),
    // 选时间的控件给的总是几点几分，改过就不再是「只说了哪天」。
    allDay: due == null && allDay,
    who: who,
    added: added ?? this.added,
    dropped: dropped ?? this.dropped,
  );
}

const String kEngine = '百炼 · 按段识别';

/// 分得出谁说的，要整场一起转。
const String kWholeEngine = '百炼 · 整场转写，分说话人';

SaidLine _said(int i, String at, int spk, String text, [bool mark = false]) {
  final p = at.split(':');
  return SaidLine(
    i,
    Duration(minutes: int.parse(p[0]), seconds: int.parse(p[1])),
    text,
    spk: spk,
    mark: mark,
  );
}

/// 那场有全文的会。
RecordDetail talkedMeeting(DemoPlan p) {
  final day = p.tripDay;
  final bom = p.soon(16);
  final text = [
    ('00:12', 1, '新方案这周能定下来吗？', false),
    ('00:48', 2, '$day我去上海见星河智能的王敏，当面讲。', true),
    ('02:05', 1, '物料清单${fmtDay(bom, p.now)}下班前要确认。', false),
    ('03:30', 3, '样机后天能出两台。', true),
    ('05:16', 1, '方案$day下午三点前发我。', false),
    ('06:02', 2, '好，我$day上午见完王敏就改。', false),
    ('07:44', 3, '外壳有一个问题，供应商说磨砂那一道要多排两天。', false),
    ('08:20', 1, '先按两天留，别压到装配。', false),
    ('11:05', 2, '包装那边云帆报了新价，比上次低一点，起订量提高了。', false),
    ('12:36', 1, '起订量先别答应，等第一批卖出去再说。', true),
    ('15:10', 3, '磁吸的力量测了三台，都在范围里，甩不掉。', false),
    ('18:42', 2, '用户访谈里有人说按键找不到，要不要加一点凸起？', false),
    ('21:03', 3, '左右两颗加个小凸点，改模具的钱不多。', false),
    ('24:57', 1, '行，样机上先试一版。', false),
    ('28:40', 1, '那就按这个节奏走。', false),
    ('30:15', 2, '预算这块我再确认一下。', false),
  ];
  return RecordDetail(
    row: RecordRow(
      id: recId('r', p.talked, '7f3a'),
      kind: ERecKind.meeting,
      title: kTalkedTitle,
      start: p.talked,
      dur: const Duration(minutes: 32, seconds: 8),
      line: '$day去上海见星河智能的王敏，带新方案过去。',
      audio: EAudioWhere.both,
      marks: 3,
      todosLeft: 3,
    ),
    lines: ['$day去上海见星河智能的王敏，带新方案过去。', '物料清单${fmtWhen(bom, p.now)} 前确认，李娜跟进。', '方案$day 15:00 前发给李娜。'],
    todos: [
      MinuteItem(0, '确认物料清单', due: bom, who: '李娜'),
      MinuteItem(1, '整理给王敏的新方案', due: p.soon(17)),
      MinuteItem(2, '查$day去上海的机票', due: p.soon(17, 30)),
      MinuteItem(3, '方案发给李娜', due: DateTime(p.trip.year, p.trip.month, p.trip.day, 15), added: true),
    ],
    text: [for (final (i, (at, spk, t, mark)) in text.indexed) _said(i, at, spk, t, mark)],
    speakers: const {1: '李娜', 2: '我', 3: '张工'},
    marks: const [
      RecMark(ms: 52000, kind: EMarkKind.mark),
      RecMark(ms: 214000, kind: EMarkKind.mark),
      RecMark(ms: 760000, kind: EMarkKind.mark),
      RecMark(ms: 1822000, kind: EMarkKind.note, text: '预算要再确认'),
    ],
    engine: kWholeEngine,
  );
}

/// 没接到的那通电话，「今天」里有它的卡。
({String id, String name, String number, DateTime at, String line}) missedCall(DemoPlan p) {
  final at = p.ago(10, 52);
  return (id: recId('p', at, '52c8'), name: '陈经理', number: '137****1207', at: at, line: '响了 25 秒，没接到');
}

/// 除那场会以外的记录，以及录音盘满了时多出来的一大批。
List<RecordDetail> otherRecords(DemoPlan p, DemoScene scene) {
  final now = p.now;
  final connected = scene.startsConnected;
  final memo = now.subtract(const Duration(minutes: 16));
  final sorting = now.subtract(const Duration(minutes: 75));
  final call = p.ago(11, 26);
  final missed = missedCall(p);
  final idea = p.ago(9, 12);
  final supply = p.supply;
  final mold = DateTime(supply.year, supply.month, supply.day, 11);
  final chat = p.at(-1, 20, 40);
  final talk = p.at(-2, 15);
  final note = p.at(-3, 18, 22);
  final sample = p.at(-5, 10);
  final sim = p.at(-6, 14, 33);
  final year = p.at(-9, 14);
  return [
    RecordDetail(
      row: RecordRow(
        id: recId('m', memo, 'a06d'),
        kind: ERecKind.memo,
        title: '闪记 ${fmtClock(memo)}',
        start: memo,
        dur: const Duration(seconds: 18),
        stage: connected ? RecStage.fetching : RecStage.onClip,
        pct: connected ? 60 : null,
        level: connected ? Level.busy : Level.plain,
        status: connected ? '正在传到手机' : '还在背夹上，连上后自动传',
        audio: EAudioWhere.clip,
      ),
      fix: connected ? Fix.none : Fix.connect,
    ),
    RecordDetail(
      row: RecordRow(
        id: recId('r', sorting, '1b94'),
        kind: ERecKind.meeting,
        title: '结构件排期沟通',
        start: sorting,
        dur: const Duration(minutes: 26, seconds: 40),
        stage: RecStage.transcribing,
        pct: 42,
        level: scene == DemoScene.offline ? Level.warn : Level.busy,
        status: scene == DemoScene.offline ? '手机没网，连上后接着转写' : '正在转写 3/7',
        audio: EAudioWhere.both,
        marks: 1,
      ),
      text: [
        _said(0, '00:09', 0, '外壳的排期供应商说要往后顺延一天。'),
        _said(1, '01:22', 0, '顺延一天不影响装机，但是丝印要跟着改。', true),
        _said(2, '03:41', 0, '丝印那边我去说，今天给大家准信。'),
      ],
      marks: const [RecMark(ms: 88000, kind: EMarkKind.mark)],
      engine: kEngine,
    ),
    RecordDetail(
      row: RecordRow(
        id: recId('p', call, '3e71'),
        kind: ERecKind.call,
        title: '王敏',
        start: call,
        dur: const Duration(minutes: 3, seconds: 12),
        line: '${p.tripDay} 10:00 到星河智能，前台报王敏的名字。',
        todosLeft: 1,
      ),
      lines: ['${p.tripDay} 10:00 到星河智能，前台报王敏的名字。', '带两台样机，她想当场试磁吸。', '合同先带草稿，价格见面再谈。'],
      todos: [MinuteItem(0, '带两台样机给王敏', due: DateTime(p.trip.year, p.trip.month, p.trip.day), allDay: true)],
      body: '挂断后口述：${p.tripDay}上午十点到星河智能，前台报王敏的名字。带两台样机，她想当场试磁吸。合同先带草稿，价格见面再谈。',
      facts: const ['对方打来，你接的', '139****2207', '通话 3 分钟', '声音没有留'],
      engine: kEngine,
    ),
    RecordDetail(
      row: RecordRow(
        id: missed.id,
        kind: ERecKind.call,
        title: missed.name,
        start: missed.at,
        line: missed.line,
      ),
      facts: [missed.line, missed.number],
    ),
    talkedMeeting(p),
    RecordDetail(
      row: RecordRow(
        id: recId('m', idea, 'c5e2'),
        kind: ERecKind.memo,
        title: '展台布置的想法',
        start: idea,
        dur: const Duration(seconds: 41),
        line: '展台中间放一块大磁铁，让人自己把背夹吸上去。',
        audio: EAudioWhere.both,
      ),
      body: '展台中间放一块大磁铁，让人自己把背夹吸上去，比我们讲半天管用。旁边放两台手机，一台苹果一台安卓。',
      engine: kEngine,
    ),
    RecordDetail(
      row: RecordRow(
        id: recId('r', supply, kSupplyTail),
        kind: ERecKind.meeting,
        title: '供应链周会',
        start: supply,
        dur: const Duration(minutes: 57, seconds: 20),
        line: '电池和磁吸环两项降价，起订量从 3000 提到 5000。',
        audio: EAudioWhere.phone,
        marks: 2,
      ),
      lines: const ['电池和磁吸环两项降价，起订量从 3000 提到 5000。', '外壳的磨砂工序多排两天，不影响装机。', '下周三前把三家外壳供应商的报价放在一起看。'],
      todos: const [
        MinuteItem(0, '问云帆包装能不能先按 3000 起订', added: true),
        MinuteItem(1, '把三家报价整理成一张表', added: true),
        MinuteItem(2, '约财务对一下付款周期', dropped: true),
      ],
      text: [
        _said(0, '00:31', 1, '先过一遍上周的几件事。'),
        _said(1, '04:18', 2, '电池和磁吸环都降了，起订量要 5000。', true),
        _said(2, '09:52', 1, '5000 有点多，问问能不能先按 3000 来。'),
        _said(3, '17:05', 3, '外壳磨砂那一道要多两天，装机不受影响。', true),
        _said(4, '38:40', 4, '三家外壳我都去看过，各有各的问题，放一张表里比。'),
        _said(5, '55:12', 1, '下周三前给我，散会。'),
      ],
      speakers: const {1: '李娜', 2: 'Mia', 3: '张工', 4: '我'},
      marks: const [
        RecMark(ms: 262000, kind: EMarkKind.mark),
        RecMark(ms: 1030000, kind: EMarkKind.mark),
      ],
      engine: kWholeEngine,
    ),
    RecordDetail(
      row: RecordRow(
        id: recId('r', mold, '40f7'),
        kind: ERecKind.meeting,
        title: '模具厂沟通',
        start: mold,
        dur: const Duration(minutes: 19, seconds: 5),
        stage: RecStage.failed,
        level: Level.warn,
        status: '没整理成，原声在',
        audio: EAudioWhere.both,
      ),
      fix: Fix.retry,
    ),
    RecordDetail(
      row: RecordRow(
        id: recId('c', chat, '77ab'),
        kind: ERecKind.chat,
        title: '问了几句包装的报价',
        start: chat,
        line: '云帆的报价到月底有效，起订量 3000。',
      ),
      body: '我：云帆包装的报价到什么时候？\n助理：到月底。起订量 3000，比上次低一点。\n我：记个待办，月底前续签。\n助理：记到待办了：续签云帆包装的报价。',
    ),
    RecordDetail(
      row: RecordRow(
        id: recId('r', talk, '2ac9'),
        kind: ERecKind.meeting,
        title: '用户访谈 · 第 3 位',
        start: talk,
        dur: const Duration(minutes: 46, seconds: 30),
        line: '开会时最怕的是没记下来谁答应了什么。',
        audio: EAudioWhere.both,
        marks: 4,
      ),
      lines: const ['开会时最怕的是没记下来谁答应了什么。', '愿意把背夹一直吸在手机上，前提是不硌手。', '按键要能摸得出来，不想低头看。'],
      text: [
        _said(0, '02:10', 0, '你平时开会怎么记？'),
        _said(1, '02:31', 0, '手写，写着写着就跟不上了。', true),
        _said(2, '14:08', 0, '最怕的是会后谁也不记得谁答应了什么。', true),
        _said(3, '29:47', 0, '一直吸着没问题，别硌手就行。', true),
        _said(4, '37:20', 0, '按键能摸出来就好，我不想低头看。', true),
      ],
      marks: const [
        RecMark(ms: 152000, kind: EMarkKind.mark),
        RecMark(ms: 850000, kind: EMarkKind.mark),
        RecMark(ms: 1790000, kind: EMarkKind.mark),
        RecMark(ms: 2242000, kind: EMarkKind.mark),
      ],
      engine: kEngine,
    ),
    RecordDetail(
      row: RecordRow(
        id: recId('m', note, '19fe'),
        kind: ERecKind.memo,
        title: '车位在地下二层',
        start: note,
        dur: const Duration(seconds: 9),
        line: '车停在地下二层 C 区 18 号。',
        audio: EAudioWhere.phone,
      ),
      body: '车停在地下二层 C 区 18 号。',
      engine: kEngine,
    ),
    // 整理好过，后来点「重新整理」没成：原来那份照样能看。
    RecordDetail(
      row: RecordRow(
        id: recId('r', sample, '63d5'),
        kind: ERecKind.meeting,
        title: '样机装配评审',
        start: sample,
        dur: const Duration(hours: 1, minutes: 24, seconds: 11),
        level: Level.warn,
        status: '重新整理没成：百炼太忙，过一会儿再试',
        line: '喇叭和麦克风之间加一圈泡棉，其余不动。',
        audio: EAudioWhere.phone,
      ),
      lines: const ['喇叭和麦克风之间加一圈泡棉，其余不动。', '屏的排线弯折处离边 2 毫米以上。', '下一版样机月底前出。'],
      fix: Fix.retry,
      engine: kEngine,
    ),
    RecordDetail(
      row: RecordRow(
        id: recId('p', sim, 'e8b3'),
        kind: ERecKind.call,
        title: '快递 · 模拟来电',
        start: sim,
        dur: const Duration(seconds: 48),
        line: '快递放门口，没有要签字的。',
      ),
      lines: const ['快递放门口，没有要签字的。'],
      body: '对方：您好，快递，您在家吗？\n助理：放门口就行，谢谢。\n对方：好的，放门口了。',
      facts: const ['这是演示，电话是假的', '通话 48 秒'],
      engine: kEngine,
    ),
    RecordDetail(
      row: RecordRow(
        id: recId('r', year, 'f20c'),
        kind: ERecKind.meeting,
        title: '明年的产品计划讨论（第二轮，含渠道、成本、海外和售后四个部分的分工）',
        start: year,
        dur: const Duration(hours: 2, minutes: 3),
        line: '上半年只做一款，把背夹做扎实。',
        marks: 6,
      ),
      lines: const ['上半年只做一款，把背夹做扎实。', '海外先走线上，年中再谈线下。', '售后按整机换新算成本。'],
      engine: kEngine,
    ),
    const RecordDetail(
      // 录的时候背夹没对过时，所以没有时间。编号写法见 docs/07 第 16 节。
      row: RecordRow(
        id: 'm0-12-9c41',
        kind: ERecKind.memo,
        title: '没有时间的闪记',
        dur: Duration(seconds: 14),
        line: '问一下包装的尺寸改了没有。',
        audio: EAudioWhere.both,
      ),
      body: '问一下包装的尺寸改了没有。',
      engine: kEngine,
    ),
    if (scene == DemoScene.storageFull)
      for (var i = 1; i <= _kLectures; i++)
        RecordDetail(
          row: RecordRow(
            id: recId('r', p.at(-10 - i, 9), '${1000 + i}'),
            kind: ERecKind.meeting,
            title: '产线培训 第 ${_kLectures + 1 - i} 讲',
            start: p.at(-10 - i, 9),
            dur: _kLectureDur,
            line: '现场录音，按工位讲一遍装配要点。',
            audio: EAudioWhere.both,
          ),
          lines: const ['现场录音，按工位讲一遍装配要点。'],
          engine: kEngine,
        ),
  ];
}

/* 这么多场、每场这么长，加上别的记录，正好把 480 MB 的录音盘录满，一分钟都不剩。改了别的记录的长短，这里要跟着调。 */
const int _kLectures = 13;
const Duration _kLectureDur = Duration(hours: 2, minutes: 44, seconds: 26);

/// 正在录时屏上滚动的字幕，原型的 LIVE_LINES。
List<String> liveLines(String day) => [
  '新方案这周能定下来吗？',
  '$day我去上海见王敏，当面讲。',
  '物料清单今天下班前要确认。',
  '方案$day下午三点前发我。',
  '那就按这个节奏走。',
];

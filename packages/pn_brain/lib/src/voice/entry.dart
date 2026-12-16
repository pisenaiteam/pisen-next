/// 一条对话，也是「听 → 想 → 办」办到哪一步的记录。每走一步都先存盘，App 被杀了能照着接下去。
library;

import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';

/// 怎么撤。动手之前先存好，真办成了才有东西可撤；没办成时照着撤一遍也不会出错。
enum UndoKind {
  /// 删掉刚加的待办 [Undo.id]。
  dropTodo,

  /// 把勾掉的待办 [Undo.id] 重新打开。
  reopenTodo,

  /// 把待办 [Undo.id] 改回 [Undo.data]（当时整条的样子）。
  restoreTodo,

  /// 删掉刚存的闪记 [Undo.id]。
  dropMemo,

  /// 停掉刚开始的录音。
  stopRec,

  /// 对卡片 [Undo.id] 再说一句 [Undo.say]，把条件改回去。
  sayToCard,
}

class Undo {
  const Undo(this.kind, {this.id = '', this.say = '', this.data = const {}});
  final UndoKind kind;
  final String id;
  final String say;
  final Map<String, dynamic> data;

  Map<String, dynamic> toJson() => {
    'kind': kind.name,
    if (id.isNotEmpty) 'id': id,
    if (say.isNotEmpty) 'say': say,
    if (data.isNotEmpty) 'data': data,
  };

  static Undo? parse(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    final kind = UndoKind.values.asNameMap()[j['kind']];
    final data = j['data'];
    return kind == null
        ? null
        : Undo(
            kind,
            id: _s(j['id']),
            say: _s(j['say']),
            data: data is Map<String, dynamic> ? data : const {},
          );
  }
}

/// 一次比价问的是什么。
class Asked {
  const Asked({this.to = '', this.eventId, this.day, this.direct});
  final String to;
  final String? eventId;
  final DateTime? day;
  final bool? direct;

  Map<String, dynamic> toJson() => {
    if (to.isNotEmpty) 'to': to,
    if (eventId != null) 'event': eventId,
    if (day != null) 'day': toSec(day!),
    if (direct != null) 'direct': direct,
  };

  static Asked? parse(Object? j) => j is! Map<String, dynamic>
      ? null
      : Asked(
          to: _s(j['to']),
          eventId: _id(j['event']),
          day: fromSecOrNull(_i(j['day'])),
          direct: j['direct'] is bool ? j['direct'] as bool : null,
        );
}

/// 一句话办完以后给用户看的，背夹、手机、朗读用的是同一份。
class Answer {
  const Answer({
    this.kicker = '',
    required this.head,
    this.body = '',
    this.st = TalkSt.done,
    this.buttons = const [],
    this.link,
    this.undo = const [],
    this.todoId = '',
    this.also = '',
    this.record,
    this.auto,
    this.err = '',
  }) : unsure = false;

  /// 没办成。[err] 是原因名，只给埋点和背夹的诊断用，不给人看。
  const Answer.fail(
    this.head,
    this.body, {
    this.kicker = '',
    this.buttons = const [],
    required this.err,
    this.unsure = false,
  }) : st = TalkSt.failed,
       link = null,
       undo = const [],
       todoId = '',
       also = '',
       record = null,
       auto = null;

  final String kicker;
  final String head;
  final String body;
  final TalkSt st;
  final List<ClipButton> buttons;
  final ClipButton? link;
  final List<Undo> undo;

  /// 这句话加的、改的是哪条待办：下一句「改到五点」说的就是它。
  final String todoId;

  /// 等你确认的那件之外，这句话里已经办完的：「已加待办：带电脑」。要确认的那件最后没办，就只说这些。
  final String also;

  /// 留进「记录」的哪一类。
  final ERecKind? record;

  /// 背夹 1.6 秒后自己做，不用再按。
  final ClipAction? auto;
  final String err;

  /// 不知道对方办成没有（超时）。这时不给「再办一次」，免得办两遍。
  final bool unsure;
}

/// 句子末尾补上句号，已经有标点的不补。
String ended(String s) => RegExp(r'[。！？!?.]$').hasMatch(s) ? s : '$s。';

String _s(Object? v) => v is String ? v : '';
int? _i(Object? v) => v is int ? v : null;
String? _id(Object? v) => v is String && v.isNotEmpty && v.length <= Lim.idMax ? v : null;

/// 背夹发来的编号能不能直接拿来当文件名和 talk_put 的行编号（要留一个字给「q」）。
final _plain = RegExp(r'^[0-9A-Za-z][0-9A-Za-z_-]{0,29}$');

/// 这次说话在手机上叫什么：平常就是背夹给的 req_id，写法奇怪的换成固定算出来的短编号。
String entryId(String reqId) => _plain.hasMatch(reqId) ? reqId : shortId('rq', reqId);

final class Entry {
  Entry({
    required this.id,
    required this.at,
    this.reqId,
    this.kind = EVoiceKind.ask,
    this.st = TalkSt.thinking,
  });

  /// 背夹上按住说的一句。编号不像样的当没给。
  factory Entry.begin(PushAiBegin p, DateTime at) =>
      Entry(id: entryId(p.reqId), at: at, reqId: p.reqId, kind: p.kind, st: TalkSt.hearing)
        ..page = cut(p.page ?? '', 16)
        ..cardId = _id(p.cardId)
        ..eventId = _id(p.eventId)
        ..todoId = _id(p.todoId)
        ..actId = _id(p.actId)
        ..callId = _id(p.callId)
        ..recId = _id(p.recId)
        ..recMs = max(0, p.recMs ?? 0);

  final String id;

  /// 什么时候说的。
  final DateTime at;

  /// 背夹那边的编号，原样。空 = 不是从背夹来的（手机打字、助理自己说的）。
  final String? reqId;
  final EVoiceKind kind;

  /* 说话那一刻眼前是什么，「这个」「改到五点」全靠它 */
  String page = '';
  String? cardId, eventId, todoId, actId, callId, recId;
  int recMs = 0;

  /// 上一句问的是哪一类，「那明天呢」接着它问。说的时候就记下来：再办一次、App 重启以后，接的还是那一句。
  String topic = '';

  /// 说了多久。
  int ms = 0;

  TalkSt st;
  String heard = '', kicker = '', head = '', body = '', err = '';
  List<ClipButton> buttons = const [];
  ClipButton? link;

  List<Undo> undo = const [];

  /// 按过撤销、还没撤完。
  bool undoDue = false;
  String also = '';

  /// 有结果的时刻。能撤多久、确认按钮多久作废，都从这里算起。
  DateTime? doneAt;

  /// 已经开始动手了。重启后不能当没办过再来一遍。
  bool acting = false;

  /// 办没办成说不准，不许再来一遍。
  bool unsure = false;

  /// 声音还留着：没听成，可以再试一次。
  bool audio = false;

  /// 留进「记录」的那一条，编号在存之前就定好，重来一次也不会变成两条。
  ERecKind? record;
  String keepId = '';

  /// 还没存进「记录」。
  bool keepOwed = false;

  /// 「刚才加的那条」待办。
  String touched = '';

  /// 比价时问的是去哪、哪天。「只看直飞」没说到的从这里补。
  Asked? flight;

  /// 结果还没送到背夹。
  bool owed = false;

  /// 备注的文字还没写回背夹。
  bool markOwed = false;

  bool get fromClip => reqId != null;

  /// 助理自己说的一句，没有人问。
  bool get told => heard.isEmpty && !fromClip;

  /// 没听到东西，也没有声音可以再试：不往对话里放（J12）。
  bool get blank => fromClip && heard.isEmpty && !audio && !busy;

  /// 「再办一次」。对着卡片说的不给：卡片多半已经不是那张了。
  bool get canAgain =>
      !busy && !unsure && st != TalkSt.needConfirm && kind != EVoiceKind.edit && (heard.isNotEmpty || audio);

  /// 给人看的按钮。助理自己说的那句带着的入口，也当一颗按钮。
  List<ClipButton> get shown => [...buttons, ?link];
  bool get busy => st == TalkSt.hearing || st == TalkSt.thinking;

  void take(Answer a, DateTime now) {
    kicker = a.kicker;
    head = a.head;
    body = a.body;
    st = a.st;
    err = a.err;
    buttons = a.buttons;
    link = a.link;
    undo = a.undo;
    doneAt = now;
    also = a.also;
    record = a.record;
    if (a.todoId.isNotEmpty) touched = a.todoId;
    acting = false;
    unsure = a.unsure;
  }

  /// 再办一次：上一次的结果不要了。编号都留着，办过的那部分不会变成两份。
  void again() {
    take(const Answer(head: ''), at);
    st = TalkSt.thinking;
    doneAt = null;
    owed = false;
  }

  /// 按了「确认叫车」这样的按钮。办得怎么样由办事的模块说，这里只记下按过了。一张卡上还有另一件没按的，接着等。
  void pressed(ClipButton b) {
    final left = [
      for (final x in buttons)
        if (!identical(x, b)) x,
    ];
    final more = left.any((x) => x.run != null);
    kicker = more ? kicker : kicker.split(' · ').first;
    body = '按了「${b.label}」。$body';
    st = more ? TalkSt.needConfirm : TalkSt.done;
    buttons = more ? left : const [];
    undo = const [];
    also = '';
  }

  void undone(String how, DateTime now) {
    kicker = '已撤销';
    body = how;
    st = TalkSt.undone;
    buttons = const [];
    link = null;
    also = '';
    undoDue = false;
    doneAt = now;
  }

  void notUndone(String why) {
    body = '没撤成。$why';
    undoDue = false;
  }

  /// 照原话另起一条，眼前的东西还是当时那些。
  Entry copy(String id, DateTime now) => Entry(id: id, at: now, kind: kind)
    ..page = page
    ..cardId = cardId
    ..eventId = eventId
    ..todoId = todoId
    ..actId = actId
    ..callId = callId
    ..recId = recId
    ..recMs = recMs
    ..topic = topic
    ..flight = flight
    ..heard = heard;

  /// 要确认的那件没办：过期了，或者按了「先不叫」。
  void passOver() {
    final done = also;
    kicker = done.isEmpty ? kicker.split(' · ').first : '';
    head = done.isEmpty ? head : done;
    body = done.isEmpty ? '没确认，没有办。' : '另一件没确认，没有办。';
    st = done.isEmpty ? TalkSt.undone : TalkSt.done;
    buttons = const [];
    also = '';
  }

  /// [canUndo] 由 TalkBook 按计时器说了算，不按手机时间：时间会被拨来拨去。
  TalkEntry view({required bool canUndo}) => TalkEntry(
    id: id,
    at: at,
    heard: heard,
    kicker: kicker,
    head: head,
    body: body,
    st: st,
    buttons: shown,
    canUndo: canUndo,
    canAgain: canAgain,
    onPhone: !fromClip,
  );

  Map<String, dynamic> toJson() => {
    'id': id,
    'at': at.millisecondsSinceEpoch,
    if (reqId != null) 'req': reqId,
    if (kind != EVoiceKind.ask) 'kind': kind.wire,
    if (page.isNotEmpty) 'page': page,
    if (cardId != null) 'card': cardId,
    if (eventId != null) 'event': eventId,
    if (todoId != null) 'todo': todoId,
    if (actId != null) 'act': actId,
    if (callId != null) 'call': callId,
    if (recId != null) 'rec': recId,
    if (recMs > 0) 'rec_ms': recMs,
    if (topic.isNotEmpty) 'topic': topic,
    if (ms > 0) 'ms': ms,
    'st': st.name,
    if (heard.isNotEmpty) 'heard': heard,
    if (kicker.isNotEmpty) 'kicker': kicker,
    if (head.isNotEmpty) 'head': head,
    if (body.isNotEmpty) 'body': body,
    if (err.isNotEmpty) 'err': err,
    if (buttons.isNotEmpty) 'btns': [for (final b in buttons) b.toJson()],
    if (link != null) 'link': link!.toJson(),
    if (undo.isNotEmpty) 'undo': [for (final u in undo) u.toJson()],
    if (undoDue) 'undo_due': true,
    if (also.isNotEmpty) 'also': also,
    if (doneAt != null) 'done_at': doneAt!.millisecondsSinceEpoch,
    if (acting) 'acting': true,
    if (unsure) 'unsure': true,
    if (audio) 'audio': true,
    if (record != null) 'record': record!.wire,
    if (keepId.isNotEmpty) 'keep': keepId,
    if (keepOwed) 'keep_owed': true,
    if (touched.isNotEmpty) 'touched': touched,
    if (flight != null) 'flight': flight!.toJson(),
    if (owed) 'owed': true,
    if (markOwed) 'mark_owed': true,
  };

  /// 存盘的内容也可能是坏的（写到一半没电、旧版本写的）：看不懂的这一条不要，别的照常。
  static Entry? parse(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    final id = _s(j['id']), at = _i(j['at']), st = TalkSt.values.asNameMap()[j['st']];
    if (!_plain.hasMatch(id) || at == null || st == null) return null;
    final undo = j['undo'], buttons = j['btns'], link = j['link'], done = _i(j['done_at']);
    try {
      return Entry(
          id: id,
          at: DateTime.fromMillisecondsSinceEpoch(at),
          reqId: _id(j['req']),
          kind: j['kind'] is String ? EVoiceKind.parse(_s(j['kind'])) : EVoiceKind.ask,
          st: st,
        )
        ..page = _s(j['page'])
        ..cardId = _id(j['card'])
        ..eventId = _id(j['event'])
        ..todoId = _id(j['todo'])
        ..actId = _id(j['act'])
        ..callId = _id(j['call'])
        ..recId = _id(j['rec'])
        ..recMs = _i(j['rec_ms']) ?? 0
        ..topic = _s(j['topic'])
        ..ms = _i(j['ms']) ?? 0
        ..heard = _s(j['heard'])
        ..kicker = _s(j['kicker'])
        ..head = _s(j['head'])
        ..body = _s(j['body'])
        ..err = _s(j['err'])
        ..buttons = [
          if (buttons is List)
            for (final b in buttons)
              if (b is Map<String, dynamic>) ClipButton.fromJson(b),
        ]
        ..link = link is Map<String, dynamic> ? ClipButton.fromJson(link) : null
        ..undo = [if (undo is List) ...undo.map(Undo.parse).nonNulls]
        ..undoDue = j['undo_due'] == true
        ..also = _s(j['also'])
        ..doneAt = done == null ? null : DateTime.fromMillisecondsSinceEpoch(done)
        ..acting = j['acting'] == true
        ..unsure = j['unsure'] == true
        ..audio = j['audio'] == true
        ..record = j['record'] is String ? ERecKind.parse(_s(j['record'])) : null
        ..keepId = _s(j['keep'])
        ..keepOwed = j['keep_owed'] == true
        ..touched = _s(j['touched'])
        ..flight = Asked.parse(j['flight'])
        ..owed = j['owed'] == true
        ..markOwed = j['mark_owed'] == true;
    } on FormatException {
      return null;
    }
  }
}

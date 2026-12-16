/// 一条待办的各个字段怎么收拾：手机上写的、背夹发来的、要发给背夹的。全是纯函数。
library;

import 'dart:convert';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import '../live.dart';
import 'merge.dart';

/* 协议给各字段的字节数（docs/02a 的 todo、src、action）。 */
const int _kNoteWire = 360;
const int _kNameWire = 48;
const int _kRefWire = 48;
const int _kLabelWire = 24;
const int _kArgWire = 64;

/// 手机上留全文，比背夹放得下的长。再长的多半是贴错了，不收。
const int kTitleBytes = 600;
const int kNoteBytes = 3000;

/// 比这晚的时间不信（2100-01-01）。早的用对时的界线 [kClockMin]。
const int _kTimeMax = 4102444800;

/// 只说了哪天的，早上几点提醒。「明早」「下周」也落在这个钟点。原型没写，取常见提醒软件的默认，待样机定。
const int kMorning = 9;

/// 「今晚」是几点（调研 03 §2.6）。
const int kTonight = 20;

/// 凌晨这个点以前还算前一天：半夜两点说「明早」，是几个小时以后，不是后天早上。待样机定。
const int kDayTurns = 5;

/// 和背夹的 pn_id_ok 一致。
final RegExp _idOk = RegExp(r'^[0-9A-Za-z_:-][0-9A-Za-z_:.-]{0,31}$');

bool todoIdOk(String id) => _idOk.hasMatch(id);

/// 正好截在空格后面的，把空格也去掉：不然截过的再截一次又变一次，会当成两边不一样，白发一遍。
String fit(String s, int max) => cut(s, max).trimRight();

String? _opt(String? s, int max) {
  final t = s == null ? '' : fit(s, max);
  return t.isEmpty ? null : t;
}

/// 发给背夹的样子：截到协议的长度。超一个字节背夹就整批不收。
Todo wireTodo(Todo t) {
  final s = t.src, a = t.action;
  return Todo(
    id: t.id,
    title: fit(t.title, Lim.titleMax),
    note: _opt(t.note, _kNoteWire),
    due: t.due,
    allDay: t.allDay,
    remindAt: t.remindAt,
    snoozeUntil: t.snoozeUntil,
    state: t.state,
    doneAt: t.doneAt,
    createdAt: t.createdAt,
    updatedAt: t.updatedAt,
    src: s == null
        ? null
        : TodoSrc(type: s.type, ref: _opt(s.ref, _kRefWire), atMs: s.atMs, who: _opt(s.who, _kNameWire)),
    assignee: _opt(t.assignee, _kNameWire),
    action: a == null
        ? null
        : ClipAction(type: a.type, label: _opt(a.label, _kLabelWire), arg: _opt(a.arg, _kArgWire)),
    pri: t.pri,
    repeat: t.repeat,
    remindedAt: t.remindedAt,
    gText: t.gText,
    gTime: t.gTime,
    gState: t.gState,
  );
}

/// 背夹发来的先过一遍。编号或标题不对返回 null，整条不用；别的字段不对就当没有。
///
/// 时间戳不拿手机的钟去改：合并靠「和上次一样不一样」判断谁改过，改了就认不出来了。
Todo? tidyTodo(Todo t) {
  final title = fit(t.title, Lim.titleMax);
  if (!todoIdOk(t.id) || title.isEmpty) return null;
  int? when(int? s) => s != null && s >= kClockMin && s < _kTimeMax ? s : null;
  int? stamp(int? s) => s == null ? null : (s > 0 && s < _kTimeMax ? s : 0);
  final due = when(t.due);
  final w = wireTodo(t);
  return Todo(
    id: t.id,
    title: title,
    note: w.note,
    due: due,
    allDay: due != null && t.allDay == true ? true : null,
    remindAt: when(t.remindAt),
    snoozeUntil: when(t.snoozeUntil),
    state: t.state,
    doneAt: t.state == ETodoState.open ? null : stamp(t.doneAt),
    createdAt: stamp(t.createdAt)!,
    updatedAt: stamp(t.updatedAt)!,
    src: w.src,
    assignee: w.assignee,
    action: w.action,
    pri: t.pri == null || t.pri! <= 0 ? null : 1,
    repeat: t.repeat == ERepeat.none ? null : t.repeat,
    remindedAt: when(t.remindedAt),
    gText: stamp(t.gText),
    gTime: stamp(t.gTime),
    gState: stamp(t.gState),
  );
}

/// 这一组改了，时间戳要比原来的大：手机的钟往回跳过也不能变小，不然背夹会当成没改。
int bump(int? old, int now) => max(now, (old ?? 0) + 1);

/* ---------------- 手机上写的 ---------------- */

int _bytes(String s) => utf8.encode(s).length;

/// 备注：换行留着，其余控制符去掉，截到 [kNoteBytes]。
String _note(String s) {
  final t = s.replaceAll(RegExp(r'\r\n?'), '\n').replaceAll(RegExp(r'[\x00-\x09\x0b-\x1f\x7f]+'), ' ').trim();
  if (_bytes(t) <= kNoteBytes) return t;
  return t.split('\n').fold('', (all, l) {
    final left = kNoteBytes - _bytes(all) - 1;
    return left <= 0 ? all : '$all\n${cut(l, left)}';
  }).trim();
}

void checkTitle(String title) {
  if (fit(title, kTitleBytes).isEmpty) throw const BrainError('写一句要做什么，再保存。', code: 'empty_title');
}

/// 用户在手机上填的：空的、太长的当场说。[old] 是改之前的，没动过的提醒时间过去了也不拦。
void checkDraft(TodoDraft d, DateTime now, {Todo? old}) {
  checkTitle(d.title);
  if (_bytes(d.title.trim()) > kTitleBytes) {
    throw const BrainError('标题最多 200 个字。长的写到备注里。', code: 'too_long');
  }
  if (_bytes(d.note.trim()) > kNoteBytes) throw const BrainError('备注最多 1000 个字，删短一点再保存。', code: 'too_long');
  final r = d.remindAt;
  if (r != null && !r.isAfter(now) && toSec(r) != old?.remindAt) {
    throw const BrainError('提醒的时间已经过了，换一个晚一点的。', code: 'past_time');
  }
}

/// 什么时候提醒：没写就到点提醒，只有日子的早上提醒。
int? _askedRemind(TodoDraft d) {
  final due = d.due;
  final at =
      d.remindAt ??
      (due == null ? null : (d.allDay ? DateTime(due.year, due.month, due.day, kMorning) : due));
  return at == null ? null : toSec(at);
}

/// 已经过去的不提醒，不然刚存下就响。
int? _ahead(int? at, int now) => at != null && at > now ? at : null;

int? _dueOf(TodoDraft d) =>
    d.due == null ? null : toSec(d.allDay ? DateTime(d.due!.year, d.due!.month, d.due!.day) : d.due!);

Todo newTodo(TodoDraft d, DateTime at, {required String id, TodoSrc? src, ClipAction? action}) {
  final now = toSec(at), due = _dueOf(d), note = _note(d.note);
  return Todo(
    id: id,
    title: fit(d.title, kTitleBytes),
    note: note.isEmpty ? null : note,
    due: due,
    allDay: due != null && d.allDay ? true : null,
    remindAt: _ahead(_askedRemind(d), now),
    state: ETodoState.open,
    createdAt: now,
    updatedAt: now,
    src: src,
    action: action,
    pri: d.important ? 1 : null,
    repeat: d.repeat == ERepeat.none ? null : d.repeat,
    gText: now,
    gTime: now,
    gState: now,
  );
}

/// 整条改成 [d]。只有真变了的那一组才换时间戳：改个标题不能把背夹上刚点的「推迟」盖掉。没变返回原来的。
Todo editTodo(Todo t, TodoDraft d, DateTime at) {
  final now = toSec(at);
  final title = fit(d.title, kTitleBytes), note = _note(d.note), pri = d.important ? 1 : null;
  final text = title != t.title || note != (t.note ?? '') || (pri ?? 0) != (t.pri ?? 0);
  final due = _dueOf(d), allDay = due != null && d.allDay;
  final repeat = d.repeat == ERepeat.none ? null : d.repeat;
  final remind = _askedRemind(d);
  final time =
      allDay != (t.allDay ?? false) ||
      (allDay ? !_sameDay(due, t.due!) : due != t.due) ||
      repeat != t.repeat ||
      // 已经过去的提醒存的是「没有」，不算他改了。
      (remind != t.remindAt && (t.remindAt != null || remind! > now));
  if (!text && !time) return t;
  return Todo(
    id: t.id,
    title: text ? title : t.title,
    note: text ? (note.isEmpty ? null : note) : t.note,
    due: time ? due : t.due,
    allDay: time ? (allDay ? true : null) : t.allDay,
    remindAt: time ? _ahead(remind, now) : t.remindAt,
    // 重新定了时间，原来那次推迟就不算了。
    snoozeUntil: time ? null : t.snoozeUntil,
    state: t.state,
    doneAt: t.doneAt,
    createdAt: t.createdAt,
    updatedAt: max(now, t.updatedAt),
    src: t.src,
    assignee: t.assignee,
    action: t.action,
    pri: text ? pri : t.pri,
    repeat: time ? repeat : t.repeat,
    remindedAt: t.remindedAt,
    gText: text ? bump(t.gText, now) : t.gText,
    gTime: time ? bump(t.gTime, now) : t.gTime,
    gState: t.gState,
  );
}

bool _sameDay(int a, int b) {
  final x = fromSec(a), y = fromSec(b);
  return x.year == y.year && x.month == y.month && x.day == y.day;
}

Todo withState(Todo t, ETodoState to, int now) => joinTodo(
  t.copyWith(updatedAt: max(now, t.updatedAt)),
  state: Todo(
    id: t.id,
    title: '',
    state: to,
    // 删掉的留着做完的时刻，找回来还是做完。
    doneAt: switch (to) {
      ETodoState.done => t.state == ETodoState.deleted ? t.doneAt ?? now : now,
      ETodoState.deleted => t.doneAt,
      ETodoState.open || ETodoState.dismissed => null,
    },
    gState: bump(t.gState, now),
    createdAt: 0,
    updatedAt: 0,
  ),
);

Todo snoozed(Todo t, int until, int now) =>
    t.copyWith(snoozeUntil: until, gTime: bump(t.gTime, now), updatedAt: max(now, t.updatedAt));

/// 把 [g] 那一组换回 [before] 的样子，时间戳还是新的：已经送到背夹的也要跟着换回来。
Todo putBack(Todo t, Todo before, TodoGroup g, int now) {
  final stamp = bump(g.of(t), now);
  final old = switch (g) {
    TodoGroup.text => before.copyWith(gText: stamp),
    TodoGroup.time => before.copyWith(gTime: stamp),
    TodoGroup.state => before.copyWith(gState: stamp),
  };
  return joinTodo(
    t.copyWith(updatedAt: max(now, t.updatedAt)),
    text: g == TodoGroup.text ? old : null,
    time: g == TodoGroup.time ? old : null,
    state: g == TodoGroup.state ? old : null,
  );
}

/// 背夹没对过时的时候新建、做完的，时间戳是 0。手机知道现在几点，补上：排序、留 30 天都要用。
/// 没带时间戳的那一组是建好以后没动过，跟着建的时间。
Todo fillStamps(Todo t, int now) {
  if (!clockOk(now)) return t;
  final made = clockOk(t.createdAt) ? t.createdAt : now;
  int fix(int? s) => s == null ? made : (clockOk(s) ? s : now);
  return t.copyWith(
    createdAt: made,
    updatedAt: clockOk(t.updatedAt) ? t.updatedAt : now,
    gText: fix(t.gText),
    gTime: fix(t.gTime),
    gState: fix(t.gState),
    doneAt: t.state == ETodoState.done && !clockOk(t.doneAt) ? fix(t.gState) : null,
  );
}

/* ---------------- 时间 ---------------- */

/// 到什么时候提醒：推迟过的按推迟的。没有是 null。
int? ringAt(Todo t) => t.snoozeUntil ?? t.remindAt;

/// 排先后用的时间。没写时间的排最后。
int whenOf(Todo t) => t.snoozeUntil ?? t.due ?? t.remindAt ?? _kTimeMax;

/// 推迟四种，按当地时间算。
DateTime laterAt(TodoLater w, DateTime now) {
  final hour = now.add(const Duration(hours: 1));
  final day = now.hour < kDayTurns ? DateTime(now.year, now.month, now.day - 1) : now;
  final tonight = DateTime(day.year, day.month, day.day, kTonight);
  return switch (w) {
    TodoLater.hour => hour,
    // 已经过了今晚的点，「今晚」就当再过一小时。
    TodoLater.tonight => tonight.isAfter(now) ? tonight : hour,
    TodoLater.tomorrow => DateTime(day.year, day.month, day.day + 1, kMorning),
    TodoLater.nextWeek => DateTime(day.year, day.month, day.day + 8 - day.weekday, kMorning),
  };
}

/* ---------------- 从哪来 ---------------- */

/// 「来自 …」后面那几个字。[given] 是加的时候说的。
String fromText(TodoSrc? s, String given) {
  if (given.isNotEmpty) return given;
  final who = s?.who ?? '';
  return switch (s?.type) {
    ESrcType.minutes => '会议纪要',
    ESrcType.call => who.isEmpty ? '通话' : '和$who的通话',
    ESrcType.voice => '说过的话',
    ESrcType.calendar => '日程',
    ESrcType.dingtalk => '钉钉',
    ESrcType.reminder => '提醒事项',
    ESrcType.message => '消息',
    ESrcType.manual || null => '',
  };
}

/// 记录编号第一个字母说明是哪一种（docs/07 第 16 节）。页面路径见 app/lib/pages 各目录的 routes.dart。
final RegExp _recId = RegExp(r'^([rmcp])\d+-[0-9A-Za-z-]+$');

/// 「看出处」去哪一页。写法见 docs/02a 的 src.ref；认不出的没有出处可看。
String? fromRoute(TodoSrc? s) {
  final ref = s?.ref ?? '';
  final i = ref.indexOf(':');
  final id = ref.substring(i + 1);
  if (i > 0 && ref.substring(0, i) == 'cal') return todoIdOk(id) ? '/today/event?id=$id' : null;
  final page = switch (_recId.firstMatch(id)?[1]) {
    'r' => 'minutes',
    'm' => 'memo',
    'c' => 'talk',
    'p' => 'call',
    _ => null,
  };
  return page == null ? null : '/records/$page?id=$id';
}

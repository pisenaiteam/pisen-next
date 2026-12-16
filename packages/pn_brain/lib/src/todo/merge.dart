/// 待办的合并，和重复待办的下一次。全是纯函数：不看钟，不碰存盘。
///
/// 固件里是 pn_todo_merge.c，两边跑同一组样本 protocol/fixtures/todo_merge.json，结果必须一模一样，
/// 否则背夹和手机会各留各的。规则见 docs/02 第 11 节和样本文件里的 rules。改这里要连固件一起改。
library;

import 'dart:convert';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

/// 2025-01-01。比这早的时间戳 = 背夹那时没对过时（docs/02 第 11 节规则 4）。
const int kClockMin = 1735689600;

const int _kDayS = 86400;

bool clockOk(int? t) => (t ?? 0) >= kClockMin;

/// 字段分三组，各记各的最后改动时间，合并时整组搬。
enum TodoGroup {
  text,
  time,
  state;

  /// 这一组的时间戳。没有当 0。
  int of(Todo t) =>
      switch (this) {
        TodoGroup.text => t.gText,
        TodoGroup.time => t.gTime,
        TodoGroup.state => t.gState,
      } ??
      0;
}

/// 三组各取一份拼起来。其余的（编号、建的时间、提醒记录、版本）照 [rest]。
Todo joinTodo(Todo rest, {Todo? text, Todo? time, Todo? state}) {
  final x = text ?? rest, w = time ?? rest, s = state ?? rest;
  return Todo(
    id: rest.id,
    title: x.title,
    note: x.note,
    src: x.src,
    assignee: x.assignee,
    action: x.action,
    pri: x.pri,
    gText: x.gText,
    due: w.due,
    allDay: w.allDay,
    remindAt: w.remindAt,
    snoozeUntil: w.snoozeUntil,
    repeat: w.repeat,
    gTime: w.gTime,
    state: s.state,
    doneAt: s.doneAt,
    gState: s.gState,
    createdAt: rest.createdAt,
    updatedAt: rest.updatedAt,
    remindedAt: rest.remindedAt,
    rev: rest.rev,
  );
}

/// 两边各改了没有。看时间戳，不看内容：背夹上的标题可能截短过，内容不同不等于用户改过。
/// 不知道以前的样子（[base] 为空）时，新建那一刻盖的时间戳不算改过。
(bool clip, bool phone) _changed(TodoGroup g, Todo? base, Todo clip, Todo phone) {
  bool one(Todo t) {
    if (g == TodoGroup.state) {
      // 没对过时的改动时间戳是 0，所以还要比状态。
      if (base == null) return t.state != ETodoState.open || g.of(t) > t.createdAt;
      return g.of(t) != g.of(base) || t.state != base.state;
    }
    return base == null ? g.of(t) > t.createdAt : g.of(t) != g.of(base);
  }

  return (one(clip), one(phone));
}

/// 文字组、时间组用不用背夹的。
bool _clipWins(TodoGroup g, Todo? base, Todo clip, Todo phone) {
  if (!clockOk(g.of(clip))) return false; // 规则 4
  final (c, p) = _changed(g, base, clip, phone);
  if (c != p) return c;
  if (base != null && !c) return false; // 都没改：手机是主库
  return g.of(clip) > g.of(phone); // 一样新：手机
}

bool _stateClipWins(Todo? base, Todo clip, Todo phone) {
  final kd = clip.state == ETodoState.deleted, pd = phone.state == ETodoState.deleted;
  // 不知道以前的样子，分不出「找回」，按删除算。
  if (base == null && kd != pd) return kd;
  final (c, p) = _changed(TodoGroup.state, base, clip, phone);
  if (c != p) return c; // 只有一边动过。找回删掉的也走这里
  if (base != null && !c) return false;
  if (kd != pd) return kd; // 规则 1
  if (!clockOk(clip.gState)) return clip.state == ETodoState.done; // 规则 4：完成不丢
  return TodoGroup.state.of(clip) > TodoGroup.state.of(phone);
}

/// [base] = 两边上次一致时的样子，不知道是 null。[clip]、[phone] 是 null = 那一边没有这一条。
/// 返回 null = 合并后这一条不该存在。
Todo? mergeTodo({Todo? base, Todo? clip, Todo? phone}) {
  // 以前有、手机现在没有 = 手机删掉并清干净了。
  if (phone == null) return base == null ? clip : null;
  if (clip == null) return phone;
  final t = joinTodo(
    phone,
    text: _clipWins(TodoGroup.text, base, clip, phone) ? clip : phone,
    time: _clipWins(TodoGroup.time, base, clip, phone) ? clip : phone,
    state: _stateClipWins(base, clip, phone) ? clip : phone,
  );
  final older = clockOk(clip.createdAt) && (!clockOk(phone.createdAt) || clip.createdAt < phone.createdAt);
  return t.copyWith(
    createdAt: older ? clip.createdAt : null,
    updatedAt: max(clip.updatedAt, phone.updatedAt),
    // 哪边提醒过都算提醒过。
    remindedAt: clip.remindedAt == null ? null : max(clip.remindedAt!, phone.remindedAt ?? 0),
  );
}

/// 两边都动过的有几组。只进埋点。
int bothChanged({Todo? base, Todo? clip, Todo? phone}) {
  if (clip == null || phone == null) return 0;
  return TodoGroup.values.where((g) => _changed(g, base, clip, phone) == (true, true)).length;
}

/// 三组字段、来源、提醒记录都一样。不比 rev 和 updated_at：它们只是记账。
bool sameTodo(Todo a, Todo b) => _face(a) == _face(b);

String _face(Todo t) => jsonEncode(t.copyWith(rev: 0, updatedAt: 0).toJson());

/* ---------------- 重复 ---------------- */

/// 当地第几天，从 1970-01-01 数起。
int _dayOf(int sec, int tzMin) => ((sec + tzMin * 60) / _kDayS).floor();

/// 当地第 [day] 天 0 点。
int _startOf(int day, int tzMin) => day * _kDayS - tzMin * 60;

DateTime _date(int day) => DateTime.utc(1970, 1, 1 + day);

/// 从 [from] 那个月起第 [n] 个月的同一号；那个月没有这一天就取月末。
int _monthDay(DateTime from, int n) {
  final last = DateTime.utc(from.year, from.month + n + 1, 0);
  final d = DateTime.utc(last.year, last.month, min(from.day, last.day));
  return d.millisecondsSinceEpoch ~/ Duration.millisecondsPerDay;
}

/// 不早于 [from]、又在 [anchor] 之后的第一个重复日。
int _nextDay(ERepeat repeat, int anchor, int from) {
  var d = max(anchor + 1, from);
  switch (repeat) {
    case ERepeat.none || ERepeat.daily:
      return d;
    case ERepeat.workday:
      while (_date(d).weekday > DateTime.friday) {
        d++;
      }
      return d;
    case ERepeat.weekly:
      return anchor + (d - anchor + 6) ~/ 7 * 7;
    case ERepeat.monthly:
      final a = _date(anchor), t = _date(d);
      final n = max(1, (t.year - a.year) * 12 + t.month - a.month);
      final r = _monthDay(a, n);
      return r >= d ? r : _monthDay(a, n + 1);
  }
}

/// 完成了一条重复待办以后，下一次长什么样。[now] 是完成的时刻（Unix 秒，0 = 没对过时），[tzMin] 是当地时区。
/// 不重复，或者没对过时又没有日期可推，返回 null。
Todo? nextTodo(Todo t, int now, int tzMin) {
  final repeat = t.repeat ?? ERepeat.none;
  if (repeat == ERepeat.none) return null;
  final timed = clockOk(now), hasDue = (t.due ?? 0) > 0, hasRemind = (t.remindAt ?? 0) > 0;
  if (!timed && !hasDue && !hasRemind) return null;
  final at = hasDue
      ? t.due!
      : hasRemind
      ? t.remindAt!
      : now;
  // 什么时间都没写的，下一次算「那一天」。
  final allDay = hasDue ? t.allDay ?? false : !hasRemind;
  final day0 = _dayOf(at, tzMin), today = timed ? _dayOf(now, tzMin) : day0 + 1;
  final tod = at - _startOf(day0, tzMin);
  var d = _nextDay(repeat, day0, today);
  // 拖过了好几次：跳到还没到的那一次。
  if (timed && !allDay && _startOf(d, tzMin) + tod <= now) d = _nextDay(repeat, day0, d + 1);

  final shift = (d - day0) * _kDayS;
  final bare = !hasDue && !hasRemind;
  final w = _date(d);
  final ymd = '${w.year}${'${w.month}'.padLeft(2, '0')}${'${w.day}'.padLeft(2, '0')}';
  final stamp = timed ? now : 0;
  return Todo(
    id: '${t.id.length > 20 ? t.id.substring(0, 20) : t.id}-$ymd',
    title: t.title,
    note: t.note,
    due: bare
        ? _startOf(d, tzMin)
        : hasDue
        ? t.due! + shift
        : t.due,
    allDay: bare ? true : t.allDay,
    remindAt: hasRemind ? t.remindAt! + shift : t.remindAt,
    state: ETodoState.open,
    createdAt: stamp,
    updatedAt: stamp,
    src: t.src,
    assignee: t.assignee,
    action: t.action,
    pri: t.pri,
    repeat: t.repeat,
    gText: stamp,
    gTime: stamp,
    gState: stamp,
  );
}

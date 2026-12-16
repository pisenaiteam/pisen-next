/// 日程怎么送到背夹：挑哪些、写成什么样、分几批。全是纯函数。
library;

import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CalEvent, Reply;

import '../api.dart';
import '../ids.dart';
import 'rules.dart';

/// 一批几条日程、几个删除编号，见 docs/02a 的 cal_sync。
const int _kBatchEvents = 12;
const int _kBatchDels = 40;

/// 一批最多多少字节。协议一条最多 8192，超了对方整条拒收；留 512 给外面那层字段。
const int kBatchBytes = Lim.ctlMax - 512;

/// 有链接、没取消、没说不去，就能入会。会开没开完看钟，由用的地方再判断。
bool joinable(CalEvent e) => e.joinUrl != null && !e.cancelled && e.myReply != Reply.declined;

/// 有地点，能叫车、能导航。值不值得叫车（离多远、来不来得及）由 trip 判断。
bool rideable(CalEvent e) => !e.cancelled && e.myReply != Reply.declined && isRealPlace(e.place);

/// 背夹上放哪些。[from]、[to] 是放得全的那一段，背夹靠它分清「这天没安排」和「这天没送来」。
typedef ClipPick = ({List<DayEvent> keep, DateTime from, DateTime to, bool dropped});

/// 背夹最多存 96 条（Lim.eventsMax）。放不下时今天的先留，再留往后最近的，最后才是昨天的。
ClipPick pickForClip(List<DayEvent> all, (DateTime, DateTime) window, DateTime now) {
  if (all.length <= Lim.eventsMax) return (keep: all, from: window.$1, to: window.$2, dropped: false);
  final day0 = DateTime(now.year, now.month, now.day), day1 = DateTime(now.year, now.month, now.day + 1);
  int group(CalEvent e) =>
      e.end.isAfter(day0) && e.start.isBefore(day1) ? 0 : (e.start.isBefore(now) ? 2 : 1);
  final order = [...all]
    ..sort((a, b) {
      final g = group(a.raw) - group(b.raw);
      return g != 0 ? g : a.raw.start.difference(now).abs().compareTo(b.raw.start.difference(now).abs());
    });
  final keep = order.take(Lim.eventsMax).toSet();
  var from = window.$1, to = window.$2;
  for (final d in order.skip(Lim.eventsMax)) {
    if (d.raw.start.isBefore(now)) {
      if (d.raw.end.isAfter(from)) from = d.raw.end;
    } else if (d.raw.start.isBefore(to)) {
      to = d.raw.start;
    }
  }
  return (
    keep: [
      for (final d in all)
        if (keep.contains(d)) d,
    ],
    from: from,
    to: to,
    dropped: true,
  );
}

/// 写成背夹认的样子。能不能入会、叫车只看日程本身，不看钟：钟走一格就重发一遍没有意义，开没开完背夹自己会看。
ClipEvent clipEvent(DayEvent d, {ClipAction? act, List<String> met = const []}) {
  final e = d.raw;
  final join = joinable(e), ride = rideable(e);
  final place = fit(e.place, 120),
      who = fit(e.organizer, 48),
      hint = fit(d.hint, 160),
      names = _names(met, 48);
  final a =
      act ??
      (join
          ? const ClipAction(type: EActionType.join, label: '入会')
          : ride
          ? const ClipAction(type: EActionType.ride, label: '叫车')
          : null);
  return ClipEvent(
    id: d.id,
    title: fit(e.title, 120),
    start: toSec(e.start),
    end: toSec(e.end),
    allDay: e.allDay ? true : null,
    kind: eventKind(e.title, join: e.joinUrl != null, place: isRealPlace(e.place)),
    place: place.isEmpty ? null : place,
    people: e.people > 0 ? e.people : null,
    who: who.isEmpty ? null : who,
    resp: switch (e.myReply) {
      Reply.none => EResp.none,
      Reply.accepted => EResp.accepted,
      Reply.declined => EResp.declined,
      Reply.tentative => EResp.tentative,
    },
    join: join ? true : null,
    cancelled: e.cancelled ? true : null,
    hint: hint.isEmpty ? null : hint,
    act: a == null || e.cancelled
        ? null
        : ClipAction(type: a.type, label: a.label == null ? null : fit(a.label!, 24), arg: a.arg),
    ride: ride ? true : null,
    met: names.isEmpty ? null : names,
  );
}

/// 「王敏、李娜」；放不下的写「王敏、李娜 等 5 人」。
String _names(List<String> all, int max) {
  final whole = all.join('、');
  if (utf8.encode(whole).length <= max) return whole;
  final tail = ' 等 ${all.length} 人';
  var out = fit(all.first, max, tail: tail);
  for (var n = 2; n < all.length; n++) {
    final s = '${all.take(n).join('、')}$tail';
    if (utf8.encode(s).length > max) break;
    out = s;
  }
  return out;
}

/// 内容变没变。存盘只留这一小段，不把发过的日程再存一份。
String clipHash(ClipEvent e) => hexEncode(sha256(utf8.encode(jsonEncode(e.toJson())))).substring(0, 16);

/// 分批。按条数分，也按量出来的字节数分：标题全是引号的那种，12 条就超过一条消息的上限了。
/// 什么都没有时也给一批空的：全量靠它把背夹清空，增量靠它告诉背夹「还是这些」。
List<CalSyncReq> calBatches({
  required int rev,
  required bool full,
  required List<ClipEvent> up,
  List<String> del = const [],
  required DateTime from,
  required DateTime to,
}) {
  final parts = <(List<ClipEvent>, List<String>)>[([], [])];
  var size = 0;
  void next() {
    parts.add(([], []));
    size = 0;
  }

  for (final id in del) {
    final w = id.length + 3;
    if (parts.last.$2.length == _kBatchDels || size + w > kBatchBytes) next();
    parts.last.$2.add(id);
    size += w;
  }
  for (final e in up) {
    final w = utf8.encode(jsonEncode(e.toJson())).length + 1;
    if (parts.last.$1.length == _kBatchEvents || size + w > kBatchBytes) next();
    parts.last.$1.add(e);
    size += w;
  }
  return [
    for (final (i, (events, gone)) in parts.indexed)
      CalSyncReq(
        rev: rev,
        full: full,
        first: i == 0,
        more: i < parts.length - 1,
        from: toSec(from),
        to: toSec(to),
        events: events,
        del: gone.isEmpty ? null : gone,
      ),
  ];
}

/// 「助理在跟进」最多 6 件（docs/03 的 F11）。每个模块先各给一件，再轮第二件，谁也不能把别人挤掉。
List<TrackItem> mergeTracks(Map<String, List<TrackItem>> byOwner) {
  final picked = <TrackItem>{};
  final seen = <String>{};
  for (var i = 0; picked.length < _kTracks; i++) {
    final row = [
      for (final l in byOwner.values)
        if (i < l.length) l[i],
    ];
    if (row.isEmpty) break;
    for (final t in row) {
      if (picked.length < _kTracks && seen.add(t.id)) picked.add(t);
    }
  }
  return [
    for (final l in byOwner.values)
      for (final t in l)
        if (picked.contains(t))
          TrackItem(id: t.id, title: fit(t.title, 120), hint: fit(t.hint, 160), act: t.act),
  ];
}

const int _kTracks = 6;

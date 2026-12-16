/// 日程怎么入账：外面拉来的先洗一遍，再把两边的同一场会并成一条，最后给每一次配一个不变的编号。
/// 全是纯函数；什么时候拉、存在哪、怎么发，在 plan.dart 和 sync.dart。
library;

import 'package:pn_services/pn_services.dart' show CalEvent, Reply;

import '../ids.dart';
import 'rules.dart';

const String kDing = 'dingtalk';
const String kPhone = 'phone';

/// 看多远：昨天到 14 天后（docs/08 第 2 节、调研 01 的 1.4.7）。
const int kDaysBack = 1;
const int kDaysAhead = 14;

/// 没写多久、或者结束不晚于开始的，按一小时算（调研 03 的 2.10）。
const Duration kDefaultLen = Duration(hours: 1);

/// 没有标题的日程显示成什么。
const String kNoTitle = '没有标题的日程';

/// 手机上留多少字。再长的多半是把会议纪要贴进了标题。
const int _kTitleChars = 200;
const int _kPlaceChars = 200;
const int _kWhoChars = 40;

/// 一个来源最多收几条，和钉钉一次最多翻的 5 页 × 100 条一致。
const int _kRowsMax = 500;

/// 外部编号正常几十个字符。太长的不收：它要存盘，还要原样还给对方。
const int _kRawIdMax = 512;

/// 从昨天零点到第 14 天结束。用日历上的日子算，不用加减 24 小时：夏令时那天不是 24 小时。
(DateTime, DateTime) planWindow(DateTime now) => (
  DateTime(now.year, now.month, now.day - kDaysBack),
  DateTime(now.year, now.month, now.day + kDaysAhead + 1),
);

bool _inside(CalEvent e, (DateTime, DateTime) w) => e.end.isAfter(w.$1) && e.start.isBefore(w.$2);

/// 一个来源里的一条，已经洗过。
class Row {
  Row(this.e)
    : root = e.source == kPhone ? e.id.replaceFirst(_occurrence, '') : e.id,
      when = e.allDay ? _ymd(e.start) : '${toSec(e.start)}';
  final CalEvent e;

  /// 同一个重复日程的每一次，这个都一样。
  final String root;

  /// 是哪一次。全天的记日子不记时刻：出差换了时区，「11 月 26 日全天」还是那一天。
  final String when;
  String get key => '${e.source}|$root|$when';
}

/// 手机日历的编号后面由 App 补了「@开始时间」，见 app/lib/host/calendar.dart 和两端的 PnCalendar。
final _occurrence = RegExp(r'@\d+$');

String _ymd(DateTime t) => '${t.year}-${'${t.month}'.padLeft(2, '0')}-${'${t.day}'.padLeft(2, '0')}';

/// 洗一批：丢掉没编号的、时间离谱的、不在 [window] 里的、重复的。
List<Row> cleanRows(Iterable<CalEvent> raw, String source, (DateTime, DateTime) window) {
  final out = <String, Row>{};
  for (final r in raw) {
    final e = _clean(r, source);
    if (e == null || !_inside(e, window)) continue;
    final row = Row(e);
    final old = out[row.key];
    // 同一次给了两遍：留没取消的那条。
    if (old == null || (old.e.cancelled && !e.cancelled)) out[row.key] = row;
    if (out.length >= _kRowsMax) break;
  }
  return out.values.toList();
}

CalEvent? _clean(CalEvent e, String source) {
  final id = e.id.trim();
  if (id.isEmpty || id.length > _kRawIdMax) return null;
  var start = e.start.toLocal(), end = e.end.toLocal();
  if (start.year < 2000 || start.year > 2100) return null;
  if (e.allDay) {
    start = DateTime(start.year, start.month, start.day);
    // 最后一天算不算在内，各家写法不同：正好是那天的开头 = 不算，别的时刻（苹果给 23:59:59）= 算。
    // 不能只看是不是零点：古巴、智利在零点换夏令时，那天从一点开始。
    if (end.isAfter(DateTime(end.year, end.month, end.day))) end = DateTime(end.year, end.month, end.day + 1);
    if (!end.isAfter(start)) end = DateTime(start.year, start.month, start.day + 1);
  } else if (!end.isAfter(start)) {
    end = start.add(kDefaultLen);
  }
  final who = tidy(e.organizer, _kWhoChars);
  return CalEvent(
    id: id,
    source: source,
    title: tidy(e.title, _kTitleChars),
    start: start,
    end: end,
    allDay: e.allDay,
    place: tidy(e.place, _kPlaceChars),
    // 安卓的日历只给发起人的邮箱，不是名字，不往卡上写。
    organizer: who.contains('@') ? '' : who,
    people: e.people.clamp(0, 9999),
    joinUrl: safeJoinUrl(e.joinUrl),
    myReply: e.myReply,
    cancelled: e.cancelled,
    conferenceId: _code(e.conferenceId),
    roomCode: _code(e.roomCode),
  );
}

String? _code(String? s) => s == null || s.isEmpty || s.length > _kRawIdMax ? null : s;

CalEvent withReply(CalEvent e, Reply r) => _fill([e], reply: r);

/* ================= 两边的同一场会并成一条 ================= */

/// 并好的一条。[from] 是它由哪几条来的，钉钉的在前。
class Merged {
  Merged(Row first) : from = [first];
  final List<Row> from;
  late final CalEvent e = _fill([for (final r in from) r.e], noTitle: kNoTitle);
}

/// 以第一条为准（钉钉的取消、改期、回复比手机日历准），它没写的从后面的补。
CalEvent _fill(List<CalEvent> all, {Reply? reply, String noTitle = ''}) {
  final a = all.first;
  String text(String Function(CalEvent e) get) =>
      all.map(get).firstWhere((v) => v.isNotEmpty, orElse: () => '');
  final title = text((e) => e.title);
  final answered = all.map((e) => e.myReply).firstWhere((v) => v != Reply.none, orElse: () => Reply.none);
  return CalEvent(
    id: a.id,
    source: a.source,
    title: title.isEmpty ? noTitle : title,
    start: a.start,
    end: a.end,
    allDay: a.allDay,
    place: text((e) => e.place),
    organizer: text((e) => e.organizer),
    people: all.map((e) => e.people).firstWhere((v) => v > 0, orElse: () => 0),
    joinUrl: all.map((e) => e.joinUrl).nonNulls.firstOrNull,
    myReply: reply ?? (a.source == kDing ? a.myReply : answered),
    cancelled: a.cancelled,
    conferenceId: a.conferenceId,
    roomCode: a.roomCode,
  );
}

/// 同一时刻开始的两条是不是一场会。两边都有链接就只看链接：同名的「站会」可以是两个组各开各的。
bool _same(CalEvent a, CalEvent b) {
  final x = linkKey(a.joinUrl), y = linkKey(b.joinUrl);
  if (x != null && y != null) return x == y;
  return titleKey(a.title) == titleKey(b.title);
}

List<Merged> mergeRows(List<Row> ding, List<Row> phone) {
  final all = <Merged>[];
  final at = <String, List<Merged>>{};
  void add(Row r) => (at[r.when] ??= []).add((all..add(Merged(r))).last);
  ding.forEach(add);

  final left = <Row>[];
  for (final r in phone) {
    // 几个日历账号订了同一场会，手机日历自己也会有两条一样的，一起并掉。
    final m = at[r.when]?.where((m) => m.from.any((x) => _same(x.e, r.e))).firstOrNull;
    if (m == null) {
      left.add(r);
      add(r);
    } else {
      m.from.add(r);
    }
  }

  // 钉钉里刚改了时间，手机日历里的那份要过一阵才跟着变。链接、标题、日子都对得上、只有时刻不同的，
  // 是还没更新的旧副本，收进来，不然会按旧时间再提醒一次。
  for (final r in left) {
    final key = linkKey(r.e.joinUrl);
    if (key == null) continue;
    final fresh = all.where((m) {
      final e = m.from.first.e;
      return m.from.length == 1 &&
          e.source == kDing &&
          linkKey(e.joinUrl) == key &&
          titleKey(e.title) == titleKey(r.e.title) &&
          _ymd(e.start) == _ymd(r.e.start);
    }).firstOrNull;
    if (fresh == null) continue;
    fresh.from.add(r);
    all.removeWhere((m) => identical(m.from.first, r));
  }
  return all..sort((a, b) {
    final s = a.e.start.compareTo(b.e.start);
    if (s != 0) return s;
    if (a.e.allDay != b.e.allDay) return a.e.allDay ? -1 : 1;
    return a.from.first.key.compareTo(b.from.first.key);
  });
}

/* ================= 编号 ================= */

/// 同一条日程改了时间，背夹上的编号要跟过去，不然卡片、提示、收过的名片全断了。
///
/// 外部编号一样的几次，按「少了哪几次、多了哪几次」配对：数目对得上就是挪了时间，对不上就当成新的。
/// 只看两次拉取都该看得见的那一段，免得把「过了昨天，从窗口里掉出去的」当成被挪走。
void carryIds(
  Map<String, String> ids, {
  required List<Row> was,
  required (DateTime, DateTime) wasWindow,
  required List<Row> now,
  required (DateTime, DateTime) window,
}) {
  Map<String, List<Row>> minus(List<Row> a, List<Row> b, (DateTime, DateTime) w) {
    final known = {for (final r in b) r.key};
    final out = <String, List<Row>>{};
    for (final r in a) {
      if (!known.contains(r.key) && _inside(r.e, w)) (out[r.root] ??= []).add(r);
    }
    return out;
  }

  final gone = minus(was, now, window), came = minus(now, was, wasWindow);
  for (final MapEntry(key: root, value: to) in came.entries) {
    final old = gone[root];
    if (old == null || old.length != to.length) continue;
    old.sort((a, b) => a.e.start.compareTo(b.e.start));
    to.sort((a, b) => a.e.start.compareTo(b.e.start));
    for (var i = 0; i < to.length; i++) {
      final id = ids.remove(old[i].key);
      if (id != null) ids[to[i].key] = id;
    }
  }
}

/// 给并好的每一条一个编号。用过的接着用，没有的按外部编号算：重装 App 以后算出来还是同一个。
Map<Merged, String> assignIds(Map<String, String> ids, List<Merged> all) {
  final out = <Merged, String>{};
  final used = <String>{};
  for (final m in all) {
    final old = m.from.map((r) => ids[r.key]).where((id) => id != null && !used.contains(id)).firstOrNull;
    if (old != null) used.add(out[m] = old);
  }
  for (final m in all) {
    if (out.containsKey(m)) continue;
    final raw = m.from.first.key;
    var id = shortId('ev', raw);
    // 算出来的编号可能正被「从这个时刻挪走的那一条」用着。
    for (var i = 2; used.contains(id); i++) {
      id = shortId('ev', '$raw|$i');
    }
    used.add(out[m] = id);
  }
  for (final MapEntry(key: m, value: id) in out.entries) {
    for (final r in m.from) {
      ids[r.key] = id;
    }
  }
  return out;
}

/* ================= 存盘 ================= */

/// 全天的存日子不存时刻，换了时区读回来还是那一天。
Map<String, dynamic> eventJson(CalEvent e) => {
  'id': e.id,
  'title': e.title,
  if (e.allDay) 'all_day': true,
  'start': e.allDay ? _ymd(e.start) : toSec(e.start),
  'end': e.allDay ? _ymd(e.end) : toSec(e.end),
  if (e.place.isNotEmpty) 'place': e.place,
  if (e.organizer.isNotEmpty) 'who': e.organizer,
  if (e.people > 0) 'people': e.people,
  if (e.joinUrl != null) 'url': '${e.joinUrl}',
  if (e.myReply != Reply.none) 'reply': e.myReply.name,
  if (e.cancelled) 'cancelled': true,
  if (e.conferenceId != null) 'conf': e.conferenceId,
  if (e.roomCode != null) 'room': e.roomCode,
};

/// 读回来。再洗一遍：文件可能是旧版写的、写坏的。
List<Row> rowsOf(Object? j, String source, (DateTime, DateTime) window) =>
    cleanRows([if (j is List) ...j.map((x) => _eventOf(x, source)).nonNulls], source, window);

CalEvent? _eventOf(Object? j, String source) {
  if (j is! Map) return null;
  DateTime? at(Object? v) => switch (v) {
    final int s => fromSec(s),
    final String d => DateTime.tryParse(d),
    _ => null,
  };
  String str(Object? v) => v is String ? v : '';
  final id = j['id'], start = at(j['start']), end = at(j['end']), conf = j['conf'], room = j['room'];
  if (id is! String || start == null || end == null) return null;
  return CalEvent(
    id: id,
    source: source,
    title: str(j['title']),
    start: start,
    end: end,
    allDay: j['all_day'] == true,
    place: str(j['place']),
    organizer: str(j['who']),
    people: j['people'] is int ? j['people'] as int : 0,
    joinUrl: j['url'] is String ? Uri.tryParse(j['url'] as String) : null,
    myReply: Reply.values.asNameMap()[j['reply']] ?? Reply.none,
    cancelled: j['cancelled'] == true,
    conferenceId: conf is String ? conf : null,
    roomCode: room is String ? room : null,
  );
}

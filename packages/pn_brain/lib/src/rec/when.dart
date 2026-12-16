/// 会上说的时间 → 哪天几点。只认说清楚了的；「下周」「过两天」「月底」这种一律不猜：宁可不写，也不能写错。
library;

import 'consts.dart';
import 'numbers.dart';

/// [words] 是照抄的原话，如「周五下午三点前」；[said] 是说这句话的时刻。[allDay] = 只说了哪天。
({DateTime at, bool allDay})? whenSaid(String words, DateTime said) {
  final s = _digits(words);
  final day0 = DateTime(said.year, said.month, said.day);
  DateTime plus(int n) => DateTime(day0.year, day0.month, day0.day + n);

  // 一句里可能说两遍（「明天周五」），对得上才算数，对不上就是没说清。
  final days = <DateTime>{};
  void day(DateTime? d) {
    if (d != null) days.add(d);
  }

  if (s.contains('大后天')) {
    day(plus(3));
  } else if (s.contains('后天')) {
    day(plus(2));
  }
  if (RegExp('明[天早晚日儿]').hasMatch(s)) day(plus(1));
  if (RegExp('今[天早晚日儿]').hasMatch(s)) day(day0);

  final rest = s.replaceAllMapped(RegExp(r'(\d{1,2})月(\d{1,2})[号日]?'), (m) {
    final mo = int.parse(m[1]!), d = int.parse(m[2]!);
    final here = _date(day0.year, mo, d);
    day(here != null && !here.isBefore(day0) ? here : _date(day0.year + 1, mo, d));
    return '';
  });
  // 「三号会议室」「二号线」说的不是日子。
  for (final m in RegExp(r'(下个?月)?(\d{1,2})[号日](?![楼线门厅馆机会样])').allMatches(rest)) {
    final d = int.parse(m[2]!);
    final next = m[1] != null || d < day0.day;
    day(_date(day0.year, day0.month + (next ? 1 : 0), d));
  }
  for (final m in RegExp(r'(下+|[这本上])?个?周(\d)').allMatches(s)) {
    final pre = m[1] ?? '';
    final d = plus(int.parse(m[2]!) - day0.weekday + (pre.startsWith('下') ? 7 * pre.length : 0));
    if (pre == '上') return null;
    // 今天就是周五，又说「周五」：分不清是今天还是下周，不猜。
    if (pre.isEmpty) day(d == day0 ? null : (d.isBefore(day0) ? d.add(const Duration(days: 7)) : d));
    if (pre.isNotEmpty) day(d.isBefore(day0) ? null : d);
  }
  if (RegExp(r'(\d{1,3})天(之?后|以后|[之以]?内)').firstMatch(s) case final m?) day(plus(int.parse(m[1]!)));

  final time = _time(s);
  // 没说哪天，只说了几点、或「下班前」：就是当天。
  if (days.isEmpty && (time != null || s.contains('下班前'))) day(day0);
  if (days.length != 1) return null;
  final d = days.first;
  if (d.isBefore(day0) || d.difference(day0) > kDueMax) return null;
  if (time == null) return (at: d, allDay: true);
  final at = DateTime(d.year, d.month, d.day, time.$1, time.$2);
  return at.isAfter(said) ? (at: at, allDay: false) : null;
}

/// 有没有 2 月 30 日这种。月份可以超过 12，会进到下一年。
DateTime? _date(int y, int m, int d) {
  final t = DateTime(y, m, d);
  return t.day == d ? t : null;
}

(int, int)? _time(String s) {
  final m = RegExp(r'(?<!第)(\d{1,2})(?:点钟?|[:：](?=\d\d))(半|[13]刻|\d{1,2})?').firstMatch(s);
  if (m == null) return null;
  var h = int.parse(m[1]!);
  final tail = m[2] ?? '';
  final min = switch (tail) {
    '' => 0,
    '半' => 30,
    '1刻' => 15,
    '3刻' => 45,
    _ => int.parse(tail),
  };
  if (h < 12) {
    final pm = RegExp('下午|傍晚|晚|夜').hasMatch(s);
    final am = RegExp('上午|早|凌晨').hasMatch(s);
    final noon = s.contains('中午');
    // 「三点」在会上说的都是下午三点；八点以后照字面。
    if (pm || noon && h < 3 || !am && !noon && h < 8) h += 12;
  }
  return h > 23 || min > 59 ? null : (h, min);
}

/// 汉字数字换成阿拉伯数字。星期先换：「周一十点」里的「一十」不是 10。
String _digits(String words) => words
    .replaceAll(RegExp(r'\s+'), '')
    .replaceAllMapped(RegExp('(?:周|星期|礼拜)([一二三四五六日天])'), (m) {
      final i = '一二三四五六日天'.indexOf(m[1]!);
      return '周${i > 6 ? 7 : i + 1},';
    })
    .replaceAllMapped(RegExp('[零〇一二两三四五六七八九十]+'), (m) => '${zhValue(m[0]!)}');

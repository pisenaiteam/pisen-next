/// 叫车和比价共用的几样小东西：排队办、顺手办、过没过点、存盘时的写法。
library;

import 'dart:async';

import '../fmt.dart';
import '../live.dart';

/// 通知点开去哪一页（app/lib/pages/today/routes.dart）。
const String kTodayPage = '/today';

/// 一件办完再办下一件。同一张单上「下单」和「取消」挤在一起时，后来的要等前面的有结果再看现状。
final class Serial {
  Future<void> _tail = Future.value();

  Future<T> run<T>(Future<T> Function() f) {
    final r = _tail.then((_) => f());
    _tail = r.then((_) {}, onError: (_) {});
    return r;
  }
}

/// 顺手做的事（说一句、弹个通知、后台对一遍）：不等它，办不成也不耽误正事。
void aside(Future<void> f) => unawaited(f.onError<BrainError>((_, _) {}));

/// 外面给的一句话末尾多半没有标点，接在别的话前面时补上句号。
String dot(String s) => s.isEmpty || RegExp(r'[。！？!?…]$').hasMatch(s) ? s : '$s。';

/// 离 [last] 过了 [gap] 没有。手机时间往回拨过（[last] 在将来）也算过了，免得一直等下去。
bool passed(DateTime? last, Duration gap, DateTime now) {
  if (last == null) return true;
  final d = now.difference(last);
  return d >= gap || d < const Duration(minutes: -1);
}

/// 这一刻是哪天（零点）。
DateTime dateOf(DateTime t) => DateTime(t.year, t.month, t.day);

/// 下一个零点。
DateTime midnight(DateTime now) => DateTime(now.year, now.month, now.day + 1);

/// 哪天。推送卡、日程上那句话在背夹上一放好几天，手机不在身边就没人去改，所以不写「明天」「后天」，写周几。
String dayName(DateTime t, DateTime now) {
  final s = fmtDay(t, now);
  return s == '明天' || s == '后天' ? fmtWeekday(t) : s;
}

/// 「今天」页一过零点就把前一天的卡收起来。还在路上的、等人拿主意的，日子按今天算，别让它自己没了。
DateTime keepUp(DateTime at, DateTime now) => at.isBefore(dateOf(now)) ? dateOf(now) : at;

/* 存盘的写法：时间存毫秒，没有就不写。读的时候类型不对当成没有，文件被改坏也不会崩。 */

int? ms(DateTime? t) => t?.millisecondsSinceEpoch;
DateTime? atMs(Object? v) => v is int && v > 0 ? DateTime.fromMillisecondsSinceEpoch(v) : null;
String strOf(Object? v) => v is String ? v : '';
String? strOrNull(Object? v) => v is String && v.isNotEmpty ? v : null;
int? intOf(Object? v) => v is int ? v : null;
Map<String, dynamic>? mapOf(Object? v) => v is Map<String, dynamic> ? v : null;
Iterable<Map<String, dynamic>> mapsOf(Object? v) =>
    v is List ? v.whereType<Map<String, dynamic>>() : const [];

/// 按名字认枚举，不认识返回 null。
T? enumOf<T extends Enum>(List<T> values, Object? name) {
  for (final v in values) {
    if (v.name == name) return v;
  }
  return null;
}

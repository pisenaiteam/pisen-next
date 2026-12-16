/// 演示里的几件大事排在什么时候。都从「现在」推出来：今天来不及的排到明天，几点打开都有下一件事。
/// 「现在」是周四 14:05 时，排出来的和原型（data.js 的 TODOS0）一样。
library;

import '../fmt.dart';

/// 下一场会至少留这么久，界面上才来得及看到「还有几分钟」。
const Duration _kReviewLead = Duration(minutes: 15);

/// 会议都开在整点或半点。
const int _kSlotMin = 30;

final class DemoPlan {
  DemoPlan(this.now) {
    review = _nextReview();
    dinner = now.isBefore(at(0, 17, 30)) ? at(0, 19, 0) : at(1, 19, 0);
    trip = _nextTrip();
    talked = ago(10, 0);
    supply = _lastWorkday(16);
    due = DateTime(now.year, now.month, now.day, now.hour, now.minute - now.minute % _kSlotMin);
  }

  final DateTime now;

  /// 产品评审，钉钉会议。
  late final DateTime review;

  /// 和 Alex 吃饭，要叫车。
  late final DateTime dinner;

  /// 去上海拜访王敏，没订票。
  late final DateTime trip;

  /// 已经开完、有全文的那场会。
  late final DateTime talked;

  /// 供应链周会：上一个工作日。周一打开时是上周五，免得周日也在开会。
  late final DateTime supply;

  /// 下一次供应链周会，每周同一天。
  DateTime get nextSupply => DateTime(supply.year, supply.month, supply.day + 7, supply.hour);

  /// 刚刚到点的那条待办：上一个整点或半点。
  late final DateTime due;

  /// 今天往后数第 [day] 天的几点几分。
  DateTime at(int day, int h, [int m = 0]) => DateTime(now.year, now.month, now.day + day, h, m);

  /// 今天的这个点还没到就用今天的，过了用明天的。
  DateTime soon(int h, [int m = 0]) {
    final t = at(0, h, m);
    return t.isAfter(now.add(const Duration(minutes: 30))) ? t : at(1, h, m);
  }

  /// 今天的这个点早过了就用今天的，没到用昨天的。
  DateTime ago(int h, [int m = 0]) {
    final t = at(0, h, m);
    return t.isBefore(now.subtract(const Duration(minutes: 40))) ? t : at(-1, h, m);
  }

  /// 「周五」。行程总在几天以内，说周几不会弄错。
  String get tripDay => fmtWeekday(trip);

  DateTime _nextReview() {
    final t = now.add(_kReviewLead);
    final past = t.minute % _kSlotMin;
    final slot = DateTime(t.year, t.month, t.day, t.hour, t.minute + (past == 0 ? 0 : _kSlotMin - past));
    if (slot.isBefore(at(0, 9))) return at(0, 14, 30);
    return slot.isAfter(at(0, 16, 30)) ? at(1, 14, 30) : slot;
  }

  DateTime _lastWorkday(int h) {
    var d = -1;
    while (at(d, h).weekday > DateTime.friday) {
      d--;
    }
    return at(d, h);
  }

  /// 排在评审和晚饭之后的第一个工作日，免得同一天又在深圳又在上海。
  DateTime _nextTrip() {
    final busy = review.isAfter(dinner) ? review : dinner;
    var day = DateTime(busy.year, busy.month, busy.day + 1, 10);
    while (day.weekday > DateTime.friday) {
      day = DateTime(day.year, day.month, day.day + 1, 10);
    }
    return day;
  }
}

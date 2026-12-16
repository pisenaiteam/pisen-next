/// 一个日历来源：上次拉到了什么、为什么没拉成、隔多久再试、怎么跟用户说。
library;

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import 'book.dart';

/// 没拉成以后隔多久再自动试。前几次短，是因为多半只是进了电梯。待样机定。
const _kBackoff = [
  Duration(minutes: 1),
  Duration(minutes: 2),
  Duration(minutes: 5),
  Duration(minutes: 10),
  Duration(minutes: 30),
];

/// 这几种再试也没用，要等用户去重新授权。隔最久的那一档，免得一直去敲钉钉的门。
const _needUser = {'auth', 'denied', 'notConfigured', 'toolMissing'};

/// 对方嫌我们拉得太勤，从第几档退起（10 分钟）。
const int _kBusyStep = 3;

/// 手机日历没有权限。不是故障，不算拉失败。
const String kDenied = 'denied';

class CalSource {
  CalSource(this.id, this.name, this.no);

  /// [kDing] 或 [kPhone]，和 CalEvent.source 一致。
  final String id;

  /// 「钉钉日历」「手机日历」
  final String name;

  /// 埋点 cal.one 里的第几个来源。
  final int no;

  /// 用户没关，钉钉也连着。关着的不拉、不显示。
  bool on = false;
  List<Row> rows = const [];

  /// 上次拉成是几点，拉的是哪一段。
  DateTime? at;
  (DateTime, DateTime)? window;

  /// 上次为什么没拉成：ServiceErr 的名字，或 [kDenied]。null = 成了，或还没拉过。
  String? err;

  DateTime? _tried;
  DateTime? _again;
  int _fails = 0;

  bool get isPhone => id == kPhone;

  /// 手机日历等着用户给权限。
  bool get locked => isPhone && err == kDenied;

  /// 现在该不该拉。[gap] 内刚拉成过的不再拉；[patient] = 自动触发的，没拉成以后要按退避等。
  /// 手机的钟可能被往回拨，所以「上次」比现在还晚的一律不算数。
  bool due(DateTime now, {required bool force, required Duration gap, required bool patient}) {
    if (!on) return false;
    if (force || locked) return true;
    final tried = _tried, again = _again;
    if (err == null) return tried == null || now.isBefore(tried) || now.difference(tried) >= gap;
    if (!patient || again == null || !now.isBefore(again)) return true;
    return again.difference(now) > _kBackoff.last;
  }

  void gotRows(List<Row> r, (DateTime, DateTime) w, DateTime now) {
    rows = r;
    window = w;
    at = _tried = now;
    err = _again = null;
    _fails = 0;
  }

  void failed(String kind, DateTime now) {
    err = kind;
    _tried = now;
    final step = _needUser.contains(kind)
        ? _kBackoff.length - 1
        : kind == 'quota' || kind == 'rateLimit'
        ? _fails + _kBusyStep
        : _fails;
    _fails++;
    _again = now.add(_kBackoff[step.clamp(0, _kBackoff.length - 1)]);
  }

  /// 重新授权好了，或者刚打开开关：马上就能再拉。
  void retryNow() {
    _tried = _again = null;
    _fails = 0;
  }

  /// 用户关掉了、断开了、没给权限：它的日程不该再留在手机上。
  void forget() {
    rows = const [];
    at = null;
    window = null;
    err = null;
    retryNow();
  }

  /* ---------------- 存盘 ---------------- */

  Map<String, dynamic> json() => {
    if (at != null) 'at': toSec(at!),
    if (window != null) 'from': toSec(window!.$1),
    if (window != null) 'to': toSec(window!.$2),
    if (err != null) 'err': err,
    'list': [for (final r in rows) eventJson(r.e)],
  };

  void load(Object? j, DateTime now) {
    if (j is! Map) return;
    final t = j['at'], a = j['from'], b = j['to'], e = j['err'];
    if (t is int) at = fromSec(t);
    if (a is int && b is int) window = (fromSec(a), fromSec(b));
    if (e is String) err = e;
    rows = rowsOf(j['list'], id, planWindow(now));
  }

  /* ---------------- 怎么说 ---------------- */

  String get _why => switch (err) {
    _ when isPhone => '手机日历没读出来',
    'offline' => '手机没网',
    'auth' => '钉钉授权过期了',
    'notConfigured' => '钉钉的日历还没连上',
    'denied' || 'toolMissing' => '钉钉没给看日历的权限',
    'quota' || 'rateLimit' => '钉钉这会儿太忙',
    _ => '钉钉没回应',
  };

  Fix get _fix => !isPhone && _needUser.contains(err) ? Fix.configure : Fix.retry;

  String _since(DateTime t, DateTime now) => fmtDay(t, now) == '今天' ? fmtClock(t) : fmtWhen(t, now);

  /// 「连接」那一行怎么写。[wanted] 用户在偏好里开着没有；[busy] 正在拉；[dingOn] 钉钉连着（日历那一块可能没连）；
  /// [note] 接在后面的一句。
  SourceView view(
    DateTime now, {
    required bool wanted,
    required bool busy,
    required bool dingOn,
    String note = '',
  }) {
    if (!wanted) return SourceView(id, name, Level.plain, '你关掉了，不看$name');
    if (locked) return SourceView(id, name, Level.plain, '还没给日历权限', fix: Fix.permission, arg: 'calendar');
    if (!on) {
      final what = dingOn ? '钉钉的日历还没连上' : '还没连钉钉';
      return SourceView(id, name, Level.plain, '$what，没有会前提醒', fix: Fix.configure, arg: 'dingtalk');
    }
    final t = at;
    if (err != null) {
      final text = t == null ? '$_why，日程还没拉到' : '$_why · 上次同步 ${_since(t, now)}$note';
      final fix = _fix;
      return SourceView(
        id,
        name,
        Level.warn,
        text,
        at: t,
        fix: fix,
        arg: fix == Fix.configure ? 'dingtalk' : null,
      );
    }
    if (t == null) {
      return busy
          ? SourceView(id, name, Level.busy, '正在同步…')
          : SourceView(id, name, Level.plain, '还没同步过，下拉刷新一下', fix: Fix.retry);
    }
    return SourceView(id, name, Level.ok, '上次同步 ${_since(t, now)}$note', at: t);
  }

  /// 用户自己下拉刷新、却什么都没拉到时说什么。
  BrainError problem(DateTime now) {
    if (locked) {
      return const BrainError('还不能读手机日历。给了权限，日程就会出现。', fix: Fix.permission, arg: 'calendar', code: kDenied);
    }
    final t = at, fix = _fix;
    final next = fix == Fix.configure ? '去「连接与授权」重新连一次。' : '过一会儿再试。';
    final old = t == null ? '' : '现在看到的是 ${_since(t, now)} 的。';
    return BrainError(
      '$_why，日程没更新。$old$next',
      fix: fix,
      arg: fix == Fix.configure ? 'dingtalk' : null,
      code: err,
    );
  }
}

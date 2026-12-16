/// 每一场会走到哪了。存在 join.json：App 随时会被系统关掉，说过的「不加入」、打开过哪场会，重启后都要记得。
library;

import 'package:pn_protocol/pn_protocol.dart' show ERun;

import '../ids.dart';

const String kJoinFile = 'join.json';
const int _kVer = 1;

/// 会开始以后，这场会的账再留几天：「今天」的卡要用，来源一时拉不到又回来时也接得上。
const Duration _kKeep = Duration(days: 2);

/// 提前这么多就打开会议，多半只是试一下链接，到点还是要叫他。待样机定。
const Duration kEarlyOpen = Duration(minutes: 15);

/// 卡上那颗主钮按下去做什么。钮上写了的才做，没写的不做。
enum Way {
  /// 只打开会议软件。
  open('入会', ERun.dingJoin),

  /// 先回复「参加」再打开。卡上默认没有，他按着 AI 键说了要这样才换上。
  both('参加并入会', ERun.dingAccept),
  accept('回复参加', ERun.dingAccept),
  decline('回复不参加', ERun.dingDecline);

  const Way(this.label, this.run);
  final String label;
  final ERun run;

  /// 要替他对外说话，没有他刚按过的确认不许办。
  bool get replies => this != open;
  bool get opens => this == open || this == both;
}

enum Stand {
  /// 还没拍板。
  wait,

  /// 说了不加入。当天不再提（docs/08 第 4 节）。
  no,

  /// 在手机上打开了。进没进会，会议软件说了算。
  opened,

  /// App 不在前台，弹了通知，等他点。
  tap,

  /// 参会名单里有他。
  inside,

  /// 只回复了「参加」。
  replied,

  /// 回复了「不参加」。
  refused,

  /// 回复发出去没有说不准，怎么说在 [Seat.note]。
  unsure,

  /// 没办成，原因在 [Seat.note]。
  failed,

  /// 只提醒一声的那种，他说知道了。
  seen,

  /// 提醒了，一直没理，过点了。
  missed,
}

/// 一场会在这里的账。
class Seat {
  Seat(this.ev, this.start);

  /// 日程在背夹上的编号。
  final String ev;

  /// 这本账说的是几点开始的那一次，Unix 秒。
  int start;

  /// 卡上选的是哪种按法；办过以后是当时按的哪一种。
  Way way = Way.open;
  Stand at = Stand.wait;

  /// 什么时候走到这一步的。
  DateTime when = fromSec(0);

  /// 没办成的原因；或者打开之前，「参加」回复出去没有。
  String note = '';

  /// 卡在背夹那边，到这个时刻过期。null = 没给过，或者收回来了。
  DateTime? till;

  /// 最近一次是哪个动作办的，后来查到他进会了要往这一条上改。空的 = 没从我们这里办过。
  String act = '';

  /// 那个动作是背夹上按的，以及带着哪张卡。
  bool onClip = false;
  String card = '';

  /// 这场会重新问过几次。早上从背夹的日程里打开过，背夹会把等着的那张卡一起收掉，到点却还要再问。
  /// 推送卡那边只认「提醒时刻变了才是新的一次」，所以每多一次就晚一秒弹。
  int nth = 0;

  void settle(Stand to, DateTime now, {Way? by, String why = ''}) {
    at = to;
    when = now;
    note = why;
    way = by ?? way;
  }

  /// 翻篇，重新等他拍板。背夹上那张卡还在不在，另外记着。
  void restart([Way way = Way.open]) {
    settle(Stand.wait, fromSec(0), by: way);
    act = card = '';
    onClip = false;
  }

  /// 早先办过的还作不作数。早上回复了「参加」，下午开会照样要叫他进去；提前很久打开过的也是。
  bool again(DateTime show) => switch (at) {
    Stand.replied || Stand.unsure || Stand.failed => when.isBefore(show),
    Stand.opened ||
    Stand.tap ||
    Stand.inside => when.isBefore(show) && when.isBefore(fromSec(start).subtract(kEarlyOpen)),
    _ => false,
  };

  /// 背夹上该不该有这张卡。没办成的也留着，让他还能再按一次。
  bool asks(DateTime show) => at == Stand.wait || at == Stand.failed || again(show);

  /// 是他自己拍的板。没按我们的钮、从电脑上进了会的不算。
  bool get byHand => switch (at) {
    Stand.wait || Stand.failed || Stand.missed => false,
    Stand.inside => act.isNotEmpty,
    _ => true,
  };

  /// 打开了，还不知道他进没进去。
  bool get pending => at == Stand.opened || at == Stand.tap;

  Map<String, dynamic> toJson() => {
    'start': start,
    'way': way.name,
    'at': at.name,
    if (at != Stand.wait) 'when': toSec(when),
    if (note.isNotEmpty) 'note': note,
    if (till != null) 'till': toSec(till!),
    if (act.isNotEmpty) 'act': act,
    if (onClip) 'on_clip': true,
    if (card.isNotEmpty) 'card': card,
    if (nth > 0) 'nth': nth,
  };

  static Seat? tryParse(String ev, Object? v) {
    if (v case {'start': final int start, 'way': final String way, 'at': final String at}) {
      final w = Way.values.asNameMap()[way], a = Stand.values.asNameMap()[at];
      if (w == null || a == null) return null;
      String text(String k) => v[k] is String ? v[k] as String : '';
      int? sec(String k) => v[k] is int ? v[k] as int : null;
      return Seat(ev, start)
        ..settle(a, fromSec(sec('when') ?? 0), by: w, why: text('note'))
        ..till = fromSecOrNull(sec('till'))
        ..act = text('act')
        ..onClip = v['on_clip'] == true
        ..card = text('card')
        ..nth = sec('nth') ?? 0;
    }
    return null;
  }
}

class JoinBook {
  final seats = <String, Seat>{};

  /// 这场会的账，没有就开一本。改期了、到点该重新问了，都在这里翻篇。
  Seat seat(String ev, DateTime start, {required DateTime show, required DateTime now}) {
    final s = seats[ev] ??= Seat(ev, toSec(start));
    if (s.start != toSec(start)) _moved(s, toSec(start), show, now);
    if (!now.isBefore(show) && s.again(show)) s.restart();
    return s;
  }

  static void _moved(Seat s, int start, DateTime show, DateTime now) {
    s.start = start;
    // 原来那一次的卡自己过点了，新的这一次不欠它什么，别算成错过。
    if (s.till != null && !now.isBefore(s.till!)) s.till = null;
    switch (s.at) {
      // 办过的先留着，到新的时间再看还作不作数（[Seat.again]）。
      case Stand.opened || Stand.tap || Stand.inside || Stand.replied || Stand.unsure || Stand.failed:
        return;
      // 说了不去的，挪到当天别的时间也不再提（docs/08 第 4 节）；挪到别的日子就再问一次。
      case Stand.no || Stand.refused when dayOf(show) == dayOf(s.when):
        return;
      default:
        s.restart();
    }
  }

  /// 开完很久的不留。
  void tidy(DateTime now) => seats.removeWhere((_, s) => fromSec(s.start).add(_kKeep).isBefore(now));

  static (int, int, int) dayOf(DateTime t) => (t.year, t.month, t.day);

  Map<String, dynamic> toJson() => {
    'v': _kVer,
    'seats': {for (final s in seats.values) s.ev: s.toJson()},
  };

  void load(Map<String, dynamic>? j) {
    if (j == null || j['v'] != _kVer) return;
    if (j['seats'] case final Map<String, dynamic> m) {
      for (final MapEntry(:key, :value) in m.entries) {
        final s = Seat.tryParse(key, value);
        if (s != null) seats[key] = s;
      }
    }
  }
}

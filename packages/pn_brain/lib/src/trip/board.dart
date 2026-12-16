/// 手机上看得见的三处：「今天」的卡、日程上那句话、「助理在跟进」。叫车、比价各有一份。
///
/// 每次都照现在的样子整个画一遍，和上次比，少了的收掉、变了的换掉。只动自己放过的：别的模块也在用这三处。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../kernel.dart';
import 'util.dart';

final class Board {
  Board(this.k, this.owner);
  final Kernel k;

  /// [AgendaPort.track] 用的名字：ride、price。
  final String owner;

  /// 现在挂着的。存在各自的文件里，重启后才知道该收哪些。
  Set<String> _cards = {};
  Map<String, String> _hints = {};

  /// 日程上的话这次启动后写过没有。头一遍不管盘上怎么记都重写：写的那一刻 App 没了，两边就对不上。
  bool _spoke = false;

  /// 上次放进「助理在跟进」的内容，一样就不再放。
  String _tracked = '[]';

  void read(Map<String, dynamic> m) {
    final ids = m['shown'];
    _cards = {if (ids is List) ...ids.whereType<String>()};
    _hints = {for (final e in (mapOf(m['hints']) ?? const {}).entries) e.key: strOf(e.value)};
  }

  Map<String, dynamic> json() => {
    'shown': [..._cards],
    'hints': _hints,
  };

  /// 忘掉挂着什么，不去收。停了以后、换一次启动时用。
  void forget() {
    _cards = {};
    _hints = {};
    _spoke = false;
    _tracked = '[]';
  }

  /// 返回挂着的东西变没变，变了要存盘。[hints] 为 null = 日程还没读出来，这时写上去、清掉都落不了地，先不动。
  bool paint({
    required Iterable<TodayCard> cards,
    required Map<String, String>? hints,
    required List<TrackItem> tracks,
    required Future<void> Function(String cardId, String key) onTap,
  }) {
    final ids = {for (final c in cards) c.id};
    final gone = _cards.where((id) => !ids.contains(id)).toList();
    var same = gone.isEmpty && ids.length == _cards.length;
    gone.forEach(k.today.del);
    for (final c in cards) {
      k.today.put(c, onAction: (key) => onTap(c.id, key));
    }
    if (hints != null && !_say(hints)) same = false;
    final track = jsonEncode([for (final t in tracks) t.toJson()]);
    if (track != _tracked) k.agenda.track(owner, tracks);
    _cards = ids;
    _tracked = track;
    return !same;
  }

  /// 返回和上次写的是不是一样。
  bool _say(Map<String, String> hints) {
    final said = _hints, all = !_spoke;
    said.keys.where((id) => !hints.containsKey(id)).forEach((id) => k.agenda.hint(id, null));
    hints.forEach((id, text) {
      if (all || said[id] != text) k.agenda.hint(id, text);
    });
    _hints = hints;
    _spoke = true;
    return jsonEncode(said) == jsonEncode(hints);
  }
}

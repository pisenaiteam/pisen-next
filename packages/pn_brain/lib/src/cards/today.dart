/// 「今天」页的卡：背夹上推过、办过的事，在手机上留一份。
///
/// 内容由各模块放进来，这里只管排先后、过了当天收起、重启后还在。
/// 卡上的按钮要主人在场才点得动：重启后先只显示内容，主人重新 [put] 一次按钮才回来，免得点了没反应。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import '../plan/first_read.dart';
import 'card_rec.dart';

/// 最多留几张，再多页面也翻不过来。丢最旧的。
const int _kMax = 50;

// 内容可能来自第三方（会议标题、模型写的纪要），截到页面放得下的长度。
const int _kTitleMax = 240;
const int _kLineMax = 600;
const int _kLinesMax = 12;

const String _kFile = 'today.json';

typedef _OnAction = Future<void> Function(String key);

final class TodayBoard implements TodayApi, TodayPort {
  TodayBoard(this.k);
  final Kernel k;

  @override
  final Cell<List<TodayCard>> cards = Cell(const []);

  @override
  Live<List<TrackItem>> get tracks => k.tracks;

  final _all = <String, TodayCard>{};
  final _on = <String, _OnAction>{};

  /// 用户划掉的：编号 → 当时的内容。主人原样再送来不显示，内容变了（司机到了）才重新出现。
  final _hidden = <String, String>{};

  /// 哪一天划掉的。换一天就不算了。
  int _hiddenDay = 0;

  /// 读完之前不许写：别的模块可能先放卡，一写就把早先存的全冲掉了。
  late final _disk = FirstRead(k.store, _kFile);

  /// 读完之前就该写的，读完补上。
  bool _unsaved = false;

  /// 读完之前就要撤的，读出来也不要了。
  final _gone = <String>{};

  /// 正在办的按钮，连点两下只办一次。
  final _busy = <String, Future<void>>{};

  /// 停掉以后不再定闹钟、不再写盘。
  bool _live = true;

  Timer? _midnight;
  StreamSubscription<bool>? _front;

  Future<void> start() async {
    _front = k.host.opener.foregroundChanges.listen((on) {
      if (on) _emit();
    });
    await _disk.start(_load);
  }

  void _load(Map<String, dynamic>? j) {
    if (j != null) {
      if (j['hidden_day'] case final int d) _hiddenDay = d;
      if (j['hidden'] case final Map<String, dynamic> m) {
        for (final e in m.entries) {
          if (e.value is String) _hidden.putIfAbsent(e.key, () => e.value as String);
        }
      }
      if (j['cards'] case final List<dynamic> l) {
        for (final v in l) {
          final c = _fromJson(v);
          // 读盘的工夫里主人可能已经放了新的。
          if (c != null && !_gone.contains(c.id)) _all.putIfAbsent(c.id, () => c);
        }
      }
      // 读完之前放进来的，那时还不知道划掉的是哪一版，这里补着比。
      _hidden.removeWhere((id, old) => _all[id] != null && _face(_all[id]!) != old);
    }
    _gone.clear();
    _emit();
    if (_unsaved) _save();
  }

  Future<void> stop() async {
    _live = false;
    _disk.stop();
    _midnight?.cancel();
    await _front?.cancel();
  }

  Future<void> wipe() async {
    _disk.blank();
    _unsaved = false;
    _all.clear();
    _on.clear();
    _hidden.clear();
    _midnight?.cancel();
    cards.value = const [];
  }

  /* ---------------- 主人 ---------------- */

  @override
  void put(TodayCard c, {Future<void> Function(String key)? onAction}) {
    final t = TodayCard(
      id: c.id,
      kind: c.kind,
      kicker: cut(c.kicker, _kTitleMax),
      title: cut(c.title, _kTitleMax),
      lines: [
        for (final l in c.lines.take(_kLinesMax))
          if (cut(l, _kLineMax).isNotEmpty) cut(l, _kLineMax),
      ],
      level: c.level,
      at: c.at,
      actions: onAction == null ? const [] : c.actions,
      route: c.route,
    );
    if (onAction == null) {
      _on.remove(c.id);
    } else {
      _on[c.id] = onAction;
    }
    if (_hidden[c.id] case final String old when old != _face(t)) _hidden.remove(c.id);
    final same = _all[c.id] != null && jsonEncode(_toJson(_all[c.id]!)) == jsonEncode(_toJson(t));
    _all[c.id] = t;
    if (same) return;
    _emit();
    _save();
  }

  @override
  void del(String id) {
    _on.remove(id);
    if (!_disk.done) _gone.add(id);
    if (_all.remove(id) == null && _disk.done) return;
    _emit();
    _save();
  }

  /* ---------------- 页面 ---------------- */

  @override
  Future<void> run(String cardId, String actionKey) {
    final f = _on[cardId];
    if (f == null || !(_all[cardId]?.actions.any((a) => a.key == actionKey) ?? false)) {
      return Future.error(const BrainError('这张卡已经过期了，看看最新的。', code: 'stale_card'));
    }
    final key = '$cardId $actionKey';
    // 花括号不能省：remove 返回的就是这个 Future 自己，交给 whenComplete 会变成自己等自己。
    return _busy[key] ??= _run(f, actionKey).whenComplete(() {
      _busy.remove(key);
    });
  }

  Future<void> _run(_OnAction f, String key) async {
    try {
      await f(key);
    } on BrainError {
      rethrow;
    } on Object {
      throw const BrainError('没办成。再试一次。', fix: Fix.retry, code: 'app');
    }
  }

  @override
  Future<void> dismiss(String cardId) async {
    final c = _all[cardId];
    if (c == null) return;
    _hidden[cardId] = _face(c);
    _hiddenDay = dayOf(k.now());
    _emit();
    _save();
  }

  /* ---------------- 内部 ---------------- */

  /// 要你处理的：有主按钮的，或者出了问题的。
  static bool _needsYou(TodayCard c) =>
      c.level == Level.warn || c.level == Level.bad || c.actions.any((a) => a.primary);

  void _emit() {
    final now = k.now();
    final today = dayOf(now);
    if (_hiddenDay < today) _hidden.clear();
    // 过了当天收起。时间往回跳时不动，按原来的日子留着。
    _all.removeWhere((id, c) {
      final old = dayOf(c.at) < today;
      if (old) _on.remove(id);
      return old;
    });
    final list = _all.values.toList()
      ..sort((a, b) {
        if (_needsYou(a) != _needsYou(b)) return _needsYou(a) ? -1 : 1;
        final n = b.at.compareTo(a.at);
        return n != 0 ? n : a.id.compareTo(b.id);
      });
    for (final c in list.skip(_kMax)) {
      _all.remove(c.id);
      _on.remove(c.id);
    }
    cards.value = [
      for (final c in list.take(_kMax))
        if (!_hidden.containsKey(c.id)) c,
    ];
    _midnight?.cancel();
    if (_all.isEmpty || !_live) return;
    _midnight = Timer(DateTime(now.year, now.month, now.day + 1).difference(now), _emit);
  }

  /// 看得见的内容，用来比「还是不是划掉的那一张」。按钮不算：重启后按钮会先没有、再回来。
  static String _face(TodayCard c) => jsonEncode([c.kicker, c.title, c.lines, c.level.name]);

  /// 没存住也不打断用户：这里只是一份给人看的副本，主人那边有底。
  void _save() {
    _unsaved = !_disk.done;
    if (_unsaved || !_live) return;
    final j = {
      'v': 1,
      'cards': [for (final c in _all.values) _toJson(c)],
      'hidden': _hidden,
      'hidden_day': _hiddenDay,
    };
    unawaited(k.store.putJson(_kFile, j).catchError((Object _) {}));
  }

  static Map<String, dynamic> _toJson(TodayCard c) => {
    'id': c.id,
    'kind': c.kind.name,
    'kicker': c.kicker,
    'title': c.title,
    'lines': c.lines,
    'level': c.level.name,
    'at': c.at.millisecondsSinceEpoch,
    if (c.route != null) 'route': c.route,
    // 只为比较「变没变」，读回来时不要。
    if (c.actions.isNotEmpty)
      'actions': [
        for (final a in c.actions) [a.key, a.label, a.primary],
      ],
  };

  static TodayCard? _fromJson(Object? v) {
    if (v case {
      'id': final String id,
      'kind': final String kind,
      'title': final String title,
      'at': final int at,
    }) {
      final kd = TodayKind.values.asNameMap()[kind];
      if (kd == null) return null;
      return TodayCard(
        id: id,
        kind: kd,
        kicker: v['kicker'] is String ? v['kicker'] as String : '',
        title: title,
        lines: v['lines'] is List ? (v['lines'] as List).whereType<String>().toList() : const [],
        level: Level.values.asNameMap()[v['level']] ?? Level.plain,
        at: DateTime.fromMillisecondsSinceEpoch(at),
        route: v['route'] is String ? v['route'] as String : null,
      );
    }
    return null;
  }
}

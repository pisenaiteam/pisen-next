/// 背夹上的设置。手机上改了马上生效、先存盘，连着就发，没连着等连上补；背夹上也能改。
///
/// 谁说了算（固件 pn_settings.c 照同一套）：发的时候带上「我以为你现在是第几版」。
/// 背夹没在那以后改过，全听手机的；改过的那几项留背夹的，再推回来，其余听手机的。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../live.dart';
import 'core.dart';

/// 数字项的范围，照固件 pn_settings.c。超出的固件整条拒收，所以发之前先收进来。
const Map<String, (int, int)> _kRange = {
  'bri': (0, 100),
  'vol': (0, 100),
  'call_vol': (0, 100),
  'night_from': (0, 1439),
  'night_to': (0, 1439),
  'off_home_s': (5, 600),
  'off_page_s': (5, 600),
  'join_before_min': (0, 60),
};

/// 现在只有中文。
const Set<String> _kLangs = {'zh'};

class SettingsSync {
  SettingsSync(this._core);
  final LinkCore _core;

  /// 界面和别的模块看到的：背夹上次的样子，盖上手机改了还没送到的。
  final Cell<ClipSettings> cell = Cell(const ClipSettings());

  Future<void> _tail = Future.value();

  /// 正在路上的那几项，和这期间背夹推来的改动。
  Map<String, dynamic>? _flying;
  final Map<String, dynamic> _meanwhile = {};
  int _meanwhileRev = -1;

  void refresh() {
    final b = _core.book;
    cell.value = _same(b.settings.toJson(), b.pending)
        ? b.settings
        : ClipSettings.fromJson({...b.settings.toJson(), ...b.pending});
  }

  static bool _same(Map<String, dynamic> base, Map<String, dynamic> over) =>
      over.entries.every((e) => base[e.key] == e.value);

  /// 只带变了的字段。没连着、半路断线都算成功：已经记下，连上再送。背夹不收才抛错。
  Future<void> set(ClipSettings patch) async {
    _core.book.needLoaded();
    if (!_core.book.bound) throw const BrainError('还没有背夹。先添加一台。', code: 'no_device');
    final p = _clamp(patch.toJson()..remove('rev'));
    if (p.isEmpty) return;
    final before = {..._core.book.pending};
    _core.book.pending.addAll(p);
    try {
      await _core.book.save();
    } on Object {
      _core.book.pending = before;
      throw const BrainError('手机没存下来，多半是空间满了。清一清再改。', fix: Fix.retry, code: 'store');
    }
    refresh();
    if (_core.ready.value) await _queue(_push);
  }

  Future<void> _queue(Future<void> Function() f) {
    final run = _tail.then((_) => f());
    _tail = run.then((_) {}, onError: (Object _) {});
    return run;
  }

  /// 连上以后：先把手机改的送过去，再看背夹那边变没变过。
  Future<void> sync(int clipRev) => _queue(() async {
    final b = _core.book;
    final stale = b.setRev != clipRev;
    await _push();
    if (!stale && b.settings.toJson().isNotEmpty) return;
    final r = await _core.call(const SettingsGetReq());
    b.settings = ClipSettings.fromJson(_trust(r.set.toJson()));
    b.setRev = r.set.rev ?? clipRev;
    refresh();
    await b.saveSoft();
  });

  Future<void> _push() async {
    final b = _core.book;
    if (b.pending.isEmpty) return;
    final sent = _flying = {...b.pending};
    _meanwhile.clear();
    _meanwhileRev = -1;
    try {
      final r = await _core.call(SettingsSetReq(set: ClipSettings.fromJson({...sent, 'rev': ?b.setRev})));
      final ours = {...sent};
      // 背夹也改过的那几项，它留了自己的并且已经推回来了：应答比推送晚到时不能再盖回去
      if (_meanwhileRev >= r.rev) ours.removeWhere((k, _) => _meanwhile.containsKey(k));
      b.settings = ClipSettings.fromJson({...b.settings.toJson(), ...ours, 'rev': r.rev});
      b.setRev = r.rev;
      _settle(sent);
    } on BrainError catch (e) {
      // 说不准送到没有：留着，下次连上再送一遍，同样的值送两遍没有坏处
      if (e.maybeDone || identical(e, BrainError.noClip)) return;
      _settle(sent);
      rethrow;
    } finally {
      _flying = null;
      refresh();
      await b.saveSoft();
    }
  }

  /// 这几项有结果了。送的时候又改过的不算，那是新的一次。
  void _settle(Map<String, dynamic> sent) =>
      _core.book.pending.removeWhere((k, v) => sent.containsKey(k) && sent[k] == v);

  /// 在背夹上改了。
  Future<void> changed(PushSettingsChg p) async {
    final s = p.set;
    if (s == null) return;
    final b = _core.book;
    final j = _trust(s.toJson());
    final rev = s.rev;
    j.remove('rev');
    if (_flying != null) {
      _meanwhile.addAll(j);
      if (rev != null) _meanwhileRev = rev;
    }
    b.settings = ClipSettings.fromJson({...b.settings.toJson(), ...j, 'rev': ?rev});
    if (rev != null) b.setRev = rev;
    // 手机上改了还没送出去的，比背夹上刚改的旧；正在路上的由背夹自己裁决
    b.pending.removeWhere((k, _) => j.containsKey(k) && !(_flying?.containsKey(k) ?? false));
    refresh();
    await b.save();
  }

  static Map<String, dynamic> _clamp(Map<String, dynamic> j) => {
    for (final MapEntry(:key, :value) in j.entries)
      if (_kRange[key] case (final lo, final hi) when value is int)
        key: value.clamp(lo, hi)
      else if (key != 'lang' || _kLangs.contains(value))
        key: value,
  };

  /// 背夹给的，范围不对的那一项不要。
  static Map<String, dynamic> _trust(Map<String, dynamic> j) => {
    for (final MapEntry(:key, :value) in j.entries)
      if (_kRange[key] case (final lo, final hi)?)
        if (value is int && value >= lo && value <= hi) key: value else ...const {}
      else if (key != 'lang' || _kLangs.contains(value))
        key: value,
  };
}

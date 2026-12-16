/// 偏好、搜地点、导出全部数据、清空手机。
///
/// 别的模块直接读 [Kernel.prefs]，所以它要第一个启动、读完再启动别的。
library;

import 'dart:async';

import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../badge/badge.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import '../todo/kept.dart';
import '../trip/cities.dart' show citiesIn;
import '../trip/places.dart' show placeOk;
import '../trip/util.dart' show Serial, dot;
import 'model.dart';
import 'names.dart';
import 'pack.dart';

/// 搜地点：最多搜多长的字、给几条挑、地图自己的编号最长多少（高德的是 10 位）。
const int _kAskBytes = 240;
const int _kFoundMax = 10;
const int _kIdMax = 64;

/// 拦过一次、用户再点一次就放行的事，多久之内算「再点一次」。
const Duration _kAgain = Duration(minutes: 10);

/// 一个模块清自己的，最多等多久。卡住的不能让其余的都清不成。待样机定。
const Duration _kWipeMax = Duration(seconds: 20);

const BrainError _noRoom = BrainError('手机存不下这个文件，清出一些空间再导出。', fix: Fix.retry, code: 'io');

class PrefsModule extends BrainModule implements PrefsApi {
  PrefsModule(super.k);

  late Kept<Prefs> _db = _open();
  StreamSubscription<bool>? _front;

  /// 拦过哪几样，什么时候。
  final _warned = <String, DateTime>{};

  /// 打包和清空一件一件来，不然刚清完又冒出一个装着全部数据的包。
  final _turns = Serial();
  Future<String>? _packing;
  Future<void>? _erasing;

  Kept<Prefs> _open({bool blank = false}) {
    final db = Kept(k.store, 'prefs.json', const Prefs(), read: prefsFrom, show: prefsJson, blank: blank);
    return db
      ..onChange = (() => k.prefs.value = db.value)
      ..onBroken = () => tellBroken(k, 'prefs', '偏好打不开了', '都回到了最初的样子，常用地点、常用词要重新填一次。');
  }

  @override
  Live<Prefs> get value => k.prefs;

  @override
  Future<void> start() async {
    _front = k.host.opener.foregroundChanges.listen((on) {
      if (on) _read();
    });
    await _read();
  }

  /// 读不出来（手机重启后还没解锁过）就先用默认的，等用户打开 App 再读。
  Future<void> _read() => _db.load().onError<BrainError>((_, _) {});

  @override
  Future<void> stop() async => _front?.cancel();

  @override
  Future<void> wipe() async {
    await _db.close();
    _db = _open(blank: true);
    _warned.clear();
    k.prefs.value = const Prefs();
  }

  @override
  Future<void> save(Prefs p) async {
    final next = checkPrefs(p);
    // 没变的不存：听的人每次都要重拉日历、重算路程。
    await _db.write((old) => '${prefsJson(old)}' == '${prefsJson(next)}' ? null : next);
  }

  @override
  Future<List<Place>> searchPlace(String words) async {
    final q = cut(words, _kAskBytes);
    if (q.isEmpty) return const [];
    final map = k.hub.map;
    if (map == null) {
      throw const BrainError('搜地点要先接上地图。去「连接与授权」填高德的 key。', fix: Fix.configure, arg: 'amap', code: 'no_map');
    }
    // 写了城市名的就在那个城市找，没写的先在常住城市找；没找到再放开到全国。
    final city = citiesIn(q).firstOrNull ?? k.prefs.value.homeCity;
    var found = await k.svc(kTracePlace, () => map.search(q, city: city));
    if (found.isEmpty && city.isNotEmpty) {
      found = await map.search(q).onError<ServiceException>((_, _) => const []);
    }
    return [
      for (final p in found.where(placeOk).take(_kFoundMax))
        Place(
          cut(p.name, 96),
          p.lat,
          p.lng,
          address: cut(p.address, 240),
          city: cut(p.city, 48),
          id: (p.id?.length ?? 0) > _kIdMax ? null : p.id,
          crs: p.crs,
        ),
    ];
  }

  /// 点了两下，算一次。下面的清空也一样。
  @override
  Future<String> exportAll() => _packing ??= _turns.run(_export).whenComplete(() => _packing = null);

  Future<String> _export() async {
    final t0 = k.now(), r = await packAll(k);
    final String path;
    try {
      path = await k.store.export('PISEN Next 全部数据 ${t0.year}-${_two(t0.month)}-${_two(t0.day)}.zip', r.data);
    } on Object {
      throw _noRoom;
    }
    k.trace(kTraceExport, a: k.now().difference(t0).inMilliseconds, b: r.files, c: r.data.length ~/ 1024);
    return path;
  }

  static String _two(int v) => '$v'.padLeft(2, '0');

  /* ---------------- 清空 ---------------- */

  @override
  Future<void> eraseAll() => _erasing ??= _turns.run(_erase).whenComplete(() => _erasing = null);

  Future<void> _erase() async {
    _checkClip();
    try {
      await k.modules.whereType<BadgeModule>().firstOrNull?.closePage();
    } on BrainError catch (e) {
      _warn('page_open', '名片网页没关掉，对方还打得开。${dot(e.text)}现在就要清的话，再点一次清空；以后登录同一个账号，还能把它关掉。');
    }

    BrainError? bad;
    // 后启动的先清：日志、账号、偏好这些别人都要用的，留到最后。
    for (final m in [...k.modules.reversed]) {
      try {
        await m.wipe().timeout(_kWipeMax);
      } on BrainError catch (e) {
        bad ??= e;
      } on Object {
        bad ??= const BrainError('有的内容没清掉。关掉 App 重新打开，再清空一次。', fix: Fix.retry, code: 'left');
      }
    }
    k.banner.value = null;
    k.tracks.value = const [];
    try {
      await k.store.wipe();
    } on Object {
      bad ??= const BrainError('有的文件没删掉。关掉 App 重新打开，再清空一次。', fix: Fix.retry, code: 'left');
    }
    if (bad != null) throw bad;
  }

  /// 背夹要先解绑：钥匙一清，再也没有谁能让它解绑了。
  void _checkClip() {
    switch (k.modules.whereType<ClipApi>().firstOrNull?.view.value.phase) {
      case ClipPhase.none:
        break;
      case null when k.clip.state == null:
        break;
      case ClipPhase.unbinding:
        _warn('unbinding', '背夹还没收到解绑。把它拿到手机旁边连上一次，解绑完再清空。背夹找不到了的，再点一次清空就行。');
      // 没有云端时谁那里都没登记，不用说。
      case ClipPhase.wasReset when k.cloud.on:
        _warn('was_reset', '背夹恢复了出厂，可还登记在你名下，别人添加不了它。先到「设备」里回答是不是你本人操作的，再清空。不管它了的话，再点一次清空就行。');
      case ClipPhase.wasReset:
        break;
      case ClipPhase.btOff:
        throw const BrainError('手机蓝牙没开，背夹解绑不了。打开蓝牙，到「设备」里解绑完，再清空手机上的数据。', fix: Fix.open, code: 'bt_off');
      case ClipPhase.btDenied:
        throw const BrainError(
          '没有蓝牙权限，背夹解绑不了。在手机设置里允许以后，到「设备」里解绑完，再清空手机上的数据。',
          fix: Fix.permission,
          arg: 'bluetooth',
          code: 'bt_denied',
        );
      case _:
        throw const BrainError('背夹还绑着。先在「设备」里解绑，再清空手机上的数据。', code: 'bound');
    }
  }

  /// 第一次拦下来说清楚，用户看过还要办就放行。
  void _warn(String code, String text) {
    final at = _warned[code], now = k.now();
    _warned[code] = now;
    if (at == null || now.difference(at).abs() > _kAgain) throw BrainError(text, code: code);
  }
}

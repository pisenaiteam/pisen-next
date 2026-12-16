/// 演示的偏好、地点、导出和清空。
library;

import 'dart:convert';

import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../live.dart';
import '../plan/book.dart' show eventJson;
import '../prefs/model.dart' show checkPrefs, prefsJson;
import 'world.dart';

/// 清空时拦过一次、说清楚了的，多久之内再点一次就放行。和真的一样（prefs/prefs.dart）。
const Duration _kAgain = Duration(minutes: 10);

/// 朗读用的声音，百炼的「龙小淳」。
const String kDemoVoice = 'longxiaochun_v3';

/// 吃饭的地方，叫车的目的地。
const Place kDinnerPlace = Place('鹿港小镇', 22.5362, 113.9431, address: '南山区 · 示例广场 2 层', city: '深圳');
const Place kOffice = Place('公司', 22.5405, 113.9540, address: '南山区 · 示例科技园 3 栋', city: '深圳');
const Place _kHome = Place('家', 22.5518, 113.8986, address: '宝安区 · 示例花园', city: '深圳');

const List<Place> _kPlaces = [
  kOffice,
  _kHome,
  kDinnerPlace,
  Place('深圳北站', 22.6096, 114.0290, address: '龙华区致远中路', city: '深圳'),
  Place('宝安国际机场', 22.6393, 113.8107, address: '宝安区宝安大道', city: '深圳'),
  Place('深圳会展中心', 22.5333, 114.0550, address: '福田区福华三路', city: '深圳'),
  Place('上海虹桥站', 31.1945, 121.3200, address: '闵行区申贵路', city: '上海'),
  Place('虹桥国际机场', 31.1979, 121.3363, address: '长宁区虹桥路', city: '上海'),
];

final class DemoPrefs implements PrefsApi {
  DemoPrefs(this.w) : value = Cell(w.seeded ? _seed : const Prefs());

  final DemoWorld w;

  static const Prefs _seed = Prefs(
    homeCity: '深圳',
    office: kOffice,
    home: _kHome,
    todoWriter: TodoWriter.dingtalk,
    hotwords: ['PISEN', '星河智能', '物料清单', '磨砂铝', 'CNC'],
    voice: kDemoVoice,
  );

  @override
  final Cell<Prefs> value;

  @override
  Future<void> save(Prefs p) async {
    // 收不下的当场说清楚，不悄悄丢掉。规矩和真的用同一份。
    value.value = checkPrefs(p);
    w.connect.publish();
    w.agenda.publish();
    w.today.publish();
    w.todos.publish();
    w.records.recheck();
  }

  @override
  Future<List<Place>> searchPlace(String words) async {
    final q = words.trim();
    if (q.isEmpty) return const [];
    w.needNet();
    if (!w.connect.ok(ServiceId.amap) && !w.connect.ok(ServiceId.didi)) {
      throw const BrainError('搜地点要先接上地图。去「连接与授权」填高德的 key。', fix: Fix.configure, arg: 'amap', code: 'no_map');
    }
    await w.pause(kOverNet);
    return [
      for (final p in _kPlaces)
        if (p.name.contains(q) || p.address.contains(q) || p.city.contains(q)) p,
    ];
  }

  @override
  Future<String> exportAll() async {
    await w.pause(kSlow);
    return w.write(
      'PISEN 演示数据',
      'json',
      const JsonEncoder.withIndent('  ').convert({
        'schema': 'pisen-next.export/1',
        'demo': true,
        // 三句话、待办、对话回答是大模型写的，导出去要标（docs/08 第 13 节）。
        'ai': kAiMark,
        'todos': [for (final t in w.todos.items.value) t.todo.toJson()],
        'todos_deleted': [for (final t in w.todos.deleted.value) t.todo.toJson()],
        'events': [for (final e in w.agenda.events.value) eventJson(e.raw)],
        'records': [for (final r in w.records.rows.value) w.records.exportJson(r.id)],
        'talk': [
          for (final t in w.talk.entries.value)
            {'at': t.at.toIso8601String(), 'heard': t.heard, 'head': t.head, 'body': t.body},
        ],
        'calls': w.calls.exportJson(),
        'badge': w.badge.exportJson(),
        'prefs': prefsJson(value.value),
      }),
    );
  }

  Future<void>? _erasing;

  /// 点了两下算一次，和真的一样。
  @override
  Future<void> eraseAll() => _erasing ??= _erase().whenComplete(() => _erasing = null);

  Future<void> _erase() async {
    _checkClip();
    await w.pause(kSlow);
    w.dropWaits();
    if (w.clip.bound) w.clip.forget();
    value.value = const Prefs();
    w.account.wipe();
    w.connect.wipe();
    w.records.wipe();
    w.todos.wipe();
    w.talk.wipe();
    w.badge.wipe();
    w.calls.wipe();
    w.diag.wipe();
    w.today.wipe();
    w.agenda.wipe();
    // 横幅上可能还写着一场会的名字。
    w.banner.value = null;
  }

  /// 背夹要先解绑。说的是眼下该做的那一步，和真的一样（prefs/prefs.dart）。
  void _checkClip() {
    switch (w.clip.phase) {
      case ClipPhase.none:
        break;
      case ClipPhase.unbinding:
        _warn('unbinding', '背夹还没收到解绑。把它拿到手机旁边连上一次，解绑完再清空。背夹找不到了的，再点一次清空就行。');
      case ClipPhase.wasReset when w.account.view.value.signedIn:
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

  final _warned = <String>{};

  /// 第一次拦下来说清楚，看过还要办就放行。
  void _warn(String code, String text) {
    if (!_warned.add(code)) return;
    w.after(_kAgain, () => _warned.remove(code));
    throw BrainError(text, code: code);
  }
}

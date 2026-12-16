/// 演示的「连接与授权」：每个服务一行，能填、能测、能断开、能一次导入。
///
/// 每一行写什么、粘贴的内容怎么收拾、配置文件怎么读、没测过时补哪一句，都直接用真模块的
/// （connect/ 里的 catalog、paste、import、advice）。状态怎么说、测试试哪几步，照服务包写
/// （pn_services 的 hub.dart、checks.dart）。
///
/// 填进来的 key 当场只剩后 4 位，用来显示，原文不存，哪怕用户填了真的。
library;

import 'dart:typed_data';

import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../connect/advice.dart' show explain, kTestAgain, sentence;
import '../connect/catalog.dart';
import '../connect/import.dart';
import '../connect/paste.dart' show kMask, last4, tidyAll, whoseUrl;
import '../connect/remind.dart' show editPage;
import '../live.dart';
import 'agenda.dart';
import 'prefs.dart';
import 'scene.dart';
import 'world.dart';

/// 途牛每天只有 50 次（调研 02 第 5.2 节），界面上要写出来。
const int _kTuniuPerDay = 50;

/// 测试时每一步隔多久，待样机定。
const int _kTestStepMs = 500;

/// 打开浏览器授权再回来。真的要看用户点多快，演示里只停一下。
const int _kAuthMs = 1200;

/// 朗读能选的声音，从百炼那张表里挑了几个。
const List<TtsVoice> _kVoices = [
  TtsVoice(kDemoVoice, '龙小淳', desc: '知性积极女'),
  TtsVoice('longanwen_v3', '龙安温', desc: '优雅知性女'),
  TtsVoice('longanyun_v3', '龙安昀', desc: '居家暖男'),
  TtsVoice('longanlang_v3', '龙安朗', desc: '清爽利落男'),
];

/// 钉钉账号叫什么。
const String _kWho = '林先生';

/// 「测试」的一步：试什么，通了回什么，是不是要上一步通了才去试。
typedef _Step = (String name, String said, bool follows);

List<_Step> _stepsOf(ServiceId id, Map<String, String> set) {
  final vendor = vendorOf(set['preset']) ?? ChatVendor.bailian;
  return switch (id) {
    ServiceId.bailian || ServiceId.llm => [
      ('对话', '能回话，用的是 ${set['model'] ?? {vendor.fast, vendor.smart}.join('、')}', false),
      ('听懂要办的事', '能照着去办', true),
      if (id == ServiceId.bailian) ('听写', '听出来是「今天天气很好」', false),
    ],
    ServiceId.dingtalk => const [
      ('日历', '能用', false),
      ('今天的日程', '读到了', true),
      ('待办', '能用', false),
      ('会议', '能用', false),
      ('听记', '能用', false),
      ('通讯录', '能用', false),
      ('谁的账号', _kWho, true),
    ],
    ServiceId.amap => const [('查一个固定地址', '位置对得上', false)],
    ServiceId.didi => const [('看开放了哪些能力', '能估价，也能直接叫车', false), ('查一个固定地点', '查到了', true)],
    ServiceId.tuniu => const [('看开放了哪些能力', '能查机票；没有真的去查，省一次额度', false)],
    ServiceId.relay => const [('问中转服务在不在', '飞猪能查，同程能查', false)],
    ServiceId.cloud => const [('问云端在不在', '登录有效', false)],
  };
}

/// 接上的一家。
final class _Svc {
  _Svc(this.set, {this.lastOk, this.used = 0, this.bad});

  /// 填了什么，密钥已经只剩后 4 位。网页授权的是空的。
  final Map<String, String> set;
  final int used;

  /// 上次通是什么时候；null = 填好了，还没试过。
  DateTime? lastOk;

  /// 出了什么毛病；null = 好好的。
  (ServicePhase, String)? bad;

  /// 有几个测试正在跑。
  int testing = 0;
}

final class DemoConnect implements ConnectApi {
  DemoConnect(this.w) {
    if (w.seeded) _seed();
    publish();
  }

  void _seed() {
    final expired = w.scene == DemoScene.authExpired;
    final ding = dingAge(w.scene);
    // 没网的场景里，都是断网以前的事。
    final lost = w.online ? Duration.zero : ding;
    DateTime ago(int min) => w.now().subtract(lost + Duration(minutes: min));
    _on.addAll({
      ServiceId.bailian: _Svc(const {'api_key': '${kMask}9f2c'}, lastOk: ago(4), used: 23),
      ServiceId.dingtalk: _Svc(
        const {},
        lastOk: w.now().subtract(ding),
        used: 41,
        bad: expired ? (ServicePhase.needAuth, '钉钉授权过期了，点一下重新连接') : null,
      ),
      ServiceId.amap: _Svc(const {'key': '${kMask}a71e'}, lastOk: ago(26), used: 14),
      ServiceId.didi: _Svc(
        const {'key': '${kMask}03bd', 'allow_order': 'true'},
        lastOk: ago(26),
        used: 6,
        bad: expired ? (ServicePhase.problem, '滴滴的 Key 不对或已失效') : null,
      ),
      ServiceId.tuniu: _Svc(
        const {},
        lastOk: ago(38),
        used: expired ? _kTuniuPerDay : 3,
        bad: expired ? (ServicePhase.problem, '途牛今天的查询次数用完了') : null,
      ),
      ServiceId.relay: _Svc(
        const {'base_url': 'https://relay.pisen.example/${kMask}7d2e', 'fliggy_key': '${kMask}51d0'},
        lastOk: ago(38),
        used: 3,
      ),
    });
    if (_on[ServiceId.dingtalk]!.bad case (_, final why)?) {
      w.banner.value = _expired = AppBanner(
        '${serviceName(ServiceId.dingtalk)}暂时用不了',
        '${sentence(why)}${kServices[ServiceId.dingtalk]!.down}',
        level: Level.warn,
        route: editPage(ServiceId.dingtalk),
      );
    }
  }

  /// 授权过期那条横幅。真的过几秒自己收；演示里让它留着，接好了才收，截图才抓得住。
  AppBanner? _expired;

  final DemoWorld w;

  /// 没接上的不在里面。
  final _on = <ServiceId, _Svc>{};

  /// 看着不像、已经问过一次的。只留指纹，不留 key。
  final _doubted = <int>{};

  @override
  final Cell<List<ServiceView>> services = Cell(const []);

  /// 这个服务现在能不能用。
  bool ok(ServiceId id) {
    final s = _on[id];
    return w.online && s != null && s.bad == null;
  }

  /// 填过，不管现在好不好用。
  bool filled(ServiceId id) => _on.containsKey(id);

  /// 现在查得到；没网时，之前查到过的也算。
  bool had(ServiceId id) => w.online ? ok(id) : filled(id);

  bool get canOrder => ok(ServiceId.didi) && _shown(ServiceId.didi)['allow_order'] == 'true';

  Map<String, String> _shown(ServiceId id) => _on[id]?.set ?? const {};

  /// 每一行现在填着什么，密钥只有后 4 位。真模块的几个函数要整份拿去比：同一把 Key 贴到两行要认得出来。
  Map<ServiceId, Map<String, String>> get _all => {for (final id in serviceFields.keys) id: _shown(id)};

  /* ---------------- 每一行 ---------------- */

  /// 账号名，或者 key 的后 4 位。对话模型选了百炼又没填自己的，借的就是百炼那一把。
  String? _tailOf(ServiceId id) {
    if (id == ServiceId.dingtalk) return _kWho;
    final set = _shown(id);
    final key = set['api_key'] ?? set['key'] ?? set['fliggy_key'] ?? set['tongcheng_key'];
    if (key == null) return set['preset'] == ChatVendor.bailian.name ? _tailOf(ServiceId.bailian) : null;
    return key.length > kMask.length ? key.substring(kMask.length) : null;
  }

  ServiceState _cloud() {
    final a = w.account.view.value;
    if (a.mode == AccountMode.local) return const ServiceState(ServicePhase.off, text: '没接云端');
    if (!a.signedIn) return const ServiceState(ServicePhase.needAuth, text: '还没登录，登录后才能用');
    final bad = a.level == Level.warn;
    return ServiceState(bad ? ServicePhase.problem : ServicePhase.ok, text: bad ? a.text : '可用', tail: a.who);
  }

  ServiceState _stateOf(ServiceId id) {
    if (id == ServiceId.cloud) return _cloud();
    final s = _on[id];
    if (s == null) {
      final spare = id == ServiceId.llm && filled(ServiceId.bailian);
      return ServiceState(ServicePhase.off, text: spare ? '没单独设置，用百炼的' : '没配置');
    }
    final (phase, text) = s.testing > 0
        ? (ServicePhase.testing, '正在测试…')
        : s.bad ?? (ServicePhase.ok, s.lastOk == null ? '填好了，还没测试过' : '可用');
    return ServiceState(
      phase,
      text: text,
      tail: _tailOf(id),
      lastOk: s.lastOk,
      usedToday: s.used,
      limitToday: id == ServiceId.tuniu ? _kTuniuPerDay : null,
    );
  }

  ServiceView _view(ServiceId id) {
    final info = kServices[id]!, state = _stateOf(id), set = _shown(id);
    final down = state.phase == ServicePhase.problem || state.phase == ServicePhase.needAuth;
    return ServiceView(
      id: id,
      name: info.name,
      gives: info.gives,
      without: down && info.down.isNotEmpty ? info.down : info.without,
      must: info.must,
      oauth: info.oauth,
      console: consoleOf(id, set),
      state: state,
      fields: fieldsOf(
        id,
        set,
        voices: filled(ServiceId.bailian) ? _kVoices : const [],
        voice: w.prefs.value.value.voice,
      ),
    );
  }

  /// 账号、偏好或者哪一家变了，重新给一遍。
  void publish() => services.value = [for (final id in ServiceId.values) _view(id)];

  /// 有一家接上、断开或者修好了，用得上它的都要重新看一遍。
  void _changed() {
    publish();
    w.agenda.publish();
    w.todos.publish();
    w.calls.publish();
    // 接好了收，断开不用了也收。
    if (_on[ServiceId.dingtalk]?.bad == null && identical(w.banner.value, _expired)) w.banner.value = null;
    ok(ServiceId.bailian) ? w.records.resume() : w.records.hold();
  }

  void wipe() {
    _on.clear();
    _doubted.clear();
    publish();
  }

  /* ---------------- 填、授权、断开 ---------------- */

  static void _notCloud(ServiceId id) {
    if (id == ServiceId.cloud) throw const BrainError('云端在「账号」里登录和退出，不在这里设置。', code: 'not_here');
  }

  @override
  Future<void> save(ServiceId id, Map<String, String> values) async {
    _notCloud(id);
    final (values: given, :slips) = tidyAll(id, values, set: _all);
    for (final s in slips) {
      if (s.sure) throw BrainError(s.text, code: 'field:${s.field}');
      // 只是看着不像的拦一次；原样再点一次，就是说没贴错。
      if (_doubted.add(Object.hash(id, s.field, given[s.field]))) {
        throw BrainError('${s.text}确定没贴错，就再点一次「保存」。', code: 'field:${s.field}');
      }
    }
    final voice = values[kVoiceField] ?? '';
    if (given.isEmpty && voice.isEmpty && !filled(id)) {
      final f = fieldsOf(id, const {}).first;
      throw BrainError(
        '还什么都没填。${kServices[id]!.oauth ? '点「连接」最省事；要自己填，' : ''}先填「${f.label}」，再点「保存」。',
        code: 'field:${f.key}',
      );
    }
    if (given.isNotEmpty) _fill(id, given);
    if (voice.isNotEmpty) await w.prefs.save(w.prefs.value.value.copyWith(voice: voice));
    if (given.keys.any((k) => serviceFields[id]![k]!)) w.say('这是演示', '填的 Key 没有存下来，也没有真的去连。');
  }

  /// [given] 已经收拾过。少填了、地址不对就抛出来，什么都不改。
  void _fill(ServiceId id, Map<String, String> given) {
    final was = _on[id];
    for (final MapEntry(:key, :value) in given.entries) {
      if (key.endsWith('url')) _checkUrl(id, key, value);
    }
    // 对话模型换了一家，原来的地址、模型、Key 都不是这一家的。
    final other = id == ServiceId.llm && given['preset'] != null && given['preset'] != was?.set['preset'];
    final set = {
      if (!other) ...?was?.set,
      for (final MapEntry(:key, :value) in given.entries)
        key: serviceFields[id]![key]! ? _mask(value) : value,
    };
    for (final f in fieldsOf(id, set)) {
      if (f.required && !set.containsKey(f.key)) {
        throw BrainError('还差「${f.label}」没填。', code: 'field:${f.key}');
      }
    }
    // 只动了「允许直接叫车」，Key 还是那把，测过的还算数。
    final same = was != null && given.keys.every((k) => k == 'allow_order');
    _on[id] = same
        ? _Svc(set, lastOk: was.lastOk, used: was.used, bad: was.bad)
        : _Svc(set, used: was?.used ?? 0);
    _changed();
  }

  /// 服务包存之前还要看一遍地址，说法照它的（provision.dart）。
  static void _checkUrl(ServiceId id, String key, String v) {
    BrainError bad(String text) => BrainError(text, code: 'field:$key');
    final u = Uri.tryParse(v);
    if (id == ServiceId.dingtalk) {
      if (u == null || !u.isScheme('https') || whoseUrl(v) != id) throw bad('这不是钉钉给的地址，去钉钉重新复制一次。');
      if ((u.queryParameters['key'] ?? '').isEmpty) throw bad('地址没复制完整，要带上问号后面那一段。');
    } else if (u == null || !u.isScheme('https') || u.host.isEmpty) {
      throw bad('地址要以 https:// 开头，再看一下有没有复制错。');
    }
  }

  /// 只留后 4 位；本身是地址的，看得到是哪台机器。和服务包给界面的一个样子。
  static String _mask(String v) {
    final u = Uri.tryParse(v);
    if (u == null || !u.isScheme('https') || u.host.isEmpty) return '$kMask${last4(v) ?? ''}';
    final rest = u.hasQuery ? '${u.path}?${u.query}' : u.path;
    return rest.length > 1 ? '${u.origin}/$kMask${last4(rest) ?? ''}' : u.origin;
  }

  @override
  Future<void> authorize(ServiceId id) async {
    if (!kServices[id]!.oauth) throw BrainError('${serviceName(id)}没有一键连接，要自己填 Key。', code: 'no_oauth');
    w.needNet();
    w.say('这是演示', '真的用起来，这里会打开浏览器让你授权。');
    await w.pause(ms(_kAuthMs));
    // 最后一次怎么连的就用哪种，原来填的不要了。
    _on[id] = _Svc(const {}, lastOk: w.now(), used: _on[id]?.used ?? 0);
    _changed();
  }

  @override
  Future<void> remove(ServiceId id) async {
    _notCloud(id);
    _on.remove(id);
    _changed();
  }

  /* ---------------- 测试 ---------------- */

  /// 现在去测会卡在什么上；null = 都通。
  String? _stuckOn(ServiceId id) {
    final s = _on[id], now = _stateOf(id);
    return switch (now.phase) {
      ServicePhase.off when id == ServiceId.cloud => '还没填，先填上再测：到「账号」里登录云端',
      ServicePhase.off => '还没填，先填上再测',
      _ when !w.online => '手机连不上网',
      _ when s != null => s.bad?.$2,
      ServicePhase.ok => null,
      _ => now.text,
    };
  }

  @override
  Stream<TestStep> test(ServiceId id) => w.flow((f) {
    final s = _on[id], why = _stuckOn(id);
    final steps = s == null && id != ServiceId.cloud
        ? const [('看填了没有', '', false)]
        : [
            for (final x in _stepsOf(id, _shown(id)))
              if (why == null || !x.$3) x,
          ];
    if (s != null) {
      s.testing++;
      f.onStop = () {
        s.testing--;
        publish();
      };
      publish();
    }
    for (final (i, (name, said, _)) in steps.indexed) {
      f.then(ms(_kTestStepMs), () {
        final step = why == null
            ? TestStep(name, true, detail: said, ms: 180 + 70 * i)
            : TestStep(name, false, detail: explain(id, why, or: kTestAgain).text, ms: 240);
        if (i < steps.length - 1) return f.add(step);
        if (why == null) {
          s?.lastOk = w.now();
        } else {
          // 平时断网不算毛病，测过没通才算，和服务包一样。
          s?.bad ??= (ServicePhase.problem, why);
        }
        f.end(step);
      });
    }
  });

  /* ---------------- 一次导入 ---------------- */

  ImportPlan _plan(Uint8List json) => readPlan(json, _all);

  @override
  Future<ImportResult> previewImport(Uint8List json) async {
    final p = _plan(json);
    return ImportResult(planLines(p, _all), p.skipped, p.problems);
  }

  @override
  Future<ImportResult> importFile(Uint8List json) async {
    final p = _plan(json), applied = <String>{}, problems = p.problems;
    Future<void> put(String name, Future<void> Function() f) async {
      try {
        await f();
        applied.add(name);
      } on BrainError catch (e) {
        problems.add('$name：${e.text}');
      }
    }

    for (final MapEntry(key: id, value: given) in p.services.entries) {
      // 文件里可以不写是哪一家，照着地址猜。
      final url = given['base_url'];
      if (id == ServiceId.llm && url != null) given['preset'] ??= ChatVendor.guess(url).name;
      // 钉钉五个地址一个一个存，抄错一个不连累别的。
      final parts = id == ServiceId.dingtalk
          ? [
              for (final e in given.entries) {e.key: e.value},
            ]
          : [given];
      for (final part in parts) {
        await put(kServices[id]!.name, () async => _fill(id, part));
      }
    }
    if (p.badge.isNotEmpty) await put('名片', () => _badge(p.badge));
    if (p.places.isNotEmpty) await put('常用地点', () => _places(p.places));
    if (applied.isNotEmpty) {
      w.say('导入好了', '这是演示，Key 没有真的存。原来那个文件里有你的 Key，用完把它删掉。', level: Level.ok);
    }
    return ImportResult(applied.toList(), p.skipped, problems);
  }

  Future<void> _badge(Map<String, String> v) {
    final b = w.badge.mine.value;
    return w.badge.save(
      MyBadge(
        name: v['name'] ?? b.name,
        org: v['org'] ?? b.org,
        title: v['title'] ?? b.title,
        phone: v['phone'] ?? b.phone,
        email: v['email'] ?? b.email,
        note: b.note,
        showPhone: b.showPhone,
        showEmail: b.showEmail,
        until: b.until,
        on: b.on,
      ),
    );
  }

  /// 文件里只有地址，没有坐标，照着字搜。演示只认得几个地方，搜不到就照实说。
  Future<void> _places(Map<String, String> v) async {
    final now = w.prefs.value.value, city = v['home_city'];
    if (city != null) await w.prefs.save(now.copyWith(homeCity: city));
    for (final MapEntry(:key, value: label) in kPlaceFields.entries) {
      final words = key == 'home_city' ? null : v[key];
      if (words == null) continue;
      final at = (await w.prefs.searchPlace(words)).firstOrNull;
      if (at == null) throw BrainError('「$label」的地址没找到，到「常用地点」里选一下。', code: 'no_place');
      final p = w.prefs.value.value;
      await w.prefs.save(key == 'home' ? p.copyWith(home: at) : p.copyWith(office: at));
    }
  }
}

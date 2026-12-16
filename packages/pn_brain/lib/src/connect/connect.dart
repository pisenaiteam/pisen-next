/// 「连接与授权」：填 Key、一键连接、测试、断开、一次导入。
///
/// 用户填的、授权拿到的、今天用了几次，都由服务包存进系统钥匙串，这里任何接口都只给后 4 位。
/// connect.json 只记两件事：哪一家授权到一半、今天提醒过什么。里面没有密钥。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'advice.dart';
import 'auth.dart';
import 'catalog.dart';
import 'import.dart';
import 'paste.dart';
import 'remind.dart';

const String _kFile = 'connect.json';

/// 授权到一半 App 被系统收走，这么久以内再打开就主动说一声；再久，用户多半已经不在办这件事了。待真机定。
const Duration kHalfwayFresh = Duration(hours: 1);

class ConnectModule extends BrainModule implements ConnectApi {
  ConnectModule(super.k);

  late final _Rows _rows = _Rows(() => ServiceId.values.map(_row).toList());
  late final Reminder _remind = Reminder(k, _save);
  late final Authorizer _auth = Authorizer(k, _save);
  final _subs = <StreamSubscription<Object?>>[];

  /// 上次授权到一半 App 没了的那一家，写在它那一行上，再点一次就不写了。
  ServiceId? _halfway;

  /// 看着不像、已经问过用户一次的。只留指纹，不留 Key。
  final _doubted = <int>{};

  Future<void> _line = Future.value(), _disk = Future.value();

  /// 清空过几次。等结果的时候变了，说明手机被清空过。
  int _life = 0;
  bool _wiping = false;

  @override
  Live<List<ServiceView>> get services => _rows;

  /* ================= 开机、清空 ================= */

  @override
  Future<void> start() async {
    final j = await k.store.json(_kFile) ?? const {};
    if (j['told'] case final Map<String, dynamic> told) {
      told.forEach((what, day) => _remind.told[what] = '$day');
    }
    if (j['open'] case {'id': final String id, 'at': final int at}) _lost(id, fromSec(at));
    _subs.addAll([
      k.hub.changes.listen((_) => _refresh()),
      k.prefs.changes.listen((_) => _rows.tell()),
      ?_of<AccountApi>()?.view.changes.listen((_) => _rows.tell()),
      // 回到前台：可能已经过了一天，也可能有在后台时没好说的。
      k.host.opener.foregroundChanges.where((front) => front).listen((_) => _refresh()),
    ]);
    _remind.check();
  }

  void _refresh() {
    _rows.tell();
    if (!_wiping) _remind.check();
  }

  /// 浏览器开着的时候 App 被系统收走了，这次授权也就断了。
  void _lost(String name, DateTime at) {
    unawaited(_save());
    final id = serviceFields.keys.where((s) => s.name == name).firstOrNull;
    if (id == null || k.hub.stateOf(id).phase == ServicePhase.ok) return;
    _halfway = id;
    if (k.now().difference(at).abs() > kHalfwayFresh) return;
    _remind.show(
      AppBanner(
        '${serviceName(id)}还没连上',
        '刚才授权到一半，App 被系统关掉了。再点一次「连接」就好。',
        level: Level.warn,
        route: editPage(id),
      ),
    );
  }

  @override
  Future<void> stop() async {
    _remind.close();
    for (final s in _subs) {
      unawaited(s.cancel());
    }
    _subs.clear();
    await _auth.close();
    await _disk;
  }

  @override
  Future<void> wipe() async {
    // 正等着浏览器、等着搜地点的，回来以后都不能再往下写。
    _life++;
    _auth.forget();
    _doubted.clear();
    _halfway = null;
    _remind.clear();
    // 一家一家删的时候，还没轮到的那些可能正坏着，不要这时候提醒。
    _wiping = true;
    final left = await _inTurn(_disconnectAll).whenComplete(() => _wiping = false);
    // 排着的那次写盘等它写完，免得晚于 store.wipe() 又冒出一个文件来。
    await _disk;
    if (left) throw const BrainError('有的 Key 没从钥匙串里删掉，再清空一次。', fix: Fix.retry, code: 'vault');
  }

  /// true = 有没删掉的。一家删不掉不耽误别家。
  Future<bool> _disconnectAll() async {
    final hub = k.hub;
    if (hub is! DefaultServiceHub) return false;
    var left = false;
    for (final id in serviceFields.keys) {
      try {
        await hub.disconnect(id);
      } on ServiceException {
        left = true;
      }
    }
    return left;
  }

  /// 一次写完再写下一次，写的总是最新的样子。
  Future<void> _save() => _disk = _disk.then((_) async {
    final told = _remind.told, open = _auth.open;
    try {
      if (told.isEmpty && open == null) return await k.store.remove(_kFile);
      await k.store.putJson(_kFile, {
        'told': told,
        if (open != null) 'open': {'id': open.id.name, 'at': toSec(open.at)},
      });
    } on Object {
      // 存不下来，最多是重启以后多提醒一次，不耽误正在办的事。
    }
  });

  /// 存、删、导入一件一件来：服务包是先算好整份再存的，两件同时做，后存的会把先存的盖掉。
  ///
  /// 排着队的时候不叫别的模块办事：清空时 prefs 在等我们排完，我们再等它就谁也动不了了。
  Future<T> _inTurn<T>(Future<T> Function() f) {
    final r = _line.then((_) => f());
    _line = r.then((_) {}, onError: (_) {});
    return r;
  }

  /* ================= 每一行 ================= */

  T? _of<T>() => k.modules.whereType<T>().firstOrNull;

  Map<String, String> _set(ServiceId id) {
    final hub = k.hub;
    return hub is DefaultServiceHub ? hub.configOf(id) : const {};
  }

  /// 每一行现在填着什么，密钥只有后 4 位。
  Map<ServiceId, Map<String, String>> get _all => {for (final id in serviceFields.keys) id: _set(id)};

  DefaultServiceHub _hub(ServiceId id) {
    if (id == ServiceId.cloud) {
      throw const BrainError('云端在「账号」里登录和退出，不在这里设置。', code: 'not_here');
    }
    final hub = k.hub;
    return hub is DefaultServiceHub ? hub : throw const BrainError('连接设置还没准备好，把 App 关掉再打开。', code: 'no_hub');
  }

  ServiceView _row(ServiceId id) {
    final info = kServices[id]!, set = _set(id);
    var s = id == ServiceId.cloud ? _cloud() : k.hub.stateOf(id);
    if (id == _halfway && s.phase == ServicePhase.off) {
      s = const ServiceState(ServicePhase.off, text: '上次没连完，再点一次「连接」');
    }
    return ServiceView(
      id: id,
      name: info.name,
      gives: info.gives,
      without: lossOf(id, s),
      state: s,
      must: info.must,
      oauth: info.oauth,
      console: consoleOf(id, set),
      fields: fieldsOf(id, set, voices: _voices, voice: k.prefs.value.voice),
    );
  }

  /// 声音存在偏好里，没有偏好模块就没处存，不给选。
  List<TtsVoice> get _voices => _of<PrefsApi>() == null ? const [] : k.hub.tts?.voices ?? const [];

  ServiceState _cloud() {
    final v = _of<AccountApi>()?.view.value;
    if (v == null ? !k.cloud.on : v.mode == AccountMode.local) {
      return const ServiceState(ServicePhase.off, text: '没接云端');
    }
    if (v != null && !v.signedIn) {
      return const ServiceState(ServicePhase.needAuth, text: '还没登录，登录后才能用');
    }
    final bad = v != null && (v.level == Level.warn || v.level == Level.bad);
    return ServiceState(
      bad ? ServicePhase.problem : ServicePhase.ok,
      text: bad ? v.text : '可用',
      tail: v?.who,
    );
  }

  /* ================= 填、连接、断开 ================= */

  @override
  Future<void> save(ServiceId id, Map<String, String> values) async {
    final hub = _hub(id);
    final voice = _newVoice(values[kVoiceField]?.trim() ?? '');
    await _inTurn(() => _configure(hub, id, values));
    _remind.touched(id);
    if (voice == null) return;
    final prefs = _of<PrefsApi>()!;
    await prefs.save(prefs.value.value.copyWith(voice: voice));
  }

  Future<void> _configure(DefaultServiceHub hub, ServiceId id, Map<String, String> values) async {
    final (values: given, :slips) = tidyAll(id, values, set: _all);
    for (final s in slips) {
      if (s.sure) throw BrainError(s.text, code: 'field:${s.field}');
      // 只是看着不像的拦一次。用户原样再点一次，就是说没贴错。
      if (_doubted.add(Object.hash(id, s.field, given[s.field]))) {
        throw BrainError('${s.text}确定没贴错，就再点一次「保存」。', code: 'field:${s.field}');
      }
    }
    if (given.isEmpty && hub.stateOf(id).phase == ServicePhase.off) {
      final f = fieldsOf(id, const {}).first, info = kServices[id]!;
      throw BrainError(
        '还什么都没填。${info.oauth ? '点「连接」最省事；要自己填，' : ''}先填「${f.label}」，再点「保存」。',
        code: 'field:${f.key}',
      );
    }
    try {
      await hub.configure(id, given);
    } on ServiceException catch (e) {
      throw BrainError(explain(id, e.userText).text, code: e.code ?? e.kind.name);
    }
  }

  /// 换了声音才有值。只有百炼那一行有这一项。
  String? _newVoice(String id) {
    final voices = _voices;
    if (id.isEmpty || voices.isEmpty) return null;
    if (!voices.any((v) => v.id == id)) throw const BrainError('这个声音已经没有了，换一个。', code: 'field:$kVoiceField');
    final now = k.prefs.value.voice;
    return id == (now.isEmpty ? voices.first.id : now) ? null : id;
  }

  @override
  Future<void> authorize(ServiceId id) async {
    final hub = _hub(id);
    if (!kServices[id]!.oauth) {
      throw BrainError('${serviceName(id)}没有一键连接，要自己填 Key。', code: 'no_oauth');
    }
    _halfway = null;
    try {
      await _auth.run(hub, id);
    } finally {
      _remind.touched(id);
      _rows.tell();
    }
  }

  @override
  Future<void> remove(ServiceId id) => _inTurn(() async {
    final hub = _hub(id);
    if (_halfway == id) _halfway = null;
    try {
      // 令牌顺便让对方作废；没网作废不了，本机的也照删。
      await hub.disconnect(id);
    } on ServiceException catch (e) {
      throw BrainError('没删干净，再点一次「断开」。', fix: Fix.retry, arg: id.name, code: e.code ?? e.kind.name);
    }
  });

  /* ================= 测试 ================= */

  @override
  Stream<TestStep> test(ServiceId id) {
    _remind.touched(id);
    ServiceErr? bad;
    // 整个测试算一次，记用了多久、卡在哪一类。中途不听了就不算，什么也不记。
    final end = Completer<void>();
    k.svc(TraceName.svcTest, () => end.future, s: id.name).ignore();
    final steps = id == ServiceId.cloud ? _askCloud((kind) => bad = kind) : k.hub.test(id);
    // 直接套在原来的流上：这边一取消，那边马上知道，后面的步骤就不做了。
    return steps.transform(
      StreamTransformer.fromHandlers(
        handleData: (s, out) {
          if (s.ok || id == ServiceId.cloud) return out.add(s);
          final why = explain(id, s.detail, or: kTestAgain);
          bad ??= why.kind;
          out.add(TestStep(s.name, false, detail: why.text, ms: s.ms));
        },
        handleError: (_, _, out) {
          bad ??= ServiceErr.unknown;
          out.add(const TestStep('测试', false, detail: '没测完。$kTestAgain'));
        },
        handleDone: (out) {
          final b = bad;
          b == null ? end.complete() : end.completeError(ServiceException(id, b, ''));
          out.close();
        },
      ),
    );
  }

  /// 只问一下名下有哪些背夹：只读，登录不对也会在这里露出来。
  Stream<TestStep> _askCloud(void Function(ServiceErr kind) failed) async* {
    const name = '问云端在不在';
    if (!k.cloud.on) {
      failed(ServiceErr.notConfigured);
      yield const TestStep(name, false, detail: '还没登录云端。到「账号」里登录。');
      return;
    }
    final t0 = k.now();
    int ms() => k.now().difference(t0).inMilliseconds;
    try {
      await k.cloud.get('/v1/me/devices');
      yield TestStep(name, true, detail: '登录有效', ms: ms());
    } on BrainError catch (e) {
      // 云端的错误名多数和外部服务的同名；不同名的都是登录上的事。
      failed(ServiceErr.values.asNameMap()[e.code] ?? ServiceErr.auth);
      yield TestStep(name, false, detail: e.text, ms: ms());
    }
  }

  /* ================= 一次导入 ================= */

  ImportPlan _plan(Uint8List json) => readPlan(json, _all);

  @override
  Future<ImportResult> previewImport(Uint8List json) async {
    final p = _plan(json);
    return ImportResult(planLines(p, _all), p.skipped, p.problems);
  }

  @override
  Future<ImportResult> importFile(Uint8List json) async {
    final life = _life, applied = <String>[];
    final p = await _inTurn(() async {
      final p = _plan(json);
      if (p.services.isEmpty) return p;
      final r = await _hub(p.services.keys.first).importProvision(p.encode());
      r.applied.forEach(_remind.touched);
      applied.addAll(r.applied.map((id) => kServices[id]!.name));
      p.problems.addAll(r.problems.map(sentence));
      return p;
    });
    final problems = p.problems;
    _still(life);
    if (p.badge.isNotEmpty) {
      final badge = _of<BadgeApi>();
      badge == null ? problems.add('名片没导入，到「我的名片」里自己填。') : await saveBadge(p.badge, badge, applied, problems);
    }
    if (p.places.isNotEmpty) {
      final prefs = _of<PrefsApi>();
      if (prefs == null) {
        problems.add('常用地点没导入，到「常用地点」里自己选。');
      } else {
        // 地点要上网搜坐标，用的就是上面刚存好的高德或滴滴。
        final found = await findPlaces(p.places, prefs, problems);
        _still(life);
        await savePlaces(p.places['home_city'], found, prefs, applied, problems);
      }
    }
    if (applied.isNotEmpty) {
      _remind.show(const AppBanner('导入好了', '那个文件里有你的 Key，现在把它删掉。聊天里收到的那一份也要删。', level: Level.ok));
    }
    return ImportResult(applied, p.skipped, problems);
  }

  /// 等的时候手机清空了就到此为止，不能再往回写。
  void _still(int life) {
    if (life != _life) throw const BrainError('手机上的数据刚清空过，没导完的不再导了。', code: 'wiped');
  }
}

/// 每次读都现算：今天用了几次随时在涨，服务包不会为它发通知。
class _Rows implements Live<List<ServiceView>> {
  _Rows(this._make);
  final List<ServiceView> Function() _make;
  final _c = StreamController<List<ServiceView>>.broadcast();

  @override
  List<ServiceView> get value => _make();

  @override
  Stream<List<ServiceView>> get changes => _c.stream;
  void tell() => _c.add(value);
}

/// 连接页测试用的场子：服务包有真的（不上网，只测填写、导入、断开），也有照剧本演的（授权、测试、出毛病）。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/connect/connect.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_services/pn_services.dart';

/// 编的 Key，只是样子像。
const String kBailianKey = 'sk-0a1b2c3d4e5f60718293a4b5c6d79f2c';
const String kDeepseekKey = 'sk-ffeeddccbbaa00998877665544331177';
const String kAmapKey = '0123456789abcdef0123456789aba71e';
const String kDidiKey = 'DIDIfake0123456789abcdef03bd';
const String kDingUrl = 'https://mcp-gw.dingtalk.com/server/fakecalendar01?key=fakekey0123456789ab51d0';

class Rig {
  Rig(this.t, ServiceHub hub, {FakeWorld? world, Store? store, List<BrainModule> Function(Kernel k)? friends})
    : w = world ?? FakeWorld() {
    k = Kernel(host: w.host, hub: hub, store: store ?? w.store)
      ..clip = w.bus
      ..trace = w.trace
      ..today = w.today
      ..cloud = w.cloud;
    m = ConnectModule(k);
    k.modules.addAll([...?friends?.call(k), m]);
    m.services.changes.listen((_) => told++);
    k.banner.changes.listen((b) => b == null ? null : banners.add(b));
    for (final x in k.modules) {
      x.start();
      t.flushMicrotasks();
    }
  }

  /// 真的服务包，配置在假钥匙串里。给了 [world] 就是「App 被杀掉又打开」：钥匙串和存盘都还在。
  factory Rig.real(FakeAsync t, {FakeWorld? world, List<BrainModule> Function(Kernel k)? friends}) {
    final w = world ?? FakeWorld();
    final hub = DefaultServiceHub.open(w.host.vault, openAuth: w.host.authorize, now: w.now);
    return Rig(t, done(t, hub), world: w, friends: friends);
  }

  final FakeAsync t;
  final FakeWorld w;
  late final Kernel k;
  late final ConnectModule m;

  /// 出现过的横幅，收掉的不算。
  final banners = <AppBanner>[];

  /// 「每一行」通知过几次。
  int told = 0;

  ServiceView row(ServiceId id) => m.services.value.singleWhere((s) => s.id == id);
  CredField field(ServiceId id, String key) => row(id).fields.singleWhere((f) => f.key == key);
  Map<String, String> shown(ServiceId id) => {for (final f in row(id).fields) f.key: f.value};

  void save(ServiceId id, Map<String, String> v) => done(t, m.save(id, v));

  /// 存不进去时的那个错。
  BrainError refused(ServiceId id, Map<String, String> v) => failed(t, m.save(id, v));

  /// 钥匙串里存着的这一家，没有是 null。
  Map<String, dynamic>? stored(ServiceId id) {
    final s = w.host.vault.m['pn.svc.${id.name}'];
    return s == null ? null : jsonDecode(s) as Map<String, dynamic>;
  }
}

/// 等一个不用快进时间就能办完的结果。
T done<T>(FakeAsync t, Future<T> f) {
  late T r;
  Object? e;
  var ok = false;
  f.then(
    (v) {
      r = v;
      ok = true;
    },
    onError: (Object x) {
      e = x;
    },
  );
  t.flushMicrotasks();
  if (e != null) throw e!;
  if (!ok) throw StateError('还没办完');
  return r;
}

BrainError failed(FakeAsync t, Future<Object?> f) {
  Object? e;
  f.then(
    (_) {},
    onError: (Object x) {
      e = x;
    },
  );
  t.flushMicrotasks();
  return e is BrainError ? e! as BrainError : throw StateError('没有按说好的失败：$e');
}

Uint8List file(Object json) => utf8.encode(json is String ? json : jsonEncode(json));

Map<String, dynamic> provision(Map<String, dynamic> body) => {'schema': provisionSchema, ...body};

/// 扮演浏览器去敲本机那个小网页，不跟着跳。
Future<({int status, String? location, String? cache, String body})> knock(
  Uri u, {
  String method = 'GET',
}) async {
  final c = HttpClient();
  try {
    final rq = await c.openUrl(method, u)
      ..followRedirects = false;
    final r = await rq.close();
    return (
      status: r.statusCode,
      location: r.headers.value('location'),
      cache: r.headers.value('cache-control'),
      body: await utf8.decodeStream(r),
    );
  } finally {
    c.close(force: true);
  }
}

/// 照剧本演的服务包。
class ScriptHub extends FakeHub implements DefaultServiceHub {
  Future<void> Function(ServiceId id, Uri? redirect)? onConnect;
  Stream<TestStep> Function(ServiceId id)? onTest;

  /// 叫过什么：('connect', 哪一家)。
  final did = <(String, ServiceId)>[];

  /// 换状态，像真的那样发通知。
  void become(ServiceId id, ServicePhase phase, String text) {
    states[id] = ServiceState(phase, text: text);
    changed(id);
  }

  @override
  Map<String, String> configOf(ServiceId id) => const {};

  @override
  Future<void> connect(ServiceId id, {Uri? redirect}) async {
    did.add(('connect', id));
    await onConnect!(id, redirect);
  }

  @override
  Future<void> disconnect(ServiceId id) async {
    did.add(('disconnect', id));
    states.remove(id);
    changed(id);
  }

  @override
  Stream<TestStep> test(ServiceId id) => onTest!(id);

  @override
  Object? noSuchMethod(Invocation i) => super.noSuchMethod(i);
}

/// 写得很慢的盘：[go] 以后才真的落下去。
class SlowStore implements Store {
  SlowStore(this.real, this.go);
  final Store real;
  final Future<void> go;

  @override
  Future<Map<String, dynamic>?> json(String name) => real.json(name);

  @override
  Future<void> putJson(String name, Map<String, dynamic> v) => go.then((_) => real.putJson(name, v));

  @override
  Future<void> remove(String name) => go.then((_) => real.remove(name));

  @override
  Object? noSuchMethod(Invocation i) => super.noSuchMethod(i);
}

/// 偏好模块的替身：存在内存里，搜地点照 [found] 回。
class FakePrefs extends BrainModule implements PrefsApi {
  FakePrefs(super.k);
  final found = <String, Object>{};
  int saves = 0;

  @override
  Live<Prefs> get value => k.prefs;

  @override
  Future<void> save(Prefs p) async {
    await busy;
    saves++;
    k.prefs.value = p;
  }

  /// 正忙着别的，存偏好要等它。
  Future<void>? busy;

  @override
  Future<List<Place>> searchPlace(String words) async {
    final r = found[words];
    if (r is Future<List<Place>>) return r;
    return r is List<Place> ? r : throw r ?? const BrainError('手机现在没网。连上网再试一次。', code: 'offline');
  }

  @override
  Object? noSuchMethod(Invocation i) => super.noSuchMethod(i);
}

class FakeBadge extends BrainModule implements BadgeApi {
  FakeBadge(super.k);
  @override
  final Cell<MyBadge> mine = Cell(const MyBadge(name: '旧名字', note: '备注', showPhone: false, on: true));

  @override
  Future<void> save(MyBadge b) async => mine.value = b;

  @override
  Object? noSuchMethod(Invocation i) => super.noSuchMethod(i);
}

class FakeAccount extends BrainModule implements AccountApi {
  FakeAccount(super.k);
  @override
  final Cell<AccountView> view = Cell(const AccountView());

  @override
  Object? noSuchMethod(Invocation i) => super.noSuchMethod(i);
}

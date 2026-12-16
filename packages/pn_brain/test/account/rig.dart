/// account 的测试台：真的 AccountModule，接假云端（cloud_sim.dart）。
/// 背夹那一头有两种：[App.boot] 用真的 LinkModule 加协议包的假背夹，从头走到尾；[App.alone] 用 [ClipSim]，
/// 背夹说什么由测试定，好演那些难碰到的情况。两种都能杀掉 App 再打开。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/account/account.dart';
import 'package:pn_brain/src/link/link.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'cloud_sim.dart';

export 'package:fake_async/fake_async.dart' show FakeAsync;
export 'package:pn_brain/pn_brain.dart';
export 'package:pn_brain/testing.dart';
export 'cloud_sim.dart';

final DateTime kStart = DateTime(2026, 12, 16, 14);
const Duration ms = Duration(milliseconds: 1), sec = Duration(seconds: 1), min = Duration(minutes: 1);
Future<void> pass(Duration d) => Future<void>.delayed(d);

const String kPhone = '13800136688', kMask = '138****6688', kCode = '246810', kId = 'PSN-4E1A-07C2';

/// 另一个人的手机号。
const String kOther = '15900001234', kOtherMask = '159****1234';

/// 在假时钟里跑一段异步代码，遇到等待就快进。
void inFake(Future<void> Function(FakeAsync t) body, {Duration limit = const Duration(days: 9)}) {
  FakeAsync(initialTime: kStart).run((t) {
    (Object, StackTrace)? err;
    var done = false;
    body(t).then<void>(
      (_) => done = true,
      onError: (Object e, StackTrace s) {
        err = (e, s);
        done = true;
      },
    );
    t.flushMicrotasks();
    while (!done && t.elapsed < limit) {
      t.elapse(const Duration(milliseconds: 20));
    }
    if (err case (final e, final s)) Error.throwWithStackTrace(e, s);
    if (!done) fail('卡住了');
  });
}

/// 一条用例：一片新天地。跑完不管测的是什么，都查一遍不该漏出去的东西。
void play(
  String name,
  Future<void> Function(World w) body, {
  String cloudUrl = 'https://cloud.test/api',
  bool dev = false,
}) => test(name, () {
  inFake((t) async {
    final w = World(() => t.elapsed, cloudUrl: cloudUrl, devBuild: dev);
    await body(w);
    w.noLeak();
  });
});

Matcher brainError(String code, {Object? text, Object? fix, Object? arg, Object? maybeDone}) => throwsA(
  isA<BrainError>()
      .having((e) => e.code, 'code', code)
      .having((e) => e.text, 'text', text ?? anything)
      .having((e) => e.fix, 'fix', fix ?? anything)
      .having((e) => e.arg, 'arg', arg ?? anything)
      .having((e) => e.maybeDone, 'maybeDone', maybeDone ?? anything),
);

Matcher bindError(String code, [Object? text]) => throwsA(
  isA<BindError>()
      .having((e) => e.code, 'code', code)
      .having((e) => e.userText, 'userText', text ?? anything),
);

/// 用户看得到的字里不许有的：换词表里的，和一看就是程序漏出来的。
final RegExp kBanned = RegExp('小光|工牌|约车|AI ?代接|首屏|圆键|长条键|飞书|手机端|设备端|请稍后重试|null|Exception|Error|Instance of');

/// 手机系统那一层。
class SimHost extends FakeHost {
  SimHost(this._world) : super(() => _world.now) {
    phoneModel = 'iPhone 15 Pro';
    platform = 'ios';
  }
  final World _world;
  bool dead = false;

  /// 离背夹近不近。两部手机都在时，背夹只能连一部，先得让另一部走开。
  bool near = true;

  /// 系统里留着的配对：连接编号 → 链路密钥。
  final Map<String, String> bonds = {};

  @override
  Future<ClipLink> connect(String remoteId, {Duration timeout = const Duration(seconds: 15)}) async {
    final end = _world.elapsed() + timeout;
    while (true) {
      if (dead) return Completer<ClipLink>().future;
      final c = near ? _world.air[remoteId] : null;
      if (c != null) {
        final link = c.connect(ltk: bonds[remoteId], confirmNumber: (_) async => true);
        link.states.listen((s) {
          if (s.encrypted && link.ltk != null) bonds[remoteId] = link.ltk!;
        });
        return link;
      }
      if (_world.elapsed() >= end) throw const LinkClosed('timeout');
      await pass(ms * 200);
    }
  }

  @override
  Stream<ClipAdv> scan() =>
      Stream.periodic(ms * 300, (_) => near ? _world.advs() : <ClipAdv>[]).expand((l) => l);

  void frontTo(bool on) {
    front = on;
    frontC.add(on);
  }
}

/// 背夹说什么由测试定。
class ClipSim extends FakeBus implements ClipApi {
  @override
  final Cell<ClipView> view = Cell(const ClipView());

  /// 叫它解绑时怎么回。
  Future<List<UnbindProgress>> Function()? onUnbind;
  int unbinds = 0;

  @override
  Stream<UnbindProgress> unbind() async* {
    unbinds++;
    for (final p in await onUnbind!()) {
      yield p;
    }
  }

  /// 绑着 [id]，现在是 [phase]。连上的话把 onReady 也跑了。
  Future<void> be(ClipPhase phase, [String? id = kId]) async {
    view.value = ClipView(phase: phase, deviceId: phase == ClipPhase.none ? null : id);
    phase == ClipPhase.ready ? await up() : down();
  }

  @override
  Object? noSuchMethod(Invocation i) => super.noSuchMethod(i);
}

/// 一次 App 进程。
class App {
  App._(this.world, this._disk, Map<String, String> keys, Map<String, String> bonds, {required bool locked}) {
    host
      ..vault.m.addAll(keys)
      ..vault.locked = locked
      ..bonds.addAll(bonds)
      ..cloudUrl = world.cloudUrl
      ..devBuild = world.devBuild;
  }
  final World world;
  final MemStore _disk;
  late final SimHost host = SimHost(world);
  late final SimWire wire = SimWire(world.cloud, online: () => host.isOnline);
  final FakeTrace trace = FakeTrace();
  final List<AppBanner> banners = [];

  /// 账号这一块给用户看过的字。
  final List<String> said = [];
  late Kernel k;
  late AccountModule acc;

  /// 用 [alone] 起来的才有。
  late ClipSim sim;

  /// 用 [boot] 起来的才有。
  late LinkModule link;

  AccountView get view => acc.view.value;
  Map<String, String> get keys => host.vault.m;
  MemStore get disk => _disk;

  /// 存着的：密钥库里的一项。
  Json? saved(String key) => switch (keys[key]) {
    null => null,
    final s => jsonDecode(s) as Json,
  };
  Json? get me => saved('pn.account.me');
  Json? get login => saved('pn.account.login');
  Json? get file => switch (_disk.files['account.json']) {
    null => null,
    final b => jsonDecode(utf8.decode(b)) as Json,
  };

  /// 一个进程一个区：进程没了，它定的闹钟、排着队的活都不再发生。
  late final Zone _zone = Zone.current.fork(
    specification: ZoneSpecification(
      createTimer: (_, up, z, d, f) => up.createTimer(z, d, () => host.dead ? null : f()),
      createPeriodicTimer: (_, up, z, d, f) =>
          up.createPeriodicTimer(z, d, (t) => host.dead ? t.cancel() : f(t)),
      scheduleMicrotask: (_, up, z, f) => up.scheduleMicrotask(z, () => host.dead ? null : f()),
    ),
  );

  /// 用假的 link。[phase] 是 link 起来时背夹的样子。
  Future<void> alone([ClipPhase phase = ClipPhase.none]) => _zone.run(() async {
    _make();
    sim = ClipSim()..view.value = ClipView(phase: phase, deviceId: phase == ClipPhase.none ? null : kId);
    k
      ..cloud = acc
      ..clip = sim
      ..modules.add(acc);
    await acc.start();
  });

  /// 用真的 link。
  Future<void> boot() => _zone.run(() async {
    _make();
    link = LinkModule(k, nowMs: () => world.elapsed().inMilliseconds);
    k
      ..cloud = acc
      ..clip = link
      ..modules.addAll([link, acc]);
    await link.start();
    await acc.start();
  });

  void _make() {
    k = Kernel(host: host, hub: FakeHub(), store: _disk)..trace = trace;
    acc = world.live ? AccountModule(k) : AccountModule(k, wire: wire);
    k.banner.changes.listen((b) {
      if (b == null) return;
      banners.add(b);
      said.addAll([b.title, b.text]);
    });
    acc.view.changes.listen((v) => said.addAll([v.text, for (final d in v.devices) d.text]));
  }

  Future<void> until(
    bool Function() ok, {
    String what = '',
    Duration limit = const Duration(minutes: 5),
  }) async {
    final end = world.elapsed() + limit;
    while (!ok()) {
      if (world.elapsed() >= end) fail('等了 $limit 还没等到$what');
      await pass(ms * 20);
    }
  }

  Future<void> phase(ClipPhase p) async {
    await pass(ms * 20);
    await until(() => link.view.value.phase == p, what: ' $p，现在是 ${link.view.value.phase}');
  }

  /// 验证码、登录。
  Future<void> signIn([String phone = kPhone]) async {
    await acc.sendCode(phone);
    await acc.signIn(phone, kCode);
    await pass(sec);
  }

  /// 用真的 link 绑 [clip]，等它连好、对完账。
  Future<void> bind(FakeClip clip) async {
    final steps = await link.bind(world.adv(clip)).toList();
    expect(steps.last.stage, BindStage.done, reason: steps.last.text);
    await phase(ClipPhase.ready);
    await pass(sec * 2);
  }
}

class World {
  World(this.elapsed, {this.cloudUrl = 'https://cloud.test/api', this.devBuild = false, this.live = false}) {
    _open(App._(this, MemStore(), const {}, const {}, locked: false));
  }

  App _open(App a) {
    if (apps.isNotEmpty) a.host.isOnline = net;
    apps.add(a);
    return app = a;
  }

  /// 开始到现在过了多久。假时钟里是快进出来的。
  final Duration Function() elapsed;

  /// 用真的网络连真的云端（real_cloud_test.dart），时间也是真的。
  final bool live;

  /// 编译时给的云端地址。改了以后，下一次打开 App 才算数。
  String cloudUrl;
  bool devBuild;
  late final CloudSim cloud = CloudSim(() => clock);

  /// 现在打开着的 App，和开过的全部。
  late App app;
  final List<App> apps = [];

  /// 手机号、令牌、私钥、签名不许出现在埋点和普通文件里；给用户看的字不许有黑话和程序漏出来的东西。
  void noLeak() {
    final secret = RegExp('$kPhone|$kOther|[ar]_[0-9a-f]{16}|[0-9a-f]{64}');
    for (final a in apps) {
      for (final s in a.trace.steps) {
        expect('$s', isNot(matches(secret)), reason: '埋点里有不该有的');
      }
      for (final MapEntry(:key, :value) in a.disk.files.entries) {
        // 等着上报的证明就是一段 64 位的十六进制，不算密钥，放在文件里没关系
        final text = utf8.decode(value, allowMalformed: true).replaceAll(RegExp(r'"mac":"[0-9a-f]+"'), '');
        if (key.startsWith('account')) expect(text, isNot(matches(secret)), reason: '$key 里有不该有的');
      }
      for (final MapEntry(:key, :value) in a.keys.entries) {
        if (key.startsWith('pn.account.')) expect(value, isNot(matches('$kPhone|$kOther')), reason: key);
      }
      for (final s in a.said) {
        expect(s, isNot(matches(kBanned)));
        expect(s, isNot(matches('$kPhone|$kOther')));
      }
    }
  }

  /// 现在这部手机有没有网。
  bool get net => app.host.isOnline;
  set net(bool v) => app.host.isOnline = v;

  /// 用户把手机时间改了多少。云端和背夹不跟着变。
  Duration skew = Duration.zero;
  DateTime get clock => live ? DateTime.now() : kStart.add(elapsed());
  DateTime get now => clock.add(skew);

  /// 在身边的背夹：连接编号 → 哪台。
  final Map<String, FakeClip> air = {};
  List<ClipAdv> advs() => [
    for (final c in air.values)
      if (!c.online) adv(c),
  ];
  ClipAdv adv(FakeClip c) => ClipAdv(
    remoteId: 'R-${c.deviceId}',
    name: 'PISEN ${c.deviceId.split('-')[1]}',
    proto: 1,
    pairing: c.st == EBindSt.unbound,
    bound: c.st == EBindSt.bound,
    hasEnded: c.ended != null,
    lowBatt: false,
    tail: c.deviceId.split('-')[1],
    rssi: -50,
  );

  void come(FakeClip c) => air['R-${c.deviceId}'] = c;
  void goAway(FakeClip c) {
    air.remove('R-${c.deviceId}');
    c.cut('lost:8');
  }

  /// 杀掉 App 再打开。密钥库、文件、系统里的配对都还在。[locked]：手机重启后还没解锁。
  App reopen({bool locked = false}) {
    final old = app;
    _end(old);
    final disk = MemStore()
      ..files.addAll({for (final e in old.disk.files.entries) e.key: Uint8List.fromList(e.value)});
    return _open(App._(this, disk, old.keys, old.host.bonds, locked: locked));
  }

  /// 删了 App 重装：文件没了；[keys]：密钥库还在不在（iPhone 在，安卓不在）。系统里的配对一直在。
  App reinstall({required bool keys}) {
    final old = app;
    _end(old);
    return _open(App._(this, MemStore(), keys ? old.keys : const {}, old.host.bonds, locked: false));
  }

  /// 另一部新手机。原来那部还开着，自己留着引用。
  App another({String model = 'Mate 70', String platform = 'android'}) {
    final a = App._(this, MemStore(), const {}, const {}, locked: false);
    a.host
      ..phoneModel = model
      ..platform = platform;
    return _open(a);
  }

  void _end(App old) {
    old.host.dead = true;
    live ? unawaited(old.acc.stop()) : old.wire.close();
    for (final c in {...air.values}) {
      c.cut('App 没了');
    }
  }
}

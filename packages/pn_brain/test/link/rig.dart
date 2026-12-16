/// link 的测试台：真的 LinkModule，加一部能关蓝牙、能被杀掉的假手机，和协议包的假背夹。
/// 手机和背夹共用一个能快进的时钟。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/link/link.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

export 'package:fake_async/fake_async.dart' show FakeAsync;

final DateTime kStart = DateTime(2026, 12, 16, 14);

/// 不管哪条用例，跑完都不许有的：同时开着两路扫描，同时用着两条线。
final List<String> _wrong = [];

/// 在假时钟里跑一段异步代码，遇到等待就快进。真套接字不能在这里用。
void inFake(Future<void> Function(FakeAsync t) body, {Duration limit = const Duration(hours: 60)}) {
  _wrong.clear();
  FakeAsync(initialTime: kStart).run((t) {
    (Object, StackTrace)? err;
    var done = false;
    body(t).then<void>(
      (_) {
        done = true;
      },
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
    expect(_wrong, isEmpty);
  });
}

const Duration ms = Duration(milliseconds: 1);
const Duration sec = Duration(seconds: 1);
Future<void> pass(Duration d) => Future<void>.delayed(d);

/// 手机系统那一层：蓝牙、配对、扫描。比 testing.dart 的 FakeHost 多做一件事：连接会一直等到背夹出现。
class PhoneHost extends FakeHost {
  PhoneHost(this.rig, String platform) : super(() => rig.now) {
    this.platform = platform;
  }
  final Rig rig;

  /// 每次连接：第几毫秒、连谁、最多等多久。
  final List<({int ms, String rid, Duration limit})> dials = [];

  /// 系统里留着的配对：连接编号 → 链路密钥。
  final Map<String, String> bonds = {};

  /// 手机上弹出六位数，按不按「配对」。不给就当作按了。
  Future<bool> Function(int code)? onNumber;

  /// 下一次连接直接报这个错。
  final List<String> failNext = [];
  int scans = 0;

  /// 正开着几路扫描。系统只认一路，超过一路就是错的。
  int scanning = 0;

  /// 还连着的线路。
  final List<MemoryLink> _up = [];
  bool dead = false;
  final Map<String, int> _turn = {};

  late final FakeVault _keys = _Vault(this);
  @override
  FakeVault get vault => _keys;

  Future<void> _store(Future<void> Function() f) async {
    if (dead || rig.event()) return Completer<void>().future;
    await f();
    if (rig.event()) return Completer<void>().future;
  }

  @override
  Future<ClipLink> connect(String remoteId, {Duration timeout = const Duration(seconds: 15)}) async {
    dials.add((ms: rig.t.elapsed.inMilliseconds, rid: remoteId, limit: timeout));
    final me = _turn[remoteId] = (_turn[remoteId] ?? 0) + 1;
    final end = rig.t.elapsed + timeout;
    while (true) {
      if (failNext.isNotEmpty) throw LinkClosed(failNext.removeAt(0));
      if (dead || me != _turn[remoteId]) throw const LinkClosed('closed');
      if (radioNow == RadioState.off) throw const LinkClosed('radio_off');
      if (radioNow == RadioState.unauthorized) throw const LinkClosed('unauthorized');
      final c = rig.air[remoteId];
      if (c != null) {
        final link = c.connect(ltk: bonds[remoteId], confirmNumber: onNumber ?? (_) async => true);
        link.states.listen((s) {
          if (s.encrypted && link.ltk != null) bonds[remoteId] = link.ltk!;
        });
        _up.add(link);
        if (_lines > 1) {
          // 交给系统一直等着的那次连接叫不停（HostLinks 没有这一项），晚到了要当场关掉
          Timer(ms * 20, () => _lines > 1 ? _wrong.add('$remoteId 连上以后，同时用着两条线') : null);
        }
        rig.links[remoteId] = link;
        return _Ble(link);
      }
      if (rig.t.elapsed >= end) throw const LinkClosed('timeout');
      await pass(ms * 200);
    }
  }

  int get _lines => (_up..removeWhere((l) => l.state.phase == LinkPhase.down)).length;

  @override
  Stream<ClipAdv> scan() {
    scans++;
    if (++scanning > 1) _wrong.add('同时开着 $scanning 路扫描');
    Timer? tick;
    late final StreamController<ClipAdv> out;
    out = StreamController(
      onListen: () => tick = Timer.periodic(ms * 300, (_) {
        if (!dead && radioNow == RadioState.on) rig.advs().forEach(out.add);
      }),
      onCancel: () async {
        tick?.cancel();
        // 停扫描要过一会儿，和真手机一样
        await pass(ms * 50);
        scanning--;
      },
    );
    return out.stream;
  }

  void radioTo(RadioState s) {
    radioNow = s;
    if (s == RadioState.off) {
      for (final c in {...rig.air.values}) {
        c.cut('radio_off');
      }
    }
    radioC.add(s);
  }

  void frontTo(bool on) {
    front = on;
    frontC.add(on);
  }
}

/// 内存线路说自己是 TCP，协议包会替它定时探活。真手机上是蓝牙，没有这一道，照真的来。
class _Ble implements ClipLink {
  _Ble(this._in);
  final MemoryLink _in;
  @override
  LineKind get kind => LineKind.ble;
  @override
  int get maxFrame => _in.maxFrame;
  @override
  LinkState get state => _in.state;
  @override
  Stream<LinkState> get states => _in.states;
  @override
  Stream<LinkFrame> get frames => _in.frames;
  @override
  Future<void> send(int chan, Uint8List frame, {bool withResponse = true}) =>
      _in.send(chan, frame, withResponse: withResponse);
  @override
  Future<Uint8List> read(int chan) => _in.read(chan);
  @override
  Future<bool> secure({void Function(int code)? onNumber}) => _in.secure(onNumber: onNumber);
  @override
  Future<void> close() => _in.close();
}

/// 手机上存东西的地方，存之前、存之后都可能正好被杀。杀掉以后那个进程再也写不动。
class _Vault extends FakeVault {
  _Vault(this.host);
  final PhoneHost host;
  @override
  Future<void> write(String key, String value) => host._store(() => super.write(key, value));
  @override
  Future<void> delete(String key) => host._store(() => super.delete(key));
}

class _Disk implements Store {
  _Disk(this.host, this.m);
  final PhoneHost host;
  final MemStore m;
  @override
  Future<Map<String, dynamic>?> json(String name) => m.json(name);
  @override
  Future<Uint8List?> bytes(String name) => m.bytes(name);
  @override
  Future<void> putJson(String name, Map<String, dynamic> v) => host._store(() => m.putJson(name, v));
  @override
  Future<void> putBytes(String name, Uint8List b) => host._store(() => m.putBytes(name, b));
  @override
  Future<void> remove(String name) => host._store(() => m.remove(name));
  @override
  Future<List<StoreItem>> list(String dir) => m.list(dir);
  @override
  Future<String> export(String fileName, Uint8List b) => m.export(fileName, b);
  @override
  Future<void> wipe() => host._store(m.wipe);
}

/// 签发方。照常用本机签，另外记下叫过什么，还能让某一步出错。
class SpyIssuer implements Issuer {
  SpyIssuer(this._in);
  final Issuer _in;
  final List<String> log = [];

  /// 方法名 → 要抛的错。抛一次就没了；要一直抛的放进 [always]。
  final Map<String, Object> once = {}, always = {};
  Precheck? verdict;

  /// 方法名 → 网络慢，多久才答。
  final Map<String, Duration> slow = {};
  final List<EndedProof> ended = [];

  void _at(String m) {
    log.add(m);
    final e = once.remove(m) ?? always[m];
    if (e != null) throw e;
  }

  @override
  Future<Precheck> precheck(DevInfo info) async {
    _at('precheck');
    return verdict ?? await _in.precheck(info);
  }

  @override
  Future<SignedCmd> bindToken(DevInfo info, {required String phoneId}) async {
    _at('bindToken');
    return _in.bindToken(info, phoneId: phoneId);
  }

  @override
  Future<void> bindConfirm({
    required String deviceId,
    required Uint8List bindId,
    required Uint8List proof,
    required String fw,
  }) async {
    await pass(slow['bindConfirm'] ?? Duration.zero);
    _at('bindConfirm');
  }

  @override
  Future<SignedCmd> unbind(String deviceId, Uint8List bindId) async {
    _at('unbind');
    return _in.unbind(deviceId, bindId);
  }

  @override
  Future<void> unbindAck(String deviceId, {required Uint8List cmdId, required Uint8List proof}) async =>
      _at('unbindAck');
  @override
  Future<SignedCmd> renew(DevInfo info, {required int typ, required String phoneId}) async {
    _at(typ == SignTyp.swap ? 'swap' : 'rekey');
    return _in.renew(info, typ: typ, phoneId: phoneId);
  }

  @override
  Future<void> endReport(String deviceId, EndedProof e) async {
    _at('endReport');
    ended.add(e);
  }
}

/// 别的模块：记下解绑、清空时有没有叫到它。
class SpyModule extends BrainModule {
  SpyModule(super.k, {this.bad = false});
  final bool bad;

  /// 清自己的东西要多久。
  Duration slow = Duration.zero;
  int unbounds = 0;
  @override
  Future<void> unbound() async {
    unbounds++;
    await pass(slow);
    if (bad) throw StateError('坏模块');
  }
}

/// 一次 App 进程。
class Phone {
  Phone(this.rig, this.host, this.store);
  final Rig rig;
  final PhoneHost host;
  final MemStore store;
  final FakeTrace trace = FakeTrace();
  late Kernel k;
  late LinkModule link;
  late FakeCloud cloud;
  late SpyModule spy, badSpy;

  /// 模块登记推送、onReady 的地方。
  void Function(LinkModule l)? setup;
  final List<ClipPhase> phases = [];
  final List<AppBanner> banners = [];

  /// 一个进程一个区：进程没了，它定的闹钟、排着队的活都不再发生。
  late final Zone _zone = Zone.current.fork(
    specification: ZoneSpecification(
      createTimer: (_, up, z, d, f) => up.createTimer(z, d, () => host.dead ? null : f()),
      createPeriodicTimer: (_, up, z, d, f) =>
          up.createPeriodicTimer(z, d, (t) => host.dead ? t.cancel() : f(t)),
      scheduleMicrotask: (_, up, z, f) => up.scheduleMicrotask(z, () => host.dead ? null : f()),
    ),
  );

  Future<void> boot() => _zone.run(_boot);

  Future<void> _boot() async {
    k = Kernel(host: host, hub: FakeHub(), store: _Disk(host, store))
      ..trace = trace
      ..cloud = cloud = rig.cloud;
    link = LinkModule(k, nowMs: () => rig.t.elapsed.inMilliseconds);
    k.clip = link;
    badSpy = SpyModule(k, bad: true);
    spy = SpyModule(k);
    k.modules.addAll([link, badSpy, spy]);
    link.view.changes.listen((v) {
      if (phases.isEmpty || phases.last != v.phase) phases.add(v.phase);
    });
    k.banner.changes.listen((b) => banners.add(b!));
    setup?.call(link);
    await link.start();
  }

  ClipView get view => link.view.value;

  Future<void> until(ClipPhase p, {Duration limit = const Duration(minutes: 5)}) async {
    final end = rig.t.elapsed + limit;
    // 刚掐断线时，状态要下一拍才变
    await pass(ms * 20);
    while (view.phase != p) {
      if (rig.t.elapsed >= end) fail('等了 $limit 还是 ${view.phase}，没有变成 $p');
      await pass(ms * 20);
    }
  }

  Iterable<({String step, bool ok, ELayer? layer, int? a, int? b, int? c, String? s})> traced(String step) =>
      trace.steps.where((s) => s.step == step);
}

class Rig {
  Rig(this.t, {String platform = 'ios'}) {
    clip = FakeClip(now: () => clock);
    cloud = FakeCloud(() => now);
    cloud.issuerNow = issuer = SpyIssuer(cloud.issuerNow);
    phone = Phone(this, PhoneHost(this, platform), MemStore());
    come();
  }
  final FakeAsync t;
  late FakeClip clip;
  late FakeCloud cloud;
  late SpyIssuer issuer;
  late Phone phone;

  /// 用户把手机时间改了多少。背夹不跟着变。
  Duration skew = Duration.zero;
  DateTime get clock => kStart.add(t.elapsed);

  /// 手机现在的时区，不给就是这台电脑的。
  Duration? zone;
  DateTime get now => zone == null ? clock.add(skew) : _Zoned(clock.add(skew), zone!);

  /// 会出事的地方一共数到第几个了：每存一次盘的前后、每收发一帧。[dieAt] 是在第几个上出事。
  int events = 0;
  int? dieAt;

  /// 真出事了没有。没出事说明这一遍已经数到头了。
  bool died = false;

  /// 出的什么事。不给就是 App 被杀。
  void Function()? onDie;

  /// 返回 true = 就在这里出事，而且这一下没做成。
  bool event() {
    if (dieAt == null || died || events++ != dieAt) return false;
    died = true;
    if (onDie case final void Function() f) {
      f();
      return false;
    }
    phone.host.dead = true;
    clip.cut('App 没了');
    return true;
  }

  /// 从现在起数，数到第 [n] 个出事。收发的帧也算。
  void armAt(int n, {void Function()? onDie}) {
    events = 0;
    died = false;
    dieAt = n;
    this.onDie = onDie;
    List<Uint8List> pass(int _, Uint8List f) => event() ? const [] : [f];
    clip
      ..onTx = pass
      ..onRx = pass;
  }

  void disarm() {
    dieAt = null;
    clip
      ..onTx = null
      ..onRx = null;
  }

  /// 在身边的背夹：连接编号 → 哪台。
  Map<String, FakeClip> air = {};

  /// 最近一次给每个编号的线路。
  final Map<String, MemoryLink> links = {};
  String rid = 'R1';

  void come([String? as]) {
    rid = as ?? rid;
    air[rid] = clip;
  }

  void goAway() {
    air.removeWhere((_, c) => c == clip);
    clip.cut('lost:8');
  }

  /// 背夹清空以后换了蓝牙地址。
  void newAddress() {
    air.removeWhere((_, c) => c == clip);
    come('${rid}x');
  }

  /// 信号，连接编号 → dBm。没写的是 -50。
  final Map<String, int> rssi = {};
  List<ClipAdv> advs() => [
    for (final MapEntry(:key, value: c) in air.entries)
      if (!c.online) advOf(key, c, rssi: rssi[key] ?? -50),
  ];

  static ClipAdv advOf(String rid, FakeClip c, {int rssi = -50}) => ClipAdv(
    remoteId: rid,
    name: 'PISEN ${c.deviceId.split('-')[1]}',
    proto: 1,
    pairing: c.st == EBindSt.unbound,
    bound: c.st == EBindSt.bound,
    hasEnded: c.ended != null,
    lowBatt: c.batt < 10,
    tail: c.deviceId.split('-')[1],
    rssi: rssi,
  );

  ClipAdv get adv => advOf(rid, clip);

  /// 下一个进程起来时，手机还没解锁过。
  bool locked = false;

  /// App 被系统杀掉，再打开。钥匙串、文件、系统里的配对都还在，内存里的全没了。
  Future<Phone> kill({void Function(LinkModule l)? setup}) async {
    final old = phone;
    disarm();
    old.host.dead = true;
    for (final c in {...air.values}) {
      c.cut('App 没了');
    }
    final h = PhoneHost(this, old.host.platform)
      ..radioNow = old.host.radioNow
      ..vault.m.addAll(old.host.vault.m)
      ..vault.locked = locked
      ..bonds.addAll(old.host.bonds);
    final s = MemStore()
      ..files.addAll({for (final e in old.store.files.entries) e.key: Uint8List.fromList(e.value)});
    phone = Phone(this, h, s)..setup = setup;
    await phone.boot();
    return phone;
  }

  /// 装好 App、绑好背夹、连上。
  Future<Phone> bound({void Function(LinkModule l)? setup}) async {
    phone.setup = setup;
    await phone.boot();
    final steps = await phone.link.bind(adv).toList();
    expect(steps.last.stage, BindStage.done, reason: steps.last.text);
    await phone.until(ClipPhase.ready);
    await pass(sec);
    return phone;
  }
}

/// 到了别的时区：时刻没变，和格林尼治差的变了。
class _Zoned extends DateTime {
  _Zoned(DateTime d, this.timeZoneOffset) : super.fromMillisecondsSinceEpoch(d.millisecondsSinceEpoch);
  @override
  final Duration timeZoneOffset;
}

/// 尾号一样、其实是另一台的背夹，已经绑在别人手里。
abstract final class FakeClipTwin {
  static FakeClip make(Rig r) => FakeClip(deviceId: 'PSN-4E1A-9999', now: () => r.clock)..preBound();
}

/// 让假背夹说自己是别的协议版本；[deny] 是它不肯和我们谈，`auth` 一律回 `denied`。
void speakProto(FakeClip c, int proto, {bool deny = false}) {
  c.onTx = (chan, f) {
    if (chan != Chan.devInfo) return [f];
    final j = jsonDecode(utf8.decode(f)) as Map<String, dynamic>;
    return [
      utf8.encode(jsonEncode({...j, if (j.containsKey('proto')) 'proto': proto})),
    ];
  };
  if (!deny) return;
  final parser = FrameParser();
  var pack = BytesBuilder();
  void say(Object body, {int id = 0}) {
    for (final x in sliceCtl(utf8.encode(jsonEncode(body)), id: id, maxFrame: 244, isAck: id != 0)) {
      c.inject(Chan.ctlTx, x);
    }
  }

  c.onRx = (chan, f) {
    if (chan == Chan.bulkRx) {
      if (parser.add(f) case final FileChunk d) {
        pack.add(d.data);
        say(PushXferAck(xfer: d.xfer, off: pack.length, crc32: crc32(pack.toBytes())).toJson());
      }
      return const [];
    }
    if (chan != Chan.ctlRx) return [f];
    final m = parser.add(f);
    if (m is! CtlMessage) return [f];
    final op = (jsonDecode(utf8.decode(m.body)) as Map<String, dynamic>)['op'];
    final rsp = switch (op) {
      'auth' => {'ok': false, 'error': 'denied'},
      'state_get' => {'ok': true, 'data': c.state().toJson()..remove('type')},
      'ota_begin' => {'ok': true, 'data': const OtaBeginRsp(xfer: 1, off: 0).toJson()},
      'ota_abort' => {'ok': true},
      _ => null,
    };
    if (rsp == null) return [f];
    if (op == 'ota_begin') pack = BytesBuilder();
    say(rsp, id: m.id);
    return const [];
  };
}

/// 换手机的意思：背夹现在认另一把钥匙了。返回那部手机的记录。
BindRecord takenByOther(FakeClip c) => c.preBound(acct: '139****0000', phoneName: 'iPhone 13').rec;

TypeMatcher<BrainError> brainError(String code, {bool? maybeDone, Fix? fix}) => isA<BrainError>()
    .having((e) => e.code, 'code', code)
    .having((e) => maybeDone == null || e.maybeDone == maybeDone, 'maybeDone', isTrue)
    .having((e) => fix == null || e.fix == fix, 'fix', isTrue);

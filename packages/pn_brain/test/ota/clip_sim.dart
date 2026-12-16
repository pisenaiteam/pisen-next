/// 会升级的假背夹：收包、验签、分区、重启换新、没过检查退回去，照 plat_ota.c 的规矩演。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/diag/diag.dart';
import 'package:pn_brain/src/ota/ota.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

/// 固件那边 `ota_apply` 还没定稿，三种可能的做法都要能升成。
enum ApplyStyle {
  /// 收齐了几块就一起换（events.json 的说法）。
  all,

  /// 只换最后核对的那一块（plat_ota.c 现在的样子），新主控开机时把暂存区里的无线芯片固件补上（调研 07 §8.5）。
  last,

  /// 只换最后核对的那一块，新主控开机也不管无线芯片。
  lastOnly,
}

/// 只在测试里用的签名钥匙。
final testKey = P256KeyPair.fromPrivate(Uint8List(32)..[31] = 9);

const _chip = {EOtaTarget.p4: 0x12, EOtaTarget.c6: 0x0D};

/// 一块像样的固件：头上有魔数和芯片编号。
Uint8List image(EOtaTarget t, int size, [int seed = 1]) {
  final b = Uint8List.fromList([for (var i = 0; i < size; i++) (i * 7 + seed) & 0xff]);
  if (_chip[t] case final int id) {
    b[0] = 0xE9;
    b[12] = id;
    b[13] = 0;
  }
  return b;
}

Map<String, dynamic> part(EOtaTarget t, String ver, Uint8List b, {P256KeyPair? key, String? url}) => {
  'target': t.wire,
  'ver': ver,
  'size': b.length,
  'sha256': hexEncode(sha256(b)),
  'kid': Kid.ota,
  'sig': hexEncode(
    (key ?? testKey).sign(SignBytes.ota(target: t, version: ver, size: b.length, sha256: sha256(b))),
  ),
  'url': ?url,
};

Map<String, dynamic> head(
  String ver,
  List<Map<String, dynamic>> parts, {
  Map<String, String>? set,
  List<int> proto = const [1, 1],
  String notes = '录音更稳。\n修了几处小毛病。',
}) => {
  'v': 1,
  'product': 'pisen-next',
  'ver': ver,
  'notes': notes,
  'proto': proto,
  'set': set ?? {for (final p in parts) p['target'] as String: p['ver'] as String},
  'parts': parts,
};

Uint8List packBytes(Map<String, dynamic> head, List<Uint8List> body) {
  final h = utf8.encode(jsonEncode(head));
  final out = BytesBuilder()
    ..add('PNPK'.codeUnits)
    ..add(Uint8List(4)..buffer.asByteData().setUint32(0, h.length, Endian.little))
    ..add(h);
  body.forEach(out.add);
  return out.toBytes();
}

/// 一整套 0.2.0：三块都换。
class Kit {
  Kit({this.ver = '0.2.0', this.res = '2', int seed = 1, P256KeyPair? key})
    : body = {
        EOtaTarget.c6: image(EOtaTarget.c6, 1900, seed),
        EOtaTarget.p4: image(EOtaTarget.p4, 4600, seed),
        EOtaTarget.res: image(EOtaTarget.res, 3000, seed),
      },
      _key = key;
  final String ver, res;
  final P256KeyPair? _key;
  final Map<EOtaTarget, Uint8List> body;
  String verOf(EOtaTarget t) => t == EOtaTarget.res ? res : ver;
  List<Map<String, dynamic>> parts({bool url = false}) => [
    for (final e in body.entries)
      part(
        e.key,
        verOf(e.key),
        e.value,
        key: _key,
        url: url ? 'https://dl.example.com/${e.key.wire}.bin' : null,
      ),
  ];
  Uint8List get file => packBytes(head(ver, parts()), [...body.values]);
}

/// 一块要下好几秒的云端。
class SlowCloud extends FakeCloud {
  final got = <String>[];
  @override
  Future<Uint8List> download(
    Uri url, {
    void Function(int done, int total)? onProgress,
    CancelToken? cancel,
  }) async {
    final b = await super.download(url);
    for (var i = 1; i <= 4; i++) {
      await Future<void>.delayed(const Duration(seconds: 1));
      if (cancel?.cancelled ?? false) throw const BrainError('取消', code: 'cancelled');
      onProgress?.call(b.length * i ~/ 4, b.length);
    }
    got.add(url.pathSegments.last);
    return b;
  }
}

class OtaRig {
  /// [diag] = 埋点用真的模块，背夹那边也照样打点，能看诊断页怎么说。
  /// [locked] = 手机重启后还没解锁过，存盘的东西这会儿读不出来。
  OtaRig(
    this.t, {
    OtaRig? after,
    this.style = ApplyStyle.last,
    SlowCloud? slow,
    bool diag = false,
    bool locked = false,
  }) : w = FakeWorld(at: after?.w.now(), real: {if (slow != null) 'cloud', if (diag) 'trace'}) {
    if (slow != null) w.k.cloud = slow;
    if (diag) {
      w.k.trace = d = DiagModule(w.k);
      d!.start();
      w.bus.on_<EvtPullReq>((q) {
        final items = log.skip(q.since).take(q.limit).toList();
        return EvtPullRsp(items: items, next: q.since + items.length, lost: 0);
      });
    }
    if (after != null) {
      w.store.files.addAll(after.w.store.files);
      w.cloud
        ..on = after.w.cloud.on
        ..rsp.addAll(after.w.cloud.rsp)
        ..blobs.addAll(after.w.cloud.blobs);
      // 背夹还是那一台，只是手机上的 App 重开了。
      st = after.st;
      flash = after.flash;
      mark = after.mark;
      staged.addAll(after.staged);
      last = after.last;
      stored = after.stored;
    }
    _wire();
    w.store.locked = locked;
    m = OtaModule(w.k);
    m.start();
    t.flushMicrotasks();
  }
  final FakeAsync t;
  final FakeWorld w;
  DiagModule? d;

  /// 背夹打的点。
  final log = <TraceEvt>[];
  void _evt(String n, {bool ok = true, int? a}) =>
      log.add(TraceEvt(t: w.k.now().millisecondsSinceEpoch, up: st.upS * 1000, n: n, ok: ok, a: a));

  /// 诊断页上「升级」那一行。
  ChainView get chain {
    run(d!.api.events()); // 先把两边的点凑齐
    return d!.api.chains.value.firstWhere((c) => c.id == 'ota');
  }

  late final OtaModule m;
  OtaApi get api => m.api;
  OtaView get v => api.view.value;

  /* ---------- 背夹里面 ---------- */

  ApplyStyle style;
  PushState st = fakeState();

  /// 三个地方现在写着的内容（还没生效的也算）。
  Map<EOtaTarget, Uint8List> flash = {};

  /// 续传记号：一共只有一个，换一块就忘掉上一块的（plat_ota.c 的 ota_mark）。
  ({EOtaTarget t, String sha, int got})? mark;
  final staged = <EOtaTarget, String>{};
  EOtaTarget? last;
  OtaBeginReq? cur;

  /// 存着、每次连上都再推一遍的结果（docs/02 §15）。
  PushOtaEvt? stored;

  /// 新主控开机检查过不了。
  bool sick = false;

  /// 一次最多收这么多字节就断开，演传到一半断线。0 = 不断。
  int cutAfter = 0;

  /// 叫它装，它没听见（线路在这时断了）。
  bool deafOnce = false;

  /// 重启要多久。
  Duration boot = const Duration(seconds: 20);
  Timer? _rebooting;

  /// 每 100 字节要多久。
  Duration tick = const Duration(milliseconds: 100);
  int _op = 100;

  void _wire() {
    final b = w.bus;
    b.state = st;
    b.on_<StateGetReq>((_) => st);
    b.on_<OtaBeginReq>((r) {
      void no(BrainError e) {
        _evt(TraceName.otaBegin, ok: false, a: -11);
        throw e;
      }

      if (st.rec != null) no(const BrainError('录音中', code: ClipErr.recording));
      if (st.batt < 30 && !st.extPower) no(const BrainError('没电', code: ClipErr.lowBatt));
      final sig = hexDecode(r.sig), sha = hexDecode(r.sha256);
      if (!p256Verify(
        testKey.publicKey,
        SignBytes.ota(kid: r.kid, target: r.target, version: r.ver, size: r.size, sha256: sha),
        sig,
      )) {
        no(const BrainError('背夹没认出这台手机，请重新绑定', code: ClipErr.badSig));
      }
      _evt(TraceName.otaBegin, a: r.target.index);
      cur = r;
      final m = mark;
      if (m == null || m.t != r.target || m.sha != r.sha256) {
        mark = (t: r.target, sha: r.sha256, got: 0);
        flash[r.target] = Uint8List(r.size);
        staged.remove(r.target);
      }
      return OtaBeginRsp(xfer: 5, off: mark!.got);
    });
    b.onSend = (xfer, off, data, onProgress, cancel) async {
      final r = cur!;
      final buf = flash[r.target]!;
      for (var i = off; i < data.length;) {
        await Future<void>.delayed(tick);
        if (cancel?.cancelled ?? false) throw const BrainError('取消', code: ClipErr.cancelled);
        if (!b.ready.value) throw const BrainError('断了', code: ClipError.linkLost);
        final n = (i + 100).clamp(0, data.length);
        buf.setRange(i, n, data, i);
        i = n;
        mark = (t: r.target, sha: r.sha256, got: i);
        onProgress?.call(i);
        if (cutAfter > 0 && i >= cutAfter) {
          cutAfter = 0;
          b.down();
          throw const BrainError('断了', code: ClipError.linkLost);
        }
      }
    };
    b.on_<OtaEndReq>((r) {
      final id = _op++, ok = hexEncode(sha256(flash[r.target]!)) == cur!.sha256;
      _evt(TraceName.otaData, a: r.target.index);
      _evt(TraceName.otaVerify, ok: ok, a: ok ? r.target.index : -9);
      if (ok) {
        staged[r.target] = cur!.ver;
        last = r.target;
      } else {
        mark = null;
        b.opResults[id] = const BrainError('内容不对', code: ClipErr.badHash);
      }
      return OtaEndRsp(opId: id);
    });
    b.on_<OtaApplyReq>((_) {
      if (deafOnce) {
        deafOnce = false;
        scheduleMicrotask(b.down);
        throw const BrainError('断了', code: ClipError.linkLost);
      }
      if (staged.isEmpty) throw const BrainError('没有能装的', code: ClipErr.notFound);
      _rebooting = Timer(const Duration(milliseconds: 100), _reboot);
      return OtaApplyReq().parseRsp(const {});
    });
    b.on_<OtaAbortReq>((r) {
      staged.clear();
      mark = null;
      return r.parseRsp(const {});
    });
  }

  FwVersions _with(FwVersions f, EOtaTarget t, String v) => switch (t) {
    EOtaTarget.p4 => f.copyWith(p4: v, core: v),
    EOtaTarget.c6 => f.copyWith(c6: v),
    EOtaTarget.res => f.copyWith(res: v),
  };

  void _reboot() {
    w.bus.down();
    _evt(TraceName.otaApply, a: 100);
    final old = st.fw;
    var f = old;
    final now = style == ApplyStyle.all ? staged.keys.toList() : [last!];
    for (final x in now) {
      f = _with(f, x, staged[x]!);
    }
    final p4 = now.contains(EOtaTarget.p4);
    if (p4 && style == ApplyStyle.last && staged.containsKey(EOtaTarget.c6)) {
      f = f.copyWith(c6: staged[EOtaTarget.c6]);
    }
    final ver = staged[now.last]!;
    if (p4 && sick) {
      // 新版本跑起来又没过检查，退回旧槽：一共重启两次。
      _evt(TraceName.otaTrial, ok: false, a: 3);
      stored = PushOtaEvt(target: EOtaTarget.p4, st: EOtaSt.failed, pct: 0, ver: ver, err: 'trial');
      st = st.copyWith(bootId: st.bootId + 2, bootWhy: EBootWhy.ota, upS: 5);
    } else {
      _evt(TraceName.otaTrial, a: 0);
      stored = PushOtaEvt(target: now.last, st: EOtaSt.done, pct: 100, ver: ver);
      st = st.copyWith(bootId: st.bootId + 1, bootWhy: EBootWhy.ota, upS: 5, fw: f);
    }
    staged.clear();
    mark = null;
    last = null;
    if (boot != Duration.zero) Timer(boot, up);
  }

  /// 中途断电再开机：暂存区里的内容和续传记号还在，「核对过」忘了。
  void powerCut() {
    _rebooting?.cancel();
    w.bus.down();
    staged.clear();
    last = null;
    st = st.copyWith(bootId: st.bootId + 1, bootWhy: EBootWhy.powerOn, upS: 5);
  }

  void up() {
    w.bus.up(st);
    final s = stored;
    if (s != null) w.bus.push(s);
    t.flushMicrotasks();
  }

  void down() {
    w.bus.down();
    t.flushMicrotasks();
  }

  /// 背夹状态变了，推一条。
  void change(PushState s) {
    st = s;
    if (w.bus.ready.value) w.bus.push(s);
    t.flushMicrotasks();
  }

  Object? run(Future<Object?> f, [Duration d = const Duration(milliseconds: 50)]) {
    Object? out = '还没有结果';
    f.then((v) => out = v, onError: (Object e) => out = e);
    t.elapse(d);
    return out;
  }

  /// 快进到某件事发生。十分钟还没发生就是测试本身不对。
  void until(bool Function() ok) {
    for (var i = 0; i < 12000; i++) {
      if (ok()) return;
      t.elapse(const Duration(milliseconds: 50));
    }
    throw StateError('等了十分钟也没发生');
  }

  Map<String, dynamic> get saved =>
      jsonDecode(utf8.decode(w.store.files['ota.json']!)) as Map<String, dynamic>;
  Iterable<String> get parts => w.store.files.keys.where((f) => f.startsWith('ota/'));
  String get fw => '${st.fw.p4} ${st.fw.c6} ${st.fw.res}';
}

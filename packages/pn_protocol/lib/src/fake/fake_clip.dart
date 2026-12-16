/// 用 Dart 写的假背夹。模拟器（firmware/sim）没好之前，App 和大脑拿它开发、测试。
///
/// 配对、绑定、会话、应答和重发、传文件、放音、局域网直连照 docs/02-协议.md 认真做；
/// 其余操作只有「收下、存着、能读回来」的样子，不要拿它证明业务对不对。
/// 它不检查字段，也不说 bad_op：要看背夹拒绝时怎么办，用 [FakeClip.on] 抛一个 [FakeErr]。
library;

import 'dart:async';
import 'dart:collection';
import 'dart:convert';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import '../bind.dart' show BindRecord;
import '../bytes.dart';
import '../crc.dart';
import '../crypto.dart';
import '../dev_info.dart';
import '../frame.dart';
import '../gen/diag.g.dart';
import '../gen/messages.g.dart';
import '../lan_record.dart';
import '../link.dart';
import '../links/memory_link.dart';
import '../ogg_opus.dart';
import '../outer.dart';
import '../sign.dart';

part 'fake_conn.dart';

/// 在 [FakeClip.on] 里抛它，背夹就回这个错误。
class FakeErr implements Exception {
  const FakeErr(this.code);
  final String code;
}

/// 放过的一段声音。
class FakePlay {
  FakePlay._(this.id, this.kind, this.text);
  final int id;
  final EPlayKind kind;
  final String? text;
  final List<Uint8List> packets = [];
  int lost = 0;
  EPlaySt? end;

  /// 手机最多比实时早送了多少毫秒，也就是背夹至少要留多大的缓冲。
  int maxAheadMs = 0;
  int _endAt = 0;
}

class FakeRec {
  FakeRec(this.item, this.segs, {List<RecMark>? marks}) : marks = marks ?? [];
  RecItem item;

  /// 每段一个完整的 Ogg Opus 文件。
  final List<Uint8List> segs;
  final List<RecMark> marks;
  final Set<int> acked = {};
}

class _Out {
  _Out(this.data, this.openAt) : sent = openAt, acked = openAt;
  final Uint8List data;
  final int openAt;
  int sent, acked;
}

class _Ota {
  _Ota(this.req);
  OtaBeginReq req;
  final BytesBuilder buf = BytesBuilder();
  int xfer = 0, openAt = 0, acked = 0, crc = 0;
}

typedef FakeOp = FutureOr<Map<String, dynamic>?> Function(Map<String, dynamic> req);

class FakeClip {
  /// [kidKeys]：云端公钥（kid 1、2）和升级公钥（kid 3）。不给 kid 3 就不验升级包的签名。
  FakeClip({
    this.deviceId = 'PSN-4E1A-07C2',
    Uint8List? deviceKey,
    this.localIssuer = true,
    this.kidKeys = const {},
    DateTime Function()? now,
  }) : deviceKey = deviceKey ?? sha256(utf8.encode('fake clip $deviceId')),
       now = now ?? DateTime.now;

  final String deviceId;
  final Uint8List deviceKey;
  final bool localIssuer;
  final Map<int, Uint8List> kidKeys;
  final DateTime Function() now;

  /* ---------------- 注入故障 ---------------- */

  /// 背夹发出的每一帧都从这里过：返回空 = 丢掉，两份 = 重复，改过的 = 坏帧。[onRx] 是反方向。
  List<Uint8List> Function(int chan, Uint8List frame)? onTx, onRx;

  /// 这些操作照样执行，但不应答。
  final Set<String> mute = {};

  /// 应答晚多久。
  Duration delay = Duration.zero;

  /// 读 dev_info 时先回几次「等一下」。
  int notReady = 0;

  /// auth 回一个错的证明，装作是另一台背夹。
  bool lieAboutAuth = false;

  /// 自己接管某个操作：返回 data，抛 [FakeErr] 回错误。
  final Map<String, FakeOp> on = {};

  /// 直接塞一帧给手机，不经过 [onTx]。
  void inject(int chan, Uint8List frame) {
    for (final c in _conns) {
      c.end.tx(chan, frame);
    }
  }

  /// 掐断所有连接。
  void cut([String why = '信号没了']) {
    for (final c in _conns.toList()) {
      c.close(why);
    }
  }

  /* ---------------- 背夹旁边的人 ---------------- */

  /// 屏上出了六位数，按不按 ✓。不给就当作按了。
  Future<bool> Function(int code)? onNumber;

  /* ---------------- 状态，测试可以直接看、直接改 ---------------- */

  EBindSt st = EBindSt.unbound;
  Uint8List? bindId;
  Uint8List? _bindKey, _pub;
  String acct = '', phoneName = '', phoneId = '';
  final Set<String> _bonds = {};
  EndedProof? ended;
  int _endedCtr = 0;
  Timer? _pendingTimer;

  String fw = '0.1.0';
  int bootId = 1, batt = 80;
  bool timeOk = false, extPower = false;
  Set<String> caps = {'sd', 'screen', 'touch', 'nfc', 'mic', 'spk', 'wifi', 'ancs', 'lan', 'local_issuer'};
  ClipRevs revs = const ClipRevs(cal: 0, todo: 0, set: 0, badge: 0, call: 0);

  /// 收到的业务请求，按先后。
  final List<({String op, Map<String, dynamic> req})> calls = [];
  int dupRequests = 0;

  final Map<String, dynamic> settings = {'bri': 60, 'vol': 60, 'lang': 'zh'};
  final Map<String, dynamic> callCfg = {'popup': true, 'answer_when': 'never'};
  final Map<String, ClipEvent> events = {};
  final Map<String, Todo> todos = {};
  final Map<String, PushCard> cards = {};
  final Map<String, TalkLine> talks = {};
  List<TrackItem> tracks = [];
  final Map<String, ActPutReq> acts = {};
  RideInfo? ride;
  PriceInfo? price;
  BadgeInfo? badge;
  final Map<String, FakeRec> recs = {}, trash = {};
  final Map<String, MinutesPutReq> minutes = {};
  final Map<(String, int), TextPutReq> pages = {};
  final List<FakePlay> plays = [];
  final Map<String, String?> wifi = {};
  WifiNet net = const WifiNet(st: EWifiSt.idle);

  /// `file_open` 除录音外还能取到的文件，键是 `src/id/file`。
  final Map<String, Uint8List> files = {};

  /// 产线锁定过。
  bool locked = false;

  /// 现在的画面，480 宽的 RGB565。
  Uint8List shot = Uint8List(480 * 600 * 2);

  /// 升级收完、校验过的包。
  final Map<EOtaTarget, Uint8List> otaReady = {};
  FakeRec? _live;
  Timer? _levels;

  final List<_Conn> _conns = [];
  ServerSocket? _lanPort;

  bool get online => _main != null;
  _Conn? get _main => _conns.where((c) => c.authed && !c.end.isLan).lastOrNull;

  /* ---------------- 连接 ---------------- */

  /// 手机连上来。状态跨连接保留，所以可以断了再连。
  MemoryLink connect({String? ltk, int maxFrame = 244, Future<bool> Function(int code)? confirmNumber}) {
    final (link, end) = MemoryLink.pair(maxFrame: maxFrame, ltk: ltk, confirmNumber: confirmNumber);
    attach(end);
    return link;
  }

  /// 接一条别的线路。
  void attach(ClipEnd end) => _conns.add(_Conn(this, end));

  /// 开一个本机端口，协议和模拟器一样，用 [TcpLink] 连。
  Future<ServerSocket> serve({int port = 0}) async {
    final s = await ServerSocket.bind(InternetAddress.loopbackIPv4, port);
    s.listen((c) => attach(_SocketEnd(c)));
    return s;
  }

  void _gone(_Conn c) {
    _conns.remove(c);
    if (_main == null) _levels?.cancel();
    if (_bulkConn == null) _outs.clear();
  }

  /// 直接变成已经绑好的，跳过配对和绑定。返回手机该存着的记录，和连接时要带的链路密钥。
  ({BindRecord rec, String ltk}) preBound({String acct = '138****0000', String phoneName = 'iPhone'}) {
    _forget();
    this
      ..acct = acct
      ..phoneName = phoneName
      ..st = EBindSt.bound
      ..bindId = randomBytes(16)
      .._bindKey = randomBytes(32);
    final ltk = hexEncode(randomBytes(16));
    _bonds.add(ltk);
    final rec = BindRecord(
      deviceId: deviceId,
      bindId: bindId!,
      bindKey: _bindKey!,
      proof: Proof.bind(deviceKey, deviceId, bindId!),
      committed: true,
    );
    return (rec: rec, ltk: ltk);
  }

  void _onSession(_Conn c) {
    unawaited(c.push(state().toJson(), needAck: false));
    unawaited(_flush());
  }

  /* ---------------- 推送 ---------------- */

  static const Set<String> _keep = {'todo_op', 'card_ack', 'rec_evt', 'mtodo_add'};
  final Queue<ClipPush> outbox = Queue();
  bool _flushing = false;

  /// 推一条给手机。要应答的返回送没送到；断线时 keep 类的先留着，连上后按顺序补发。
  Future<bool> push(ClipPush p) async {
    if (_keep.contains(p.type)) {
      outbox.add(p);
      await _flush();
      return !outbox.contains(p);
    }
    return await (_main ?? _lan)?.push(p.toJson(), needAck: p.needAck) ?? false;
  }

  Future<void> _flush() async {
    if (_flushing) return;
    _flushing = true;
    while (outbox.isNotEmpty) {
      final p = outbox.first;
      if (!(await _main?.push(p.toJson(), needAck: true) ?? false)) break;
      outbox.remove(p);
    }
    _flushing = false;
  }

  /// 推一条不在协议里的，装作固件比 App 新。
  Future<bool> pushRaw(Map<String, dynamic> body, {bool needAck = false}) async =>
      await _main?.push(body, needAck: needAck) ?? false;

  PushState state() => PushState(
    bootId: bootId,
    bootWhy: EBootWhy.powerOn,
    upS: 60,
    batt: batt,
    battMv: 3900,
    extPower: extPower,
    low: batt < 10,
    screen: true,
    net: net,
    fs: fsInfo(),
    fw: FwVersions(p4: fw, c6: fw, res: fw, core: fw),
    rec: _live?.item.id,
    ancs: caps.contains('ancs'),
    timeOk: timeOk,
    revs: revs,
    pending: outbox.length,
  );

  /* ---------------- 说话 ---------------- */

  int _stream = 0, _seq = 0;

  /// 按住 AI 键说一句。[lose] 是半路丢掉的第几包（从 0 数）。返回 req_id。
  Future<String> speak(
    List<Uint8List> packets, {
    EVoiceKind kind = EVoiceKind.ask,
    String? cardId,
    String? recId,
    int? recMs,
    bool cancelled = false,
    Set<int> lose = const {},
  }) async {
    final s = _stream = _stream % 255 + 1;
    final id = 'ai-$bootId-${++_seq}';
    final begin = push(
      PushAiBegin(
        reqId: id,
        stream: s,
        kind: kind,
        cardId: cardId,
        recId: recId,
        recMs: recMs,
        at: now().millisecondsSinceEpoch ~/ 1000,
      ),
    );
    for (final (i, p) in packets.indexed) {
      if (!lose.contains(i)) _bulk(sliceVoice(p, stream: s, seq: i, maxFrame: _bulkMax));
    }
    final end = push(PushAiEnd(reqId: id, ms: packets.length * Lim.opusFrameMs, cancelled: cancelled));
    await Future.wait([begin, end]);
    return id;
  }

  /* ---------------- 大数据 ---------------- */

  _Conn? get _lan => _conns.where((c) => c.end.isLan).lastOrNull;

  /// 和固件一样：有局域网直连就走那边，哪怕请求是从蓝牙来的。
  _Conn? get _bulkConn => _lan ?? _main;
  int get _bulkMax => _bulkConn?.end.maxFrame ?? 244;
  void _bulk(Iterable<Uint8List> frames) {
    for (final f in frames) {
      _bulkConn?.raw(Chan.bulkTx, f);
    }
  }

  final Map<int, _Out> _outs = {};
  int _xfer = 0;
  _Ota? _ota;

  /// 还没送完的文件有几个。
  int get transfersOpen => _outs.length;

  /// 断线后留着的半截升级包收到哪了。
  int get otaGot => _ota?.buf.length ?? 0;

  void _pump(int xfer) {
    final o = _outs[xfer];
    if (o == null) return;
    final room = min(o.acked + Lim.xferWindow, o.data.length);
    do {
      if (o.sent >= room && o.data.isNotEmpty && o.sent > o.openAt) return;
      final to = min(o.sent + _bulkMax - kFrameHead, room);
      final part = Uint8List.sublistView(o.data, o.sent, to);
      _bulk([fileFrame(xfer, o.sent, part, last: to == o.data.length)]);
      o.sent = to;
    } while (o.sent < room);
  }

  void _xferEnd(int xfer, {required bool ok, int size = 0, int crc = 0, String? err}) {
    unawaited(push(PushXferEnd(xfer: xfer, ok: ok, size: size, crc32: crc, err: err)));
  }

  void _onAck(XferAckReq a) {
    final o = _outs[a.xfer] ?? (throw const FakeErr(ClipErr.notFound));
    if (a.off < o.acked || a.off > o.sent) return;
    final crc = crc32(Uint8List.sublistView(o.data, o.openAt, a.off));
    if (a.crc32 != null && a.crc32 != crc) {
      _outs.remove(a.xfer);
      return _xferEnd(a.xfer, ok: false, size: o.data.length, crc: crc, err: ClipErr.badHash);
    }
    o.acked = a.off;
    if (a.off == o.data.length) {
      _outs.remove(a.xfer);
      _xferEnd(a.xfer, ok: true, size: o.data.length, crc: crc);
    } else {
      _pump(a.xfer);
    }
  }

  void _onBulk(_Conn c, FrameItem it) {
    switch (it) {
      case final VoicePacket v:
        final p = plays.where((p) => p.id == v.stream && p.end == null).lastOrNull;
        if (p == null) return;
        p.packets.add(v.data);
        p.lost += v.lost;
        final t = now().millisecondsSinceEpoch;
        p._endAt = max(p._endAt, t) + opusPacketMs(v.data).round();
        p.maxAheadMs = max(p.maxAheadMs, p._endAt - t);
      case final FileChunk f when f.xfer == _ota?.xfer:
        _otaChunk(_ota!, f);
      default:
    }
  }

  void _otaChunk(_Ota o, FileChunk f) {
    final at = o.buf.length;
    if (f.off < at) return;
    if (f.off > at) {
      o.xfer = 0;
      return _xferEnd(f.xfer, ok: false, size: at, crc: o.crc, err: ClipErr.io);
    }
    o.buf.add(f.data);
    o.crc = crc32(f.data, o.crc);
    final n = o.buf.length;
    if (n - o.acked >= Lim.xferWindow ~/ 2 || n == o.req.size) {
      o.acked = n;
      unawaited(push(PushXferAck(xfer: f.xfer, off: n, crc32: o.crc)));
    }
  }

  void _stopPlay(EPlaySt why) {
    for (final p in plays.where((p) => p.end == null)) {
      p.end = why;
      unawaited(push(PushPlayEvt(playId: p.id, st: why, lost: p.lost)));
    }
  }

  /* ---------------- 绑定 ---------------- */

  Map<String, dynamic> _devInfo(_Conn c) => {
    'v': 1,
    'id': deviceId,
    'model': 'PN1',
    'hw': 'V3',
    'fw': fw,
    'proto': kProtoVersion,
    'st': st.wire,
    'chal': hexEncode(c.chal),
    'auth': hexEncode(Proof.info(deviceKey, deviceId, c.chal)),
    if (bindId != null) 'bid': hexEncode(bindId!),
    if (localIssuer) 'li': 1,
    'dev': 1,
    if (ended case final EndedProof e) 'ended': {'why': e.why.wire, 'bid': e.bindId, 'ctr': e.ctr, 'mac': e.mac},
  };

  Map<String, dynamic> get bindState => {
    'st': st.wire,
    if (bindId != null) 'bid': hexEncode(bindId!),
    'acct': acct,
    'pn': phoneName,
    'ancs': st == EBindSt.bound && caps.contains('ancs') ? 1 : 0,
    'bonds': _bonds.length,
  };

  /// 绑定状态变了主动说一声，比如 iPhone 通知刚被允许。
  void notifyBindState() => _main?.json(Chan.bindState, bindState);

  void _evt(_Conn c, String op, String code, {Uint8List? bid, Uint8List? mac}) => c.json(Chan.bindEvt, {
    'op': op,
    'code': code,
    if (bid != null) 'bid': hexEncode(bid),
    if (mac != null) 'mac': hexEncode(mac),
  });

  /// 验一条签名。返回内容，或错误码。
  (SignedContent?, String) _verify(Map<String, dynamic> j, Set<int> typs, {Uint8List? pub}) {
    final t = hexTryDecode(j['t']), s = hexTryDecode(j['s'], length: 64);
    final c = t == null ? null : SignedContent.parse(t);
    if (c == null || s == null || !typs.contains(c.typ) || c.deviceId != deviceId) return (null, 'SIG_BAD');
    final key = c.kid == Kid.local ? (localIssuer ? pub : null) : kidKeys[c.kid];
    return key != null && p256Verify(key, t!, s) ? (c, 'OK') : (null, 'SIG_BAD');
  }

  void _signed(_Conn c, Map<String, dynamic> j) {
    final (cmd, code) = _verify(j, {SignTyp.unbind, SignTyp.swap, SignTyp.rekey}, pub: _pub);
    final typ = cmd?.typ ?? (hexTryDecode(j['t'])?.elementAtOrNull(3) ?? 0);
    final op = switch (typ) {
      SignTyp.swap => 'swap',
      SignTyp.rekey => 'rekey',
      _ => 'unbind',
    };
    final bid = bindId;
    // 没绑定就没有本机签发方的公钥，验签必然不过；先说没绑定，手机才知道怎么办
    if (bid == null || st == EBindSt.unbound) return _evt(c, op, 'NOT_BOUND');
    if (cmd == null) return _evt(c, op, code);
    if (!bytesEqual(cmd.bindId!, bid)) return _evt(c, op, 'NOT_BOUND');
    if (typ == SignTyp.unbind) {
      _evt(c, op, 'OK', bid: bid, mac: Proof.unbind(deviceKey, deviceId, bid, cmd.cmdId!));
      st = EBindSt.unbinding;
      // 晚一拍再清，让证明先发出去
      Timer(const Duration(milliseconds: 50), () => wipe(EEndedWhy.unbind));
      return;
    }
    if (c.chalUsed || !bytesEqual(cmd.chal!, c.chal)) return _evt(c, op, 'TOKEN_REPLAY');
    if (c.chalExpired) return _evt(c, op, 'TOKEN_EXPIRED');
    c.chalUsed = true;
    c.openWindow(op, cmd.newBindId!);
    _evt(c, op, 'OK');
  }

  void _bindReq(_Conn c, Map<String, dynamic> j) {
    if (hexTryDecode(j['commit'], length: 16) case final Uint8List bid) {
      if (bindId == null || !bytesEqual(bid, bindId!)) return _evt(c, 'commit', 'NOT_BOUND');
      _pendingTimer?.cancel();
      st = EBindSt.bound;
      return _evt(c, 'commit', 'OK', bid: bid);
    }
    final key = hexTryDecode(j['k'], length: 32);
    if (hexTryDecode(j['nb'], length: 16) case final Uint8List nb) {
      final op = c.renewOp;
      if (!c.window || c.newBindId == null || !bytesEqual(nb, c.newBindId!)) return _evt(c, op, 'TOKEN_EXPIRED');
      if (key == null) return _evt(c, op, 'SIG_BAD');
      _hold(nb, key, j);
      c.newBindId = null;
      // 换了手机，别的手机的配对都不认了
      _bonds.removeWhere((k) => k != c.ltk);
      return _evt(c, op, 'OK', bid: nb, mac: Proof.bind(deviceKey, deviceId, nb));
    }
    final pub = hexTryDecode(j['pub'], length: 64);
    if (st == EBindSt.bound || st == EBindSt.unbinding) return _evt(c, 'bind', 'BUSY_BOUND');
    if (batt < 10 && !extPower) return _evt(c, 'bind', 'LOW_BATT');
    final t = SignedContent.parse(hexTryDecode(j['t']) ?? Uint8List(0));
    if (t == null || t.typ != SignTyp.token || t.deviceId != deviceId) return _evt(c, 'bind', 'SIG_BAD');
    if (c.chalUsed || !bytesEqual(t.chal!, c.chal)) return _evt(c, 'bind', 'TOKEN_REPLAY');
    if (c.chalExpired) return _evt(c, 'bind', 'TOKEN_EXPIRED');
    final (ok, code) = _verify(j, {SignTyp.token}, pub: pub);
    if (ok == null || key == null) return _evt(c, 'bind', code == 'OK' ? 'SIG_BAD' : code);
    c.chalUsed = true;
    acct = ok.acctMask;
    _pub = ok.kid == Kid.local ? pub : null;
    ended = null;
    _hold(ok.bindId!, key, j);
    st = EBindSt.pending;
    _pendingTimer?.cancel();
    _pendingTimer = Timer(const Duration(minutes: 10), _forget);
    _evt(c, 'bind', 'OK', bid: bindId, mac: Proof.bind(deviceKey, deviceId, bindId!));
  }

  void _hold(Uint8List bid, Uint8List key, Map<String, dynamic> j) {
    bindId = bid;
    _bindKey = key;
    phoneId = '${j['pid'] ?? ''}';
    phoneName = '${j['pn'] ?? ''}';
  }

  void _forget() {
    _pendingTimer?.cancel();
    st = EBindSt.unbound;
    bindId = _bindKey = _pub = null;
    acct = phoneName = phoneId = '';
    _bonds.clear();
  }

  /// 解绑或恢复出厂：留下结束证明，清空，断开。
  void wipe(EEndedWhy why) {
    final bid = bindId;
    if (bid != null) {
      ended = EndedProof(
        why: why,
        bindId: hexEncode(bid),
        ctr: ++_endedCtr,
        mac: hexEncode(Proof.ended(deviceKey, deviceId, bid, why, _endedCtr)),
      );
      unawaited(push(PushResetNotify(ended: ended!)));
    }
    _forget();
    for (final m in <Map<Object?, Object?>>[events, todos, cards, talks, acts, recs, trash, minutes, pages, wifi]) {
      m.clear();
    }
    tracks = [];
    plays.clear();
    outbox.clear();
    ride = null;
    price = null;
    badge = null;
    _live = null;
    revs = const ClipRevs(cal: 0, todo: 0, set: 0, badge: 0, call: 0);
    // 让 reset_notify 先出去
    Timer(const Duration(milliseconds: 50), () => cut('清空了'));
  }

  /// 断电再开机。
  void reboot() {
    bootId++;
    cut('重启');
  }

  /* ---------------- 录音 ---------------- */

  String _recId() {
    final t = now(), tail = hexEncode(randomBytes(2));
    String two(int n) => '$n'.padLeft(2, '0');
    return timeOk
        ? 'r${two(t.year % 100)}${two(t.month)}${two(t.day)}-${two(t.hour)}${two(t.minute)}-$tail'
        : 'r0-$bootId-$tail';
  }

  /// 一段假的 Ogg Opus，内容是占位的，长度是真的。
  static Uint8List fakeOgg(int seconds, {int seed = 1}) {
    final r = Random(seed);
    return muxOggOpus([
      for (var i = 0; i < seconds * 1000 ~/ Lim.opusFrameMs; i++) fakeOpus(60 + r.nextInt(120), r),
    ], packetsPerPage: 17);
  }

  /// 一个假的 60 ms Opus 包：头字节是对的，内容是乱数。
  static Uint8List fakeOpus(int n, [Random? r]) {
    final rnd = r ?? Random(n);
    return Uint8List.fromList([0x58, for (var i = 1; i < n; i++) rnd.nextInt(256)]);
  }

  /// 放一场录好的。[seconds] 按 60 秒一段切。
  FakeRec addRec({String? id, String title = '产品评审', int seconds = 65, ERecKind kind = ERecKind.meeting, DateTime? start}) {
    final key = id ?? _recId();
    final segs = [
      for (var left = seconds, i = 0; left > 0; left -= 60, i++) fakeOgg(min(left, 60), seed: key.hashCode + i),
    ];
    final r = FakeRec(
      RecItem(
        id: key,
        kind: kind,
        title: title,
        start: (start ?? now()).millisecondsSinceEpoch ~/ 1000,
        clock: true,
        durMs: seconds * 1000,
        state: ERecState.saved,
        end: ERecEnd.user,
        segs: segs.length,
        bytes: segs.fold<int>(0, (a, b) => a + b.length),
        marks: 0,
        audio: EAudioWhere.clip,
        acked: 0,
      ),
      segs,
    );
    return recs[key] = r;
  }

  /// 开始录音，等于在背夹上按住左键。
  RecItem startRec({String? title, String? eventId}) {
    if (_live != null) throw const FakeErr(ClipErr.recording);
    final r = FakeRec(
      RecItem(
        id: _recId(),
        kind: ERecKind.meeting,
        title: title ?? '新录音',
        start: now().millisecondsSinceEpoch ~/ 1000,
        clock: timeOk,
        durMs: 0,
        state: ERecState.recording,
        eventId: eventId,
      ),
      [],
    );
    _live = recs[r.item.id] = r;
    unawaited(push(PushRecEvt(rec: r.item)));
    return r.item;
  }

  /// 停止录音，当作录了 [seconds] 秒。每段先推 rec_seg，再推 rec_evt(saved)。
  RecItem stopRec({int seconds = 65}) {
    final live = _live ?? (throw const FakeErr(ClipErr.notFound));
    _live = null;
    final done = addRec(id: live.item.id, title: live.item.title, seconds: seconds);
    done.marks.addAll(live.marks);
    done.item = done.item.copyWith(start: live.item.start, eventId: live.item.eventId, marks: live.marks.length);
    for (final s in _segments(done)) {
      unawaited(push(PushRecSeg(id: done.item.id, seg: s)));
    }
    unawaited(push(PushRecEvt(rec: done.item)));
    return done.item;
  }

  List<RecSegment> _segments(FakeRec r) => [
    for (final (i, b) in r.segs.indexed)
      RecSegment(
        n: i + 1,
        t0Ms: i * Lim.recSegMs,
        durMs: min(Lim.recSegMs, r.item.durMs - i * Lim.recSegMs),
        bytes: b.length,
        crc32: crc32(b),
      ),
  ];

  static String segName(int n) => 'seg_${'$n'.padLeft(4, '0')}';

  FsInfo fsInfo() {
    const total = 240 * 1024 * 1024;
    int kb(Iterable<FakeRec> l) => l.fold(0, (a, r) => a + (r.item.bytes ?? 0)) ~/ 1024;
    final used = kb(recs.values), gone = kb(trash.values);
    return FsInfo(
      st: caps.contains('sd') ? EFsState.ok : EFsState.none,
      total: total,
      free: total - used - gone,
      rec: used,
      text: 0,
      trash: gone,
      export: 0,
      log: 0,
      freeMin: (total - used - gone) ~/ 180,
      unsynced: recs.values.where((r) => r.acked.length < r.segs.length).length,
      cleanable: kb(recs.values.where((r) => r.segs.isNotEmpty && r.acked.length == r.segs.length)),
    );
  }

  /* ---------------- 各个操作 ---------------- */

  int _opId = 0;

  /// 慢操作：先回 op_id，应答出去以后再推 op_done。
  (Map<String, dynamic>, void Function()?) _slow(String op, {String? err, String? text, void Function()? act}) {
    final id = ++_opId;
    return (
      {'op_id': id},
      () {
        act?.call();
        unawaited(push(PushOpDone(opId: id, op: op, ok: err == null, err: err, text: text)));
      },
    );
  }

  void _sync<T>(Map<String, T> live, Map<String, T> stage, bool full, bool first, bool more, Map<String, T> items, List<String>? del) {
    if (!full) {
      live.addAll(items);
      del?.forEach(live.remove);
      return;
    }
    if (first) stage.clear();
    stage.addAll(items);
    if (more) return;
    // 最后一批到了才整体换上，中途断了旧的还在
    live
      ..clear()
      ..addAll(stage);
    stage.clear();
  }

  final Map<String, ClipEvent> _evStage = {};
  final Map<String, Todo> _tdStage = {};

  (List<T>, String?) _page<T>(List<T> all, String Function(T) id, String? cursor, int limit, int cap) {
    final from = cursor == null ? 0 : all.indexWhere((x) => id(x) == cursor) + 1;
    final n = min(limit == 0 ? cap : limit, cap);
    final part = all.skip(from).take(n).toList();
    return (part, from + part.length < all.length ? id(part.last) : null);
  }

  FakeRec _rec(String id) => recs[id] ?? (throw const FakeErr(ClipErr.notFound));

  Future<(Map<String, dynamic>, void Function()?)> _handle(_Conn c, String op, Map<String, dynamic> j) async {
    const none = <String, dynamic>{};
    (Map<String, dynamic>, void Function()?) ok([Map<String, dynamic> data = none, void Function()? then]) =>
        (data, then);

    switch (op) {
      case 'time_set':
        timeOk = true;
        return ok();
      case 'state_get':
        return ok(state().toJson()..remove('type'));
      case 'settings_get':
        return ok({'set': settings, 'call': callCfg});
      case 'settings_set':
        if (j['set'] case final Map<String, dynamic> m) settings.addAll(m);
        if (j['call'] case final Map<String, dynamic> m) callCfg.addAll(m);
        final given = settings['rev'];
        final rev = given is int && given > revs.set ? given : revs.set + 1;
        settings['rev'] = rev;
        revs = revs.copyWith(set: rev);
        return ok({'rev': rev});
      case 'power':
        return ok(none, () => Timer(const Duration(milliseconds: 100), reboot));

      case 'cal_sync':
        final r = CalSyncReq.fromJson(j);
        _sync(events, _evStage, r.full, r.first, r.more, {for (final e in r.events) e.id: e}, r.del);
        if (!r.more) revs = revs.copyWith(cal: r.rev);
        return ok({'rev': revs.cal, 'n': events.length});
      case 'track_put':
        tracks = TrackPutReq.fromJson(j).items;
        return ok();
      case 'todo_sync':
        final r = TodoSyncReq.fromJson(j);
        _sync(todos, _tdStage, r.full, r.first, r.more, {for (final t in r.items) t.id: t}, r.del);
        if (!r.more) revs = revs.copyWith(todo: r.rev);
        return ok({'rev': revs.todo, 'n': todos.length});
      case 'todo_pull':
        final r = TodoPullReq.fromJson(j);
        final all = todos.values.toList()..sort((a, b) => a.id.compareTo(b.id));
        final (items, next) = _page(all, (t) => t.id, r.cursor, r.limit, 8);
        return ok(TodoPullRsp(items: items, next: next).toJson());

      case 'card_put':
        final card = CardPutReq.fromJson(j).card;
        final old = cards[card.id];
        if (old == null || card.rev >= old.rev) cards[card.id] = card;
        return ok();
      case 'card_del':
        cards.remove(j['id']);
        return ok();
      case 'card_list':
        return ok({'ids': cards.keys.take(Lim.cardsMax).toList()});
      case 'talk_put':
        for (final t in TalkPutReq.fromJson(j).items) {
          talks[t.id] = t;
        }
        return ok();
      case 'act_put':
        final a = ActPutReq.fromJson(j);
        acts[a.actId] = a;
        return ok();
      case 'ride_put':
        ride = RidePutReq.fromJson(j).ride;
        return ok();
      case 'price_put':
        price = PricePutReq.fromJson(j).price;
        return ok();
      case 'badge_set':
        badge = BadgeSetReq.fromJson(j).badge;
        revs = revs.copyWith(badge: badge!.rev);
        return ok();

      case 'play_begin':
        final r = PlayBeginReq.fromJson(j);
        if (!caps.contains('spk')) throw const FakeErr(ClipErr.notSupported);
        if (_live != null) throw const FakeErr(ClipErr.recording);
        _stopPlay(EPlaySt.stopped);
        c.parser(Chan.bulkRx).resetVoice(r.playId);
        plays.add(FakePlay._(r.playId, r.kind, r.text));
        return ok(none, () => unawaited(push(PushPlayEvt(playId: r.playId, st: EPlaySt.started))));
      case 'play_end':
        final p = plays.where((p) => p.id == j['play_id'] && p.end == null).lastOrNull;
        if (p == null) throw const FakeErr(ClipErr.notFound);
        final left = max(0, p._endAt - now().millisecondsSinceEpoch);
        return ok(none, () {
          Timer(Duration(milliseconds: left), () {
            if (p.end == null) _stopPlay(EPlaySt.done);
          });
        });
      case 'play_stop':
        return ok(none, () => _stopPlay(EPlaySt.stopped));

      case 'rec_ctl':
        final r = RecCtlReq.fromJson(j);
        switch (r.do_) {
          case ERecDo.start:
            if (!caps.contains('mic')) throw const FakeErr(ClipErr.notSupported);
            final it = startRec(title: r.title, eventId: r.eventId);
            return ok({'id': it.id, 'state': it.state.wire});
          case ERecDo.stop:
            final it = stopRec();
            return ok({'id': it.id, 'state': it.state.wire});
          case ERecDo.mark:
            final live = _live ?? (throw const FakeErr(ClipErr.notFound));
            final m = RecMark(ms: 1000 * (live.marks.length + 1), kind: EMarkKind.mark);
            live.marks.add(m);
            return ok({'id': live.item.id}, () => unawaited(push(PushRecMark(id: live.item.id, mark: m))));
          case ERecDo.cancel:
            recs.remove(_live?.item.id ?? (throw const FakeErr(ClipErr.notFound)));
            _live = null;
            return ok();
        }
      case 'rec_watch':
        _levels?.cancel();
        if (j['on'] == true) {
          var s = 0;
          _levels = Timer.periodic(const Duration(seconds: 1), (_) {
            final id = _live?.item.id;
            if (id != null) unawaited(push(PushRecLevel(id: id, ms: ++s * 1000, db: -30 - s % 5)));
          });
        }
        return ok();
      case 'mark_put':
        final r = MarkPutReq.fromJson(j);
        final marks = _rec(r.id).marks;
        final i = marks.indexWhere((m) => m.ms == r.ms && m.kind == r.kind);
        final m = RecMark(ms: r.ms, kind: r.kind, text: r.text);
        i < 0 ? marks.add(m) : marks[i] = m;
        return ok();
      case 'rec_list':
        final r = RecListReq.fromJson(j);
        final all = recs.values.map((x) => x.item).where((x) => r.kind == null || x.kind == r.kind).toList()
          ..sort((a, b) => b.start != a.start ? b.start - a.start : b.id.compareTo(a.id));
        final (items, next) = _page(all, (x) => x.id, r.cursor, r.limit, 10);
        return ok(RecListRsp(items: items, next: next).toJson());
      case 'rec_get':
        final r = RecGetReq.fromJson(j);
        final rec = _rec(r.id);
        final from = max(1, r.segFrom ?? 1);
        final segs = _segments(rec).where((s) => s.n >= from).toList();
        return ok(
          RecGetRsp(
            rec: rec.item,
            segs: segs.take(60).toList(),
            marks: from == 1 ? rec.marks.take(40).toList() : const [],
            more: segs.length > 60,
          ).toJson(),
        );
      case 'rec_ack':
        final r = RecAckReq.fromJson(j);
        final rec = _rec(r.id);
        if (r.seg < 1 || r.seg > rec.segs.length) throw const FakeErr('bad_field:seg');
        if (crc32(rec.segs[r.seg - 1]) != r.crc32) throw const FakeErr(ClipErr.badHash);
        rec.acked.add(r.seg);
        final all = rec.acked.length == rec.segs.length;
        rec.item = rec.item.copyWith(acked: rec.acked.length, audio: all ? EAudioWhere.both : null);
        return ok({'acked': rec.acked.length});
      case 'rec_rename':
        final r = _rec('${j['id']}');
        r.item = r.item.copyWith(title: '${j['title']}');
        return ok();
      case 'rec_remove':
        final r = _rec('${j['id']}');
        recs.remove(r.item.id);
        if (j['hard'] != true) trash[r.item.id] = r;
        return ok();
      case 'rec_state_put':
        final r = RecStatePutReq.fromJson(j);
        _rec(r.id).item = _rec(r.id).item.copyWith(state: r.state);
        return ok();
      case 'minutes_put':
        final m = MinutesPutReq.fromJson(j);
        minutes[m.id] = m;
        return ok();
      case 'text_put':
        final t = TextPutReq.fromJson(j);
        pages[(t.id, t.page)] = t;
        return ok();
      case 'upload_ticket':
        final r = UploadTicketReq.fromJson(j);
        return ok(none, () => unawaited(push(PushUploadDone(id: r.id, seg: r.seg, ok: true, code: 200))));

      case 'fs_stat':
        return ok({'info': fsInfo().toJson()});
      case 'fs_list':
        final r = FsListReq.fromJson(j);
        final from = r.kind == EFsKind.trash ? trash : recs;
        final want = switch (r.kind) {
          EFsKind.memo => ERecKind.memo,
          EFsKind.call => ERecKind.call,
          EFsKind.rec => ERecKind.meeting,
          _ => null,
        };
        final all = [
          if (want != null || r.kind == EFsKind.trash)
            for (final x in from.values)
              if (want == null || x.item.kind == want)
                FsItem(
                  kind: r.kind,
                  id: x.item.id,
                  title: x.item.title,
                  bytes: x.item.bytes ?? 0,
                  at: x.item.start,
                  files: x.segs.length,
                ),
        ];
        final (items, next) = _page(all, (x) => x.id, r.cursor, r.limit, 16);
        return ok(FsListRsp(items: items, next: next).toJson());
      case 'fs_remove':
        final r = FsRemoveReq.fromJson(j);
        final from = r.kind == EFsKind.trash ? trash : recs;
        final gone = [for (final id in r.ids) ?from.remove(id)];
        if (r.hard != true && r.kind != EFsKind.trash) trash.addAll({for (final g in gone) g.item.id: g});
        return ok({'n': gone.length, 'freed_kb': gone.fold<int>(0, (a, g) => a + (g.item.bytes ?? 0)) ~/ 1024});
      case 'fs_restore':
        final back = [for (final id in FsRestoreReq.fromJson(j).ids) ?trash.remove(id)];
        recs.addAll({for (final b in back) b.item.id: b});
        return ok({'n': back.length});
      case 'fs_clean':
        final can = recs.values.where((r) => r.segs.isNotEmpty && r.acked.length == r.segs.length).toList();
        final kb = can.fold<int>(0, (a, r) => a + (r.item.bytes ?? 0)) ~/ 1024;
        if (j['dry'] != true) {
          for (final r in can) {
            // 只删声音，文字留着
            r.segs.clear();
            r.item = r.item.copyWith(bytes: 0, audio: EAudioWhere.phone);
          }
        }
        return ok({'n': can.length, 'freed_kb': kb});
      case 'fs_check':
        return _slow(op, text: '没发现问题');
      case 'fs_format':
        return _slow(op, act: () => [recs, trash].forEach(_clear));
      case 'usb_drive':
        return _slow(op);

      case 'file_open':
        final r = FileOpenReq.fromJson(j);
        final seg = RegExp(r'^seg_(\d{4})$').firstMatch(r.file);
        final rec = recs[r.id];
        final n = int.tryParse(seg?[1] ?? '') ?? 0;
        final b = rec != null && n >= 1 && n <= rec.segs.length
            ? rec.segs[n - 1]
            : files['${r.src.wire}/${r.id}/${r.file}'] ?? (throw const FakeErr(ClipErr.notFound));
        if (_outs.length >= 2) throw const FakeErr(ClipErr.busy);
        final off = r.off ?? 0;
        if (off > b.length) throw const FakeErr('bad_field:off');
        final x = _xfer = _xfer % 255 + 1;
        _outs[x] = _Out(b, off);
        return ok(FileOpenRsp(xfer: x, size: b.length, crc32: crc32(b)).toJson(), () => _pump(x));
      case 'xfer_ack':
        _onAck(XferAckReq.fromJson(j));
        return ok();
      case 'xfer_abort':
        _outs.remove(j['xfer']);
        if (_ota?.xfer == j['xfer']) _ota!.xfer = 0;
        return ok();

      case 'wifi_scan':
        const found = [WifiAp(ssid: 'PISEN-Office', rssi: -48, lock: true), WifiAp(ssid: '前台访客', rssi: -70)];
        final (data, then) = _slow(op);
        return ok(data, () {
          unawaited(push(PushWifiEvt(net: net, scan: found)));
          then?.call();
        });
      case 'wifi_list':
        final saved = [for (final s in wifi.keys.take(5)) WifiAp(ssid: s, saved: true, up: s == net.ssid)];
        return ok(WifiListRsp(net: net, saved: saved).toJson());
      case 'wifi_set':
        final r = WifiSetReq.fromJson(j);
        wifi[r.ssid] = r.psk;
        net = WifiNet(st: EWifiSt.up, ssid: r.ssid, rssi: -50, ip: '127.0.0.1');
        return ok(none, () => unawaited(push(PushWifiEvt(net: net))));
      case 'wifi_del':
        wifi.remove(j['ssid']);
        if (net.ssid == j['ssid']) net = const WifiNet(st: EWifiSt.idle);
        return ok(none, () => unawaited(push(PushWifiEvt(net: net))));
      case 'lan_open':
        return ok(await _openLan(c, LanOpenReq.fromJson(j).ttlS));

      case 'ota_begin':
        return _otaBegin(OtaBeginReq.fromJson(j));
      case 'ota_end':
        return _otaEnd(op, OtaEndReq.fromJson(j).target);
      case 'ota_apply':
        if (otaReady.isEmpty) throw const FakeErr(ClipErr.notFound);
        return ok(none, () {
          fw = _ota?.req.ver ?? fw;
          otaReady.clear();
          Timer(const Duration(milliseconds: 100), reboot);
        });
      case 'ota_abort':
        _ota = null;
        otaReady.clear();
        return ok();

      case 'diag_start':
        return _diag(DiagStartReq.fromJson(j));
      case 'diag_last':
        final from = DiagLastReq.fromJson(j).from;
        final part = _diagLast.skip(from).take(12).toList();
        return ok(DiagLastRsp(at: 0, items: part, more: from + part.length < _diagLast.length).toJson());
      case 'evt_pull':
        return ok({'items': <Object>[], 'next': j['since'], 'lost': 0});
      case 'crash_get':
        return ok({'found': files.containsKey('crash/last/dump')});

      case _ when op.startsWith('fac_') && (!c.usb || locked):
        throw const FakeErr(ClipErr.denied);
      case 'fac_info':
        return ok(
          FacInfoRsp(
            deviceId: deviceId,
            sn: 'SN0001',
            hw: 'V3',
            macC6: '00:00:00:00:00:00',
            locked: false,
            fw: state().fw,
          ).toJson(),
        );
      case 'fac_lock':
        locked = true;
        return ok();
      case 'fac_shot':
        final x = _xfer = _xfer % 255 + 1;
        _outs[x] = _Out(shot, 0);
        return ok(FacShotRsp(xfer: x, w: 480, h: shot.length ~/ 960, size: shot.length).toJson());
      default:
        // 记在 calls 里就够了。协议新加的操作也走这里
        return ok();
    }
  }

  static void _clear(Map<Object?, Object?> m) => m.clear();

  (Map<String, dynamic>, void Function()?) _otaBegin(OtaBeginReq r) {
    if (_live != null) throw const FakeErr(ClipErr.recording);
    if (batt < 30 && !extPower) throw const FakeErr(ClipErr.lowBatt);
    final sha = hexTryDecode(r.sha256, length: 32) ?? (throw const FakeErr('bad_field:sha256'));
    final sig = hexTryDecode(r.sig, length: 64) ?? (throw const FakeErr('bad_field:sig'));
    final pub = kidKeys[r.kid];
    if (pub != null &&
        !p256Verify(pub, SignBytes.ota(kid: r.kid, target: r.target, version: r.ver, size: r.size, sha256: sha), sig)) {
      throw const FakeErr(ClipErr.badSig);
    }
    var o = _ota;
    final from = r.off;
    if (o == null || o.req.sha256 != r.sha256 || (from != null && from > o.buf.length)) {
      o = _ota = _Ota(r);
    } else if (from != null) {
      final keep = o.buf.takeBytes().sublist(0, from);
      o.buf.add(keep);
    }
    o
      ..req = r
      ..xfer = (_xfer = _xfer % 255 + 1)
      ..openAt = o.buf.length
      ..acked = o.buf.length
      ..crc = 0;
    return (OtaBeginRsp(xfer: o.xfer, off: o.openAt).toJson(), null);
  }

  (Map<String, dynamic>, void Function()?) _otaEnd(String op, EOtaTarget t) {
    final o = _ota;
    if (o == null || o.req.target != t || o.buf.length != o.req.size) throw const FakeErr(ClipErr.notFound);
    final b = o.buf.toBytes();
    final good = hexEncode(sha256(b)) == o.req.sha256;
    if (good) {
      otaReady[t] = b;
    } else {
      _ota = null;
    }
    final (data, then) = _slow(op, err: good ? null : ClipErr.badHash);
    return (
      data,
      () {
        unawaited(
          push(
            PushOtaEvt(
              target: t,
              st: good ? EOtaSt.ready : EOtaSt.failed,
              pct: 100,
              ver: o.req.ver,
              err: good ? null : ClipErr.badHash,
            ),
          ),
        );
        then?.call();
      },
    );
  }

  List<DiagItem> _diagLast = [];
  int _run = 0;

  /// 全部当作通过；要人看的项停在 human。
  (Map<String, dynamic>, void Function()?) _diag(DiagStartReq r) {
    final pick = r.ids;
    final defs = [
      for (final d in kDiagItems)
        if (pick == null ? d.suites.contains(r.suite ?? EDiagSuite.quick) : pick.contains(d.id)) d,
    ];
    if (defs.isEmpty) throw const FakeErr(ClipErr.notFound);
    final run = ++_run;
    final items = _diagLast = [
      for (final d in defs)
        DiagItem(
          id: d.id,
          st: d.by == DiagBy.human ? EDiagSt.human : EDiagSt.pass,
          val: ((d.lo ?? d.hi ?? 0) + (d.hi ?? d.lo ?? 0)) / 2,
          lo: d.lo,
          hi: d.hi,
          unit: d.unit,
          ms: d.ms,
        ),
    ];
    final human = items.where((i) => i.st == EDiagSt.human).length;
    return (
      {'run': run, 'n': items.length},
      () {
        for (final (i, it) in items.indexed) {
          unawaited(push(PushDiagItem(run: run, i: i, n: items.length, item: it)));
        }
        unawaited(
          push(
            PushDiagDone(run: run, pass: items.length - human, fail: 0, absent: 0, skip: 0, human: human, ms: 1000),
          ),
        );
      },
    );
  }

  /* ---------------- 局域网直连 ---------------- */

  Future<Map<String, dynamic>> _openLan(_Conn c, int ttlS) async {
    final key = _bindKey, na = c.nApp, nc = c.nClip;
    if (!caps.contains('lan')) throw const FakeErr(ClipErr.notSupported);
    if (net.st != EWifiSt.up || key == null || na == null || nc == null) return {'st': ELanSt.off.wire};
    final sid = randomBytes(16);
    await _lanPort?.close();
    final s = _lanPort = await ServerSocket.bind(InternetAddress.loopbackIPv4, 0);
    final ttl = Timer(Duration(seconds: ttlS), s.close);
    s.listen((sock) {
      ttl.cancel();
      unawaited(s.close()); // 只接受一个
      attach(
        _SocketEnd(
          sock,
          kA2c: SessionMac.lanA2c(key, sid, na, nc),
          kC2a: SessionMac.lanC2a(key, sid, na, nc),
        ),
      );
    });
    return LanOpenRsp(st: ELanSt.ready, ip: '127.0.0.1', port: s.port, sid: hexEncode(sid)).toJson();
  }
}

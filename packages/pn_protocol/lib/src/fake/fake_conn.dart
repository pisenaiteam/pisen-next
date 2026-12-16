part of 'fake_clip.dart';

/// 一条连接：配对、绑定通道、会话、应答、推送、大数据。
class _Conn {
  _Conn(this.clip, this.end) : _since = clip.now() {
    if (end.isLan) encrypted = authed = true;
    _sub = end.rx.listen(_onFrame, onDone: close);
  }
  final FakeClip clip;
  final ClipEnd end;
  late final StreamSubscription<LinkFrame> _sub;

  bool open = true, encrypted = false, authed = false, usb = false;
  String? ltk;
  final Uint8List chal = randomBytes(16);
  bool chalUsed = false;
  final DateTime _since;
  Uint8List? nApp, nClip;
  int _authFails = 0;

  /// 换手机窗口。
  Uint8List? newBindId;
  String renewOp = 'swap';
  DateTime? _windowEnd;
  bool get window => _windowEnd != null && clip.now().isBefore(_windowEnd!);

  final Map<int, FrameParser> _parsers = {};
  FrameParser parser(int chan) => _parsers[chan] ??= FrameParser();

  void close([String? why]) {
    if (!open) return;
    open = false;
    for (final w in _acks.values.toList()) {
      w.finish(false);
    }
    unawaited(_sub.cancel());
    end.close(why);
    clip._gone(this);
  }

  /* ---------------- 发 ---------------- */

  void raw(int chan, Uint8List frame) {
    if (!open) return;
    for (final f in clip.onTx?.call(chan, frame) ?? [frame]) {
      end.tx(chan, f);
    }
  }

  void json(int chan, Object body, {int id = 0, bool isAck = false, bool needAck = false}) {
    final b = utf8.encode(jsonEncode(body));
    for (final f in sliceCtl(b, id: id, maxFrame: end.maxFrame, isAck: isAck, needAck: needAck)) {
      raw(chan, f);
    }
  }

  int _nextId = 1;
  final Map<int, _Wait> _acks = {};

  /// 推一条。要应答的等到应答才算送到，没应答照协议重发。
  Future<bool> push(Map<String, dynamic> body, {required bool needAck}) {
    if (!open) return Future.value(false);
    if (!needAck) {
      json(Chan.ctlTx, body);
      return Future.value(true);
    }
    final id = _nextId;
    _nextId = id == 0xFFFF ? 1 : id + 1;
    final w = _acks[id] = _Wait(() => json(Chan.ctlTx, body, id: id, needAck: true), () => _acks.remove(id));
    w.fire();
    return w.done.future;
  }

  /* ---------------- 收 ---------------- */

  void _onFrame(LinkFrame f0) {
    if (!open) return;
    for (final b in clip.onRx?.call(f0.chan, f0.bytes) ?? [f0.bytes]) {
      _one(f0.chan, b);
    }
  }

  void _one(int chan, Uint8List b) {
    if (chan == Chan.link) return _lc(decodeObject(b) ?? const {});
    if (b.isEmpty) return _read(chan);
    if (!encrypted && chan != Chan.signedCmd) return;
    final it = parser(chan).add(b);
    if (it == null) return;
    if (chan == Chan.bulkRx) {
      if (authed) clip._onBulk(this, it);
      return;
    }
    if (it is! CtlMessage) return;
    final j = decodeObject(it.body);
    switch (chan) {
      case Chan.signedCmd when j != null:
        clip._signed(this, j);
      case Chan.bindReq when j != null:
        clip._bindReq(this, j);
      case Chan.ctlRx when it.isAck:
        _acks[it.id]?.finish(j?['ok'] == true);
      case Chan.ctlRx:
        _request(it.id, j);
    }
  }

  void _read(int chan) {
    if (clip.notReady > 0) {
      clip.notReady--;
      raw(chan, utf8.encode('{"v":1,"st":"wait"}'));
    } else if (chan == Chan.devInfo) {
      raw(chan, utf8.encode(jsonEncode(clip._devInfo(this))));
    } else if (chan == Chan.bindState && encrypted) {
      raw(chan, utf8.encode(jsonEncode(clip.bindState)));
    }
  }

  /* ---------------- 0xF0：代替蓝牙配对 ---------------- */

  Completer<bool>? _phone;

  void _lc(Map<String, dynamic> m) {
    switch (m['lc']) {
      case 'pair':
        unawaited(_pair());
      case 'num_ok':
        if (_phone case final c? when !c.isCompleted) c.complete(m['ok'] == true);
      case 'resume':
        final k = m['ltk'];
        clip._bonds.contains(k) ? _enc(k as String) : _say({'lc': 'enc', 'ok': false, 'why': 'NOT_BOUND'});
      case 'usb':
        encrypted = authed = usb = true;
    }
  }

  void _say(Map<String, Object?> m) => raw(Chan.link, utf8.encode(jsonEncode(m)));

  void _enc(String key) {
    encrypted = true;
    ltk = key;
    _say({'lc': 'enc', 'ok': true, 'ltk': key});
  }

  Future<void> _pair() async {
    if (clip.st == EBindSt.bound && !window) return _say({'lc': 'enc', 'ok': false, 'why': 'BUSY_BOUND'});
    final code = 100000 + randomBytes(4).buffer.asByteData().getUint32(0) % 900000;
    final phone = _phone = Completer<bool>();
    final human = clip.onNumber?.call(code) ?? Future.value(true);
    _say({'lc': 'num', 'code': code});
    final ok = await Future.wait([
      phone.future,
      human,
    ]).timeout(const Duration(seconds: 30), onTimeout: () => const []);
    if (!open) return;
    if (ok.isEmpty) return _say({'lc': 'enc', 'ok': false, 'why': 'PAIR_TIMEOUT'});
    if (ok.contains(false)) return _say({'lc': 'enc', 'ok': false, 'why': 'USER_NO'});
    final key = hexEncode(randomBytes(16));
    clip._bonds.add(key);
    _enc(key);
  }

  void openWindow(String op, Uint8List nb) {
    renewOp = op;
    newBindId = nb;
    _windowEnd = clip.now().add(const Duration(seconds: Lim.swapWindowS));
  }

  bool get chalExpired => clip.now().difference(_since).inSeconds > Lim.bindTokenTtlS;

  /* ---------------- 请求 ---------------- */

  /// 消息号 → 应答；null = 还在办。重复的直接回旧应答，不重复执行。
  final LinkedHashMap<int, Map<String, dynamic>?> _ring = LinkedHashMap();

  Future<void> _request(int id, Map<String, dynamic>? j) async {
    if (_ring.containsKey(id)) {
      clip.dupRequests++;
      if (_ring[id] case final Map<String, dynamic> old) _reply(id, '${j?['op']}', old);
      return;
    }
    _ring[id] = null;
    if (_ring.length > Lim.dedupeRing) _ring.remove(_ring.keys.first);
    final op = '${j?['op']}';
    Map<String, dynamic> rsp;
    void Function()? after;
    try {
      if (j == null) throw const FakeErr(ClipErr.badJson);
      final (data, then) = await _run(op, j);
      rsp = {'ok': true, if (data.isNotEmpty) 'data': data};
      after = then;
    } on FakeErr catch (e) {
      rsp = {'ok': false, 'error': e.code};
    }
    if (clip.delay > Duration.zero) await Future<void>.delayed(clip.delay);
    if (_ring.containsKey(id)) _ring[id] = rsp;
    _reply(id, op, rsp);
    after?.call();
  }

  void _reply(int id, String op, Map<String, dynamic> rsp) {
    if (clip.mute.contains(op)) return;
    json(Chan.ctlTx, rsp, id: id, isAck: true);
  }

  Future<(Map<String, dynamic>, void Function()?)> _run(String op, Map<String, dynamic> j) async {
    if (op == 'hello') return (_hello(HelloReq.fromJson(j)), null);
    if (op == 'auth') return _auth(AuthReq.fromJson(j));
    if (!authed) throw const FakeErr(ClipErr.noSession);
    clip.calls.add((op: op, req: j));
    final mine = clip.on[op];
    if (mine != null) return ((await mine(j)) ?? const {}, null);
    return clip._handle(this, op, j);
  }

  Map<String, dynamic> _hello(HelloReq r) {
    authed = false;
    nApp = hexTryDecode(r.nApp, length: 16) ?? (throw const FakeErr('bad_field:n_app'));
    nClip = randomBytes(16);
    return HelloRsp(
      nClip: hexEncode(nClip!),
      deviceId: clip.deviceId,
      proto: kProtoVersion,
      fw: clip.fw,
      st: clip.st,
    ).toJson();
  }

  (Map<String, dynamic>, void Function()?) _auth(AuthReq r) {
    final a = nApp, c = nClip, key = clip._bindKey, bid = clip.bindId;
    if (a == null || c == null) throw const FakeErr(ClipErr.noSession);
    if (clip.st != EBindSt.bound || key == null || bid == null) throw const FakeErr(ClipErr.notBound);
    final mac = hexTryDecode(r.mac, length: 32);
    if (mac == null || !bytesEqual(mac, SessionMac.app(key, a, c, bid))) {
      if (++_authFails >= 3) Timer(const Duration(milliseconds: 50), () => close('auth_fail'));
      throw const FakeErr(ClipErr.badSig);
    }
    authed = true;
    _authFails = 0;
    final rsp = AuthRsp(
      mac: hexEncode(clip.lieAboutAuth ? randomBytes(32) : SessionMac.clip(key, a, c, bid)),
      bootId: clip.bootId,
      timeOk: clip.timeOk,
      caps: clip.caps.toList(),
      revs: clip.revs,
    );
    return (rsp.toJson(), () => clip._onSession(this));
  }
}

/// 一条等应答的推送：3 秒重发，最多 [Lim.rspRetry] 次。
class _Wait {
  _Wait(this._send, this._gone);
  final void Function() _send, _gone;
  final Completer<bool> done = Completer();
  Timer? _t;
  int _n = 0;

  void fire() {
    _send();
    _t = Timer(const Duration(milliseconds: Lim.rspTimeoutMs), () => _n++ < Lim.rspRetry ? fire() : finish(false));
  }

  void finish(bool ok) {
    if (done.isCompleted) return;
    _t?.cancel();
    _gone();
    done.complete(ok);
  }
}

/// 真套接字的背夹这一头，局域网直连和 [FakeClip.serve] 用。
class _SocketEnd implements ClipEnd {
  _SocketEnd(this._s, {Uint8List? kA2c, Uint8List? kC2a})
    : _open = kA2c == null ? null : LanOpener(kA2c),
      _seal = kC2a == null ? null : LanSealer(kC2a) {
    _s.setOption(SocketOption.tcpNoDelay, true);
    _s.listen((d) {
      try {
        _open == null ? _tcp.add(d, _rx.add) : _open.add(d, _rx.add);
      } on FormatException {
        close();
      }
    }, onDone: close, onError: (_) => close());
  }
  final Socket _s;
  final LanOpener? _open;
  final LanSealer? _seal;
  final TcpDecoder _tcp = TcpDecoder();
  final StreamController<LinkFrame> _rx = StreamController();

  @override
  Stream<LinkFrame> get rx => _rx.stream;
  @override
  int get maxFrame => isLan ? kLanPlainMax - 1 : 244;
  @override
  bool get isLan => _seal != null;

  @override
  void tx(int chan, Uint8List bytes) {
    if (!_rx.isClosed) _s.add(_seal?.seal(chan, bytes) ?? TcpCodec.encode(chan, bytes));
  }

  @override
  void close([String? reason]) {
    if (_rx.isClosed) return;
    unawaited(_rx.close());
    // 先把写进去的送完再断，直接 destroy 会丢最后几帧
    unawaited(_s.close().whenComplete(_s.destroy).onError((_, _) {}));
  }
}

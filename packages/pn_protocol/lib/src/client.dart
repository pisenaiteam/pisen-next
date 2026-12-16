/// 和一台背夹说话：请求应答、推送、会话、收语音。规则见 docs/02-协议.md 第 3、4 节。
library;

import 'dart:async';
import 'dart:collection';
import 'dart:convert';
import 'dart:typed_data';

import 'bytes.dart';
import 'dev_info.dart';
import 'errors.dart';
import 'frame.dart';
import 'gen/messages.g.dart';
import 'link.dart';
import 'links/tcp_link.dart';
import 'sign.dart';

/// `bind_evt` 的一条：刚写的那次绑定、解绑、换手机，背夹说成没成。
class BindEvt {
  const BindEvt(this.op, this.code, {this.bindId, this.mac});

  /// bind commit swap rekey unbind
  final String op;

  /// `OK` 或 docs/02-协议.md 5.4 的错误码。
  final String code;
  final Uint8List? bindId, mac;
  bool get ok => code == 'OK';
}

/// 通过校验的会话。
class ClipSession {
  ClipSession(this.hello, this.auth, this._nApp, this._nClip, this._bindKey) : caps = auth.caps.toSet();
  final HelloRsp hello;
  final AuthRsp auth;

  /// 这台背夹现在有哪些能力，名字见 [kCapNames]。
  final Set<String> caps;
  final Uint8List _nApp, _nClip, _bindKey;
}

/// 诊断页和埋点用的计数。
class ClientStats {
  /// 重复的推送（只补了应答）、看不懂的推送、这个版本不认识的推送。
  int dupPushes = 0, badPushes = 0, unknownPushes = 0;

  /// 重发次数、到底没等到应答的请求数、等不到之后才来的应答数。
  int retries = 0, timeouts = 0, lateReplies = 0;

  /// 没人要的文件块和语音包。
  int strayBulk = 0;
}

/// 传文件的一方。由 transfer.dart 实现。
abstract interface class XferRoute {
  void onChunk(FileChunk c);
  void onAck(PushXferAck a);
  void onEnd(PushXferEnd e);
}

class VoiceEnd {
  const VoiceEnd({required this.packets, required this.lost, this.cancelled = false, this.broken = false});

  /// 收到几包，丢了几包。
  final int packets, lost;

  /// 用户取消了，或太短。
  final bool cancelled;

  /// 说到一半断线了。
  final bool broken;
}

/// 背夹送来的一段说话，从 ai_begin 到 ai_end。
class VoiceIn {
  VoiceIn._(this.begin, this._onDone);
  final PushAiBegin begin;
  final void Function() _onDone;

  /// 控制消息和语音包走两个通道，ai_end 可能插到最后几包前面。这么久没有新包才当作收完。
  static const Duration tail = Duration(milliseconds: 400);

  final StreamController<VoicePacket> _c = StreamController();
  final Completer<VoiceEnd> _end = Completer();
  int _got = 0, _lost = 0, _skipped = 0;
  int? _want;
  Timer? _timer;

  /// 到现在收到几包、丢了几包。
  int get received => _got;
  int get lost => _lost;

  /// 没人听时最多替他攒这么多包（一分钟）。字幕那一路能说几个小时，不能一直攒。
  static const int maxWaiting = 1000;

  /// 单订阅。没来得及听的先攒着，攒满 [maxWaiting] 包以后的算丢了。
  Stream<VoicePacket> get packets => _c.stream;

  /// 收完、取消或断线。
  Future<VoiceEnd> get end => _end.future;

  void _add(VoicePacket p) {
    if (_end.isCompleted) return;
    _lost += p.lost;
    if (!_c.hasListener && _got >= maxWaiting) {
      _lost++;
      _skipped += p.lost + 1;
    } else {
      _got++;
      _c.add(_skipped == 0 ? p : VoicePacket(p.stream, p.seq, p.data, lost: p.lost + _skipped));
      _skipped = 0;
    }
    if (_want != null) _check();
  }

  void _finish(PushAiEnd e) {
    if (e.cancelled) return _close(cancelled: true);
    _want = e.ms ~/ Lim.opusFrameMs;
    _check();
  }

  void _check() {
    _timer?.cancel();
    if (_got + _lost >= _want!) return _close();
    _timer = Timer(tail, () {
      // 开头或结尾丢的包，序号看不出来，用总长补
      _lost = _want! - _got;
      _close();
    });
  }

  void _close({bool cancelled = false, bool broken = false}) {
    if (_end.isCompleted) return;
    _timer?.cancel();
    _end.complete(VoiceEnd(packets: _got, lost: _lost, cancelled: cancelled, broken: broken));
    unawaited(_c.close());
    _onDone();
  }
}

/// 蓝牙和局域网两条连接共用的大数据入口：背夹有局域网连接时，语音和文件优先走那边，
/// 哪怕请求是从蓝牙发的，所以两边收到的都要能找到主人。
class _Bulk {
  final FrameParser parser = FrameParser();
  final Map<int, XferRoute> files = {};
  final Map<int, VoiceIn> voices = {};

  /// ai_begin 丢了在等重发，它的语音包和 ai_end 先到了：留着，开头不能丢，结尾也要等得到。
  final Map<int, _Early> early = {};
  final Map<String, PushAiEnd> earlyEnds = {};

  /// 挂在 ai_begin 那条推送上：谁拿着推送，谁就能取到声音，不用另外管它什么时候作废。
  final Expando<VoiceIn> of = Expando();
}

class _Early {
  _Early(this.since);
  final int since;
  final List<VoicePacket> packets = [];

  /// 重发最多隔 3 + 3 秒。比这还老的是上一段的尾巴，流编号又用回来了。
  static const int keepMs = 8000;
}

class _Pending {
  _Pending(this.op, this.body, this.done);
  final String op;
  final Uint8List body;
  final void Function(ClipError? e, Map<String, dynamic> data) done;
  int id = 0, sent = 0;
  Timer? timer;
  bool over = false;
}

/// 一条线路配一个，独占它的 [ClipLink.frames]。线路断了就作废，重新连上要新建一个。
class ClipClient {
  /// [beforeAck]：需要应答的推送先交给它，它返回以后才应答。业务在这里把 keep 类的推送存盘；
  /// 抛错 = 没收下，不应答，背夹会再发。不给就收到马上应答。
  ///
  /// [heartbeat]：这么久没收到任何东西就发一次 state_get，没回应就断开。蓝牙自己会发现断线，
  /// 只有 TCP 用得着。
  ///
  /// [nowMs]：单调时钟，测试里用来快进。
  ClipClient(ClipLink link, {Future<void> Function(ClipPush push)? beforeAck, Duration? heartbeat, int Function()? nowMs})
    : this._(link, _Bulk(), beforeAck, heartbeat, nowMs ?? _clock());

  ClipClient._(this.link, this._bulk, this._beforeAck, this._heartbeat, this.nowMs) {
    _sub = link.frames.listen(_onFrame, onDone: () => _down(link.state.reason));
    _stateSub = link.states.listen((s) {
      if (s.phase == LinkPhase.down) _down(s.reason);
    }, onDone: () => _down(link.state.reason));
    if (link.state.phase == LinkPhase.down) _down(link.state.reason);
  }

  static int Function() _clock() {
    final sw = Stopwatch()..start();
    return () => sw.elapsedMilliseconds;
  }

  final ClipLink link;
  final int Function() nowMs;
  final ClientStats stats = ClientStats();
  final _Bulk _bulk;
  final Future<void> Function(ClipPush push)? _beforeAck;
  final Duration? _heartbeat;

  late final StreamSubscription<LinkFrame> _sub;
  late final StreamSubscription<LinkState> _stateSub;

  // 每个通道各拼各的
  final FrameParser _ctl = FrameParser(), _evt = FrameParser(), _bst = FrameParser();
  final StreamController<ClipPush> _pushes = StreamController.broadcast();
  final StreamController<BindState> _bindStates = StreamController.broadcast();
  final Completer<String?> _closed = Completer();
  ClipSession? _session;

  /// 断了返回原因，没断一直等着。
  Future<String?> get closed => _closed.future;
  bool get isUp => !_closed.isCompleted;

  /// 校验通过才有。
  ClipSession? get session => _session;

  /// 背夹推来的消息，重复的已经去掉。传文件的 xfer_ack、xfer_end 有人接时不出现在这里。
  Stream<ClipPush> get pushes => _pushes.stream;

  /// 这次说话的声音。[begin] 是 [pushes] 或 beforeAck 给出来的那一条，什么时候取都行，不会漏开头。
  VoiceIn voiceOf(PushAiBegin begin) => _bulk.of[begin] ?? (throw ArgumentError('不是这条连接收到的 ai_begin'));

  /// 绑定状态变了背夹会主动说，比如 iPhone 通知刚被允许。
  Stream<BindState> get bindStates => _bindStates.stream;

  int get badFrames => _ctl.badFrames + _evt.badFrames + _bst.badFrames + _bulk.parser.badFrames;

  Future<void> close() async {
    _down('closed');
    await link.close();
  }

  /* ---------------- 读 ---------------- */

  static const Duration _waitGap = Duration(milliseconds: 200);
  static const int _waitMax = 10;

  /// 背夹刚开机时会说「等一下」，照 docs/02-协议.md 第 1 节重读。
  Future<DevInfo> readDevInfo() async {
    for (var i = 0; ; i++) {
      final DevInfo? d;
      try {
        d = DevInfo.parse(await _guard('dev_info', () => link.read(Chan.devInfo)));
      } on FormatException catch (e) {
        throw ClipError(ClipErrKind.badReply, ClipError.badReply, op: 'dev_info', detail: e.message);
      }
      if (d != null) return d;
      if (i + 1 >= _waitMax) throw const ClipError(ClipErrKind.timeout, ClipErr.timeout, op: 'dev_info');
      await Future<void>.delayed(_waitGap);
    }
  }

  /// 要先加密。
  Future<BindState> readBindState() async {
    final j = decodeObject(await _guard('bind_state', () => link.read(Chan.bindState)));
    if (j == null) throw const ClipError(ClipErrKind.badReply, ClipError.badReply, op: 'bind_state');
    return BindState.fromJson(j);
  }

  /// 线路层的异常统一成 [ClipError]。
  Future<T> _guard<T>(String op, Future<T> Function() f) async {
    if (!isUp) throw ClipError.closed(await closed);
    try {
      return await f();
    } on ClipError {
      rethrow;
    } on LinkClosed catch (e) {
      _down(e.reason);
      throw ClipError.closed(e.reason);
    } on TimeoutException {
      throw ClipError(ClipErrKind.timeout, ClipErr.timeout, op: op);
    } catch (e) {
      // 连接还在，是对方不让写（没加密、权限不够）
      throw ClipError(ClipErrKind.refused, ClipErr.denied, op: op, detail: '$e');
    }
  }

  /* ---------------- 绑定通道 ---------------- */

  Completer<BindEvt>? _evtWait;
  String _evtOp = '';

  /// 验签、写闪存都在里面，正常一秒内回。
  static const Duration bindTimeout = Duration(seconds: 10);

  /// 写一条绑定相关的命令，等对应 [op] 的 `bind_evt`。[chan] 是 [Chan.signedCmd] 或 [Chan.bindReq]。
  Future<BindEvt> bindWrite(int chan, Map<String, Object?> body, {required String op}) async {
    if (_evtWait != null) throw StateError('上一条绑定命令还没结果');
    final c = _evtWait = Completer<BindEvt>();
    _evtOp = op;
    c.future.ignore();
    try {
      await _guard(op, () => _sendCtl(chan, utf8.encode(jsonEncode(body)), id: 0));
      return await c.future.timeout(
        bindTimeout,
        onTimeout: () => throw ClipError(ClipErrKind.timeout, ClipErr.timeout, op: op),
      );
    } finally {
      _evtWait = null;
    }
  }

  void _onBindEvt(Uint8List b) {
    final j = decodeObject(b);
    if (j == null || j['code'] is! String) return;
    final c = _evtWait;
    if (c == null || c.isCompleted || j['op'] != _evtOp) return;
    c.complete(
      BindEvt(
        _evtOp,
        j['code'] as String,
        bindId: hexTryDecode(j['bid'], length: 16),
        mac: hexTryDecode(j['mac'], length: 32),
      ),
    );
  }

  /* ---------------- 会话 ---------------- */

  /// hello + auth，两边互相证明手里是同一把会话密钥。对方证明不了就断开。
  Future<ClipSession> openSession({
    required String deviceId,
    required Uint8List bindId,
    required Uint8List bindKey,
    required String appVer,
    required EPlatform platform,
    String? phoneName,
  }) async {
    _session = null;
    final nApp = randomBytes(16);
    final hello = await request(
      HelloReq(
        nApp: hexEncode(nApp),
        proto: kProtoVersion,
        appVer: appVer,
        platform: platform,
        phoneName: phoneName,
      ),
    );
    final nClip = hexTryDecode(hello.nClip, length: 16);
    if (nClip == null) throw const ClipError(ClipErrKind.badReply, ClipError.badReply, op: 'hello');
    if (hello.deviceId != deviceId) return _notMine('设备编号不同');
    final auth = await request(AuthReq(mac: hexEncode(SessionMac.app(bindKey, nApp, nClip, bindId))));
    final mac = hexTryDecode(auth.mac, length: 32);
    if (mac == null || !bytesEqual(mac, SessionMac.clip(bindKey, nApp, nClip, bindId))) return _notMine('mac 不对');
    final s = _session = ClipSession(hello, auth, nApp, nClip, bindKey);
    _beat();
    return s;
  }

  Future<Never> _notMine(String why) async {
    await close();
    throw ClipError(ClipErrKind.auth, ClipError.badClip, detail: why);
  }

  /// 开一条局域网直连，传大文件用。两条连接互不影响：这一条断了不管那一条。
  ///
  /// 语音和文件不管从哪条连接来，都会送到对的地方。背夹没连 Wi-Fi 时抛 `not_supported` 一类的错。
  Future<ClipClient> openLan({int ttlS = 30}) async {
    final s = _session ?? (throw const ClipError(ClipErrKind.refused, ClipErr.noSession, op: 'lan_open'));
    final r = await request(LanOpenReq(ttlS: ttlS));
    final sid = hexTryDecode(r.sid, length: 16);
    final ip = r.ip, port = r.port;
    if (r.st != ELanSt.ready || sid == null || ip == null || port == null) {
      throw const ClipError(ClipErrKind.refused, ClipErr.notSupported, op: 'lan_open');
    }
    final l = await _guardLan(
      () => LanLink.connect(
        ip,
        port,
        kA2c: SessionMac.lanA2c(s._bindKey, sid, s._nApp, s._nClip),
        kC2a: SessionMac.lanC2a(s._bindKey, sid, s._nApp, s._nClip),
      ),
    );
    return ClipClient._(l, _bulk, _beforeAck, null, nowMs).._session = s;
  }

  static Future<T> _guardLan<T>(Future<T> Function() f) async {
    try {
      return await f();
    } on LinkClosed catch (e) {
      throw ClipError.closed(e.reason);
    }
  }

  /* ---------------- 请求 ---------------- */

  /// 同时在路上的请求最多几条。
  static const int maxInFlight = 4;

  final ListQueue<_Pending> _queue = ListQueue();
  final Map<int, _Pending> _inFlight = {};
  int _nextId = 1;
  Future<void> _ctlTail = Future.value();

  /// 发一个请求，等应答。没应答会用同一个消息号重发（[Lim.rspRetry] 次），背夹不会重复执行。
  ///
  /// 失败抛 [ClipError]。[ClipErrKind.timeout] 时背夹可能已经办了。
  /// [urgent]：插到排队的最前面，别让它排在一大批同步数据后面。
  /// [onReply]：在处理下一帧之前同步调用，给「应答后面紧跟着数据」的操作登记用。
  Future<R> request<R>(ClipRequest<R> req, {bool urgent = false, void Function(R rsp)? onReply}) {
    final c = Completer<R>();
    final body = utf8.encode(jsonEncode(req.toJson()));
    if (!isUp) return Future.error(const ClipError.closed());
    if (body.length > Lim.ctlMax) {
      return Future.error(
        ClipError(ClipErrKind.refused, ClipErr.tooBig, op: req.op, detail: '${body.length} 字节，要先拆批'),
      );
    }
    final p = _Pending(req.op, body, (e, data) {
      if (e != null) return c.completeError(e);
      final R r;
      try {
        r = req.parseRsp(data);
      } catch (x) {
        return c.completeError(ClipError(ClipErrKind.badReply, ClipError.badReply, op: req.op, detail: '$x'));
      }
      onReply?.call(r);
      c.complete(r);
    });
    urgent ? _queue.addFirst(p) : _queue.add(p);
    _pump();
    return c.future;
  }

  void _pump() {
    while (isUp && _queue.isNotEmpty && _inFlight.length < maxInFlight) {
      // 背夹只记最近 32 个消息号。最老的那条还可能重发时，不能让新号把它挤出去，否则它会被执行两遍
      if (_inFlight.isNotEmpty && ((_nextId - _inFlight.keys.first) & 0xFFFF) >= Lim.dedupeRing - 1) return;
      final p = _queue.removeFirst();
      p.id = _nextId;
      _nextId = _nextId == 0xFFFF ? 1 : _nextId + 1;
      _inFlight[p.id] = p;
      unawaited(_fire(p));
    }
  }

  Future<void> _fire(_Pending p) async {
    p.sent++;
    try {
      await _guard(p.op, () => _sendCtl(Chan.ctlRx, p.body, id: p.id, needAck: true, stillWanted: () => !p.over));
    } on ClipError catch (e) {
      return _settle(p, e, const {});
    }
    if (p.over) return;
    // 整条都交给系统以后才开始数，大消息排队的时间不算
    p.timer = Timer(const Duration(milliseconds: Lim.rspTimeoutMs), () {
      if (p.sent <= Lim.rspRetry) {
        stats.retries++;
        unawaited(_fire(p));
      } else {
        stats.timeouts++;
        _settle(p, ClipError(ClipErrKind.timeout, ClipErr.timeout, op: p.op), const {});
      }
    });
  }

  void _settle(_Pending p, ClipError? e, Map<String, dynamic> data) {
    if (p.over) return;
    p.over = true;
    p.timer?.cancel();
    _inFlight.remove(p.id);
    p.done(e, data);
    _pump();
  }

  /// 一条消息的几片必须挨着发，所以整条排队。
  Future<void> _sendCtl(
    int chan,
    Uint8List body, {
    required int id,
    bool isAck = false,
    bool needAck = false,
    bool Function()? stillWanted,
  }) {
    final job = _ctlTail.then((_) async {
      if (stillWanted != null && !stillWanted()) return;
      for (final f in sliceCtl(body, id: id, maxFrame: link.maxFrame, isAck: isAck, needAck: needAck)) {
        await link.send(chan, f);
      }
    });
    _ctlTail = job.then((_) {}, onError: (_) {});
    return job;
  }

  void _onReply(CtlMessage m) {
    final p = _inFlight[m.id];
    if (p == null) {
      stats.lateReplies++;
      return;
    }
    final j = decodeObject(m.body);
    final data = j?['data'];
    if (j?['ok'] == true) {
      _settle(p, null, data is Map<String, dynamic> ? data : const {});
    } else if (j?['ok'] == false) {
      _settle(p, ClipError.refused(p.op, '${j?['error'] ?? ClipErr.internal}'), const {});
    } else {
      _settle(p, ClipError(ClipErrKind.badReply, ClipError.badReply, op: p.op), const {});
    }
  }

  /* ---------------- 推送 ---------------- */

  final ListQueue<int> _seen = ListQueue();
  final Set<int> _saving = {};

  void _onPush(CtlMessage m) {
    final id = m.needAck ? m.id : 0;
    if (id != 0) {
      if (_seen.contains(id)) {
        stats.dupPushes++;
        // 还在存盘的不急着答，存好自然会答
        if (!_saving.contains(id)) _ack(id);
        return;
      }
      _seen.add(id);
      if (_seen.length > Lim.dedupeRing) _seen.removeFirst();
    }
    final j = decodeObject(m.body);
    final push = j == null || j['type'] is! String ? null : ClipPush.parse(j);
    if (push == null) {
      // 固件比 App 新，或者它写错了。重发也不会变好，照样应答，不然 keep 类会堵住它的发件箱
      j?['type'] is String ? stats.unknownPushes++ : stats.badPushes++;
      if (id != 0) _ack(id);
      return;
    }
    _route(push);
    if (id == 0) return;
    final save = _beforeAck;
    if (save == null) return _ack(id);
    _saving.add(id);
    Future.sync(() => save(push)).then(
      (_) {
        _saving.remove(id);
        _ack(id);
      },
      onError: (_) {
        _saving.remove(id);
        _seen.remove(id);
      },
    );
  }

  void _ack(int id) {
    if (!isUp) return;
    _sendCtl(Chan.ctlRx, utf8.encode('{"ok":true}'), id: id, isAck: true).ignore();
  }

  void _route(ClipPush push) {
    switch (push) {
      case PushXferAck(:final xfer) when _bulk.files.containsKey(xfer):
        return _bulk.files[xfer]!.onAck(push);
      case PushXferEnd(:final xfer) when _bulk.files.containsKey(xfer):
        return _bulk.files[xfer]!.onEnd(push);
      case PushAiBegin():
        _voiceBegin(push);
      case PushAiEnd():
        final v = _bulk.voices.values.where((v) => v.begin.reqId == push.reqId).firstOrNull;
        if (v != null) {
          v._finish(push);
        } else {
          _bulk.earlyEnds[push.reqId] = push;
          if (_bulk.earlyEnds.length > 4) _bulk.earlyEnds.remove(_bulk.earlyEnds.keys.first);
        }
      default:
    }
    _pushes.add(push);
  }

  /* ---------------- 大数据 ---------------- */

  void _voiceBegin(PushAiBegin b) {
    final s = b.stream;
    _bulk.voices[s]?._close();
    var early = _bulk.early.remove(s);
    if (early != null && nowMs() - early.since > _Early.keepMs) early = null;
    // 流编号循环使用，上一段的序号不作数
    if (early == null) _bulk.parser.resetVoice(s);
    late final VoiceIn v;
    v = VoiceIn._(b, () {
      if (_bulk.voices[s] == v) _bulk.voices.remove(s);
      _bulk.parser.resetVoice(s);
    });
    _bulk.voices[s] = v;
    _bulk.of[b] = v;
    early?.packets.forEach(v._add);
    if (_bulk.earlyEnds.remove(b.reqId) case final PushAiEnd e) v._finish(e);
  }

  void _onBulk(FrameItem it) {
    switch (it) {
      case VoicePacket():
        final v = _bulk.voices[it.stream];
        if (v != null) return v._add(it);
        stats.strayBulk++;
        final now = nowMs();
        var e = _bulk.early[it.stream];
        if (e == null || now - e.since > _Early.keepMs) e = _bulk.early[it.stream] = _Early(now);
        e.packets.add(it);
      case FileChunk():
        final r = _bulk.files[it.xfer];
        r == null ? stats.strayBulk++ : r.onChunk(it);
      case CtlMessage():
        stats.strayBulk++;
    }
  }

  /// 传文件用：[xfer] 的数据、确认、结束都交给 [r]。传 null 撤掉。
  void routeXfer(int xfer, XferRoute? r) {
    if (r == null) {
      _bulk.files.remove(xfer);
    } else {
      _bulk.files[xfer] = r;
    }
  }

  /// 往大数据通道发一帧。返回时已经交给系统，等它就有了背压。
  Future<void> sendBulk(Uint8List frame) =>
      _guard('bulk', () => link.send(Chan.bulkRx, frame, withResponse: false));

  /* ---------------- 收 ---------------- */

  void _onFrame(LinkFrame f) {
    if (!isUp) return;
    _beat();
    switch (f.chan) {
      case Chan.ctlTx:
        if (_ctl.add(f.bytes) case final CtlMessage m) m.isAck ? _onReply(m) : _onPush(m);
      case Chan.bulkTx:
        if (_bulk.parser.add(f.bytes) case final FrameItem it) _onBulk(it);
      case Chan.bindEvt:
        if (_evt.add(f.bytes) case final CtlMessage m) _onBindEvt(m.body);
      case Chan.bindState:
        if (_bst.add(f.bytes) case final CtlMessage m) {
          if (decodeObject(m.body) case final Map<String, dynamic> j) _bindStates.add(BindState.fromJson(j));
        }
    }
  }

  Timer? _beatTimer;
  void _beat() {
    final every = _heartbeat;
    if (every == null || _session == null) return;
    _beatTimer?.cancel();
    _beatTimer = Timer(every, () async {
      try {
        await request(const StateGetReq(), urgent: true);
      } on ClipError catch (e) {
        if (e.kind == ClipErrKind.timeout) await close();
      }
    });
  }

  void _down(String? reason) {
    if (!isUp) return;
    _closed.complete(reason);
    _beatTimer?.cancel();
    unawaited(_sub.cancel());
    unawaited(_stateSub.cancel());
    final e = ClipError.closed(reason);
    for (final p in [..._inFlight.values, ..._queue]) {
      _settle(p, e, const {});
    }
    _queue.clear();
    if (_evtWait case final c? when !c.isCompleted) c.completeError(e);
    // 局域网那条断了，蓝牙这条的语音和文件不受影响
    if (link.kind != LineKind.lan) {
      for (final v in _bulk.voices.values.toList()) {
        v._close(broken: true);
      }
    }
    unawaited(_pushes.close());
    unawaited(_bindStates.close());
  }
}

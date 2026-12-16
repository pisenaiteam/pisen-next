/// 没有真蓝牙的线路（TCP、内存）共用的手机这一头：读 dev_info、用 0xF0 走配对和恢复。
/// 规则见 docs/02-协议.md 第 1、9 节。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import '../link.dart';

/// 加密的规矩：
/// - 手里有 [ltk] 就走 resume，不弹数字；没有就走 pair。
/// - 背夹说不认识这把 [ltk]（`NOT_BOUND`，它被恢复出厂过）：扔掉它，在同一次 [secure] 里改走 pair，
///   和手机系统的做法一样。
/// - 背夹说已经绑了别人（`BUSY_BOUND`）：[secure] 返回 false，原因在 `state.reason`，由绑定流程决定要不要换手机。
///
/// [transmit]、[shut]、[onRaw]、[onDown]、[onSecured] 是给子类接下层用的，业务不要碰。
abstract class OpenLink implements ClipLink {
  OpenLink({
    this.ltk,
    this.confirmNumber,
    this.pairTimeout = defPairTimeout,
    this.readTimeout = defReadTimeout,
  });

  /// 等背夹那边的人按 ✓，最久多久。蓝牙配对的标准时限是 30 秒，多留 5 秒让背夹先说超时。
  static const Duration defPairTimeout = Duration(seconds: 35);
  static const Duration defReadTimeout = Duration(seconds: 5);

  /// 上次配对拿到的链路密钥，32 个十六进制字符。
  /// 配对成功后会更新，调用方自己存起来，下次连接时传进来。
  String? ltk;

  /// 代替手机系统的配对弹窗：返回用户点没点「配对」。不给就当作点了。
  final Future<bool> Function(int code)? confirmNumber;

  final Duration pairTimeout;
  final Duration readTimeout;

  // 单订阅：监听之前到的帧先攒着，不会丢
  final StreamController<LinkFrame> _frames = StreamController();
  final StreamController<LinkState> _states = StreamController.broadcast();
  late LinkState _state = kind == LineKind.lan
      ? const LinkState(LinkPhase.up, encrypted: true, bonded: true)
      : const LinkState(LinkPhase.up);
  final Map<int, List<Completer<Uint8List>>> _reads = {};
  Completer<String?>? _lcWait;
  void Function(int code)? _onNumber;
  Future<bool>? _securing;

  @override
  LinkState get state => _state;
  @override
  Stream<LinkState> get states => _states.stream;
  @override
  Stream<LinkFrame> get frames => _frames.stream;

  /// 把「通道 + 内容」交给下层。断了抛 [LinkClosed]。
  Future<void> transmit(int chan, Uint8List bytes);

  /// 下层断开资源。
  Future<void> shut();

  @override
  Future<void> send(int chan, Uint8List frame, {bool withResponse = true}) async {
    if (_state.phase == LinkPhase.down) throw LinkClosed(_state.reason);
    if (frame.length > maxFrame) throw ArgumentError.value(frame.length, 'frame', '超过一帧的上限 $maxFrame');
    await transmit(chan, frame);
  }

  @override
  Future<Uint8List> read(int chan) async {
    if (chan != Chan.devInfo && chan != Chan.bindState) throw ArgumentError.value(chan, 'chan', '这个通道不能读');
    if (_state.phase == LinkPhase.down) throw LinkClosed(_state.reason);
    final c = Completer<Uint8List>();
    c.future.ignore();
    (_reads[chan] ??= []).add(c);
    await transmit(chan, Uint8List(0));
    return c.future.timeout(
      readTimeout,
      onTimeout: () {
        _reads[chan]?.remove(c);
        throw TimeoutException('读通道 $chan 没有回应', readTimeout);
      },
    );
  }

  @override
  Future<bool> secure({void Function(int code)? onNumber}) {
    if (_state.encrypted) return Future.value(true);
    if (_state.phase == LinkPhase.down) return Future.error(LinkClosed(_state.reason));
    _onNumber = onNumber;
    return _securing ??= _secure().whenComplete(() => _securing = null);
  }

  Future<bool> _secure() async {
    var why = 'NOT_BOUND';
    if (ltk != null) why = await _ask({'lc': 'resume', 'ltk': ltk}) ?? '';
    if (why == 'NOT_BOUND') {
      ltk = null;
      why = await _ask({'lc': 'pair'}) ?? '';
    }
    final ok = why.isEmpty;
    _set(LinkState(_state.phase, encrypted: ok, bonded: ok, reason: ok ? null : why));
    return ok;
  }

  /// 发一条，等背夹回 enc。返回失败原因，空 = 成功。
  Future<String?> _ask(Map<String, Object?> m) async {
    final c = _lcWait = Completer<String?>();
    c.future.ignore();
    await _lc(m);
    return c.future.timeout(pairTimeout, onTimeout: () => 'PAIR_TIMEOUT');
  }

  @override
  Future<void> close() async {
    onDown('closed');
    await shut();
  }

  Future<void> _lc(Map<String, Object?> m) => transmit(Chan.link, utf8.encode(jsonEncode(m)));

  /// 不走配对的线路自己说「可以用了」。
  void onSecured() => _set(const LinkState(LinkPhase.up, encrypted: true));

  void _set(LinkState s) {
    if (_state.phase == LinkPhase.down) return;
    _state = s;
    _states.add(s);
  }

  /// 下层收到一帧时调。
  void onRaw(LinkFrame f) {
    if (_state.phase == LinkPhase.down) return;
    if (f.chan == Chan.link) return _onLc(f.bytes);
    // 读的回复是纯 JSON；bind_state 的通知带控制帧头
    if ((f.chan == Chan.devInfo || f.chan == Chan.bindState) && f.bytes.isNotEmpty && f.bytes[0] == 0x7B) {
      final l = _reads[f.chan];
      if (l != null && l.isNotEmpty) l.removeAt(0).complete(f.bytes);
      return;
    }
    _frames.add(f);
  }

  void _onLc(Uint8List b) {
    final Object? m;
    try {
      m = jsonDecode(utf8.decode(b));
    } on FormatException {
      return;
    }
    final c = _lcWait;
    if (m is! Map || c == null || c.isCompleted) return;
    switch (m) {
      case {'lc': 'num', 'code': final int code}:
        _onNumber?.call(code);
        unawaited(_answerNumber(code, c));
      case {'lc': 'enc', 'ok': true}:
        if (m['ltk'] case final String k) ltk = k;
        c.complete(null);
      case {'lc': 'enc'}:
        c.complete(m['why'] is String ? m['why'] as String : 'USER_NO');
    }
  }

  Future<void> _answerNumber(int code, Completer<String?> c) async {
    final ok = await (confirmNumber?.call(code) ?? Future.value(true));
    if (_state.phase == LinkPhase.down || c.isCompleted) return;
    try {
      await _lc({'lc': 'num_ok', 'ok': ok});
    } on LinkClosed {
      return;
    }
    if (!ok && !c.isCompleted) c.complete('PAIR_NO');
  }

  /// 下层断了时调，重复调没关系。
  void onDown(String? reason) {
    if (_state.phase == LinkPhase.down) return;
    _set(LinkState(LinkPhase.down, reason: reason));
    for (final l in _reads.values) {
      for (final c in l) {
        c.completeError(LinkClosed(reason));
      }
    }
    _reads.clear();
    if (_lcWait case final c? when !c.isCompleted) c.completeError(LinkClosed(reason));
    unawaited(_frames.close());
    unawaited(_states.close());
  }
}

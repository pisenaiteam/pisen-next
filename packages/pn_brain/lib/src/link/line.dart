/// 一条连上了的线路，从核对身份到断开。断了整个作废：推送、声音、局域网都跟着它走，
/// 所以上一次连接晚到的东西混不进新的一次。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import 'consts.dart';
import 'core.dart';
import 'lan.dart';
import 'pushes.dart';
import 'voice.dart';

class Line {
  /// [own]：link 自己先处理每一条推送，返回 true = 这一种归它管。
  Line(LinkCore core, ClipLink link, this.remoteId, {required Future<bool> Function(Line l, ClipPush p) own})
    : _bornMs = core.ms() {
    lane = PushLane(core.desk, (p) => own(this, p));
    client = ClipClient(
      link,
      beforeAck: _arrive,
      heartbeat: link.kind == LineKind.ble ? null : kTcpBeat,
      nowMs: core.ms,
    );
    watch(client.pushes.where((p) => !p.needAck).listen((p) => _arrive(p).ignore()));
    voices = VoiceBox(core, this);
    lan = LanLine(core, this);
    unawaited(client.closed.then((_) => _over()));
  }

  late final ClipClient client;
  late final PushLane lane;
  late final VoiceBox voices;
  late final LanLine lan;
  final List<StreamSubscription<Object?>> _subs = [];

  final String remoteId;
  final int _bornMs;

  /// 从连上到现在多少毫秒。
  int age(int nowMs) => nowMs - _bornMs;

  Set<String> caps = const {};

  /// 两边版本对不上，只能升级。
  bool old = false;

  /// 这条线路上收到过背夹的状态了。
  bool stated = false;

  /// onReady 那一串全跑完。
  Future<void> synced = Future.value();

  /// onReady 正在跑，顺便数一数补发了多少。
  bool syncing = false;
  int batches = 0, bytes = 0;

  void count(ClipRequest<Object?> r) {
    batches++;
    bytes += bytesOf(r);
  }

  /// 跟着这条线路一起停。
  void watch(StreamSubscription<Object?> s) => _subs.add(s);

  Future<void> _arrive(ClipPush p) {
    // 声音包紧跟着就到，要在排队之前认下来
    if (p is PushAiBegin) voices.note(client.voiceOf(p));
    return lane.add(p);
  }

  void _over() {
    lane.shut();
    for (final s in _subs) {
      unawaited(s.cancel());
    }
    lan.orphaned();
  }

  Future<void> close() => client.close();
}

/// 附近的背夹。手机同一时刻只能扫一路，所以界面的列表、扫码找、换过地址的认回来，共用这一路。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../host.dart';
import 'consts.dart';
import 'core.dart';

/// 「PSN-4E1A-07C2」中间那四位，广播里只带这四位。
String tailOf(String deviceId) => deviceId.split('-').elementAtOrNull(1) ?? '';

final RegExp _tail = RegExp(r'^[0-9A-F]{4}$');

/// 信号跳得厉害，新的一次只算三成，列表才不会乱跳。
const double _kFresh = 0.3;

class _Seen {
  _Seen(this.adv, this.ms) : rssi = adv.rssi.toDouble();
  ClipAdv adv;
  int ms;
  double rssi;
}

class Adverts {
  Adverts(this._core) {
    _all = StreamController<ClipAdv>.broadcast(onListen: _start, onCancel: _stop);
  }
  final LinkCore _core;
  late final StreamController<ClipAdv> _all;
  StreamSubscription<ClipAdv>? _sub;
  Timer? _again;

  /// 上一次扫描停干净了没有。系统的「停」管的是全部扫描，晚到的「停」会把刚开的也停掉，所以新的要等它。
  Future<void> _stopped = Future.value();

  /// 安卓上没开定位服务就扫不到。成功扫到一次就清掉。
  bool locationOff = false;

  /// 扫码认出来的：这个连接编号应该是哪台。绑定时拿 dev_info 再核对一遍，免得连到尾号相同的另一台。
  final Map<String, String> expected = {};

  /// 有人在扫。
  bool get active => _all.hasListener;

  Future<void> _start() async {
    _again?.cancel();
    await _stopped;
    if (!active || _sub != null) return;
    _sub = _core.k.host.links.scan().listen(
      (a) {
        // 广播谁都能发，尾号不像样的不是我们的
        if (!_tail.hasMatch(a.tail)) return;
        if (locationOff) {
          locationOff = false;
          _core.changed();
        }
        _all.add(a);
      },
      onError: (Object e) {
        if (e is! LinkClosed || e.reason != 'location_off' || locationOff) return;
        locationOff = true;
        _core.changed();
      },
      onDone: _later,
    );
  }

  /// 系统会自己停掉扫描（切后台、蓝牙抖一下）。还有人要就再开。
  void _later() {
    _sub = null;
    if (!active) return;
    _again = Timer(kScanAgain, _start);
  }

  void _stop() {
    _again?.cancel();
    final done = _sub?.cancel();
    _sub = null;
    if (done == null) return;
    _stopped = done.timeout(kScanStop, onTimeout: () {}).then((_) {}, onError: (Object _) {});
  }

  /// 等一台对得上的。
  Future<ClipAdv?> find(bool Function(ClipAdv a) ok, Duration limit) async {
    final c = Completer<ClipAdv?>();
    final sub = _all.stream.listen((a) {
      if (!c.isCompleted && ok(a)) c.complete(a);
    });
    try {
      return await c.future.timeout(limit, onTimeout: () => null);
    } finally {
      unawaited(sub.cancel());
      await _stopped;
    }
  }

  /// 扫一阵子，附近都有谁，信号强的在前。
  Future<List<ClipAdv>> around(Duration d) async {
    var l = const <ClipAdv>[];
    final sub = list().listen((v) => l = v);
    await Future<void>.delayed(d);
    unawaited(sub.cancel());
    await _stopped;
    return l;
  }

  /// 附近的全部，信号强的在前。取消订阅就停。
  Stream<List<ClipAdv>> list() {
    final seen = <String, _Seen>{};
    late final StreamController<List<ClipAdv>> out;
    StreamSubscription<ClipAdv>? sub;
    Timer? tick;
    var last = '';

    void emit() {
      final now = _core.ms();
      seen.removeWhere((_, s) => now - s.ms > kAdvKeep.inMilliseconds);
      final l = seen.values.toList()..sort((a, b) => b.rssi.compareTo(a.rssi));
      // 只有信号小抖动时不用重画
      final sign = [
        for (final s in l)
          '${s.adv.remoteId} ${s.adv.pairing} ${s.adv.bound} ${s.adv.lowBatt} ${s.rssi ~/ 5}',
      ].join('\n');
      if (sign == last) return;
      last = sign;
      out.add([for (final s in l) _withRssi(s.adv, s.rssi.round())]);
    }

    out = StreamController(
      onListen: () {
        sub = _all.stream.listen((a) {
          final s = seen[a.remoteId];
          if (s == null) {
            seen[a.remoteId] = _Seen(a, _core.ms());
            // 新出现的马上给，别让人等满一秒
            return emit();
          }
          s
            ..adv = a
            ..ms = _core.ms()
            ..rssi = s.rssi * (1 - _kFresh) + a.rssi * _kFresh;
        });
        tick = Timer.periodic(kScanTick, (_) => emit());
      },
      onCancel: () async {
        tick?.cancel();
        unawaited(sub?.cancel());
        await _stopped;
      },
    );
    return out.stream;
  }

  static ClipAdv _withRssi(ClipAdv a, int rssi) => ClipAdv(
    remoteId: a.remoteId,
    name: a.name,
    proto: a.proto,
    pairing: a.pairing,
    bound: a.bound,
    hasEnded: a.hasEnded,
    lowBatt: a.lowBatt,
    tail: a.tail,
    rssi: rssi,
  );
}

/// 给背夹对时。背夹没有自己的后备电池，断电、换时区、走久了都靠手机。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../live.dart';
import 'consts.dart';
import 'core.dart';

class ClockSync {
  ClockSync(this._core);
  final LinkCore _core;
  Timer? _timer;

  /// 上次对时那一刻：手机的钟、单调时钟、时区。
  ({DateTime wall, int ms, int tz})? _last;

  void start() => _timer = Timer.periodic(kClockLook, (_) => _look());
  void stop() => _timer?.cancel();

  Future<void> send() async {
    for (var i = 0; i < kClockTries; i++) {
      final now = _core.k.now(), t0 = _core.ms();
      await _core.call(TimeSetReq(epochMs: now.millisecondsSinceEpoch, tzMin: now.timeZoneOffset.inMinutes));
      _last = (wall: now, ms: t0, tz: now.timeZoneOffset.inMinutes);
      if (_core.ms() - t0 <= kClockSlow.inMilliseconds) return;
    }
  }

  /// 系统不会告诉我们用户改了时间或到了别的时区，只能自己比。
  /// 手机睡着时单调时钟可能也停了，醒来会多对一次，没有坏处。
  void _look() {
    final last = _last;
    if (!_core.ready.value || last == null) return;
    final now = _core.k.now();
    final gone = Duration(milliseconds: _core.ms() - last.ms);
    final jump = now.difference(last.wall) - gone;
    if (jump.abs() >= kClockJump || now.timeZoneOffset.inMinutes != last.tz || gone >= kClockEvery) {
      // 没对成下一分钟还会再来
      send().then((_) {}, onError: (Object e) => e is BrainError ? null : throw e);
    }
  }
}

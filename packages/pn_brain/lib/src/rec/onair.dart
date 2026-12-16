/// 正在录的那一场，给手机的录音页看：计时、音量、标记、字幕、还能录多久。
///
/// 背夹只有在有人看着时才每秒报一次音量（rec_watch），省电也省带宽。「有人看着」就是
/// 有人在听 [changes]，而且 App 在前台、背夹连着、确实在录。
library;

import 'dart:async';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'consts.dart';
import 'model.dart';

class OnAir implements Live<LiveRec?> {
  OnAir(this.k, this.book);
  final Kernel k;
  final Book book;
  late final _c = StreamController<LiveRec?>.broadcast(onListen: _watch, onCancel: _watch);

  Rec? _rec;

  /// 时长从 [_at] 那一刻的 [_ms] 起自己走；暂停时停在 [_ms]。
  int _ms = 0, _seen = 0, _level = 0;
  DateTime _at = DateTime.fromMillisecondsSinceEpoch(0);
  bool _paused = false;
  String _caption = '', _captionOf = '';

  /// 在手机上点了停，背夹还留着 5 秒「继续录」。这期间先不显示；过了还没说停，就是继续录了。
  String _stopping = '';
  Timer? _hold, _tick;

  /// 背夹现在当作有人在看。
  bool _told = false, _telling = false;

  /// 上一次告诉界面的是「没在录」，别反复说。
  bool _blank = true;

  void listen() {
    k.clip
      ..on<PushRecLevel>((p) async => _report(p))
      ..ready.changes.listen((on) {
        // 断线时背夹自动当作没人看。
        if (!on) _told = false;
        refresh();
      });
    k.host.opener.foregroundChanges.listen((_) => _watch());
    book.changed.listen((_) => refresh());
  }

  void stop() {
    _tick?.cancel();
    _hold?.cancel();
    _tick = null;
  }

  @override
  Stream<LiveRec?> get changes => _c.stream;

  @override
  LiveRec? get value {
    final r = _rec;
    if (r == null || r.dead || !r.live || !k.clip.ready.value || _stopping == r.id) return null;
    final dur = _dur;
    final free = k.clip.state?.fs.freeMin;
    final left = const Duration(milliseconds: Lim.recLimitMs) - dur;
    return LiveRec(
      r.id,
      title: r.showTitle,
      dur: dur,
      level: _level,
      marks: [...r.stars],
      caption: _captionOf == r.clipId ? _caption : '',
      left: free == null || free <= 0 ? left : Duration(seconds: min(left.inSeconds, free * 60)),
    );
  }

  Duration get _dur {
    final run = _paused ? 0 : max(0, k.now().difference(_at).inMilliseconds);
    return Duration(milliseconds: min(_ms + run, Lim.recLimitMs));
  }

  /// 记录变了：换了一场、停了、时长对过了。
  void refresh() {
    Rec? now;
    for (final r in book.newest) {
      if (r.live) {
        now = r;
        break;
      }
    }
    if (!identical(now, _rec)) {
      _rec = now;
      _level = 0;
      _seen = -1;
      _paused = false;
    }
    if (now != null) {
      if (now.durMs != _seen) {
        _seen = now.durMs;
        _set(now.durMs);
      }
      final turns = now.marks.where((m) => m.kind == EMarkKind.pause || m.kind == EMarkKind.resume);
      final paused = turns.isNotEmpty && turns.last.kind == EMarkKind.pause;
      if (paused != _paused) {
        _set(_dur.inMilliseconds);
        _paused = paused;
      }
    }
    _emit();
    _watch();
  }

  void _set(int ms) {
    _ms = ms;
    _at = k.now();
  }

  void _report(PushRecLevel p) {
    if (_rec?.clipId != p.id) return;
    if (p.ms >= 0) _set(p.ms);
    _level = ((p.db - kLevelFloorDb) * 100 ~/ -kLevelFloorDb).clamp(0, 100);
    // 还在报音量，就是还在录。
    _stopping = '';
    _emit();
  }

  void caption(String recId, String text) {
    _captionOf = recId;
    _caption = text;
    _emit();
  }

  /// 手机上刚点了停。
  void stopped() {
    _stopping = _rec?.id ?? '';
    _hold?.cancel();
    _hold = Timer(kUndoStop, () {
      _stopping = '';
      refresh();
    });
    _emit();
    _watch();
  }

  void _emit() {
    final v = value;
    if (v == null && _blank) return;
    _blank = v == null;
    _c.add(v);
  }

  void _watch() {
    final on = _c.hasListener && value != null && k.host.opener.foreground;
    if (on && _tick == null) {
      _tick = Timer.periodic(const Duration(seconds: 1), (_) => _emit());
    } else if (!on) {
      _tick?.cancel();
      _tick = null;
    }
    if (on != _told && k.clip.ready.value && !_telling) unawaited(_tell(on));
  }

  Future<void> _tell(bool on) async {
    _telling = true;
    try {
      await k.clip.call(RecWatchReq(on: on));
      _told = on;
    } on BrainError {
      // 没说成只是没有音量条，下次有变化再说。
      _telling = false;
      return;
    }
    _telling = false;
    _watch();
  }
}

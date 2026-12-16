/// 在手机上听原声：把几段接成一截交给系统放，放完接下一截。
///
/// 系统的播放器只会「放、停、告诉我放到哪了」，不会从中间开始，所以拖动就是从那个位置
/// 重新切一截（Opus 一包 60 毫秒，切在包的边上，不用解码）。
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'consts.dart';
import 'model.dart';
import 'ogg.dart';
import 'sync.dart';

class Player {
  Player(this.k, this.book, this.sync);
  final Kernel k;
  final Book book;
  final Sync sync;
  final shown = Cell<PlayView?>(null);

  /// 每次开始、暂停、拖动都换一个号；号不对的回调都是上一次的，不理。
  int _turn = 0;
  Rec? _rec;

  /// 这一截在整场里从哪开始、多长、什么时候开始放的、放到哪了。毫秒。
  int _base = 0, _len = 0, _at = 0;
  DateTime _since = DateTime(2000), _heard = DateTime(2000);
  bool _warm = false;
  StreamSubscription<Duration>? _pos;
  Timer? _tick;

  Duration _dur(Rec r) => Duration(milliseconds: max(r.durMs, r.segs.isEmpty ? 0 : r.segs.last.end));

  void _show(Rec r, int ms, {bool playing = false, bool loading = false}) {
    final dur = _dur(r);
    shown.value = PlayView(
      r.id,
      playing: playing,
      loading: loading,
      pos: Duration(milliseconds: min(ms, dur.inMilliseconds)),
      dur: dur,
    );
  }

  Future<void> play(Rec r, {Duration? from}) async {
    if (r.live) throw const BrainError('这场还在录，停了就能听。', code: ClipErr.recording);
    if (!r.segs.any((s) => s.got) && !r.clipAudio) throw _silent(r);
    final old = shown.value;
    var ms = (from ?? (old?.id == r.id ? old!.pos : Duration.zero)).inMilliseconds;
    if (ms < 0 || ms >= _dur(r).inMilliseconds - kPlayEnd.inMilliseconds) ms = 0;
    final turn = _halt();
    _rec = r;
    // 拖到了还没传过来的地方，等的时候原来那一截不该接着响。
    if (old != null && old.playing) await k.host.audio.stop();
    if (turn != _turn) return;
    try {
      await _from(r, ms, turn);
    } on BrainError {
      if (turn == _turn) _show(r, ms);
      rethrow;
    }
  }

  static BrainError _silent(Rec r) =>
      BrainError(r.cleaned ? '原声到期清掉了，只有文字。' : '这条没有留下声音，只有文字。', code: 'no_audio');

  Future<void> pause() async {
    final r = _rec, p = shown.value;
    if (r == null || p == null || !p.playing && !p.loading) return;
    _halt();
    _show(r, p.pos.inMilliseconds);
    await k.host.audio.stop();
  }

  /// 这条删了、数据清空了。
  Future<void> stop([String? id]) async {
    final p = shown.value;
    if (p == null || id != null && p.id != id) return;
    _halt();
    _rec = null;
    shown.value = null;
    if (p.playing) await k.host.audio.stop();
  }

  int _halt() {
    _tick?.cancel();
    unawaited(_pos?.cancel());
    _pos = null;
    // 还在等第一声的那次播放也算完了，不然叫它的人一直等着。
    if (_moved case final m? when !m.isCompleted) m.complete();
    return ++_turn;
  }

  /// 从 [ms] 开始放一截。没有声音的地方跳过去；还在背夹上的先取过来。
  Future<void> _from(Rec r, int ms, int turn) async {
    if (r.segs.isEmpty && r.clipAudio) {
      // 还没问过有哪几段：别的手机整理过的、刚录完的。
      _show(r, ms, loading: true);
      await _wait(r, turn, () => r.segs.isNotEmpty || !r.clipAudio);
      if (turn != _turn) return;
      if (r.dead) return stop(r.id);
      // 问的时候正好在背夹上删了。
      if (r.segs.isEmpty) throw _silent(r);
    }
    while (true) {
      final i = r.segs.indexWhere((s) => s.end > ms && !s.lost);
      if (i < 0) return _end(r);
      final s = r.segs[i];
      if (ms < s.t0) ms = s.t0;
      if (!s.got) {
        _show(r, ms, loading: true);
        await _wait(r, turn, () => s.got || s.lost, from: s.n);
        if (turn != _turn) return;
        // 等的时候在背夹上被删了，手机上也没留下什么。
        if (r.dead) return stop(r.id);
        continue;
      }
      final skip = (ms - s.t0) ~/ Lim.opusFrameMs, from = s.t0 + skip * Lim.opusFrameMs;
      final b = await _chunk(r, i, skip);
      if (turn != _turn) return;
      if (b == null) {
        // 这一段打不开，跳到下一段。
        ms = s.end;
        continue;
      }
      _base = from;
      _len = b.$2;
      return _start(r, b.$1, turn);
    }
  }

  /// 从第 [i] 段起接够一截。中间断开就先到这里，下一截再跳过去。
  Future<(Uint8List, int)?> _chunk(Rec r, int i, int skip) async {
    final j = OggJoin();
    for (var n = i; n < r.segs.length && j.ms < kChunkMs; n++) {
      final s = r.segs[n];
      if (!s.got || n > i && (s.t0 - r.segs[n - 1].end).abs() > Lim.opusFrameMs) break;
      final b = await k.store.bytes(segFile(r.id, s.n));
      try {
        if (b == null) break;
        j.add(b, skip: n == i ? skip : 0);
      } on FormatException {
        break;
      }
    }
    return j.ms == 0 ? null : (j.done(), j.ms);
  }

  /// 叫背夹传过来，等到 [ok] 为止。
  Future<void> _wait(Rec r, int turn, bool Function() ok, {int from = 1}) async {
    if (!k.clip.ready.value) {
      throw const BrainError('声音还在背夹上。把它靠近手机，连上再听。', fix: Fix.connect, code: 'no_clip');
    }
    r
      ..want = true
      ..cleaned = false;
    await book.save(r);
    sync.push(r, from: from);
    final done = Completer<void>();
    final sub = book.changed.listen((id) {
      if (id == r.id && (r.dead || ok()) && !done.isCompleted) done.complete();
    });
    try {
      // 换了一条、按了暂停，也不用再等；每秒看一眼。
      final limit = k.now().add(kPlayWait);
      while (!done.isCompleted && turn == _turn && k.clip.ready.value && k.now().isBefore(limit)) {
        await Future.any([done.future, Future<void>.delayed(const Duration(seconds: 1))]);
      }
    } finally {
      unawaited(sub.cancel());
    }
    if (done.isCompleted || turn != _turn) return;
    throw const BrainError('声音还没从背夹传过来，等会儿再听。', fix: Fix.retry, code: ClipErr.timeout);
  }

  Future<void> _start(Rec r, Uint8List ogg, int turn) async {
    _since = _heard = k.now();
    _warm = false;
    _at = 0;
    _pos = k.host.audio.position.listen((p) => _move(r, p.inMilliseconds, turn));
    _tick = Timer.periodic(const Duration(seconds: 1), (_) => _check(r, turn));
    _show(r, _base, playing: true);
    // 有的系统开始放就返回，有的放完才返回：开始动了就算成功，返回只用来发现放不出来。
    final ok = Completer<void>();
    _moved = ok;
    unawaited(
      k.host.audio
          .play(ogg)
          .then(
            (_) {
              if (!ok.isCompleted) ok.complete();
            },
            onError: (Object e) {
              if (!ok.isCompleted) ok.completeError(e);
            },
          ),
    );
    try {
      await ok.future;
    } on Object {
      if (turn == _turn) _halt();
      throw const BrainError('手机放不出这段声音，换个时候再试。', fix: Fix.retry, code: 'audio');
    }
  }

  Completer<void>? _moved;

  void _move(Rec r, int ms, int turn) {
    if (turn != _turn) return;
    final run = k.now().difference(_since).inMilliseconds;
    // 比真正过去的时间还靠后，是上一截没来得及撤掉的。
    if (ms > run + kPlaySlack.inMilliseconds) return;
    if (_moved case final m? when !m.isCompleted) m.complete();
    _heard = k.now();
    _warm = true;
    _at = ms;
    _show(r, _base + ms, playing: true);
    if (ms >= _len - kPlayEnd.inMilliseconds) _next(r);
  }

  void _check(Rec r, int turn) {
    if (turn != _turn || k.now().difference(_heard) < (_warm ? kPlayQuiet : kPlayWarm)) return;
    // 有的系统最后一下不报。剩得不多又安静了，就是放完了；还剩很多，就是被电话、别的 App 打断了。
    if (_warm && _len - _at <= kPlayQuiet.inMilliseconds) return _next(r);
    // 一声都没出来：告诉点播放的人。
    if (_moved case final m? when !m.isCompleted) m.completeError(TimeoutException(null));
    _halt();
    _show(r, _base + _at);
  }

  void _next(Rec r) {
    final at = _base + _len;
    final turn = _halt();
    _from(r, at, turn).catchError((Object _) {
      // 下一截还没传过来、或者放不出来：停在这里，用户再点一下会说原因。
      if (turn == _turn) _show(r, at);
    });
  }

  void _end(Rec r) {
    _halt();
    _show(r, _dur(r).inMilliseconds);
  }
}

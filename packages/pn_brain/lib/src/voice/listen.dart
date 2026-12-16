/// 收一句话：声音到一包就往识别送一包，屏上跟着出字；松手以后给出全部声音和识别出来的话。
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../kernel.dart';
import '../live.dart';
import 'deadline.dart';
import 'limits.dart';

/// 怎么结束的。
enum Ended {
  /// 说完松手。
  done,

  /// 背夹说这句不要了。
  cancelled,

  /// 说到一半断了线，或者一直等不到「说完了」。
  broken,
}

class Listener {
  Listener(this.k, int stream, {required this.onText}) : _heard = k.clip.hear(stream) {
    _guard = Timer(kListenMax, () => drop(ClipErr.timeout));
    _live = k.hub.stt?.openStream(hotwords: k.prefs.value.hotwords);
    _words = _live?.results.listen(
      (r) {
        _text = r.text;
        if (!r.isFinal) onText(r.text);
      },
      // 边说边识别断了不要紧：声音都留着，说完再整段识别一次。
      onError: (Object e) => _liveEnd(e),
      onDone: () => _liveEnd(null),
    );
    _sub = _heard.packets.listen(
      (p) {
        packets.add(p);
        if (p.isNotEmpty) _live?.add(p);
      },
      // 断线、背夹没说完就停了，都从这里来。
      onError: (Object e) => drop(e is BrainError ? e.code ?? ClipErr.internal : ClipErr.internal),
      onDone: _closed,
    );
  }

  final Kernel k;

  /// 边说边出的字，从头到现在的全部。
  final void Function(String text) onText;

  final Heard _heard;
  final packets = <Uint8List>[];
  int _ms = 0;

  late final StreamSubscription<Uint8List> _sub;
  late final Timer _guard;
  SttStream? _live;
  StreamSubscription<SttPartial>? _words;
  String _text = '';

  final _liveDone = Completer<Object?>();
  final _ended = Completer<Ended>();
  bool _gotEnd = false, _isClosed = false;
  Timer? _wait;

  /// 松手了（或断了、取消了）。之后 [packets] 不再变。
  Future<Ended> get ended => _ended.future;

  /// 断了的原因，背夹那边的错误名。
  String why = '';

  /// 缺了几包。丢的那一包是空的，两边数得不一样就取多的。
  int get lost => max(_heard.lost(), packets.where((p) => p.isEmpty).length);

  /// 说了多久。背夹没说就按收到的包算。
  int get ms => _ms > 0 ? _ms : packets.length * Lim.opusFrameMs;

  void _liveEnd(Object? e) {
    if (!_liveDone.isCompleted) _liveDone.complete(e);
  }

  /// 背夹推来 ai_end。它可能比最后几包先到，声音流关了才算收完。
  void end(PushAiEnd p) {
    if (p.cancelled == true) return _finish(Ended.cancelled);
    _gotEnd = true;
    _ms = p.ms.clamp(0, Lim.voiceMaxMs + 1000);
    if (_isClosed) return _finish(Ended.done);
    _wait ??= Timer(kTailWait, () => _finish(Ended.done));
  }

  void _closed() {
    _isClosed = true;
    if (_gotEnd) return _finish(Ended.done);
    // 线断了不会再有 ai_end；没断就是它丢了，过几秒会重发。一直不来，说明话没说完，不能当成说完了去办。
    _wait ??= Timer(k.clip.ready.value ? kEndWait : Duration.zero, () => drop(ClipErr.timeout));
  }

  /// 不听了，[code] 是为什么。
  void drop(String code) {
    if (!_ended.isCompleted) why = code;
    _finish(Ended.broken);
  }

  void _finish(Ended e) {
    if (_ended.isCompleted) return;
    _guard.cancel();
    _wait?.cancel();
    _ended.complete(e);
    unawaited(_sub.cancel());
    if (e != Ended.done) close();
  }

  /// 用完了：边说边识别的那条线还连着就挂掉。太短、缺包太多没去识别的，也靠它收尾。
  void close() {
    final live = _live;
    _live = null;
    unawaited(_words?.cancel());
    unawaited(live?.cancel());
  }

  /// 说完以后要那句话。边说边识别的还活着就等它收尾；它断了，就拿 [ogg] 整段识别一次。
  Future<String> text(Uint8List ogg, String id, Deadline late, CancelToken cancel) async {
    final live = _live;
    if (live != null && !_liveDone.isCompleted) {
      try {
        return await k.svc(
          TraceName.pttStt,
          () => late.wait(_tail(live), ServiceId.bailian, cancel),
          s: id,
          ok: (t) => (a: null, b: t.runes.length, c: null),
        );
      } on BrainError {
        if (cancel.cancelled) rethrow;
      } finally {
        close();
      }
    }
    return recognize(k, ogg, id, late, cancel);
  }

  Future<String> _tail(SttStream live) async {
    await live.finish();
    final e = await _liveDone.future.timeout(kLiveTail, onTimeout: () => _liveCut);
    if (e == null) return _text.trim();
    throw e is ServiceException ? e : _liveCut;
  }
}

const _liveCut = ServiceException(ServiceId.bailian, ServiceErr.timeout, '语音识别断了，再说一遍。');

/// 收到的裸包封成 Ogg，识别服务和「再办一次」都用它。
Uint8List oggOf(List<Uint8List> packets) => muxOggOpus([
  for (final p in packets)
    if (p.isNotEmpty) p,
], frameMs: Lim.opusFrameMs);

const _noStt = ServiceException(ServiceId.bailian, ServiceErr.notConfigured, '先在手机上填语音服务的 key。');

/// 整段识别一次。没听出人声返回空的。
Future<String> recognize(Kernel k, Uint8List ogg, String id, Deadline late, CancelToken cancel) async {
  final r = await k.svc(
    TraceName.pttStt,
    () {
      final stt = k.hub.stt;
      if (stt == null) throw _noStt;
      return late.wait(
        stt.recognize(ogg, hotwords: k.prefs.value.hotwords, cancel: cancel),
        ServiceId.bailian,
        cancel,
      );
    },
    s: id,
    ok: (r) => (a: null, b: r.text.trim().runes.length, c: null),
  );
  return r.text.trim();
}

/// 几乎每一包都很小 = 没人在说话。只在识别有字时用来挡「把热词当成结果」，不拿它决定听不听。
bool looksSilent(List<Uint8List> packets) {
  final full = packets.where((p) => p.isNotEmpty);
  return full.isEmpty || full.where((p) => p.length > kQuietBytes).length * 20 < full.length;
}

/// 静音时识别服务会把热词当成结果吐出来：整句话全是热词拼的。
bool onlyHotwords(String text, List<String> hotwords) {
  var t = text.replaceAll(RegExp(r'[\s，,。.、！!？?]'), '');
  if (t.isEmpty) return true;
  for (final w in [...hotwords]..sort((a, b) => b.length.compareTo(a.length))) {
    final bare = w.replaceAll(RegExp(r'\s'), '');
    if (bare.isNotEmpty) t = t.replaceAll(bare, '');
  }
  return t.isEmpty;
}

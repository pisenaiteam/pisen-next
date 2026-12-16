/// 收背夹来的说话声，往背夹放声音。
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;

import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'consts.dart';
import 'core.dart';
import 'errors.dart';
import 'line.dart';

/// play_begin 的 text 最多 240 字节（docs/02a）。
const int _kPlayText = 240;

const BrainError _cancelled = BrainError('已停下。', code: ClipErr.cancelled);

class VoiceBox {
  VoiceBox(this._core, this._line);
  final LinkCore _core;
  final Line _line;
  late final ClipPlayer _player = ClipPlayer(_line.client);

  final Map<int, VoiceIn> _in = {};
  static final Uint8List _gap = Uint8List(0);

  /// 背夹开始说一段。流编号循环用，新的盖掉旧的。
  void note(VoiceIn v) => _in[v.begin.stream] = v;

  Heard hear(int stream) {
    // 声音只能有一个人听，取走就没了
    final v = _in.remove(stream);
    if (v == null) return nothing;
    return Heard(_listen(v), () => v.lost);
  }

  /// 没有这一段，或者连接已经断了。
  static Heard get nothing => Heard(
    Stream.error(const BrainError('刚才那段声音没收到，再说一次。', fix: Fix.retry, code: ClipErr.notFound)),
    () => 0,
  );

  Stream<Uint8List> _listen(VoiceIn v) async* {
    final it = StreamIterator(v.packets);
    var filled = 0;
    try {
      while (await it.moveNext().timeout(kVoiceIdle)) {
        final p = it.current;
        for (var i = min(p.lost, kGapMax); i > 0; i--) {
          yield _gap;
        }
        filled += p.lost;
        yield p.data;
      }
    } on TimeoutException {
      // ai_end 没来，也没有新声音。半句话拿去识别会听错意思，宁可让用户再说一次
      throw const BrainError('背夹那边没说完就停了，再说一次。', fix: Fix.retry, code: ClipErr.timeout);
    } finally {
      unawaited(it.cancel());
    }
    final end = await v.end;
    // 结尾丢的几包没有下一包来报数，用总长补
    for (var i = min(end.lost - filled, kGapMax); i > 0; i--) {
      yield _gap;
    }
    if (end.broken) throw brainOf(const ClipError.closed());
  }

  Future<void> play(EPlayKind kind, Stream<Uint8List> packets, {String? text, CancelToken? cancel}) async {
    if (cancel?.cancelled ?? false) throw _cancelled;
    var begun = false, over = false;
    // ClipPlayer 等背夹应了 play_begin 才来取第一包，所以「有人来取」就是「背夹肯放了」
    Stream<Uint8List> source() async* {
      begun = true;
      if (kind == EPlayKind.reply) _core.k.trace(TraceName.sayBegin);
      yield* packets;
    }

    cancel?.onCancel(() {
      // 放完以后再取消，不能把别人后来放的停掉
      if (!over) _player.stop().ignore();
    });
    try {
      final t = text == null ? null : cut(text, _kPlayText);
      final e = await _player.play(source(), kind: kind, text: t);
      switch (e.st) {
        case EPlaySt.done:
          return;
        case EPlaySt.failed:
          throw const BrainError('背夹没放出声音，再试一次；还不行就去「硬件自检」查一下喇叭。', fix: Fix.retry, code: ClipErr.io);
        case EPlaySt.stopped || EPlaySt.started:
          throw _cancelled;
      }
    } on ClipError catch (e) {
      if (!begun && kind == EPlayKind.reply) _core.k.trace(TraceName.sayBegin, ok: false, s: e.code);
      throw brainOf(e);
    } finally {
      over = true;
    }
  }
}

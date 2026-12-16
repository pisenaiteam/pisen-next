/// 在背夹上放一段 Opus：切帧、按实时速度往下喂、等它放完。
/// 收背夹来的语音在 client.dart 的 [VoiceIn]。
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'client.dart';
import 'errors.dart';
import 'frame.dart';
import 'gen/messages.g.dart';
import 'ogg_opus.dart';

/// 一条连接配一个。同时只放一段，放新的会先停旧的。
class ClipPlayer {
  /// [lead]：最多比实时早多少送到背夹。背夹的缓冲要比它大，满了它只能丢。
  ClipPlayer(this.client, {this.lead = const Duration(milliseconds: 1500)});
  final ClipClient client;
  final Duration lead;

  int _id = 0;
  Completer<PushPlayEvt>? _now;

  /// 放一段 16 kHz 单声道 Opus，每个元素一个包；可以边合成边给。放完、被停、失败都返回背夹的结果。
  Future<PushPlayEvt> play(Stream<Uint8List> packets, {required EPlayKind kind, String? text}) async {
    await stop();
    final id = _id = _id % 255 + 1;
    final over = _now = Completer<PushPlayEvt>();
    over.future.ignore();
    final sub = client.pushes.listen(
      (p) {
        if (p is PushPlayEvt && p.playId == id && p.st != EPlaySt.started && !over.isCompleted) over.complete(p);
      },
      onDone: () {
        if (!over.isCompleted) over.completeError(const ClipError.closed());
      },
    );
    final src = StreamIterator(packets);
    var began = false;
    try {
      await client.request(PlayBeginReq(playId: id, kind: kind, text: text), urgent: true);
      began = true;
      // 已经送过去的声音会在这个时刻放完。源头断顿时从现在重新算，不然补来的一大批会撑爆背夹的缓冲
      var endAt = 0.0;
      for (var seq = 0; !over.isCompleted; seq++) {
        final more = await Future.any([src.moveNext(), over.future.then((_) => false)]);
        if (!more || over.isCompleted) break;
        final ahead = endAt - client.nowMs() - lead.inMilliseconds;
        if (ahead > 0) await Future.any([Future<void>.delayed(Duration(milliseconds: ahead.ceil())), over.future]);
        if (over.isCompleted) break;
        final p = src.current;
        for (final f in sliceVoice(p, stream: id, seq: seq, maxFrame: client.link.maxFrame)) {
          await client.sendBulk(f);
        }
        endAt = max(endAt, client.nowMs().toDouble()) + opusPacketMs(p);
      }
      if (!over.isCompleted) {
        await client.request(PlayEndReq(playId: id));
        final left = Duration(milliseconds: max(0, endAt - client.nowMs()).ceil()) + const Duration(seconds: 5);
        return await over.future.timeout(
          left,
          onTimeout: () => throw const ClipError(ClipErrKind.timeout, ClipErr.timeout, op: 'play_end'),
        );
      }
      return await over.future;
    } finally {
      if (_now == over) _now = null;
      // 声音的来源出错了，别让背夹一直等下文
      if (began && !over.isCompleted && client.isUp) client.request(const PlayStopReq(), urgent: true).ignore();
      unawaited(sub.cancel());
      unawaited(src.cancel());
    }
  }

  /// 停掉正在放的。没在放就什么都不做。
  Future<void> stop() async {
    final now = _now;
    if (now == null || now.isCompleted) return;
    now.complete(PushPlayEvt(playId: _id, st: EPlaySt.stopped));
    if (client.isUp) await client.request(const PlayStopReq(), urgent: true);
  }
}

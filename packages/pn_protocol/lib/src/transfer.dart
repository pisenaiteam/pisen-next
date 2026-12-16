/// 传文件：收（录音、日志、死机转储）和发（升级包）。规则见 docs/02-协议.md 第 7 节。
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'client.dart';
import 'crc.dart';
import 'errors.dart';
import 'frame.dart';
import 'gen/messages.g.dart';

/// 已经收好多少。断线以后拿同一个再调一次 [fetchFile]，就从这里接着传。
class FileCursor {
  FileCursor({this.off = 0, this.crc = 0});

  /// 从头开始连续写好的长度。
  int off;

  /// 这一段的 CRC-32。
  int crc;

  void _reset([int off = 0, int crc = 0]) {
    this.off = off;
    this.crc = crc;
  }
}

/// 这一次没传完，但值得从 [FileCursor] 的位置再来。
class _Again implements Exception {
  const _Again(this.code, this.why);
  final String code, why;
}

class _Route implements XferRoute {
  _Route({this.chunk, this.ack, this.end});
  final void Function(FileChunk c)? chunk;
  final void Function(PushXferAck a)? ack;
  final void Function(PushXferEnd e)? end;
  @override
  void onChunk(FileChunk c) => chunk?.call(c);
  @override
  void onAck(PushXferAck a) => ack?.call(a);
  @override
  void onEnd(PushXferEnd e) => end?.call(e);
}

/// 从背夹取一个文件，返回整个文件的长度和 CRC-32。
///
/// [write] 写完再返回：它返回以后这一块才算收好、才向背夹确认。它抛的错会原样抛出来，传输随之取消。
/// [cancel] 完成 = 不要了，抛 `cancelled`。
///
/// 丢块、停滞、校验不对会自己从断点再来，连续 [maxRetry] 次没有进展才放弃；
/// 断线抛 [ClipErrKind.closed]，重新连上后带着同一个 [cursor] 再调。
Future<({int size, int crc32})> fetchFile(
  ClipClient client, {
  required EXferSrc src,
  required String id,
  required String file,
  required FutureOr<void> Function(int off, Uint8List data) write,
  FileCursor? cursor,
  void Function(int done, int size)? onProgress,
  Duration stall = const Duration(seconds: 10),
  int maxRetry = 3,
  Future<void>? cancel,
}) async {
  final cur = cursor ?? FileCursor();
  for (var tries = 0; ;) {
    final before = cur.off;
    try {
      return await _fetchOnce(client, (route) async {
        final r = await client.request(
          FileOpenReq(src: src, id: id, file: file, off: before == 0 ? null : before),
          // 应答后面紧跟着数据，登记不能等到下一轮事件循环
          onReply: (r) => route(r.xfer),
        );
        return (xfer: r.xfer, size: r.size, crc32: r.crc32);
      }, write, cur, stall: stall, onProgress: onProgress, cancel: cancel);
    } on _Again catch (e) {
      if (cur.off > before) tries = 0;
      if (++tries > maxRetry) throw ClipError(ClipErrKind.transfer, e.code, op: 'file_open', detail: e.why);
    }
  }
}

/// 取背夹现在显示的画面，没装屏也能看。只在 USB 产线会话里能用，没锁定才行。
Future<({int w, int h, Uint8List rgb565})> fetchShot(ClipClient client) async {
  for (var tries = 1; ; tries++) {
    final out = BytesBuilder(copy: false);
    late FacShotRsp shot;
    try {
      await _fetchOnce(client, (route) async {
        shot = await client.request(const FacShotReq(), onReply: (r) => route(r.xfer));
        // 和 file_open 不一样：背夹等到这一句才开始发
        client.request(XferAckReq(xfer: shot.xfer, off: 0, crc32: 0), urgent: true).ignore();
        return (xfer: shot.xfer, size: shot.size, crc32: null);
      }, (_, d) => out.add(d), FileCursor());
      return (w: shot.w, h: shot.h, rgb565: out.takeBytes());
    } on _Again catch (e) {
      // 每次都是一张新画面，接不上前一张，只能从头来
      if (tries == 3) throw ClipError(ClipErrKind.transfer, e.code, op: 'fac_shot', detail: e.why);
    }
  }
}

typedef _Opened = ({int xfer, int size, int? crc32});

Future<({int size, int crc32})> _fetchOnce(
  ClipClient client,
  Future<_Opened> Function(void Function(int xfer) route) open,
  FutureOr<void> Function(int off, Uint8List data) write,
  FileCursor cur, {
  Duration stall = const Duration(seconds: 10),
  void Function(int done, int size)? onProgress,
  Future<void>? cancel,
}) async {
  final openAt = cur.off, crcAtOpen = cur.crc;
  final events = StreamController<Object>();
  final rsp = await open((xfer) => client.routeXfer(xfer, _Route(chunk: events.add, end: events.add)));
  void fail(Object e) {
    if (!events.isClosed) events.addError(e);
  }

  unawaited(client.closed.then((why) => fail(ClipError.closed(why))));
  unawaited(cancel?.then((_) => fail(const ClipError(ClipErrKind.transfer, ClipErr.cancelled, op: 'file_open'))));

  // 确认是累计的：前一条还在路上时只留最新的，免得后发的先到
  (int, int)? ackNext;
  var acking = false;
  Future<void> ack(int off, int crc) async {
    ackNext = (off, crc);
    if (acking) return;
    acking = true;
    while (ackNext != null) {
      final (o, c) = ackNext!;
      ackNext = null;
      try {
        await client.request(XferAckReq(xfer: rsp.xfer, off: o, crc32: c), urgent: true);
      } on ClipError catch (e) {
        if (e.kind != ClipErrKind.closed) fail(_Again(e.code, '确认没送到：$e'));
        break;
      }
    }
    acking = false;
  }

  var done = false;
  try {
    if (rsp.size < openAt) {
      cur._reset();
      throw const _Again(ClipErr.badHash, '文件变短了，从头来');
    }
    // 这次打开以来的累计，和 xfer_ack、xfer_end 同一口径
    var crc = 0, acked = openAt;
    PushXferEnd? end;

    Future<void> take(FileChunk c) async {
      if (c.off < cur.off) return; // 重复的
      if (c.off > cur.off) throw _Again(ClipErr.io, '丢了 ${cur.off}–${c.off}');
      if (cur.off + c.data.length > rsp.size) throw _Again(ClipErr.badHash, '比说好的长');
      if (c.data.isNotEmpty) {
        await write(cur.off, c.data);
        crc = crc32(c.data, crc);
        cur.crc = crc32(c.data, cur.crc);
        cur.off += c.data.length;
        onProgress?.call(cur.off, rsp.size);
      }
      if (c.last && cur.off < rsp.size) throw _Again(ClipErr.badHash, '没到说好的长度就结束了');
    }

    final it = StreamIterator(events.stream);
    // 大小为 0，或者上次其实已经收完
    if (cur.off == rsp.size) unawaited(ack(cur.off, crc));
    while (cur.off < rsp.size) {
      final more = await it.moveNext().timeout(stall, onTimeout: () => throw const _Again(ClipErr.timeout, '停住了'));
      if (!more) throw const _Again(ClipErr.internal, '事件流关了');
      switch (it.current) {
        case final FileChunk c:
          await take(c);
          if (cur.off == rsp.size || cur.off - acked >= Lim.xferWindow ~/ 2) {
            acked = cur.off;
            unawaited(ack(cur.off, crc));
          }
        case final PushXferEnd e when !e.ok:
          // 背夹发现我们算的 CRC 不对：这次收的都不可信，退回打开时的位置
          if (e.err == ClipErr.badHash) cur._reset(openAt, crcAtOpen);
          throw _Again(e.err ?? ClipErr.io, '背夹停了：${e.err}');
        case final PushXferEnd e:
          end = e; // 控制消息跑到数据前面了，后面的块还会来
      }
    }

    final whole = rsp.crc32;
    if (whole == null && end == null) {
      // 打开时不知道整个文件的 CRC，等背夹最后那一句
      while (end == null && await it.moveNext().timeout(_endWait, onTimeout: () => false)) {
        if (it.current case final PushXferEnd e) end = e;
      }
    }
    if (whole != null ? whole != cur.crc : end != null && (!end.ok || end.crc32 != crc)) {
      cur._reset();
      throw const _Again(ClipErr.badHash, '整个文件对不上，从头来');
    }
    done = true;
    return (size: rsp.size, crc32: cur.crc);
  } finally {
    client.routeXfer(rsp.xfer, null);
    unawaited(events.close());
    if (!done && client.isUp) client.request(XferAbortReq(xfer: rsp.xfer)).ignore();
  }
}

const Duration _endWait = Duration(milliseconds: Lim.rspTimeoutMs);

/// 往背夹送一个文件（升级包）。业务先发 `ota_begin` 拿到 [xfer] 和 [off]，这里从 [off] 送到底，
/// 全部确认收好才返回；之后业务再发 `ota_end`。
///
/// 中间出错抛 [ClipErrKind.transfer]，不自己重来：重来要重新 `ota_begin`，从哪接着由背夹说了算。
/// [stall] 要比背夹擦一大块闪存的时间长。[cancel] 完成 = 不要了。
Future<void> putFile(
  ClipClient client, {
  required int xfer,
  required int off,
  required Uint8List data,
  void Function(int done, int size)? onProgress,
  Duration stall = const Duration(seconds: 20),
  Future<void>? cancel,
}) async {
  if (off < 0 || off > data.length) throw RangeError.range(off, 0, data.length, 'off');
  // 有动静（确认、结束、断线、取消）就叫醒
  var wake = Completer<void>();
  void kick() {
    if (!wake.isCompleted) wake.complete();
  }

  ClipError bad(String code, String why) => ClipError(ClipErrKind.transfer, code, op: 'xfer', detail: why);

  final acks = <PushXferAck>[];
  PushXferEnd? end;
  var stopped = false;
  client.routeXfer(
    xfer,
    _Route(
      ack: (a) {
        acks.add(a);
        kick();
      },
      end: (e) {
        end = e;
        kick();
      },
    ),
  );
  unawaited(client.closed.then((_) => kick()));
  unawaited(
    cancel?.then((_) {
      stopped = true;
      kick();
    }),
  );
  try {
    var acked = off, sent = off, crc = 0;
    while (acked < data.length) {
      wake = Completer<void>();
      for (final a in acks) {
        if (a.off <= acked) continue; // 迟到的
        if (a.off > sent) throw bad(ClipErr.internal, '确认了还没发的 ${a.off}');
        crc = crc32(Uint8List.sublistView(data, acked, a.off), crc);
        if (a.crc32 != null && a.crc32 != crc) throw bad(ClipErr.badHash, '到 ${a.off} 对不上');
        acked = a.off;
        onProgress?.call(acked, data.length);
      }
      acks.clear();
      if (end case final PushXferEnd e when !e.ok) throw bad(e.err ?? ClipErr.io, '背夹停了');
      if (stopped) {
        client.request(XferAbortReq(xfer: xfer)).ignore();
        throw bad(ClipErr.cancelled, '调用方取消');
      }
      if (!client.isUp) throw ClipError.closed(await client.closed);

      final room = min(acked + Lim.xferWindow, data.length);
      if (sent < room) {
        final to = min(sent + client.link.maxFrame - kFrameHead, room);
        final last = to == data.length;
        await client.sendBulk(fileFrame(xfer, sent, Uint8List.sublistView(data, sent, to), last: last));
        sent = to;
      } else if (acked < data.length) {
        await wake.future.timeout(stall, onTimeout: () => throw bad(ClipErr.timeout, '等不到确认'));
      }
    }
  } finally {
    client.routeXfer(xfer, null);
  }
}

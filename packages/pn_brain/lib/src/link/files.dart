/// 传文件：从背夹取，往背夹送。断了从断点接着来，大的走局域网，同时传的限个数。
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;

import '../live.dart';
import 'consts.dart';
import 'core.dart';
import 'errors.dart';
import 'line.dart';

const BrainError _cancelled = BrainError('已取消。', code: ClipErr.cancelled);
const BrainError _tooBig = BrainError('这个文件大得不正常，没有继续传。', code: ClipErr.tooBig);

class _Job {
  _Job(this.src, this.id, this.file, this.auto, this.onProgress, this.cancel);
  final EXferSrc src;
  final String id, file;

  /// 自动拿的，排在用户点的后面。
  final bool auto;
  final void Function(int done, int total)? onProgress;
  final CancelToken? cancel;
  final Completer<Uint8List> done = Completer();

  /// 完成 = 不要了。给 fetchFile 用。
  final Completer<void> stop = Completer();
  BrainError? why;

  void abort(BrainError e) {
    why ??= e;
    if (!stop.isCompleted) stop.complete();
  }
}

/// 收到的内容。接着传的时候从断点往后写，所以要能退回去。
class _Buf {
  Uint8List _b = Uint8List(64 * 1024);
  int _n = 0;

  void write(int off, Uint8List d) {
    _n = off + d.length;
    if (_n > _b.length) {
      final bigger = Uint8List(max(_n, _b.length * 2));
      bigger.setRange(0, off, _b);
      _b = bigger;
    }
    _b.setRange(off, _n, d);
  }

  Uint8List take(int size) => Uint8List.sublistView(_b, 0, min(_n, size));
}

class FileRoom {
  FileRoom(this._core);
  final LinkCore _core;
  final List<_Job> _wait = [];
  final Set<_Job> _going = {};

  /// 正在往背夹送的。背夹两头加起来最多同时传两个。
  int _sending = 0;

  Future<Uint8List> fetch(
    EXferSrc src,
    String id,
    String file, {
    bool auto = false,
    void Function(int done, int total)? onProgress,
    CancelToken? cancel,
  }) {
    if (cancel?.cancelled ?? false) return Future.error(_cancelled);
    if (!_core.ready.value) return Future.error(BrainError.noClip);
    final j = _Job(src, id, file, auto, onProgress, cancel);
    final firstAuto = auto ? -1 : _wait.indexWhere((x) => x.auto);
    _wait.insert(firstAuto < 0 ? _wait.length : firstAuto, j);
    cancel?.onCancel(() {
      j.abort(_cancelled);
      if (_wait.remove(j)) j.done.completeError(_cancelled);
    });
    _pump();
    return j.done.future;
  }

  void _pump() {
    while (_wait.isNotEmpty && _going.length + _sending < kFetchSlots) {
      final j = _wait.removeAt(0);
      _going.add(j);
      unawaited(
        _run(j).then(j.done.complete, onError: j.done.completeError).whenComplete(() {
          _going.remove(j);
          _pump();
        }),
      );
    }
  }

  /// 解绑、清空：手上的都不要了。
  void dropAll() {
    for (final j in [..._wait]) {
      j.abort(_cancelled);
      j.done.completeError(_cancelled);
    }
    _wait.clear();
    for (final j in _going) {
      j.abort(_cancelled);
    }
  }

  Future<Uint8List> _run(_Job j) async {
    final t = _core.k.trace;
    final cur = FileCursor();
    final buf = _Buf();
    final t0 = _core.ms();
    var breaks = 0, busy = 0, first = true, size = 0, lanFrom = -1;
    t(TraceName.xferOpen, a: j.src.index, b: 0);

    void progress(Line l, bool byLan, int done, int total) {
      size = total;
      if (total > kFetchMax) return j.abort(_tooBig);
      if (first) {
        first = false;
        t(TraceName.xferFirst);
      }
      // 打开以后才知道多大。大的就地开局域网：一通，背夹自己会把剩下的改从那边发，
      // 中间漏掉的由 fetchFile 从断点补；开不起来，蓝牙这边一直没停过。
      if (!byLan && total - done >= kLanFrom) l.lan.open(total ~/ 1024).ignore();
      if (lanFrom < 0 && l.lan.client != null) lanFrom = done;
      j.onProgress?.call(done, total);
    }

    while (true) {
      final l = await _lineFor(j);
      final lan = l.lan.client;
      l.lan.hold();
      try {
        final r = await fetchFile(
          lan ?? l.client,
          src: j.src,
          id: j.id,
          file: j.file,
          write: buf.write,
          cursor: cur,
          onProgress: (d, n) => progress(l, lan != null, d, n),
          cancel: j.stop.future,
        );
        final bytes = buf.take(r.size);
        // fetchFile 边收边算过一遍，这里对最后交出去的这一份再算一遍：拼错、写错都瞒不过去
        if (bytes.length != r.size || crc32(bytes) != r.crc32) {
          throw const ClipError(ClipErrKind.transfer, ClipErr.badHash, op: 'file_open');
        }
        final secs = max(1, _core.ms() - t0) / 1000;
        t(TraceName.xferLast, b: r.size ~/ 1024 ~/ secs, c: breaks);
        t(TraceName.xferCrc);
        if (lanFrom >= 0) t(TraceName.lanMove, a: (r.size - lanFrom) ~/ 1024, b: r.size ~/ 1024 ~/ secs);
        return bytes;
      } on ClipError catch (e) {
        if (j.why case final BrainError why) throw why;
        // 蓝牙断了、靠局域网撑着时，背夹只让传完手上的，不让重开：也当断线，等连回来接着
        if ((e.kind == ClipErrKind.closed || !l.client.isUp) && breaks < kResumeMax) {
          breaks++;
          t(TraceName.xferHalf, b: cur.off ~/ 1024);
          continue;
        }
        if (e.kind == ClipErrKind.refused && e.code == ClipErr.busy && busy < kBusyTries) {
          busy++;
          await Future.any([Future<void>.delayed(kBusyRetry), j.stop.future]);
          if (j.why case final BrainError why) throw why;
          continue;
        }
        t(
          first
              ? TraceName.xferFirst
              : size > 0 && cur.off == size
              ? TraceName.xferCrc
              : TraceName.xferLast,
          ok: false,
          s: e.code,
        );
        throw brainOf(e);
      } finally {
        l.lan.release();
      }
    }
  }

  /// 现在能用的连接；断着就等它回来，等太久抛错。
  Future<Line> _lineFor(_Job j) async {
    if (j.why case final BrainError why) throw why;
    if (!_core.ready.value) {
      final back = _core.ready.changes.firstWhere((v) => v).timeout(kResumeWait, onTimeout: () => false);
      await Future.any([back, j.stop.future]);
      if (j.why case final BrainError why) throw why;
    }
    final l = _core.line;
    if (!_core.ready.value || l == null) throw brainOf(const ClipError.closed());
    return l;
  }

  Future<void> send(
    int xfer,
    int off,
    Uint8List data, {
    void Function(int done)? onProgress,
    CancelToken? cancel,
  }) async {
    if (cancel?.cancelled ?? false) throw _cancelled;
    final l = _core.line;
    // 版本对不上时也要能送升级包
    if (l == null || !l.client.isUp || (!_core.ready.value && !l.old)) throw BrainError.noClip;
    final stop = Completer<void>();
    cancel?.onCancel(() {
      if (!stop.isCompleted) stop.complete();
    });
    _sending++;
    l.lan.hold();
    final t0 = _core.ms();
    try {
      final kb = (data.length - off) ~/ 1024;
      final lan = data.length - off >= kLanFrom ? await l.lan.open(kb) : null;
      await putFile(
        lan ?? l.client,
        xfer: xfer,
        off: off,
        data: data,
        onProgress: (d, _) => onProgress?.call(d),
        cancel: stop.future,
      );
      if (lan != null) {
        _core.k.trace(TraceName.lanMove, a: kb, b: kb ~/ (max(1, _core.ms() - t0) / 1000));
      }
    } on ClipError catch (e) {
      throw e.code == ClipErr.cancelled ? _cancelled : brainOf(e);
    } finally {
      _sending--;
      l.lan.release();
      _pump();
    }
  }
}

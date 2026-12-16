/// 测试共用：一台假背夹、一部假手机、一个能快进的时钟。
library;

import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

export 'package:fake_async/fake_async.dart' show FakeAsync;

/// 在假时钟里跑一段异步代码，遇到等待就快进。真套接字不能在这里用。
T inFake<T>(Future<T> Function(FakeAsync t) body) => fakeAsync((t) {
  T? value;
  (Object, StackTrace)? err;
  var done = false;
  body(t).then(
    (v) {
      value = v;
      done = true;
    },
    onError: (Object e, StackTrace s) {
      err = (e, s);
      done = true;
    },
  );
  t.flushMicrotasks();
  // 一小时还没完就是卡住了
  while (!done && t.elapsed < const Duration(hours: 1)) {
    t.elapse(const Duration(milliseconds: 10));
  }
  if (err case (final e, final s)) Error.throwWithStackTrace(e, s);
  if (!done) fail('卡住了');
  return value as T;
}, initialTime: DateTime.utc(2026, 12, 16, 6));

class Rig {
  /// [t] 给了就全用假时钟。
  Rig([this.t]) : clip = FakeClip(now: t == null ? null : () => t.getClock(DateTime.utc(2026, 12, 16, 6)).now()) {
    final b = clip.preBound();
    rec = b.rec;
    ltk = b.ltk;
  }
  final FakeAsync? t;
  final FakeClip clip;
  late BindRecord rec;
  late String ltk;

  ClipClient raw({
    int maxFrame = 244,
    Future<void> Function(ClipPush push)? beforeAck,
    Duration? heartbeat,
    Future<bool> Function(int code)? confirmNumber,
    bool bonded = true,
  }) => ClipClient(
    clip.connect(ltk: bonded ? ltk : null, maxFrame: maxFrame, confirmNumber: confirmNumber),
    beforeAck: beforeAck,
    heartbeat: heartbeat,
    nowMs: t == null ? null : () => t!.elapsed.inMilliseconds,
  );

  /// 连上、加密、会话通过。
  Future<ClipClient> up({
    int maxFrame = 244,
    Future<void> Function(ClipPush push)? beforeAck,
    Duration? heartbeat,
  }) async {
    final c = raw(maxFrame: maxFrame, beforeAck: beforeAck, heartbeat: heartbeat);
    expect(await c.link.secure(), isTrue);
    await session(c);
    return c;
  }

  Future<ClipSession> session(ClipClient c, {Uint8List? bindKey, String? deviceId}) => c.openSession(
    deviceId: deviceId ?? rec.deviceId,
    bindId: rec.bindId,
    bindKey: bindKey ?? rec.bindKey,
    appVer: '3.0.0',
    platform: EPlatform.ios,
    phoneName: 'iPhone',
  );
}

Matcher clipError(ClipErrKind kind, [String? code]) => throwsA(
  isA<ClipError>().having((e) => e.kind, 'kind', kind).having((e) => e.code, 'code', code ?? anything),
);

/// 把某个通道上符合 [test] 的前 [times] 帧丢掉。
List<Uint8List> Function(int, Uint8List) dropFirst(int chan, {int times = 1, bool Function(Uint8List f)? test}) {
  var left = times;
  return (c, f) {
    if (c != chan || left == 0 || (test != null && !test(f))) return [f];
    left--;
    return const [];
  };
}

bool isAck(Uint8List f) => f[2] & FrameFlag.isAck != 0;
bool isPush(Uint8List f) => !isAck(f);
Uint8List mangle(Uint8List f, int at) => Uint8List.fromList(f)..[at] ^= 0xFF;

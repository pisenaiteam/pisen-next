/// 发一次 HTTP 请求。这里只管把字节送到、收全，不超时、不超大小；对方说了什么由 errors.dart 看。
/// 单独一层是为了测试：快进的时钟里用不了真的网络，换成假的就行。
library;

import 'dart:async';
import 'dart:io';
import 'dart:typed_data';

import 'package:pn_services/pn_services.dart' show CancelToken;

import 'consts.dart';

enum WireErr {
  /// 手机没网，或者网络里找不到这台服务器。
  offline,

  /// 太久没动静。
  silent,

  /// 加密没建起来：要网页登录的 Wi-Fi、手机日期不对，都会这样。
  tls,

  /// 连不上、连到一半断了。
  broken,
  tooBig,
  cancelled,
}

class WireFail implements Exception {
  const WireFail(this.why, {this.sent = false});
  final WireErr why;

  /// 请求已经发出去了，对方办没办不知道。
  final bool sent;

  /// 异常原文里有地址，不带出来。
  @override
  String toString() => 'WireFail(${why.name}${sent ? ' sent' : ''})';
}

class WireRsp {
  const WireRsp(this.status, this.body, {this.location});
  final int status;
  final Uint8List body;

  /// 让我们换个地址再来时给的那个地址。这一层不跟着跳，由调用方决定。
  final String? location;
}

abstract interface class Wire {
  /// 没收全就抛 [WireFail]。[idle]：多久没有新的动静算断了。
  Future<WireRsp> send(
    String method,
    Uri url, {
    Map<String, String> headers,
    Uint8List? body,
    int max,
    Duration idle,
    void Function(int done, int total)? onProgress,
    CancelToken? cancel,
  });

  void close();
}

class HttpWire implements Wire {
  HttpClient? _client;
  HttpClient get _http => _client ??= HttpClient()
    ..connectionTimeout = kDialLimit
    // 手机换网以后旧连接已经死了却看不出来，拿它发请求会白等。空着的连接很快就关，宁可重连。
    ..idleTimeout = const Duration(seconds: 3);

  @override
  void close() {
    _client?.close(force: true);
    _client = null;
  }

  @override
  Future<WireRsp> send(
    String method,
    Uri url, {
    Map<String, String> headers = const {},
    Uint8List? body,
    int max = kReplyMax,
    Duration idle = kCallLimit,
    void Function(int done, int total)? onProgress,
    CancelToken? cancel,
  }) {
    final stop = Completer<WireRsp>();
    HttpClientRequest? req;
    StreamSubscription<List<int>>? coming;
    Timer? clock;
    var sent = false;

    void cut(WireErr why) {
      clock?.cancel();
      if (stop.isCompleted) return;
      stop.completeError(WireFail(why, sent: sent));
      // 应答没来之前 abort 管用；来了以后要停掉接收，连接才真的断开，不然对方还在往这边倒流量
      req?.abort();
      unawaited(coming?.cancel());
    }

    void alive() {
      clock?.cancel();
      if (!stop.isCompleted) clock = Timer(idle, () => cut(WireErr.silent));
    }

    Future<void> go() async {
      final r = req = await _http.openUrl(method, url);
      if (stop.isCompleted) return r.abort();
      alive();
      r.followRedirects = false;
      headers.forEach(r.headers.set);
      if (body != null) {
        r
          ..contentLength = body.length
          ..add(body);
      }
      sent = true;
      final rsp = await r.close();
      final total = rsp.contentLength, got = BytesBuilder(copy: false);
      coming = rsp.listen(
        (c) {
          alive();
          got.add(c);
          // 没写长度的、写了假长度的，都边收边数
          if (got.length > max) return cut(WireErr.tooBig);
          if (rsp.statusCode == HttpStatus.ok) onProgress?.call(got.length, total < 0 ? 0 : total);
        },
        onError: (Object e) => cut(wireErrOf(e)),
        onDone: () {
          clock?.cancel();
          if (stop.isCompleted) return;
          stop.complete(WireRsp(rsp.statusCode, got.takeBytes(), location: rsp.headers.value('location')));
        },
      );
      if (total > max) cut(WireErr.tooBig);
    }

    alive();
    cancel?.onCancel(() => cut(WireErr.cancelled));
    if (!stop.isCompleted) unawaited(go().catchError((Object e) => cut(wireErrOf(e))));
    return stop.future;
  }
}

/// 系统抛的异常是哪一种。
WireErr wireErrOf(Object e) {
  if (e is TlsException) return WireErr.tls;
  if (e is! SocketException) return WireErr.broken;
  if (e.message.contains('timed out')) return WireErr.silent;
  // 50 51 64 65 是苹果系统的编号，100 101 112 113 是安卓的：网络断了、主机到不了。
  const gone = {50, 51, 64, 65, 100, 101, 112, 113};
  return e.message.contains('host lookup') || gone.contains(e.osError?.errorCode)
      ? WireErr.offline
      : WireErr.broken;
}

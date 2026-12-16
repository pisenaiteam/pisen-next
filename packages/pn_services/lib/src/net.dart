/// 网络底座：超时、取消、事件流、日志抹密、出错归一。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'api.dart';

/// 收到的每一行都已经抹掉密钥，可以直接写文件。
typedef LogSink = void Function(String line);

/// 抹掉日志里的密钥、令牌和手机号。
///
/// 日志本来只写服务名、动作、状态码和耗时，不写地址和正文；这里是最后一道，
/// 防的是以后有人顺手把地址或异常原文打进来。
String redact(String s) => s
    .replaceAllMapped(_secretPair, (m) => '${m[1]}***')
    .replaceAll(_bearer, 'Bearer ***')
    .replaceAll(_skKey, '***')
    .replaceAllMapped(_mobile, (m) => '***${m[1]}');

final _secretPair = RegExp(
  r'((?<![A-Za-z])(?:key|api[_-]?key|apikey|token|access_token|refresh_token|client_secret|code|code_verifier|'
  r'signature|sig|policy|OSSAccessKeyId|authorization)"?\s*[=:]\s*"?)(?!Bearer\b)[^&\s",}]+',
  caseSensitive: false,
);
final _bearer = RegExp(r'Bearer\s+[^\s",}]+', caseSensitive: false);
final _skKey = RegExp(r'\b(?:sk|st)-[A-Za-z0-9_\-.]{6,}');
final _mobile = RegExp(r'(?<!\d)(?:\+?86)?1[3-9]\d{5}(\d{4})(?!\d)');

/// 「×× 没回应」里的 ××。
String serviceName(ServiceId id) => switch (id) {
  ServiceId.bailian => '百炼',
  ServiceId.llm => '对话模型',
  ServiceId.dingtalk => '钉钉',
  ServiceId.amap => '高德',
  ServiceId.didi => '滴滴',
  ServiceId.tuniu => '途牛',
  ServiceId.relay => '比价服务',
  ServiceId.cloud => '云端',
};

/// 没拿到对方明确答复的失败。
class NetException extends ServiceException {
  const NetException(
    super.service,
    super.kind,
    super.userText, {
    super.code,
    super.retriable,
    super.next,
    this.unsure = false,
  });

  /// 请求已经发出去了，对方办没办不知道。写操作据此标 maybeDone。
  final bool unsure;
}

class NetReply {
  NetReply(this.status, this.headers, this.body);
  final int status;

  /// 头名一律小写。
  final Map<String, String> headers;
  final Uint8List body;

  bool get ok => status >= 200 && status < 300;
  String get text => utf8.decode(body, allowMalformed: true);

  /// 正文是 JSON 对象就给出来，不是就给 null。
  Map<String, dynamic>? get json => tryJsonMap(text);
}

/// 还没读完的应答。[body] 必须读完或取消订阅，否则连接不会放掉。
class NetStream {
  NetStream(this.status, this.headers, this.body);
  final int status;
  final Map<String, String> headers;
  final Stream<List<int>> body;
  bool get ok => status >= 200 && status < 300;
  bool get isSse => (headers['content-type'] ?? '').toLowerCase().contains('text/event-stream');
}

Map<String, dynamic>? tryJsonMap(String s) {
  try {
    final v = jsonDecode(s);
    return v is Map<String, dynamic> ? v : null;
  } on FormatException {
    return null;
  }
}

class Net {
  Net({LogSink? log, Duration connectTimeout = const Duration(seconds: 8), this.route})
    : _log = log,
      _http = HttpClient()
        ..connectionTimeout = connectTimeout
        ..idleTimeout = const Duration(seconds: 15);

  final HttpClient _http;
  final LogSink? _log;

  /// 出门前换地址。测试用它把各家的地址都指到本机假服务器。
  final Uri Function(Uri url)? route;

  void log(String line) => _log?.call(redact(line));

  void close() => _http.close(force: true);

  /// 发出去并读完整个应答。[timeout] 管全程。
  Future<NetReply> send(
    ServiceId id,
    String what,
    String method,
    Uri url, {
    Map<String, String> headers = const {},
    List<int>? body,
    Duration timeout = const Duration(seconds: 10),
    CancelToken? cancel,
  }) async {
    final sw = Stopwatch()..start();
    final r = await open(
      id,
      what,
      method,
      url,
      headers: headers,
      body: body,
      timeout: timeout,
      cancel: cancel,
    );
    final out = BytesBuilder(copy: false);
    final left = timeout - sw.elapsed;
    final done = Completer<void>();
    final sub = r.body.listen(
      out.add,
      onError: (Object e, StackTrace s) => done.isCompleted ? null : done.completeError(e, s),
      onDone: () => done.isCompleted ? null : done.complete(),
      cancelOnError: true,
    );
    try {
      await done.future.timeout(left.isNegative ? Duration.zero : left);
    } on TimeoutException {
      unawaited(sub.cancel());
      throw _fail(id, what, 'net:timeout', sent: true);
    }
    return NetReply(r.status, r.headers, out.takeBytes());
  }

  /// 只等到应答头。[timeout] 管到应答头为止，之后每两块数据之间最多等 [idle]。
  Future<NetStream> open(
    ServiceId id,
    String what,
    String method,
    Uri url, {
    Map<String, String> headers = const {},
    List<int>? body,
    Duration timeout = const Duration(seconds: 10),
    Duration? idle,
    CancelToken? cancel,
  }) async {
    final sw = Stopwatch()..start();
    if (cancel?.cancelled ?? false) throw _cancelled(id);
    HttpClientRequest? req;
    var sent = false;
    var stopped = false;
    cancel?.onCancel(() {
      stopped = true;
      req?.abort();
    });

    Future<HttpClientResponse> run() async {
      final q = req = await _http.openUrl(method, route?.call(url) ?? url);
      if (stopped) {
        q.abort();
        throw _cancelled(id);
      }
      q.followRedirects = false;
      headers.forEach(q.headers.set);
      if (body != null) {
        q.contentLength = body.length;
        q.add(body);
      }
      sent = true;
      return q.close();
    }

    final HttpClientResponse res;
    try {
      final f = run();
      res = await f.timeout(
        timeout,
        onTimeout: () {
          stopped = true;
          req?.abort();
          f.ignore();
          throw TimeoutException(null);
        },
      );
    } catch (e) {
      if (cancel?.cancelled ?? false) throw _cancelled(id);
      throw _fail(id, what, netCode(e), sent: sent, ms: sw.elapsedMilliseconds);
    }
    final h = <String, String>{};
    res.headers.forEach((k, v) => h[k.toLowerCase()] = v.join(', '));
    log('${id.name} $what ${res.statusCode} ${sw.elapsedMilliseconds}ms');
    return NetStream(res.statusCode, h, _guard(id, what, res, cancel, idle));
  }

  /// 把正文读取中的断线、超时、取消都换成 [NetException]。
  Stream<List<int>> _guard(
    ServiceId id,
    String what,
    Stream<List<int>> src,
    CancelToken? cancel,
    Duration? idle,
  ) {
    late final StreamController<List<int>> out;
    StreamSubscription<List<int>>? sub;
    Timer? t;
    void stop(Object? err) {
      t?.cancel();
      if (out.isClosed) return;
      if (err != null) out.addError(err);
      unawaited(sub?.cancel());
      unawaited(out.close());
    }

    void arm() {
      t?.cancel();
      if (idle != null) t = Timer(idle, () => stop(_fail(id, what, 'net:timeout', sent: true)));
    }

    out = StreamController<List<int>>(
      onListen: () {
        arm();
        sub = src.listen(
          (b) {
            arm();
            out.add(b);
          },
          onError: (Object e) => stop(_fail(id, what, netCode(e), sent: true)),
          onDone: () => stop(null),
          cancelOnError: true,
        );
        cancel?.onCancel(() => stop(_cancelled(id)));
      },
      onPause: () => sub?.pause(),
      onResume: () => sub?.resume(),
      onCancel: () {
        t?.cancel();
        return sub?.cancel();
      },
    );
    return out.stream;
  }

  ServiceException _cancelled(ServiceId id) => ServiceException(id, ServiceErr.cancelled, '已取消');

  NetException _fail(ServiceId id, String what, String code, {required bool sent, int? ms}) {
    log('${id.name} $what × $code${ms == null ? '' : ' ${ms}ms'}');
    return netFailure(id, code, sent: sent);
  }

  /// 连 WebSocket。握手被拒时 dart:io 只给一句话，状态码要从里面抠。
  Future<WebSocket> webSocket(
    ServiceId id,
    String what,
    Uri url, {
    Map<String, String> headers = const {},
    Duration timeout = const Duration(seconds: 8),
  }) async {
    final sw = Stopwatch()..start();
    try {
      final f = WebSocket.connect('${route?.call(url) ?? url}', headers: headers, customClient: _http);
      // 超时以后才连上的那条没人要了，关掉。
      final ws = await f.timeout(
        timeout,
        onTimeout: () {
          f.then((w) => w.close()).ignore();
          throw TimeoutException(null);
        },
      );
      log('${id.name} $what ws ${sw.elapsedMilliseconds}ms');
      return ws;
    } on WebSocketException catch (e) {
      final code = e.httpStatusCode ?? 0;
      throw _fail(id, what, code > 0 ? 'http:$code' : 'net:ws', sent: false, ms: sw.elapsedMilliseconds);
    } catch (e) {
      throw _fail(id, what, netCode(e), sent: false, ms: sw.elapsedMilliseconds);
    }
  }
}

/// 网络层的失败统一成一句话。[code] 以 net: 或 http: 开头。
NetException netFailure(ServiceId id, String code, {required bool sent}) {
  final who = serviceName(id);
  if (code == 'net:dns' || code == 'net:unreachable') {
    return NetException(id, ServiceErr.offline, '手机连不上网', code: code, retriable: true, next: 'retry');
  }
  return NetException(
    id,
    code == 'net:timeout' ? ServiceErr.timeout : ServiceErr.upstream,
    '$who没回应，过一会儿再试',
    code: code,
    retriable: true,
    next: 'retry',
    unsure: sent,
  );
}

/// 异常原文里有地址（带 key），只取类型，不取文字。
String netCode(Object e) {
  if (e is TimeoutException) return 'net:timeout';
  if (e is SocketException) {
    final os = e.osError?.errorCode;
    if (e.message.contains('timed out')) return 'net:timeout';
    if (e.message.contains('host lookup')) return 'net:dns';
    // 50/51/64/65 是苹果系统，100/101/112/113 是安卓和 Linux：网络或主机到不了。
    if (const {50, 51, 64, 65, 100, 101, 112, 113}.contains(os)) return 'net:unreachable';
    if (os == 61 || os == 111) return 'net:refused';
    return 'net:reset';
  }
  if (e is TlsException) return 'net:tls';
  return 'net:reset';
}

/* ---------------- 事件流 ---------------- */

class SseEvent {
  const SseEvent(this.event, this.data);
  final String event;
  final String data;
}

/// 解析 text/event-stream。百炼的 `data:` 后面没有空格，别家有；规范规定只去掉一个空格。
///
/// 不用 async* 写：那样取消订阅要等到下一行到了才生效，对方不再发数据时连接就一直占着。
Stream<SseEvent> parseSse(Stream<List<int>> bytes) {
  var event = '';
  final data = <String>[];
  void flush(EventSink<SseEvent> out) {
    if (data.isNotEmpty) out.add(SseEvent(event, data.join('\n')));
    event = '';
    data.clear();
  }

  return bytes
      .transform(const Utf8Decoder(allowMalformed: true))
      .transform(const LineSplitter())
      .transform(
        StreamTransformer.fromHandlers(
          handleData: (line, out) {
            if (line.isEmpty) return flush(out);
            if (line.startsWith(':')) return;
            final i = line.indexOf(':');
            final name = i < 0 ? line : line.substring(0, i);
            var value = i < 0 ? '' : line.substring(i + 1);
            if (value.startsWith(' ')) value = value.substring(1);
            if (name == 'data') data.add(value);
            if (name == 'event') event = value;
          },
          handleDone: (out) {
            // 有的服务最后一个事件后面不补空行。
            flush(out);
            out.close();
          },
        ),
      );
}

/// 等流里第一个 [pick] 认得的东西。等到、超时、断开，都会立刻放掉连接。
/// 流正常结束也没等到就返回 null；超时抛 [TimeoutException]。
Future<T?> firstOf<E, T extends Object>(Stream<E> src, T? Function(E) pick, Duration left) {
  final got = Completer<T?>();
  late final StreamSubscription<E> sub;
  void end(void Function() f) {
    if (got.isCompleted) return;
    f();
    unawaited(sub.cancel());
  }

  final timer = Timer(left.isNegative ? Duration.zero : left, () {
    end(() => got.completeError(TimeoutException(null)));
  });
  sub = src.listen(
    (e) {
      final T? v;
      try {
        v = pick(e);
      } catch (x, s) {
        return end(() => got.completeError(x, s));
      }
      if (v != null) end(() => got.complete(v));
    },
    onError: (Object e, StackTrace s) => end(() => got.completeError(e, s)),
    onDone: () => end(() => got.complete(null)),
  );
  return got.future.whenComplete(timer.cancel);
}

/// 把「边跑边给」的过程包成流。听的人走了、或者 [outer] 被取消，[run] 手里的令牌就会取消，
/// 它发起的请求跟着断开。
Stream<T> produce<T>(
  ServiceId id,
  CancelToken? outer,
  Future<void> Function(void Function(T) emit, CancelToken stop) run,
) {
  final stop = CancelToken();
  late final StreamController<T> out;
  void end([Object? e, StackTrace? s]) {
    if (out.isClosed) return;
    if (e != null) out.addError(e, s);
    unawaited(out.close());
  }

  out = StreamController<T>(
    onListen: () {
      outer?.onCancel(() {
        stop.cancel();
        end(ServiceException(id, ServiceErr.cancelled, '已取消'));
      });
      if (stop.cancelled) return;
      run(
        out.add,
        stop,
      ).then((_) => end(), onError: (Object e, StackTrace s) => stop.cancelled ? end() : end(e, s));
    },
    onCancel: stop.cancel,
  );
  return out.stream;
}

/* ---------------- 调用外壳 ---------------- */

/// 一个服务的调用外壳：记次数、记好坏、查询失败自动重试一次、写操作不重试并标 maybeDone。
class ServiceGate {
  ServiceGate(this.id, this.net, {this.onUse, this.onResult, DateTime Function()? now, this.retryDelay})
    : now = now ?? DateTime.now;

  final ServiceId id;
  final Net net;
  final DateTime Function() now;

  /// 用了一次。
  final void Function()? onUse;

  /// 一次调用结束；成功传 null。
  final void Function(ServiceException? e)? onResult;

  /// 重试前等多久。不传按出错种类定，测试里改短。
  final Duration? retryDelay;

  String get who => serviceName(id);

  /// [count] 为 false 的不算进「今天用了几次」，比如轮询进度。
  /// [within] 是连重试一共等多久：头一次就用光了，不再试。
  Future<T> query<T>(
    Future<T> Function() f, {
    CancelToken? cancel,
    bool count = true,
    Duration? within,
  }) async {
    final sw = Stopwatch()..start();
    try {
      return await _once(f, count);
    } on ServiceException catch (e) {
      final wait = retryDelay ?? Duration(milliseconds: e.kind == ServiceErr.rateLimit ? 1200 : 300);
      final late = within != null && sw.elapsed + wait >= within;
      if (!e.retriable || late || (cancel?.cancelled ?? false)) rethrow;
      await Future<void>.delayed(wait);
      if (cancel?.cancelled ?? false) throw ServiceException(id, ServiceErr.cancelled, '已取消');
      return _once(f, count);
    }
  }

  /// [unsureText] 是「不知道办没办成」时换上的话。
  Future<T> write<T>(Future<T> Function() f, {String? unsureText}) async {
    try {
      return await _once(f, true);
    } on NetException catch (e) {
      if (!e.unsure) rethrow;
      throw ServiceException(
        id,
        e.kind,
        unsureText ?? e.userText,
        code: e.code,
        retriable: e.retriable,
        maybeDone: true,
        next: e.next,
      );
    }
  }

  /// 一路往外给结果的调用：不重试，次数和好坏照记。听的人中途不要了，不算好也不算坏。
  Stream<T> stream<T>(Stream<T> Function() f) {
    onUse?.call();
    var failed = false;
    return f().transform(
      StreamTransformer.fromHandlers(
        handleError: (e, s, out) {
          failed = true;
          if (e is ServiceException) onResult?.call(e);
          out.addError(e, s);
        },
        handleDone: (out) {
          // 出错以后流照样会结束一次。
          if (!failed) onResult?.call(null);
          out.close();
        },
      ),
    );
  }

  Future<T> _once<T>(Future<T> Function() f, bool count) async {
    if (count) onUse?.call();
    try {
      final r = await f();
      onResult?.call(null);
      return r;
    } on ServiceException catch (e) {
      onResult?.call(e);
      rethrow;
    } catch (e) {
      // 对方改了返回格式。类型名够查问题，原文可能带用户内容，不记。
      net.log('${id.name} × parse:${e.runtimeType}');
      final x = NetException(id, ServiceErr.upstream, '$who回的内容看不懂，过一会儿再试', code: 'parse', unsure: true);
      onResult?.call(x);
      throw x;
    }
  }
}

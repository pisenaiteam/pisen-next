/// MCP 客户端，只做三件事：连上、看有哪些工具、调工具。
///
/// 没用现成的包（mcp_client、mcp_dart、dart_mcp）：它们带着服务端、命令行管道、采样这些用不上的东西，
/// 而我们要的「白名单、统一的超时和取消、日志不带 key、出错翻译成大白话」还得在外面再包一层。
///
/// 走 2025-11-25 及以前那一代的握手（initialize）。途牛的官方示例就是这一代；
/// 2026-07-28 版改成了不握手，三家都没有说要用，等有服务不收旧版了再加。
/// 取消只断开连接，不补发 notifications/cancelled：调用都在 15 秒以内，结果也不会再用。
library;

import 'dart:async';
import 'dart:convert';

import 'api.dart';
import 'errors.dart';
import 'net.dart';

class McpTool {
  const McpTool(this.name, this.types);

  /// 只记每个参数是什么类型，文档说法不一时以它为准。别的说明都不要：里面夹着写给 AI 的指令，存着也占地方。
  factory McpTool.of(String name, Object? schema) {
    final props = schema is Map<String, dynamic> ? schema['properties'] : null;
    return McpTool(name, {
      if (props is Map<String, dynamic>)
        for (final e in props.entries)
          if (e.value case {'type': final String t}) e.key: t,
    });
  }
  final String name;
  final Map<String, String> types;
}

/// 一次拉到的工具表。
class McpTools {
  const McpTools(this.list, this.at, {this.total = 0});

  /// 只留白名单里的。
  final List<McpTool> list;
  final DateTime at;

  /// 对方一共给了几个。0 = 什么都没开通。
  final int total;

  McpTool? operator [](String name) => list.where((t) => t.name == name).firstOrNull;

  Map<String, dynamic> toJson() => {
    'at': at.millisecondsSinceEpoch,
    'total': total,
    'tools': {for (final t in list) t.name: t.types},
  };

  static McpTools? fromJson(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    final tools = j['tools'], at = j['at'], total = j['total'];
    if (tools is! Map<String, dynamic> || at is! int || total is! int) return null;
    return McpTools(
      [
        for (final e in tools.entries)
          McpTool(e.key, {
            if (e.value case final Map<String, dynamic> m)
              for (final t in m.entries) t.key: '${t.value}',
          }),
      ],
      DateTime.fromMillisecondsSinceEpoch(at),
      total: total,
    );
  }
}

class McpResult {
  McpResult(this.structured, this.text);
  final Map<String, dynamic>? structured;

  /// 返回内容里的第一段文字。
  final String text;

  /// 先认 structuredContent，没有就把文字当 JSON。都不是给 null。
  late final Object? data = structured ?? _tryJson(text);

  /// 要求是一个 JSON 对象；不是就抛 [FormatException]，由调用外壳统一说「看不懂」。
  Map<String, dynamic> get map {
    final d = data;
    return d is Map<String, dynamic> ? d : throw const FormatException('不是 JSON 对象');
  }

  static Object? _tryJson(String s) {
    try {
      return jsonDecode(s);
    } on FormatException {
      return null;
    }
  }
}

/// 出错的原始情况，交给各家翻译。
class McpProblem {
  const McpProblem({this.status = 200, this.rpc = 0, this.text = '', this.isTool = false});

  /// HTTP 状态。200 表示这一层没错，看 [rpc] 或 [isTool]。
  final int status;

  /// JSON-RPC 错误码，0 = 没有。
  final int rpc;

  /// 对方的原文。只用来认错误码，不给用户看，也不进日志。
  final String text;

  /// 工具自己报的错（isError）。
  final bool isTool;
}

/// 每次请求前给出要带的头。[rejected] 是刚被 401 拒掉的那一份：能换新的就换，换不了原样返回。
typedef McpAuth = Future<Map<String, String>> Function(Map<String, String>? rejected);

class McpClient {
  McpClient(
    this.id,
    this.net,
    this.endpoint, {
    required this.allow,
    this.explain,
    this.auth,
    this.emptyText,
    McpTools? cached,
    this.onTools,
    DateTime Function()? now,
  }) : _tools = cached,
       _now = now ?? DateTime.now;

  final ServiceId id;
  final Net net;
  final Uri endpoint;

  /// 白名单：工具名 → 这项能力的大白话。不在里面的一律不发出去。
  final Map<String, String> allow;

  /// 把出错翻译成大白话。返回 null 用通用的说法。
  final ServiceException? Function(McpProblem p)? explain;
  final McpAuth? auth;

  /// 对方一个工具都没给时说什么。不给就按「没有开放××」说。
  final String? emptyText;

  /// 新拉到一份工具表，外面存起来，下次启动传给 cached。
  final void Function(McpTools t)? onTools;
  final DateTime Function() _now;

  static const _cacheFor = Duration(hours: 24);
  static const _readTimeout = Duration(seconds: 10);

  String? _session;
  String? _version;
  Future<void>? _starting;
  McpTools? _tools;
  Future<McpTools>? _listing;
  var _nextId = 1;

  /// 手上这份工具表，可能过期，也可能没有。
  McpTools? get known => _tools;

  /// 调一个工具。[timeout] 管这一次请求，不含第一次连接和拉工具表的时间。
  Future<McpResult> call(
    String tool,
    Map<String, dynamic> args, {
    Duration timeout = _readTimeout,
    CancelToken? cancel,
  }) async {
    await _before(need(tool));
    final r = await _request(
      'tools/call',
      {'name': tool, 'arguments': args},
      what: tool,
      timeout: timeout,
      cancel: cancel,
    );
    final content = r['content'];
    var text = '';
    if (content is List) {
      for (final c in content) {
        if (c is Map && c['text'] is String) {
          text = c['text'] as String;
          break;
        }
      }
    }
    if (r['isError'] == true) throw _explain(McpProblem(text: text, isTool: true), tool);
    final s = r['structuredContent'];
    return McpResult(s is Map<String, dynamic> ? s : null, text);
  }

  /// 确认 [tool] 在白名单里、对方也开放了。
  Future<McpTool> need(String tool) async {
    final what = allow[tool];
    if (what == null) {
      net.log('${id.name} × not_allowed');
      throw ServiceException(id, ServiceErr.denied, '这个操作不在允许的范围里', code: 'not_allowed');
    }
    final had = _tools;
    var t = (await tools())[tool];
    // 缓存里没有，可能是对方刚开通的，再问一次。
    if (t == null && had != null && identical(had, _tools)) t = (await tools(fresh: true))[tool];
    if (t != null) return t;
    if (emptyText != null && _tools?.total == 0) {
      throw ServiceException(id, ServiceErr.toolMissing, emptyText!, code: 'no_tools', next: 'open_console');
    }
    throw toolMissing(id, what, code: tool);
  }

  /// 对方开放的工具，缓存一天。
  Future<McpTools> tools({bool fresh = false}) async {
    final t = _tools;
    if (!fresh && t != null && _now().difference(t.at) < _cacheFor) return t;
    return _listing ??= _list().whenComplete(() => _listing = null);
  }

  Future<McpTools> _list() async {
    final list = <McpTool>[];
    var total = 0;
    String? cursor;
    for (var page = 0; page < 10; page++) {
      final r = await _request('tools/list', {'cursor': ?cursor}, what: 'tools/list', timeout: _readTimeout);
      final tools = r['tools'];
      if (tools is! List) throw _unreadable();
      for (final t in tools.whereType<Map<String, dynamic>>()) {
        total++;
        final name = t['name'];
        if (name is String && allow.containsKey(name)) list.add(McpTool.of(name, t['inputSchema']));
      }
      final next = r['nextCursor'];
      if (next is! String || next.isEmpty || next == cursor) break;
      cursor = next;
    }
    final t = _tools = McpTools(list, _now(), total: total);
    onTools?.call(t);
    return t;
  }

  /* ---------------- 握手和会话 ---------------- */

  /// 只握手，不调工具。「测试」按钮用它看地址和授权对不对。
  Future<void> connect() => _starting ??= _start().catchError((Object e, StackTrace s) {
    _starting = null;
    Error.throwWithStackTrace(e, s);
  });

  Future<void> _start() async {
    _session = null;
    _version = null;
    final r = await _post(
      {
        'jsonrpc': '2.0',
        'id': _nextId++,
        'method': 'initialize',
        'params': {
          'protocolVersion': '2025-06-18',
          'capabilities': <String, dynamic>{},
          'clientInfo': {'name': 'pisen-next', 'version': '1.0'},
        },
      },
      what: 'initialize',
      timeout: _readTimeout,
    );
    final v = _result(r.message, 'initialize')['protocolVersion'];
    // 对方定哪一版就用哪一版，后面每次请求都带上。
    _version = v is String ? v : null;
    _session = r.session;
    await _post(
      {'jsonrpc': '2.0', 'method': 'notifications/initialized'},
      what: 'initialized',
      timeout: _readTimeout,
    );
  }

  Future<Map<String, dynamic>> _request(
    String method,
    Map<String, dynamic> params, {
    required String what,
    required Duration timeout,
    CancelToken? cancel,
  }) async {
    for (var again = false; ; again = true) {
      final starting = connect();
      await _before(starting);
      if (cancel?.cancelled ?? false) throw ServiceException(id, ServiceErr.cancelled, '已取消');
      try {
        final r = await _post(
          {'jsonrpc': '2.0', 'id': _nextId++, 'method': method, 'params': params},
          what: what,
          timeout: timeout,
          cancel: cancel,
        );
        return _result(r.message, what);
      } on _SessionLost {
        if (again) throw _explain(const McpProblem(status: 404), what);
        // 对方不认会话，说明这次请求没被处理，重新握手再发一次是安全的，写操作也一样。
        // 几个请求同时撞上时只重来一次：别人已经换过了就直接用。
        if (identical(_starting, starting)) _starting = null;
      }
    }
  }

  /* ---------------- 一次 POST ---------------- */

  Future<({Map<String, dynamic>? message, String? session})> _post(
    Map<String, dynamic> body, {
    required String what,
    required Duration timeout,
    CancelToken? cancel,
  }) async {
    final headers = auth == null ? const <String, String>{} : await _before(auth!(null));
    try {
      return await _send(body, headers, what, timeout, cancel);
    } on _Rejected catch (e) {
      final newer = auth == null ? headers : await _before(auth!(headers));
      final changed = newer.length != headers.length || newer.entries.any((h) => headers[h.key] != h.value);
      if (!changed) throw _explain(e.problem, what);
      try {
        return await _send(body, newer, what, timeout, cancel);
      } on _Rejected catch (e) {
        throw _explain(e.problem, what);
      }
    }
  }

  Future<({Map<String, dynamic>? message, String? session})> _send(
    Map<String, dynamic> body,
    Map<String, String> authHeaders,
    String what,
    Duration timeout,
    CancelToken? cancel,
  ) async {
    final sw = Stopwatch()..start();
    final session = _session;
    final res = await net.open(
      id,
      what,
      'POST',
      endpoint,
      headers: {
        'content-type': 'application/json',
        'accept': 'application/json, text/event-stream',
        'mcp-protocol-version': ?_version,
        'mcp-session-id': ?session,
        ...authHeaders,
      },
      body: utf8.encode(jsonEncode(body)),
      timeout: timeout,
      cancel: cancel,
    );
    final left = timeout - sw.elapsed;
    final wantId = body['id'] as int?;
    if (res.ok && res.isSse && wantId != null) {
      final Map<String, dynamic>? m;
      try {
        m = await firstOf(parseSse(res.body), (e) => _pick(e.data, wantId), left);
      } on TimeoutException {
        net.log('${id.name} $what × net:timeout');
        throw netFailure(id, 'net:timeout', sent: true);
      }
      // 流完了也没给结果，等于断在半路。
      if (m == null) throw netFailure(id, 'net:eof', sent: true);
      return (message: m, session: res.headers['mcp-session-id']);
    }
    final text = await _text(res, what, left);
    if (res.ok) {
      if (wantId == null) return (message: null, session: null);
      final m = _pick(text, wantId);
      if (m == null) throw _unreadable();
      return (message: m, session: res.headers['mcp-session-id']);
    }
    final err = tryJsonMap(text)?['error'];
    final code = err is Map ? err['code'] : null;
    final p = McpProblem(status: res.status, rpc: code is int ? code : 0, text: text);
    if (res.status == 401) throw _Rejected(p);
    // 规范说会话没了回 404；照官方示例搭的服务回的是 400 加一句「No valid session ID」。
    final lost = res.status == 404 || (res.status == 400 && text.toLowerCase().contains('session'));
    if (session != null && lost) throw const _SessionLost();
    throw _explain(p, what);
  }

  Future<String> _text(NetStream res, String what, Duration left) async {
    final out = <int>[];
    try {
      await firstOf<List<int>, Object>(res.body, (b) {
        out.addAll(b);
        return null;
      }, left);
    } on TimeoutException {
      net.log('${id.name} $what × net:timeout');
      throw netFailure(id, 'net:timeout', sent: true);
    }
    return utf8.decode(out, allowMalformed: true);
  }

  /// 从一段 JSON 里挑出编号对得上的应答。对方插进来的通知和请求不理；
  /// 2025-03-26 那一版允许把几条装进一个数组。
  static Map<String, dynamic>? _pick(String data, int wantId) {
    final Object? v;
    try {
      v = jsonDecode(data);
    } on FormatException {
      return null;
    }
    for (final m in v is List ? v : [v]) {
      if (m is Map<String, dynamic> &&
          '${m['id']}' == '$wantId' &&
          (m.containsKey('result') || m['error'] != null)) {
        return m;
      }
    }
    return null;
  }

  Map<String, dynamic> _result(Map<String, dynamic>? m, String what) {
    final e = m?['error'];
    if (e is Map) {
      final code = e['code'];
      throw _explain(McpProblem(rpc: code is int ? code : 0, text: '${e['message'] ?? ''}'), what);
    }
    final r = m?['result'];
    return r is Map<String, dynamic> ? r : throw _unreadable();
  }

  ServiceException _unreadable() => NetException(
    id,
    ServiceErr.upstream,
    '${serviceName(id)}回的内容看不懂，过一会儿再试',
    code: 'mcp:format',
    unsure: true,
  );

  ServiceException _explain(McpProblem p, String what) {
    final code = p.status != 200 ? 'http:${p.status}' : (p.isTool ? 'tool_error' : 'rpc:${p.rpc}');
    final e = _gone(p, what, code) ?? explain?.call(p) ?? _common(p, what, code);
    net.log('${id.name} $what × ${e.code ?? code}');
    return e;
  }

  /// 工具表是昨天的，今天对方收回了。
  ServiceException? _gone(McpProblem p, String tool, String code) {
    final can = allow[tool];
    if (can == null || !(p.isTool || p.rpc != 0) || !_noTool.hasMatch(p.text)) return null;
    _tools = null;
    return toolMissing(id, can, code: code);
  }

  ServiceException _common(McpProblem p, String what, String code) {
    final who = serviceName(id);
    if (p.status == 401) {
      return ServiceException(id, ServiceErr.auth, '$who的 Key 不对或已失效', code: code, next: 'open_console');
    }
    if (p.status == 403) {
      return ServiceException(id, ServiceErr.denied, '$who没有给这项权限', code: code, next: 'open_console');
    }
    if (p.status == 404) return ServiceException(id, ServiceErr.notFound, '$who的地址不对', code: code);
    if (p.status == 429) {
      return ServiceException(
        id,
        ServiceErr.rateLimit,
        '$who太忙，稍后再试',
        code: code,
        retriable: true,
        next: 'retry',
      );
    }
    // 已经到了对方手里才出的错，写操作要当成「可能办了」。
    // 请求本身写得不对的那几个标准错误码除外，那是肯定没办。
    final down = p.status >= 500 || p.rpc == -32603;
    if (down || (p.status == 200 && p.rpc != 0 && !_refused.contains(p.rpc))) {
      return NetException(
        id,
        ServiceErr.upstream,
        down ? '$who没回应，过一会儿再试' : '$who没办成，过一会儿再试',
        code: code,
        retriable: true,
        next: 'retry',
        unsure: true,
      );
    }
    return ServiceException(id, ServiceErr.upstream, '$who没办成，过一会儿再试', code: code);
  }
}

/// 握手、拉工具表、换令牌时断了：要办的事还没发出去，肯定没办，不能让外面当成「可能办了」。
Future<T> _before<T>(Future<T> f) async {
  try {
    return await f;
  } on NetException catch (e) {
    throw NetException(e.service, e.kind, e.userText, code: e.code, retriable: e.retriable, next: e.next);
  }
}

const _refused = {-32700, -32600, -32601, -32602};
final _noTool = RegExp(r'unknown tool|tool\b.*\bnot found|method not found', caseSensitive: false);

class _SessionLost implements Exception {
  const _SessionLost();
}

class _Rejected implements Exception {
  const _Rejected(this.problem);
  final McpProblem problem;
}

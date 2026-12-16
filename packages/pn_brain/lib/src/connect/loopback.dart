/// 本机接回跳：有的服务注册时不收 pisennext:// 这种 App 自己的地址，只收网址（调研 02 §4.2.1 列为没验证）。
/// 这时在手机上临时开一个只有本机能连的小网页，对方跳到这里，它再转给 pisennext://，
/// 系统的授权页认出这个开头就自己关掉。做法见 RFC 8252 第 7.3 节。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:pn_protocol/pn_protocol.dart' show hexEncode, randomBytes;

class Loopback {
  Loopback._(this._server, this.uri) {
    _server.listen(_answer, onError: (Object _) {});
  }

  /// 只听 127.0.0.1，同一个 Wi-Fi 里的别人连不进来；端口由系统挑。
  static Future<Loopback> open() async {
    final s = await HttpServer.bind(InternetAddress.loopbackIPv4, 0);
    // 路径猜不到，手机上别的 App 扫到这个端口也只会得到 404。
    return Loopback._(
      s,
      Uri(scheme: 'http', host: s.address.address, port: s.port, path: hexEncode(randomBytes(16))),
    );
  }

  final HttpServer _server;

  /// 给对方的回跳地址。
  final Uri uri;

  /// 地址里带着授权码，不进日志。
  void _answer(HttpRequest r) {
    final out = r.response;
    out.headers
      ..set(HttpHeaders.cacheControlHeader, 'no-store')
      ..set('referrer-policy', 'no-referrer');
    if (r.method != 'GET' || r.uri.path != uri.path) {
      out.statusCode = HttpStatus.notFound;
    } else {
      // 参数原样转过去，授权码和核对用的 state 由服务包检查。
      final app = Uri(scheme: 'pisennext', host: 'oauth', query: r.uri.hasQuery ? r.uri.query : null);
      out
        ..statusCode = HttpStatus.found
        ..headers.contentType = ContentType.html
        ..headers.set(HttpHeaders.locationHeader, '$app')
        // 有的浏览器不肯自己跳去 App，留一个能点的。
        ..write('<!doctype html><meta name="viewport" content="width=device-width">')
        ..write('<p><a href="${const HtmlEscape().convert('$app')}">点这里回到 PISEN Next</a></p>');
    }
    out.close().ignore();
  }

  Future<void> close() => _server.close(force: true);
}

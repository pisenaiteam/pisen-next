/// 把整场录音传到钉钉听记给的临时地址。
///
/// 服务包只管「要地址」和「传完了」，中间这一下没有；先放在这里，测试里换成假的。
library;

import 'dart:async';
import 'dart:io';
import 'dart:typed_data';

import 'package:pn_services/pn_services.dart';

typedef PutFile =
    Future<void> Function(Uri url, Uint8List data, {required Duration timeout, required CancelToken cancel});

/// 地址里带着签名，不进日志，也不许写进错误里。
Future<void> httpPut(
  Uri url,
  Uint8List data, {
  required Duration timeout,
  required CancelToken cancel,
}) async {
  ServiceException no(ServiceErr kind, String text, [String? code]) => ServiceException(
    ServiceId.dingtalk,
    cancel.cancelled ? ServiceErr.cancelled : kind,
    text,
    code: code,
    retriable: true,
  );
  final c = HttpClient()..connectionTimeout = const Duration(seconds: 15);
  cancel.onCancel(() => c.close(force: true));
  try {
    final q = await c.putUrl(url);
    // 签名时没写类型，带了 Content-Type 会被当成地址不对。
    q
      ..contentLength = data.length
      ..add(data);
    final r = await q.close().timeout(timeout);
    await r.drain<void>().timeout(timeout);
    if (r.statusCode ~/ 100 == 2) return;
    throw r.statusCode == HttpStatus.forbidden
        ? no(ServiceErr.expired, '上传地址过期了，要重新上传', '${r.statusCode}')
        : no(ServiceErr.upstream, '录音没传上去，过一会儿再试', '${r.statusCode}');
  } on TimeoutException {
    throw no(ServiceErr.timeout, '录音传得太慢，换个网络再试');
  } on SocketException {
    throw no(ServiceErr.offline, '手机没网，连上后再试');
  } on IOException {
    throw no(ServiceErr.upstream, '录音没传上去，过一会儿再试');
  } finally {
    c.close(force: true);
  }
}

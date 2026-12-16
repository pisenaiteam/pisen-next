/// 下一个文件，现在只有升级包用。地址是云端清单里给的，可能在别的服务器上，所以不带登录令牌。
/// 内容对不对由升级那边核对 sha256，这里只管大小和断没断。
library;

import 'dart:typed_data';

import 'package:pn_services/pn_services.dart' show CancelToken;

import '../live.dart';
import 'consts.dart';
import 'errors.dart';
import 'server.dart';
import 'wire.dart';

const BrainError _badUrl = BrainError('下载地址不安全，没有下载。把 App 更新到最新再试。', code: 'bad_url');

Future<Uint8List> fetchFile(
  Wire wire,
  Uri url, {
  required bool dev,
  required Future<bool> Function() online,
  void Function(int done, int total)? onProgress,
  CancelToken? cancel,
}) async {
  var at = url;
  for (var hops = 0; ; hops++) {
    if (!allowed(at, dev: dev)) throw _badUrl;
    final WireRsp r;
    try {
      r = await wire.send(
        'GET',
        at,
        max: kDownloadMax,
        idle: kDownloadIdle,
        onProgress: onProgress,
        cancel: cancel,
      );
    } on WireFail catch (e) {
      if (e.why == WireErr.cancelled) throw const BrainError('已取消。', code: 'cancelled');
      if (e.why == WireErr.tooBig) throw const BrainError('文件大得不对，没有下载。过一会儿再试。', code: 'too_big');
      throw brainOf(failOf(e, online: await online()));
    }
    if (r.status == 200) return r.body;
    final moved = const {301, 302, 303, 307, 308}.contains(r.status) && r.location != null;
    final to = moved ? Uri.tryParse(r.location!) : null;
    if (to != null && hops < kRedirects) {
      at = at.resolveUri(to);
      continue;
    }
    throw r.status == 404
        ? const BrainError('云端没有这个文件了，这个版本可能收回了。重新检查一次更新。', code: 'notFound')
        : const BrainError('下载没成，过几分钟再试。', fix: Fix.retry, code: 'upstream');
  }
}

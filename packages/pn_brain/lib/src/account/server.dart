/// 云端地址能不能用。手机号和登录令牌都要发到那里，所以只收 https；
/// 开发版另外放行本机和局域网里的 http，好连自己电脑上起的服务。
library;

import 'dart:io' show InternetAddress, InternetAddressType;

import '../live.dart';
import 'consts.dart';

const BrainError _badServer = BrainError('服务器地址要以 https:// 开头，再看一下有没有填错。', code: 'bad_server');

/// 检查并理顺：去掉末尾的斜杠，前面那段路径留着（接口.md 第 1 节：地址可以带一段路径）。
/// 不能用就抛 [BrainError]，说清楚要改什么。
Uri checkServer(Uri raw, {required bool dev}) {
  if (raw.userInfo.isNotEmpty) {
    throw const BrainError('服务器地址里不能带用户名和密码。把「@」和它前面那一段去掉。', code: 'bad_server');
  }
  if (raw.host.isEmpty || '$raw'.length > kServerMax) throw _badServer;
  if (!allowed(raw, dev: dev)) throw _badServer;
  if (raw.hasQuery || raw.hasFragment) {
    throw const BrainError('服务器地址里「?」「#」和后面那一段去掉。', code: 'bad_server');
  }
  final u = raw.normalizePath();
  return u.replace(path: u.path.replaceFirst(RegExp(r'/+$'), ''));
}

/// 这个地址能不能发请求。下载地址是云端给的，也要过这一关。
bool allowed(Uri u, {required bool dev}) =>
    u.host.isNotEmpty && (u.isScheme('https') || (dev && u.isScheme('http') && _near(u.host)));

/// 本机或局域网。
bool _near(String host) {
  if (host == 'localhost' || host.endsWith('.local')) return true;
  final a = InternetAddress.tryParse(host);
  if (a == null) return false;
  if (a.isLoopback || a.isLinkLocal) return true;
  final b = a.rawAddress;
  return a.type == InternetAddressType.IPv4
      ? b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] < 32) || (b[0] == 192 && b[1] == 168)
      : b[0] & 0xFE == 0xFC;
}

/// 服务器不收的字（cloud/lib/src/http.dart 的 oddChars）：控制字符，和会改变书写方向的那几个。
/// 从聊天里粘贴的说明、系统给的手机名里都可能带着，换成空格再发。
String plain(String s) =>
    s.replaceAll(RegExp(r'[\x00-\x1f\x7f\u2028-\u202e\u2066-\u2069\ufeff]+'), ' ').trim();

/// 接口的完整地址。
Uri apiUri(Uri server, String path, [Map<String, String> query = const {}]) =>
    server.replace(path: '${server.path}$path', queryParameters: query.isEmpty ? null : query);

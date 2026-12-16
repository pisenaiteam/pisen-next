/// 云端没办成时：看懂它回了什么，再换成给用户看的一句话。
///
/// 错误码和意思见 cloud/docs/接口.md 第 1 节。对外分两种：绑定、解绑、换手机抛 [BindError]，其余抛 [BrainError]。
library;

import 'dart:convert';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

import '../ids.dart';
import '../live.dart';
import 'consts.dart';
import 'wire.dart';

/// 云端没办成。[code] 是服务器给的错误码，或者下面这几个手机自己判的。
class CloudFail implements Exception {
  const CloudFail(this.code, {this.say = '', this.wait, this.unsure = false});

  static const String offline = 'offline', silent = 'silent', tls = 'tls', broken = 'broken', odd = 'odd';
  static const String needLogin = 'need_login', notOwner = 'NOT_OWNER', rate = 'RATE_LIMIT';

  final String code;

  /// 服务器说的话，已经截短。
  final String say;

  /// 多少秒以后再来。
  final int? wait;

  /// 请求可能已经到了、也办了，只是没听到回话。
  final bool unsure;

  /// 过一会儿再来也许就成了。其余的是服务器明明白白说不行，再发一样的还是不行。
  bool get later => const {
    offline, silent, tls, broken, odd, rate, needLogin, 'internal', 'slow', 'sms_down', //
  }.contains(code);

  /// 日志里只留错误码。
  @override
  String toString() => 'CloudFail($code)';
}

/// [online]：系统说手机现在有没有网。对方没回应时，分得清是谁的事。
CloudFail failOf(WireFail e, {required bool online}) => CloudFail(switch (e.why) {
  _ when !online => CloudFail.offline,
  WireErr.offline => CloudFail.offline,
  WireErr.silent => CloudFail.silent,
  WireErr.tls => CloudFail.tls,
  WireErr.tooBig => CloudFail.odd,
  WireErr.broken || WireErr.cancelled => CloudFail.broken,
}, unsure: e.sent);

/// 读应答。不是 2xx、看不懂的，都抛 [CloudFail]。
Map<String, dynamic> readReply(WireRsp r) {
  Object? j;
  try {
    j = jsonDecode(utf8.decode(r.body));
  } on FormatException {
    // 反向代理的出错页、要网页登录的 Wi-Fi，回的都不是 JSON
  }
  final m = j is Map<String, dynamic> ? j : const <String, dynamic>{};
  if (r.status >= 200 && r.status < 300) {
    if (j is! Map<String, dynamic>) throw const CloudFail(CloudFail.odd, unsure: true);
    return m;
  }
  final code = m['code'], say = m['message'], wait = m['retry_after'];
  // 没带错误码就不是我们的服务器回的。尤其 401 不能当真，当真就把用户踢下线了；
  // 5xx 多半是反向代理回的，后面的服务也许已经办了。
  if (code is! String || !RegExp(r'^[A-Za-z0-9_.:-]{1,64}$').hasMatch(code)) {
    throw CloudFail(CloudFail.odd, unsure: r.status >= 500);
  }
  throw CloudFail(
    code,
    say: say is String ? cut(say, kSayMax) : '',
    wait: wait is int && wait > 0 ? min(wait, kWaitMax) : null,
  );
}

/// 「40 秒后」「5 分钟后」「3 小时后」
String _after(int? s) => switch (s) {
  null => '过一会儿',
  <= 90 => '$s 秒后',
  <= 5400 => '${(s / 60).ceil()} 分钟后',
  _ => '${(s / 3600).ceil()} 小时后',
};

const String _newApp = '云端没认出手机发的内容。把 App 更新到最新再试。';

/// 没登录、登录过期都用它：先去登录。
BrainError needLogin(String text) => BrainError(text, fix: Fix.configure, arg: 'cloud', code: 'no_login');

/// [write]：会改东西的请求。说不准办成没有的，不许叫用户直接重来。
BrainError brainOf(CloudFail e, {bool write = false}) {
  if (write && e.unsure) {
    return e.code == CloudFail.offline
        ? const BrainError('手机刚断了网，说不准这次办成没有。连上网先看看结果，别急着再来一次。', code: 'offline', maybeDone: true)
        : const BrainError('云端没有回音，说不准这次办成没有。过一会儿先看看结果，别急着再来一次。', code: 'timeout', maybeDone: true);
  }
  return switch (e.code) {
    CloudFail.offline => const BrainError('手机现在没网。连上网再试一次。', fix: Fix.retry, code: 'offline'),
    CloudFail.silent => const BrainError('云端没有回应，过一会儿再试。', fix: Fix.retry, code: 'timeout'),
    'slow' => const BrainError('网太慢，没传完。换个网络再试。', fix: Fix.retry, code: 'timeout'),
    CloudFail.tls => const BrainError(
      '和云端之间的加密没建起来。这个 Wi-Fi 可能要先在网页上登录，也看一下手机的日期对不对。',
      fix: Fix.retry,
      code: 'upstream',
    ),
    CloudFail.rate => BrainError('太频繁了，${_after(e.wait)}再试。', fix: Fix.retry, code: 'rateLimit'),
    CloudFail.needLogin => needLogin('登录过期了。重新登录一次，背夹不受影响。'),
    'denied' => BrainError(e.say.isEmpty ? '这个手机号现在登录不了。联系客服问一下。' : full(e.say), code: 'denied'),
    'bad_code' => const BrainError('验证码不对，或者已经过期。看一下最新那条短信，也可以重新发一次。', code: 'bad_code'),
    'sms_down' => const BrainError('短信现在发不出去，过几分钟再试。', fix: Fix.retry, code: 'upstream'),
    'off' => const BrainError('云端没有开这一项。', code: 'off'),
    'has_device' => const BrainError('云端记着这个账号下还有背夹。先解绑，再注销。', code: 'bound'),
    'not_found' || 'bad_method' => const BrainError('云端没有这一项。把 App 更新到最新再看看。', code: 'notFound'),
    'bad_json' || 'too_big' => const BrainError(_newApp, code: 'badRequest'),
    _ when e.code.startsWith('bad_field') => const BrainError(_newApp, code: 'badRequest'),
    _ when _bindCodes.contains(e.code) => BrainError(full(BindError(e.code).userText), code: e.code),
    CloudFail.broken ||
    CloudFail.odd ||
    'internal' => const BrainError('云端出了点问题，过几分钟再试。', fix: Fix.retry, code: 'upstream'),
    _ => BrainError(e.say.isEmpty ? '云端没办成，过一会儿再试。' : full(e.say), fix: Fix.retry, code: 'unknown'),
  };
}

/// 大写的错误码，和 [BindError] 的一一对应，用手机自己的文案。
const Set<String> _bindCodes = {
  CloudFail.notOwner, BindError.taken, 'RECLAIM_OTHER', 'UNKNOWN_DEVICE', 'BLOCKED', 'BUSY_BOUND', //
  'NOT_BOUND', 'TOKEN_EXPIRED', 'TOKEN_REPLAY', 'SIG_BAD',
};

/// 绑定、解绑、换手机没办成。
///
/// 只有真没网才用 [BindError.netDown]：link 看到它会说「要联网」，云端自己出问题时这么说就是误导。
/// 要先登录的用 [BindError.noLocal]：link 给它配的按钮正好是「去登录」。
BindError bindOf(CloudFail e) {
  if (e.code == CloudFail.offline) return const BindError(BindError.netDown);
  if (_bindCodes.contains(e.code)) return BindError(e.code);
  return BindError(
    switch (e.code) {
      CloudFail.needLogin => BindError.noLocal,
      CloudFail.rate => CloudFail.rate,
      _ => 'CLOUD_FAIL',
    },
    text: brainOf(e).text,
    detail: e.code,
  );
}

/// 协议包和服务器的话有的不带句号，界面上要成句。
String full(String s) => RegExp(r'[。！？]$').hasMatch(s) ? s : '$s。';

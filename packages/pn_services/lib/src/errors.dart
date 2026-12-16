/// 出错时怎么说。文案表出自调研 02 §5.4，错误码出自各家官方文档。
///
/// 一律先认对方的错误码，再看 HTTP 状态：百炼欠费回的是 400，不是 402。
/// 对方返回的原文不进文案，也不进日志，只留错误码。
library;

import 'api.dart';
import 'net.dart';

typedef Say = ({ServiceErr kind, String text, bool retriable, String? next});

ServiceException said(ServiceId id, Say s, {String? code}) =>
    ServiceException(id, s.kind, s.text, code: code, retriable: s.retriable, next: s.next);

Say _say(ServiceErr kind, String text, {bool retriable = false, String? next}) =>
    (kind: kind, text: text, retriable: retriable, next: next);

/// 工具不在对方的 tools/list 里。[what] 是这项能力的大白话。
ServiceException toolMissing(ServiceId id, String what, {String? code}) => ServiceException(
  id,
  ServiceErr.toolMissing,
  '这个${serviceName(id)}账号没有开放「$what」',
  code: code,
  next: 'open_console',
);

/* ---------------- 高德 ---------------- */

final _amapBusy = _say(ServiceErr.rateLimit, '太频繁了，稍后自动再试', retriable: true, next: 'retry');
final _amapDaily = _say(ServiceErr.quota, '今天的次数用完了，明天恢复');
final _amapAbroad = _say(ServiceErr.unsupported, '这个地点不在国内，算不了路');
final _amapDenied = _say(ServiceErr.denied, '这把 Key 没有这项服务的权限', next: 'open_console');

/// 键是 infocode，info 的英文名也认（MCP 出错时给的是英文名）。
/// 出处：https://lbs.amap.com/api/webservice/guide/tools/info
final Map<String, Say> amapCodes = {
  '10001': _say(ServiceErr.auth, 'Key 不对', next: 'open_console'),
  '10002': _amapDenied,
  '10003': _amapDaily,
  '10004': _amapBusy,
  '10005': _say(ServiceErr.denied, '这把 Key 限制了 IP，手机用不了，去掉白名单', next: 'open_console'),
  '10007': _say(ServiceErr.denied, '这把 Key 开了数字签名，去控制台关掉', next: 'open_console'),
  '10009': _say(ServiceErr.auth, 'Key 的类型不对，要选「Web 服务」', next: 'open_console'),
  '10010': _say(ServiceErr.quota, '这个网络的访问次数超了，换个网络再试'),
  '10012': _amapDenied,
  '10013': _say(ServiceErr.auth, '这把 Key 已经被删掉了，换一把', next: 'open_console'),
  '10014': _amapBusy,
  '10015': _amapBusy,
  '10016': _amapBusy,
  '10019': _amapBusy,
  '10020': _amapBusy,
  '10021': _amapBusy,
  '10026': _say(ServiceErr.denied, '高德账号被封禁了，去控制台看看', next: 'open_console'),
  '10029': _amapBusy,
  '10041': _amapDenied,
  '10044': _amapDaily,
  '10045': _amapDaily,
  '20011': _amapAbroad,
  '20012': _say(ServiceErr.badRequest, '这个词高德不给搜，换一个说法'),
  '20800': _amapAbroad,
  '20801': _say(ServiceErr.notFound, '这个地点附近没有路，换一个地点'),
  '20802': _say(ServiceErr.notFound, '这两个地方之间算不出路'),
  '20803': _say(ServiceErr.unsupported, '两地太远，算不了路'),
  '40000': _say(ServiceErr.quota, '高德的额度用完了，去控制台续上', next: 'open_console'),
  '40002': _say(ServiceErr.quota, '高德的服务到期了，去控制台续上', next: 'open_console'),
};

const _amapNames = {
  'INVALID_USER_KEY': '10001',
  'SERVICE_NOT_AVAILABLE': '10002',
  'DAILY_QUERY_OVER_LIMIT': '10003',
  'ACCESS_TOO_FREQUENT': '10004',
  'INVALID_USER_IP': '10005',
  'INVALID_USER_SIGNATURE': '10007',
  'USERKEY_PLAT_NOMATCH': '10009',
  'IP_QUERY_OVER_LIMIT': '10010',
  'INSUFFICIENT_PRIVILEGES': '10012',
  'USER_KEY_RECYCLED': '10013',
  'QPS_HAS_EXCEEDED_THE_LIMIT': '10014',
  'GATEWAY_TIMEOUT': '10015',
  'SERVER_IS_BUSY': '10016',
  'CQPS_HAS_EXCEEDED_THE_LIMIT': '10019',
  'CKQPS_HAS_EXCEEDED_THE_LIMIT': '10020',
  'CUQPS_HAS_EXCEEDED_THE_LIMIT': '10021',
  'INVALID_REQUEST': '10026',
  'ABROAD_DAILY_QUERY_OVER_LIMIT': '10029',
  'NO_EFFECTIVE_INTERFACE': '10041',
  'USER_DAILY_QUERY_OVER_LIMIT': '10044',
  'USER_ABROAD_DAILY_QUERY_OVER_LIMIT': '10045',
  'INSUFFICIENT_ABROAD_PRIVILEGES': '20011',
  'ILLEGAL_CONTENT': '20012',
  'OUT_OF_SERVICE': '20800',
  'NO_ROADS_NEARBY': '20801',
  'ROUTE_FAIL': '20802',
  'OVER_DIRECTION_RANGE': '20803',
  'QUOTA_PLAN_RUN_OUT': '40000',
  'SERVICE_EXPIRED': '40002',
};

/// [raw] 是对方的出错文字，如「Direction Driving failed: INVALID_USER_KEY」。
ServiceException amapError(String raw) {
  // 名字之间有包含关系（DAILY_… 和 USER_DAILY_…），按整词比。
  final words = raw.toUpperCase().split(RegExp(r'[^A-Z0-9_]+')).toSet();
  String? code;
  for (final w in words) {
    code ??= _amapNames[w] ?? (amapCodes.containsKey(w) ? w : null);
  }
  final s = code == null ? null : amapCodes[code];
  if (s != null) return said(ServiceId.amap, s, code: code);
  return ServiceException(
    ServiceId.amap,
    ServiceErr.upstream,
    '高德没办成，过一会儿再试',
    code: RegExp(r'\b\d{5}\b').stringMatch(raw) ?? 'unknown',
    retriable: true,
    next: 'retry',
  );
}

/* ---------------- 滴滴 ---------------- */

final _didiKey = _say(ServiceErr.auth, '滴滴的 Key 不对或已失效', next: 'open_console');
final _didiBusy = _say(ServiceErr.rateLimit, '滴滴太忙，稍后再试', retriable: true, next: 'retry');

/// 出处：https://mcp.didichuxing.com/api.md 的错误码参考。
final Map<int, Say> didiCodes = {
  -32001: _didiBusy,
  -32002: _didiKey,
  -32010: _say(ServiceErr.badRequest, '滴滴没认出这次的地点，重新选一下'),
  -32011: _say(ServiceErr.notFound, '滴滴里没有这一单'),
  -32021: _say(ServiceErr.expired, '估价过期了，重新估一次再确认', next: 'requote'),
  -32030: _say(ServiceErr.unsupported, '这个时间叫不到这种车', next: 'requote'),
  -32031: _say(ServiceErr.conflict, '你在滴滴还有没付的订单', next: 'open_app'),
  -32040: _say(ServiceErr.conflict, '这一单已经取消了'),
  -32041: _say(ServiceErr.conflict, '现在不能取消了', next: 'open_app'),
  -32050: _say(ServiceErr.upstream, '滴滴那边出错了，稍后再试', retriable: true, next: 'retry'),
  -32060: _say(ServiceErr.conflict, '滴滴付款没成功，去滴滴里看看', next: 'open_app'),
};

ServiceException didiError(int code) {
  final s = didiCodes[code];
  if (s != null) return said(ServiceId.didi, s, code: '$code');
  return ServiceException(
    ServiceId.didi,
    ServiceErr.upstream,
    '滴滴没办成，过一会儿再试',
    code: '$code',
    retriable: true,
    next: 'retry',
  );
}

/* ---------------- 百炼 ---------------- */

final _owes = RegExp('arrearage|overdue', caseSensitive: false);

/// 这个毛病是不是整个账号的：Key 不对、欠费。别的可能只是某一个模型的事。
bool wholeAccount(ServiceException e) => e.kind == ServiceErr.auth || _owes.hasMatch(e.code ?? '');

/// 出处：https://help.aliyun.com/zh/model-studio/error-code
/// [model] 是「没开通 ×× 模型」里的 ××。
ServiceException bailianError(
  int status,
  String code, {
  required String model,
  ServiceId id = ServiceId.bailian,
}) {
  final c = code.toLowerCase().replaceAll(RegExp(r'[^a-z0-9.]'), '');
  final tag = code.isEmpty ? 'http:$status' : code;
  ServiceException f(ServiceErr k, String t, {bool retriable = false, String? next = 'open_console'}) =>
      ServiceException(id, k, t, code: tag, retriable: retriable, next: next);

  if (_owes.hasMatch(c)) return f(ServiceErr.quota, '百炼账号欠费了，充值后恢复');
  if (c.contains('freetieronly')) return f(ServiceErr.quota, '百炼的免费额度用完了，去控制台开通付费');
  if (c.contains('budgetlimit')) return f(ServiceErr.quota, '百炼设的花费上限到了，去控制台调高');
  if (c.contains('invalidapikey') || c.contains('incorrectapikey')) return f(ServiceErr.auth, '百炼的 Key 不对');
  if (c.contains('workspace') || c == 'notauthorized') {
    return f(ServiceErr.auth, '百炼的业务空间 ID 不对，检查一下', next: null);
  }
  if (c.contains('accessdenied') || c.contains('modelnotfound') || c.contains('modelnotsupported')) {
    return f(ServiceErr.denied, '这把 Key 没开通 $model 模型');
  }
  if (c.contains('commoditynotpurchased')) return f(ServiceErr.denied, '这把 Key 没开通 $model 模型');
  // 是这段内容的事，不是账号的事：业务该跳过这一段，不该让人去改配置。
  if (c.contains('datainspection')) return f(ServiceErr.badRequest, '这段内容没通过百炼的安全检查', next: null);
  if (status == 429 ||
      c.startsWith('throttling') ||
      c.startsWith('limit') ||
      c.contains('ratelimit') ||
      c == 'insufficientquota') {
    return f(ServiceErr.rateLimit, '太忙了，正在重试', retriable: true, next: 'retry');
  }
  if (status == 401) return f(ServiceErr.auth, '百炼的 Key 不对');
  if (status == 403) return f(ServiceErr.denied, '这把 Key 没开通 $model 模型');
  if (status == 404) return f(ServiceErr.denied, '百炼没有 $model 这个模型，或者这把 Key 没开通');
  if (status >= 500 || c.startsWith('internal') || c.contains('unavailable') || c.contains('timeout')) {
    return f(ServiceErr.upstream, '百炼没回应，过一会儿再试', retriable: true, next: 'retry');
  }
  return f(ServiceErr.badRequest, '百炼没接受这次的请求', next: null);
}

/* ---------------- OpenAI 兼容的对话接口 ---------------- */

/// DeepSeek 402 = 余额不足；Kimi 把额度和限流都放在 429，要看 error.type；
/// OpenAI 的 insufficient_quota 也是 429。
ServiceException chatError(
  ServiceId id,
  int status,
  String code, {
  required String who,
  required String model,
}) {
  // 英文名后面接中文要空一格。
  final latin = RegExp(r'[A-Za-z]$').hasMatch(who);
  if (latin) who = '$who ';
  final c = code.toLowerCase();
  ServiceException f(ServiceErr k, String t, {bool retriable = false, String? next}) => ServiceException(
    id,
    k,
    t,
    code: code.isEmpty ? 'http:$status' : code,
    retriable: retriable,
    next: next,
  );
  if (status == 402 || c.contains('insufficient_quota') || c.contains('exceeded_current_quota')) {
    return f(ServiceErr.quota, '$who账号没余额了，充值后恢复', next: 'open_console');
  }
  if (status == 401 || c.contains('invalid_api_key') || c.contains('authentication')) {
    return f(ServiceErr.auth, '$who的 Key 不对', next: 'open_console');
  }
  if (c.contains('content_filter')) return f(ServiceErr.badRequest, '这段内容没通过${latin ? ' ' : ''}$who的安全检查');
  if (status == 403) return f(ServiceErr.denied, '这把 Key 不能用 $model', next: 'open_console');
  if (status == 404 || c.contains('model_not_found')) {
    return f(ServiceErr.notFound, '$who没有 $model 这个模型，检查模型名');
  }
  if (status == 429) return f(ServiceErr.rateLimit, '太忙了，正在重试', retriable: true, next: 'retry');
  if (c.contains('context_length')) return f(ServiceErr.badRequest, '内容太长，模型放不下');
  if (status >= 500 || status == 408) {
    return f(ServiceErr.upstream, '$who没回应，过一会儿再试', retriable: true, next: 'retry');
  }
  return f(ServiceErr.badRequest, '$who没接受这次的请求，检查模型名和地址');
}

/* ---------------- 钉钉 ---------------- */

const dingtalkReauth = '钉钉授权过期了，点一下重新连接';
const dingtalkHalfUrl = '地址没复制完整，要带上问号后面那一段';
const dingtalkEmpty = '这个服务在钉钉里还没开通能力';
const dingtalkReset = '这个地址被重置过，去钉钉重新复制一次';
const rideUnsure = '叫车结果没确认，去滴滴看看有没有这一单';
const tuniuDaily = '途牛今天的查询次数用完了';
const relayDown = '比价服务连不上，检查地址';

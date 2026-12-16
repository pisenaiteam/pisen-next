/// 途牛：查机票低价。只放行查询这一个工具，同一个服务里下单、取消的工具一律不碰。
///
/// 出处：https://open.tuniu.com/mcp/docs/ 的「机票」「MCP 授权接入」「会员与限制」。
library;

import 'dart:math';

import 'api.dart';
import 'errors.dart';
import 'mcp.dart';
import 'net.dart';
import 'oauth.dart';

final tuniuOAuthUrl = Uri.parse('https://openapi.tuniu.cn/hybrid/mcp/flight');
const tuniuScope = 'capability:invoke offline_access';
const tuniuSearchTool = 'searchLowestPriceFlight';

/// 有 [session] 走授权，没有就用 [key]（旧的 API Key 方式，地址不一样）。
McpClient tuniuClient(
  Net net, {
  OAuthSession? session,
  String key = '',
  Uri? url,
  McpTools? cached,
  void Function(McpTools)? onTools,
  DateTime Function()? now,
}) => McpClient(
  ServiceId.tuniu,
  net,
  url ?? (session == null ? Uri.parse('https://openapi.tuniu.cn/mcp/flight') : tuniuOAuthUrl),
  allow: const {tuniuSearchTool: '查机票'},
  auth: session?.headers ?? (_) async => {'apiKey': key},
  explain: (p) => _explain(p, session != null),
  cached: cached,
  onTools: onTools,
  now: now,
);

/// 出错时回什么，官方文档没写。这几个词是从途牛自己的命令行工具里看到的，它也是靠这些认的。
final _authWords = RegExp(
  r'验证服务异常|认证失败|鉴权失败|未授权|unauthorized|invalid api ?key|api ?key invalid',
  caseSensitive: false,
);
final _limitWords = RegExp(r'限流|频繁|次数|上限|超限|rate.?limit|quota|too many', caseSensitive: false);

ServiceException? _explain(McpProblem p, bool oauth) {
  final code = p.status != 200 ? 'http:${p.status}' : 'rpc:${p.rpc}';
  if (p.status == 401 || p.status == 403 || _authWords.hasMatch(p.text)) {
    return oauth
        ? reauth(ServiceId.tuniu, code: code)
        : ServiceException(
            ServiceId.tuniu,
            ServiceErr.auth,
            '途牛的 Key 不对或已失效',
            code: code,
            next: 'open_console',
          );
  }
  if (p.status == 429 || _limitWords.hasMatch(p.text)) {
    final day = RegExp(r'每天|每日|今日|今天|当日|day|daily|RPD', caseSensitive: false).hasMatch(p.text);
    return day ? _dailyOver(code) : _tooFast(code);
  }
  return null;
}

ServiceException _dailyOver(String code) =>
    ServiceException(ServiceId.tuniu, ServiceErr.quota, tuniuDaily, code: code);
ServiceException _tooFast(String code) =>
    ServiceException(ServiceId.tuniu, ServiceErr.rateLimit, '途牛一分钟只能查 5 次，过一分钟再试', code: code, next: 'retry');

/// 「深圳市」→「深圳」。途牛的例子都不带「市」。
String bareCity(String city) {
  final c = city.trim();
  return c.length > 2 && c.endsWith('市') ? c.substring(0, c.length - 1) : c;
}

/// 「2026-12-18」。
String dayText(DateTime d) =>
    '${d.year.toString().padLeft(4, '0')}-${d.month.toString().padLeft(2, '0')}-${d.day.toString().padLeft(2, '0')}';

class Tuniu implements FlightService {
  Tuniu(this.gate, this.client, {required this.usedToday});
  final ServiceGate gate;
  final McpClient client;

  /// 今天已经用了几次，由外面记着，重启也不丢。
  final int Function() usedToday;

  /// 官方的限额，同一个人名下所有 Key 共用。别处用掉的我们不知道，剩几次只是估计。
  static const perDay = 50, perMinute = 5;
  final _recent = <DateTime>[];

  @override
  String get platform => '途牛';

  @override
  int get leftToday => max(0, perDay - usedToday());

  /// 用超了就不发，发了对方也不给查。
  void _spend() {
    if (leftToday == 0) throw _dailyOver('local:day');
    final now = gate.now();
    _recent.removeWhere((t) => now.difference(t) >= const Duration(minutes: 1));
    if (_recent.length >= perMinute) throw _tooFast('local:minute');
    _recent.add(now);
    gate.onUse?.call();
  }

  @override
  Future<List<FlightOffer>> search(String fromCity, String toCity, DateTime day, {bool directOnly = false}) =>
      gate.query(() async {
        // 先确认工具在，别把次数花在一次注定失败的查询上。
        await client.need(tuniuSearchTool);
        _spend();
        final m = (await client.call(tuniuSearchTool, {
          'departureCityName': bareCity(fromCity),
          'arrivalCityName': bareCity(toCity),
          'departureDate': dayText(day),
        })).map;
        if ('${m['successCode']}' == 'false') {
          throw client.explain!(McpProblem(text: '${m['msg'] ?? ''}', isTool: true)) ??
              ServiceException(
                ServiceId.tuniu,
                ServiceErr.upstream,
                '途牛没查到，过一会儿再试',
                code: '${m['errorCode'] ?? 'failed'}',
              );
        }
        final out = [
          for (final f in (m['data'] as List? ?? const []).whereType<Map<String, dynamic>>()) ?_offer(f),
        ];
        if (directOnly) out.removeWhere((f) => !f.direct);
        return out..sort((a, b) => a.price.compareTo(b.price));
      }, count: false);

  static FlightOffer? _offer(Map<String, dynamic> f) {
    String s(String k) => '${f[k] ?? ''}'.trim();
    // 时间没带时区，国内航班都是东八区。
    DateTime? at(String k) => DateTime.tryParse('${s(k)}+08:00')?.toLocal();
    final dep = at('departureTime'), arr = at('arrivalTime');
    final base = num.tryParse(s('basePrice')), tax = num.tryParse(s('totalTax')) ?? 0;
    if (dep == null || arr == null || base == null || s('flightNumber').isEmpty) return null;
    return FlightOffer(
      platform: '途牛',
      airline: s('airlineCompany'),
      no: s('flightNumber'),
      dep: dep,
      arr: arr,
      depAirport: s('departureAirport'),
      arrAirport: s('arrivalAirport'),
      // 只显示票面价会比实付少几十块。
      price: (base + tax).ceil(),
      direct: s('type').isEmpty || s('type') == '直飞',
      seats: int.tryParse(s('remainingSeats')),
    );
  }
}

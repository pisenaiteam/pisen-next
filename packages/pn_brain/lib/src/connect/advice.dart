/// 没办成时怎么改。服务包说清了出了什么事，这里补上「去哪、点什么」。
library;

import 'package:pn_services/pn_services.dart';

import '../live.dart';
import 'catalog.dart';

/// 一句完整的话：没有句号的补上。
String sentence(String s) => s.isEmpty || RegExp(r'[。！？…]$').hasMatch(s) ? s : '$s。';

/// 测试没过、又认不出是什么事时，后面补的话。
const String kTestAgain = '再测一次；还不行就断开，重新填一次。';

/// 「太忙了，正在重试」。到我们手里时它已经重试过、还是不行，后半句不能照着说。
final _retrying = RegExp('，(正在重试|稍后自动再试)');

/// 服务包的 TestStep 和 ServiceState 只有文字，没有「哪一类」。埋点要写原因、横幅只提醒两类事，
/// 都得知道是哪一类，只好认文字。服务包改了说法，test/connect/advice_test.dart 会当场发现。
///
/// 从上往下认第一条对得上的。最后那一栏是怎么改；空的 = 服务包那句话已经说了怎么改。
final _table = <(RegExp, ServiceErr, String Function(ServiceId id))>[
  (RegExp('连不上网'), ServiceErr.offline, (_) => '连上网再来一次。'),
  (RegExp('还没填，|^还没填|^先填上|^先选'), ServiceErr.notConfigured, (_) => ''),
  (RegExp('授权过期'), ServiceErr.auth, (_) => ''),
  (RegExp('欠费|没余额|额度用完|花费上限|服务到期|次数用完|访问次数超'), ServiceErr.quota, (_) => ''),
  (RegExp('业务空间 ID (不对|也检查)'), ServiceErr.auth, (_) => 'Key 在哪个业务空间里建的，就填哪个的 ID。没分过业务空间的，先断开，再只填 Key。'),
  (RegExp('「Web 服务」'), ServiceErr.auth, (_) => '去高德控制台的「应用管理」里重新添加一把，服务平台选「Web 服务」。'),
  (RegExp('被删掉|地址被重置过'), ServiceErr.auth, (_) => ''),
  (RegExp('Key 不对'), ServiceErr.auth, _newKey),
  (RegExp('限制了 IP|数字签名|被封禁'), ServiceErr.denied, (_) => ''),
  (RegExp('没有开放「|还没开通能力'), ServiceErr.toolMissing, _turnOn),
  (RegExp('没开通|不能用|没有这项服务的权限'), ServiceErr.denied, _turnOn),
  (RegExp('没有给这项权限'), ServiceErr.denied, _askAdmin),
  (RegExp('没有 .* 这个模型'), ServiceErr.notFound, (_) => ''),
  (RegExp('不会照着去办事'), ServiceErr.unsupported, (_) => ''),
  (RegExp('地址不对'), ServiceErr.notFound, (_) => '重新复制一次，贴进来再保存。'),
  (RegExp('没接受这次的请求，'), ServiceErr.badRequest, (_) => ''),
  (_retrying, ServiceErr.rateLimit, (_) => '过一分钟再来一次。'),
  (RegExp('太忙|一分钟只能'), ServiceErr.rateLimit, (_) => ''),
  (RegExp('比价服务连不上'), ServiceErr.upstream, (_) => '在手机浏览器里打开这个地址，后面加上 $relayHealthPath，打不开就是中转服务没起来。'),
  (RegExp('还没接上|还没填 Key'), ServiceErr.unsupported, (_) => '到中转服务上把它们接好，或者在这里填上 Key。'),
  (RegExp('听成了'), ServiceErr.upstream, (_) => '声音是通的，只是没听准。过一会儿再测一次。'),
  (RegExp('再试'), ServiceErr.upstream, (_) => ''),
];

String _newKey(ServiceId id) => switch (id) {
  ServiceId.bailian => '去百炼控制台的「API Key」里重新复制。DeepSeek 的 Key 和它长得一样，看看是不是贴混了。',
  ServiceId.llm => '去那一家的控制台重新复制。几家的 Key 长得一样，看看「用哪一家」选对没有。',
  _ => '去${_console(id)}重新复制，贴进来再保存。',
};

String _turnOn(ServiceId id) =>
    id == ServiceId.dingtalk ? '去钉钉里点开这个服务，把能力加上，再测一次。' : '去${_console(id)}开通它，或者换一把 Key。';

String _askAdmin(ServiceId id) =>
    id == ServiceId.dingtalk ? '要公司的钉钉管理员开通，或者换一个组织再连。没开通前，日程先用手机自带的日历。' : _turnOn(id);

String _console(ServiceId id) => switch (id) {
  ServiceId.bailian => '百炼控制台',
  ServiceId.amap => '高德控制台',
  ServiceId.didi => '滴滴 MCP 控制台',
  ServiceId.tuniu => '途牛开放平台',
  _ => '那一家的控制台',
};

/// 把服务包给的一句话说完整：出了什么事、去哪改。[or] 是表里没有的说法后面补的。
({ServiceErr kind, String text}) explain(ServiceId id, String said, {String or = ''}) {
  final hit = _table.where((t) => t.$1.hasMatch(said)).firstOrNull;
  final fix = hit == null ? or : hit.$3(id);
  return (kind: hit?.$2 ?? ServiceErr.unknown, text: '${sentence(said.replaceFirst(_retrying, ''))}$fix');
}

/// 钉钉五块各管各的。只坏了一块时，服务包在话前面标着是哪一块：「听记」这个地址被重置过……
/// 整个都坏着，[part] 是空的。
({String part, String why}) partOf(ServiceId id, String said) {
  final m = id == ServiceId.dingtalk ? RegExp('^「([^」]+)」').firstMatch(said) : null;
  return m == null ? (part: '', why: said) : (part: m[1]!, why: said.substring(m.end));
}

/// 没填会怎样；填过但现在坏着的，恢复之前会怎样。
String lossOf(ServiceId id, ServiceState s) {
  final info = kServices[id]!;
  final broken = s.phase == ServicePhase.problem || s.phase == ServicePhase.needAuth;
  if (!broken || info.down.isEmpty) return info.without;
  return partOf(id, s.text).part.isEmpty ? info.down : '恢复之前，${serviceName(id)}的别的功能照常用。';
}

/// 错误码里可能有对方原样给的一段，太长、带怪字符的不要，免得跟着进日志。
final _plainCode = RegExp(r'^[\w.:\-]{1,48}$');

/// 网页授权没成。[e] 是服务包抛的。
BrainError authFailed(ServiceId id, ServiceException e) {
  final name = serviceName(id), raw = e.code ?? '';
  final code = _plainCode.hasMatch(raw) ? raw : e.kind.name;
  BrainError again(String text) => BrainError(text, fix: Fix.retry, arg: id.name, code: code);
  // 一键连接这条路走不通，换手动的。
  if (raw.startsWith('register:') ||
      const {'no_registration', 'pkce', 'not_https', 'no_browser'}.contains(raw)) {
    final other = id == ServiceId.dingtalk
        ? '改用贴地址的办法：去钉钉里点开「日历」这个服务，复制它给的地址，贴到「日历地址」那一栏。'
        : '改用填 Key 的办法：去${_console(id)}拿一把，贴到「API Key」那一栏。';
    return BrainError('$name没有接受这个 App，一键连接用不了。$other', fix: Fix.configure, arg: id.name, code: code);
  }
  if (raw == 'closed') {
    // 组织不让外面的应用接的，钉钉在它自己的页面上说，我们这边看到的只是「关掉了」。
    final org = id == ServiceId.dingtalk ? '要是页面上写着组织不允许，得先找公司的钉钉管理员开通。' : '';
    return again('没连上：授权页关掉了。要用时再点一次「连接」。$org');
  }
  // 刚点完同意就说「过期了」，用户听不懂。
  if (e.next == 'reauth' && e.kind == ServiceErr.auth) {
    return again('$name给的授权没生效。再点一次「连接」。');
  }
  // 令牌拿到了，门没敲开：组织没放行，重来多少次都一样。
  if (e.kind == ServiceErr.denied && raw != 'access_denied') {
    return BrainError('授权成功了，但$name没有给这项权限。${_askAdmin(id)}', arg: id.name, code: code);
  }
  return again(explain(id, e.userText).text);
}

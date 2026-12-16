/// 总入口：读配置、按需建服务、记状态和次数；还有填写、授权、测试、导入、断开。
library;

import 'dart:async';

import 'amap.dart';
import 'api.dart';
import 'bailian.dart';
import 'bailian_live.dart';
import 'chat.dart';
import 'checks.dart';
import 'didi.dart';
import 'dingtalk.dart';
import 'errors.dart';
import 'mcp.dart';
import 'net.dart';
import 'oauth.dart';
import 'provision.dart';
import 'record.dart';
import 'relay.dart';
import 'tuniu.dart';

/// 一次导入的结果。名片和常用地点不归这个包管，原样交出去。
typedef ImportOutcome = ({
  List<ServiceId> applied,
  List<ServiceId> skipped,
  List<String> problems,
  Map<String, String> badge,
  Map<String, String> places,
});

class _Svc extends ServiceRecord {
  _Svc(super.id, super.vault, super.net);

  /// 正在测试的有几个。
  var testing = 0;

  /// 换一次配置加一。旧连接上晚到的结果不作数。
  var gen = 0;

  /// 已经建好的服务，换了配置就全扔掉。
  final made = <String, Object>{};

  T keep<T extends Object>(String name, T Function() make) => (made[name] ??= make()) as T;
}

class DefaultServiceHub implements ServiceHub {
  DefaultServiceHub._(
    SecretVault vault,
    this._net,
    this._openAuth,
    this._redirect,
    this._now,
    this._retryDelay,
  ) : _all = {for (final id in serviceFields.keys) id: _Svc(id, vault, _net)};

  /// 读出存着的配置。vault 读不出来会原样抛出去：这时不能当成「没配置」，
  /// 不然后面一存，就把用户填过的盖掉了。
  ///
  /// [openAuth]：在浏览器里打开授权页并接回跳，没有就不能一键授权。
  /// [route]：出门前换地址，测试用。[retryDelay]：自动重试前等多久，测试里改短。
  static Future<DefaultServiceHub> open(
    SecretVault vault, {
    OpenAuthPage? openAuth,
    Uri? redirect,
    LogSink? log,
    DateTime Function()? now,
    Uri Function(Uri url)? route,
    Duration? retryDelay,
  }) async {
    final hub = DefaultServiceHub._(
      vault,
      Net(log: log, route: route),
      openAuth,
      redirect ?? Uri.parse('pisennext://oauth'),
      now ?? DateTime.now,
      retryDelay,
    );
    await Future.wait(hub._all.values.map((s) => s.load()));
    for (final id in hub._all.keys) {
      hub._told[id] = hub._looks(id);
    }
    return hub;
  }

  final Net _net;
  final OpenAuthPage? _openAuth;
  final Uri _redirect;
  final DateTime Function() _now;
  final Duration? _retryDelay;
  final Map<ServiceId, _Svc> _all;
  final _changes = StreamController<ServiceId>.broadcast();

  _Svc get _bailian => _all[ServiceId.bailian]!;
  _Svc get _llm => _all[ServiceId.llm]!;
  _Svc get _ding => _all[ServiceId.dingtalk]!;
  _Svc get _relay => _all[ServiceId.relay]!;

  @override
  Stream<ServiceId> get changes => _changes.stream;

  void close() {
    _net.close();
    unawaited(_changes.close());
  }

  /* ---------------- 各项服务 ---------------- */

  // 换了配置，以前给出去的就不算数了：每次用都从这里取，别存着。

  @override
  SpeechToText? get stt => _voice('asr', (api) {
    final live = _api('live');
    return BailianStt(api, live: (words) => BailianLive(live, words));
  });

  @override
  LongTranscriber? get longStt => _voice('file', BailianFileStt.new);

  @override
  TextToSpeech? get tts => _voice('tts', BailianTts.new);

  T? _voice<T extends Object>(String part, T Function(BailianApi api) make) =>
      _on(_bailian) ? _bailian.keep(part, () => make(_api(part))) : null;

  BailianApi _api(String part) => BailianApi(
    _gate(_bailian, part),
    key: _bailian.set['api_key']!,
    workspace: _bailian.set['workspace_id'] ?? '',
  );

  @override
  ChatModel? get chat => _on(_llm) ? _ownChat : _bailianChat;

  OpenAiChat? get _bailianChat => _on(_bailian)
      ? _bailian.keep('chat', () => OpenAiChat(_gate(_bailian, 'chat'), _borrowedConfig()))
      : null;

  ChatConfig _borrowedConfig({String model = '', ChatDepth depth = ChatDepth.off}) => ChatConfig(
    vendor: ChatVendor.bailian,
    key: _bailian.set['api_key']!,
    baseUrl: '${_api('chat').base}/compatible-mode/v1',
    model: model,
    depth: depth,
  );

  /// 对话模型选的是百炼、又没单独填 Key：用百炼那一行的。
  bool get _borrowing => _llm.set['preset'] == ChatVendor.bailian.name && _llm.set['api_key'] == null;

  OpenAiChat? get _ownChat {
    if (_borrowing && !_on(_bailian)) return null;
    return _llm.keep('', () {
      final c = _llm.set, model = c['model'] ?? '';
      final depth = ChatDepth.values.asNameMap()[c['depth']] ?? ChatDepth.off;
      final config = _borrowing
          ? _borrowedConfig(model: model, depth: depth)
          : ChatConfig(
              vendor: ChatVendor.values.byName(c['preset']!),
              key: c['api_key'] ?? '',
              baseUrl: c['base_url'] ?? '',
              model: model,
              depth: depth,
            );
      return OpenAiChat(_gate(_llm, ''), config);
    });
  }

  @override
  CalendarService? get calendar => _linked(DingPart.calendar) ? _dingtalk : null;

  /// 对名单要知道「我是谁」，所以通讯录也得连上。
  @override
  MeetingService? get meeting => _linked(DingPart.conference) && _linked(DingPart.contact) ? _dingtalk : null;

  @override
  RemoteTodoService? get todos => _linked(DingPart.todo) ? DingTodos(_dingtalk) : null;

  @override
  MinutesService? get minutes => _linked(DingPart.minutes) ? DingMinutes(_dingtalk) : null;

  /// 钉钉的这一块连没连。
  bool _linked(DingPart p) => _ding.set.containsKey('${p.name}_url') || _ding.uses.containsKey(p.name);

  DingTalk get _dingtalk => _ding.keep('', () {
    final gen = _ding.gen;
    return DingTalk(
      {
        for (final p in DingPart.values)
          if (_linked(p)) p: (client: _dingClient(p), gate: _gate(_ding, p.name)),
      },
      me: _ding.me,
      onMe: (me) {
        if (gen != _ding.gen) return;
        _ding.me = me;
        _touched(_ding);
      },
    );
  });

  /// 粘贴过地址的用粘贴的，没有才用授权的。
  McpClient _dingClient(DingPart p) {
    final pasted = _ding.set['${p.name}_url'];
    return dingClient(
      _net,
      p,
      pasted == null ? p.oauthUrl : Uri.parse(pasted),
      session: pasted == null ? _session(_ding, _ding.uses[p.name]!) : null,
      cached: _ding.tools[p.name],
      onTools: _keepTools(_ding, p.name),
      now: _now,
    );
  }

  @override
  MapService? get map {
    final a = _amap, d = _didi;
    return a == null ? d : (d == null ? a : _AmapFirst(a, d));
  }

  Amap? get _amap {
    final s = _all[ServiceId.amap]!;
    return _on(s) ? s.keep('', () => Amap(_gate(s, ''), s.set['key']!)) : null;
  }

  @override
  RideService? get ride => _didi;

  Didi? get _didi {
    final s = _all[ServiceId.didi]!;
    if (!_on(s)) return null;
    return s.keep(
      '',
      () => Didi(
        _gate(s, ''),
        didiClient(_net, s.set['key']!, cached: s.tools[''], onTools: _keepTools(s, ''), now: _now),
        allowOrder: s.set['allow_order'] == 'true',
      ),
    );
  }

  @override
  List<FlightService> get flights => [?_tuniu, for (final p in RelayPlatform.values) ?_relayed(p)];

  static const _tuniuGrant = 'flight';

  Tuniu? get _tuniu {
    final s = _all[ServiceId.tuniu]!;
    if (!_on(s)) return null;
    return s.keep('', () {
      final key = s.set['api_key'];
      return Tuniu(
        _gate(s, ''),
        tuniuClient(
          _net,
          session: key == null ? _session(s, _tuniuGrant) : null,
          key: key ?? '',
          cached: s.tools[''],
          onTools: _keepTools(s, ''),
          now: _now,
        ),
        usedToday: () => _usedToday(s),
      );
    });
  }

  /// 中转说没接上的、要 Key 又没填的，就不去问了。还没问过的先当能用。
  FlightService? _relayed(RelayPlatform p) => !_on(_relay) || _relayGap(p) != null
      ? null
      : _relay.keep(p.name, () => RelayFlights(_relayAt(p.name), p, key: _relay.set['${p.name}_key'] ?? ''));

  Relay _relayAt(String part) => Relay(_gate(_relay, part), Uri.parse(_relay.set['base_url']!));

  String? _relayGap(RelayPlatform p) => switch (_relay.relay[p]) {
    RelayStatus.off => '${p.label}还没接上',
    RelayStatus.needKey when !_relay.set.containsKey('${p.name}_key') => '${p.label}还没填 Key',
    _ => null,
  };

  /* ---------------- 建服务用的零件 ---------------- */

  /// [part] 是服务里的哪一部分，好坏分开记：百炼按能力分（识别、朗读、对话是不同的模型，
  /// 可能只有一个没开通），钉钉按五块分，中转按两家分，别的就一份。
  ServiceGate _gate(_Svc s, String part) {
    final gen = s.gen;
    return ServiceGate(
      s.id,
      _net,
      now: _now,
      retryDelay: _retryDelay,
      onUse: () {
        if (gen != s.gen) return;
        s.used = _usedToday(s) + 1;
        s.day = _today;
      },
      onResult: (e) {
        if (gen != s.gen) return;
        _judge(s, part, e);
        _touched(s);
      },
    );
  }

  void Function(McpTools) _keepTools(_Svc s, String part) {
    final gen = s.gen;
    return (t) {
      if (gen != s.gen) return;
      s.tools[part] = t;
      _touched(s);
    };
  }

  OAuthSession _session(_Svc s, String name) => s.keep('session:$name', () {
    final gen = s.gen;
    return OAuthSession(
      OAuth(s.id, _net, now: _now),
      s.grants[name]!,
      save: (g) async {
        if (gen != s.gen) return;
        try {
          await s.putAuth({...s.grants, name: g}, s.uses);
        } on ServiceException {
          // 这次开着的时候照样能用，日志里已经有了。
        }
      },
    );
  });

  /* ---------------- 状态 ---------------- */

  /// 各家的次数都按北京时间的一天算。
  String get _today => dayText(_now().toUtc().add(const Duration(hours: 8)));
  int _usedToday(_Svc s) => s.day == _today ? s.used : 0;

  bool _on(_Svc s) => switch (s.id) {
    ServiceId.dingtalk => DingPart.values.any(_linked),
    ServiceId.tuniu => s.set.isNotEmpty || s.grants.isNotEmpty,
    // 别家少了必填的就存不进来。
    _ => s.set.isNotEmpty,
  };

  /// 上次告诉外面时是什么样。
  final _told = <ServiceId, (ServicePhase, String, String?)>{};

  (ServicePhase, String, String?) _looks(ServiceId id) {
    final s = stateOf(id);
    return (s.phase, s.text, s.tail);
  }

  /// 存一份；状态真的变了，或者换了配置（[config]），才告诉外面。
  /// 「又用了一次」不说：业务听到会重来一遍，重来又要用一次，就成了自己叫醒自己，停不下来。
  void _touched(_Svc s, {bool config = false}) {
    if (_on(s)) s.saveRun();
    final looks = _looks(s.id);
    if (looks == _told[s.id] && !config) return;
    _told[s.id] = looks;
    if (!_changes.isClosed) _changes.add(s.id);
  }

  void _judge(_Svc s, String part, ServiceException? e) {
    if (e == null) {
      s.lastOk = _now();
      s.bad
        ..remove(part)
        ..remove(ServiceRecord.tested);
      // 百炼几项共用一把 Key：有一项通了，说明 Key 是对的，也没欠费。
      if (s == _bailian) s.bad.removeWhere((_, b) => wholeAccount(b.why));
      return;
    }
    // 中转说这一家没接上、没填 Key，不是毛病，记下来以后不问它。
    final at = RelayPlatform.values.asNameMap()[part];
    if (at != null && e.code == '$part:${RelayError.unsupported.code}') {
      s.relay[at] = RelayStatus.off;
    } else if (at != null && e.code == '$part:${RelayError.noKey.code}') {
      s.relay[at] = RelayStatus.needKey;
    } else if (_lasting(e)) {
      s.bad
        ..remove(ServiceRecord.tested)
        ..[part] = (why: e, day: _today);
    }
  }

  /// 不去处理就一直不会好的，才算「有问题」。断网、超时、太忙、这一次的内容不合适都不算。
  static bool _lasting(ServiceException e) =>
      const {ServiceErr.auth, ServiceErr.quota, ServiceErr.toolMissing}.contains(e.kind) ||
      const {'open_console', 'reauth', 'configure'}.contains(e.next) ||
      (e.service == ServiceId.llm && e.kind == ServiceErr.notFound);

  @override
  ServiceState stateOf(ServiceId id) {
    final s = _all[id];
    if (s == null) return const ServiceState(ServicePhase.off, text: '没配置');
    if (!_on(s)) {
      final spare = s == _llm && _on(_bailian);
      return ServiceState(ServicePhase.off, text: spare ? '没单独设置，用百炼的' : '没配置');
    }
    final (phase, text) = _phase(s);
    return ServiceState(
      phase,
      text: text,
      tail: switch (id) {
        ServiceId.dingtalk => s.me?.name,
        ServiceId.llm => _last4((_borrowing ? _bailian : s).set['api_key']),
        ServiceId.relay => _last4(s.set['fliggy_key'] ?? s.set['tongcheng_key']),
        _ => _last4(s.set['api_key'] ?? s.set['key']),
      },
      lastOk: s.lastOk,
      usedToday: _usedToday(s),
      limitToday: id == ServiceId.tuniu ? Tuniu.perDay : null,
    );
  }

  (ServicePhase, String) _phase(_Svc s) {
    if (s.testing > 0) return (ServicePhase.testing, '正在测试…');
    if (s == _llm && _ownChat == null) return (ServicePhase.problem, _needBailian.userText);
    final today = _today;
    final bad = {
      for (final b in s.bad.entries)
        // 没让人去控制台的「用完了」，第二天自己就好。
        if (b.value.why.kind != ServiceErr.quota || b.value.why.next != null || b.value.day == today)
          b.key: b.value.why,
    };
    for (final e in bad.values) {
      if (e.next == 'reauth') return (ServicePhase.needAuth, e.userText);
    }
    if (bad.isNotEmpty) {
      final MapEntry(key: name, value: e) = bad.entries.first;
      final part = s == _ding ? DingPart.values.asNameMap()[name] : null;
      return (ServicePhase.problem, part == null ? e.userText : '「${part.label}」${e.userText}');
    }
    final gaps = DingPart.values.where((p) => !_linked(p)).map((p) => p.label).join('、');
    return (
      ServicePhase.ok,
      [
        s.lastOk == null ? '填好了，还没测试过' : '可用',
        if (s == _ding && gaps.isNotEmpty) '$gaps还没连',
        if (s == _relay) ...RelayPlatform.values.map(_relayGap).nonNulls,
      ].join('，'),
    );
  }

  static const _needBailian = ServiceException(
    ServiceId.llm,
    ServiceErr.notConfigured,
    '先填上百炼的 Key',
    code: 'no_key',
    next: 'configure',
  );

  /// 太短的不给，给 4 位就露了大半。
  static String? _last4(String? key) => key == null || key.length < 12 ? null : key.substring(key.length - 4);

  /// 现在填着什么，给界面显示。密钥只有后 4 位：「····9f2c」；
  /// 本身是地址的，看得到是哪台机器：「https://x.com/····9f2c」。
  Map<String, String> configOf(ServiceId id) => {
    for (final e in (_all[id]?.set ?? const <String, String>{}).entries)
      e.key: serviceFields[id]![e.key]! ? _masked(e.value) : e.value,
  };

  static String _masked(String v) {
    final u = Uri.tryParse(v);
    if (u == null || u.host.isEmpty || !u.scheme.startsWith('http')) return '····${_last4(v) ?? ''}';
    final rest = u.hasQuery ? '${u.path}?${u.query}' : u.path;
    return rest.length > 1 ? '${u.origin}/····${_last4(rest) ?? ''}' : u.origin;
  }

  /* ---------------- 填写、授权、断开 ---------------- */

  _Svc _need(ServiceId id) =>
      _all[id] ?? (throw ServiceException(id, ServiceErr.unsupported, '这一项不在这里设置', code: 'not_here'));

  /// 存配置，键见 [serviceFields]。空字符串 = 不改，密钥把 [configOf] 给的样子原样交回来也是；
  /// 要去掉哪一项放进 [clear]。
  /// 填得不对抛 [ServiceException]，什么都不会改，code 是「field:哪一项」。
  Future<void> configure(ServiceId id, Map<String, String> values, {Set<String> clear = const {}}) async {
    final s = _need(id), fields = serviceFields[id]!, shown = configOf(id);
    final given = {
      for (final MapEntry(:key, :value) in values.entries)
        if (value.trim() case final v when v.isNotEmpty && fields.containsKey(key))
          if (!fields[key]! || v != shown[key]) key: checkField(id, key, v),
    };
    // 对话模型换了一家，原来的地址、模型、Key 都不是这一家的，不能接着用。
    final other = s == _llm && given['preset'] != null && given['preset'] != s.set['preset'];
    final next = {if (!other) ...s.set, ...given}..removeWhere((k, _) => clear.contains(k));
    checkWhole(id, next, bailian: _on(_bailian));
    final moved = fields.keys.where((k) => next[k] != s.set[k]).toSet();
    if (moved.isEmpty) return;
    // 只动了这个开关，Key 还是那把：状态和工具表都留着。
    final same = moved.every((k) => k == 'allow_order');
    final tools = s.tools[''];
    if (same && next['allow_order'] == 'true' && tools != null && tools['taxi_create_order'] == null) {
      throw toolMissing(id, '叫车', code: 'field:allow_order');
    }
    await s.putSet(next);
    _renew(s, same: same);
  }

  /// 打开浏览器授权，返回时已经可用。钉钉可能要连着授权几次，用户中途不点了，连上几块算几块。
  /// [redirect] 换一个回跳地址：对方不收 `pisennext://` 时，上一层改用本机网址再来一次。
  Future<void> connect(ServiceId id, {Uri? redirect}) async {
    final s = _need(id), open = _openAuth, back = redirect ?? _redirect;
    if (s != _ding && id != ServiceId.tuniu) {
      throw ServiceException(
        id,
        ServiceErr.unsupported,
        '${serviceName(id)}没有一键授权，要自己填 Key',
        code: 'no_oauth',
      );
    }
    if (open == null) {
      throw ServiceException(id, ServiceErr.unsupported, '这里打不开授权页面，改用填写的办法', code: 'no_browser');
    }
    final oauth = OAuth(id, _net, now: _now);
    final grants = <String, OAuthGrant>{}, uses = <String, String>{};
    if (s == _ding) {
      // 先连最要紧的。建待办要查本人信息，所以通讯录紧跟着待办。
      const order = [
        DingPart.calendar,
        DingPart.todo,
        DingPart.contact,
        DingPart.conference,
        DingPart.minutes,
      ];
      for (final p in order) {
        try {
          var name = await _opens(p, grants);
          if (name == null) {
            name = p.name;
            grants[name] = await oauth.authorize(
              resource: p.oauthUrl,
              redirect: back,
              open: open,
              like: grants.values.firstOrNull,
            );
          }
          uses[p.name] = name;
        } on ServiceException catch (e) {
          if (uses.isEmpty) rethrow;
          _net.log('${id.name} connect × ${p.name} ${e.code}');
          break;
        }
      }
    } else {
      uses[_tuniuGrant] = _tuniuGrant;
      grants[_tuniuGrant] = await oauth.authorize(
        resource: tuniuOAuthUrl,
        redirect: back,
        open: open,
        scope: tuniuScope,
      );
    }
    // 最后一次怎么连的就用哪种：这几块原来粘贴的地址、填的 Key 不要了。
    final drop = s == _ding ? uses.keys.map((p) => '${p}_url') : const ['api_key'];
    if (drop.any(s.set.containsKey)) {
      await s.putSet({...s.set}..removeWhere((k, _) => drop.contains(k)));
    }
    final saved = s.putAuth(grants, uses);
    _renew(s);
    await saved;
    // 拿到令牌不等于能用，敲开门才算连上。
    final (:client, :gate) = s == _ding
        ? _dingtalk.lines[DingPart.calendar]!
        : (client: _tuniu!.client, gate: _tuniu!.gate);
    await gate.query(client.connect, count: false);
    if (s != _ding || !_linked(DingPart.contact)) return;
    try {
      await _dingtalk.whoAmI();
    } on ServiceException {
      // 只是少显示一个名字。
    }
  }

  /// 已有的授权里，哪一份能开这一块的门。一份都不行给 null。
  Future<String?> _opens(DingPart p, Map<String, OAuthGrant> grants) async {
    for (final g in grants.entries) {
      final headers = {'authorization': 'Bearer ${g.value.access}'};
      try {
        await McpClient(_ding.id, _net, p.oauthUrl, allow: const {}, auth: (_) async => headers).connect();
        return g.key;
      } on ServiceException catch (e) {
        if (e.kind != ServiceErr.auth && e.kind != ServiceErr.denied) rethrow;
      }
    }
    return null;
  }

  /// 断开并删掉本机存的一切。授权的令牌顺便让对方作废，作废不了也不耽误。
  Future<void> disconnect(ServiceId id) async {
    final s = _need(id), grants = s.grants.values;
    // 先让旧连接的结果不作数，免得刚删完又被它们写回来。
    s.gen++;
    try {
      await s.wipe();
    } finally {
      _renew(s);
    }
    final oauth = OAuth(id, _net);
    for (final g in grants) {
      unawaited(oauth.revoke(g));
    }
  }

  /// 配置换了：旧的连接扔掉，旧的好坏不算数。[same] = 还是那把 Key。
  void _renew(_Svc s, {bool same = false}) {
    s.gen++;
    s.made.clear();
    if (!same) s.forget();
    _touched(s, config: true);
    if (s != _bailian) return;
    // 对话模型可能借着百炼的 Key；没借的，「用百炼的」这句话也要变。
    _borrowing ? _renew(_llm) : _touched(_llm);
  }

  /* ---------------- 导入导出 ---------------- */

  /// 导入 `pisen-next.provision/1`。文件不对抛 [FormatException]，message 可以直接给用户看；
  /// 一家有错不耽误别家。
  Future<ImportOutcome> importProvision(List<int> bytes) async {
    final p = Provision.parse(bytes);
    final applied = <ServiceId>[], skipped = <ServiceId>[], problems = [...p.problems];
    // 按固定顺序来：对话模型要借百炼的 Key，百炼得在前面。
    for (final id in serviceFields.keys) {
      final values = p.services[id];
      if (values == null) continue;
      // 钉钉五个地址一个一个存，抄错一个不连累别的。
      final parts = id == ServiceId.dingtalk
          ? [
              for (final e in values.entries) {e.key: e.value},
            ]
          : [if (values.isNotEmpty) values];
      if (parts.isEmpty) skipped.add(id);
      for (final v in parts) {
        try {
          await configure(id, v);
          if (!applied.contains(id)) applied.add(id);
        } on ServiceException catch (e) {
          final part = DingPart.values.where((d) => v.containsKey('${d.name}_url')).firstOrNull;
          problems.add('${serviceName(id)}${part == null ? '' : '「${part.label}」'}：${e.userText}');
        }
      }
    }
    return (applied: applied, skipped: skipped, problems: problems, badge: p.badge, places: p.places);
  }

  /// 同一个格式导出，密钥都是空的。
  Map<String, dynamic> exportProvision() => Provision.export({for (final s in _all.values) s.id: s.set});

  /* ---------------- 测试 ---------------- */

  @override
  Stream<TestStep> test(ServiceId id) async* {
    final s = _all[id];
    if (s == null || !_on(s)) {
      yield const TestStep('看填了没有', false, detail: '还没填，先填上再测');
      return;
    }
    final gen = s.gen, failed = <String>{};
    ServiceException? first;
    var done = false;
    s.testing++;
    s.bad.remove(ServiceRecord.tested);
    _touched(s);
    try {
      for (final c in _checks(s)) {
        if (failed.contains(c.after)) continue;
        final sw = Stopwatch()..start();
        TestStep step;
        try {
          step = TestStep(c.name, true, detail: await c.run(), ms: sw.elapsedMilliseconds);
        } on ServiceException catch (e) {
          first ??= e;
          failed.add(c.name);
          step = TestStep(c.name, false, detail: e.userText, ms: sw.elapsedMilliseconds);
        }
        yield step;
      }
      done = true;
    } finally {
      s.testing--;
      if (gen == s.gen) {
        // 全过了，以前的毛病就都不算了；没过又没记下是哪儿的，按第一个没过的说。
        if (first != null && s.bad.isEmpty) s.bad[ServiceRecord.tested] = (why: first, day: _today);
        if (first == null && done) s.bad.clear();
      }
      _touched(s);
    }
  }

  List<Check> _checks(_Svc s) => switch (s.id) {
    ServiceId.bailian => [chatCheck(_bailianChat!), toolCheck(_bailianChat!), hearCheck(stt!)],
    ServiceId.llm => [
      if (_ownChat case final c?) ...[
        chatCheck(c),
        toolCheck(c),
      ] else
        check('对话', () async => throw _needBailian),
    ],
    ServiceId.dingtalk => dingtalkChecks(_dingtalk, _now()),
    ServiceId.amap => [amapCheck(_amap!)],
    ServiceId.didi => didiChecks(_didi!),
    ServiceId.tuniu => [tuniuCheck(_tuniu!)],
    ServiceId.relay => [check('问中转服务在不在', _askRelay)],
    ServiceId.cloud => const [],
  };

  Future<String> _askRelay() async {
    _relay.relay.addAll(await _relayAt('').health());
    final says = RelayPlatform.values.map((p) => _relayGap(p) ?? '${p.label}能查').join('，');
    if (RelayPlatform.values.any((p) => _relayGap(p) == null)) return says;
    throw ServiceException(ServiceId.relay, ServiceErr.unsupported, says, code: 'none_usable');
  }
}

/// 高德算不了路时换滴滴。搜地点不换：两家的坐标不能混着用。
class _AmapFirst implements MapService {
  _AmapFirst(this._amap, this._didi);
  final Amap _amap;
  final Didi _didi;

  static const _swap = {
    ServiceErr.auth,
    ServiceErr.denied,
    ServiceErr.quota,
    ServiceErr.rateLimit,
    ServiceErr.timeout,
    ServiceErr.upstream,
  };

  @override
  Future<RouteInfo> drive(Place from, Place to) async {
    try {
      return await _amap.drive(from, to);
    } on ServiceException catch (e) {
      if (!_swap.contains(e.kind)) rethrow;
      try {
        return await _didi.drive(from, to);
      } on ServiceException {
        // 两家都不行时说高德的，它才是正主。
        throw e;
      }
    }
  }

  @override
  Future<List<Place>> search(String keywords, {String city = '', Place? near}) =>
      _amap.search(keywords, city: city, near: near);

  @override
  Future<Place> here(double lat, double lng) => _amap.here(lat, lng);
}

/// 「连接与授权」每一行写什么、要填哪几项、去哪申请。依据调研 02 §5.1。
///
/// 要填的项和服务包的 [serviceFields] 一一对应，只多一个「朗读的声音」：
/// 它存在偏好里，可用户会到这一行来找它。
library;

import 'package:pn_services/pn_services.dart';

import '../api.dart';

class ServiceInfo {
  const ServiceInfo(
    this.name, {
    required this.gives,
    required this.without,
    this.down = '',
    this.must = false,
    this.oauth = false,
    this.console,
    this.fields = const [],
  });
  final String name;
  final String gives;

  /// 不填会怎样。
  final String without;

  /// 填过、但现在坏着会怎样。和 [without] 不一样：对话模型换了别家，坏了不会自己退回百炼。
  final String down;
  final bool must;
  final bool oauth;
  final String? console;

  /// 固定不变的那部分；value 是默认值。对话模型这一行跟着选的是哪一家变，见 [fieldsOf]。
  final List<CredField> fields;
}

/// 「朗读的声音」这一项的键。服务包不认识它，存进 Prefs.voice。
const String kVoiceField = 'voice';

const Map<ServiceId, ServiceInfo> kServices = {
  ServiceId.bailian: ServiceInfo(
    '语音和对话 · 百炼',
    gives: '听懂你说的话、整理会议纪要、朗读回复、模拟来电。',
    without: '录音只存原声，按住 AI 键会提示先来这里填。',
    down: '恢复之前，录音只存原声，按住 AI 键说话也听不懂。',
    must: true,
    console: 'https://bailian.console.aliyun.com/',
    fields: [
      CredField(
        'api_key',
        'API Key',
        kind: FieldKind.secret,
        hint: '百炼控制台 › API Key 里新建一把，复制 sk- 开头的那一串',
        required: true,
      ),
      CredField('workspace_id', '业务空间 ID', hint: '没分过业务空间就不用填', advanced: true),
    ],
  ),
  ServiceId.llm: ServiceInfo(
    '对话模型换一家',
    gives: '对话和总结改用你自己选的模型。',
    without: '用百炼那把 Key，不影响使用。',
    down: '恢复之前，对话和总结用不了。断开这一项就会改用百炼。',
  ),
  ServiceId.dingtalk: ServiceInfo(
    '钉钉',
    gives: '会前提醒、一键打开会议、回复参加、待办写回钉钉。',
    without: '没有会前提醒，待办只留在 App 里。',
    down: '恢复之前，没有会前提醒，待办只留在 App 里。',
    oauth: true,
    console: 'https://aihub.dingtalk.com/',
    fields: [
      CredField(
        'calendar_url',
        '日历地址',
        kind: FieldKind.secret,
        hint: '授权不了时再用：在钉钉市场点开这个服务，复制它给的地址，要带上问号后面那一段',
        advanced: true,
      ),
      CredField('todo_url', '待办地址', kind: FieldKind.secret, hint: '每个服务的地址都不一样，各贴各的', advanced: true),
      CredField('contact_url', '通讯录地址', kind: FieldKind.secret, hint: '建待办、看入会没有都要用它', advanced: true),
      CredField('conference_url', '会议地址', kind: FieldKind.secret, hint: '看你入会没有', advanced: true),
      CredField('minutes_url', '听记地址', kind: FieldKind.secret, hint: '不填就用我们自己的转写', advanced: true),
    ],
  ),
  ServiceId.amap: ServiceInfo(
    '地图 · 高德',
    gives: '算路上要多久、什么时候该出发。',
    without: '改用滴滴算路；都没有就提前 45 分钟提醒。',
    down: '恢复之前，改用滴滴算路；滴滴也没有就提前 45 分钟提醒。',
    console: 'https://console.amap.com/',
    fields: [
      CredField(
        'key',
        'Key',
        kind: FieldKind.secret,
        hint: '高德控制台 › 应用管理 › 添加 Key，服务平台选「Web 服务」',
        required: true,
      ),
    ],
  ),
  ServiceId.didi: ServiceInfo(
    '打车 · 滴滴',
    gives: '估价；你确认后直接叫车。',
    without: '看不到估价，只提醒出发时间。',
    down: '恢复之前，看不到估价，也叫不了车，只提醒出发时间。',
    console: 'https://mcp.didichuxing.com/',
    fields: [
      CredField('key', 'MCP Key', kind: FieldKind.secret, hint: '用滴滴账号登录控制台就能看到；把整个地址贴进来也行', required: true),
      CredField(
        'allow_order',
        '允许我确认后直接叫车',
        kind: FieldKind.toggle,
        value: 'false',
        hint: '关着时只估价，叫车到滴滴里自己点',
      ),
    ],
  ),
  ServiceId.tuniu: ServiceInfo(
    '机票 · 途牛',
    gives: '比价时多一家报价。',
    without: '比价里没有途牛。',
    down: '恢复之前，比价里没有途牛。',
    oauth: true,
    console: 'https://open.tuniu.com/',
    fields: [CredField('api_key', 'API Key', kind: FieldKind.secret, hint: '授权不了时再填', advanced: true)],
  ),
  ServiceId.relay: ServiceInfo(
    '机票 · 飞猪和同程',
    gives: '比价时多两家报价。要有自己部署的中转服务。',
    without: '比价里没有这两家。三家都没有就不比价。',
    down: '恢复之前，比价里可能少了飞猪和同程的报价。',
    fields: [
      // 地址里有一段猜不到的路径，谁拿到都能用，所以和 Key 一样收着。
      CredField('base_url', '中转服务地址', kind: FieldKind.secret, hint: 'https:// 开头，整段复制', required: true),
      CredField('fliggy_key', '飞猪 Key', kind: FieldKind.secret, hint: 'Key 放在中转服务上的话，这里不用填'),
      CredField('tongcheng_key', '同程 Key', kind: FieldKind.secret, hint: 'Key 放在中转服务上的话，这里不用填'),
    ],
  ),
  ServiceId.cloud: ServiceInfo('PISEN 云端', gives: '换手机时认得你的背夹、名片网页、升级包。', without: '背夹只登记在这部手机上，名片没有网页。'),
};

/// 各家对话模型在哪拿 Key。
const Map<ChatVendor, String> _vendorConsole = {
  ChatVendor.bailian: 'https://bailian.console.aliyun.com/',
  ChatVendor.deepseek: 'https://platform.deepseek.com/api_keys',
  ChatVendor.openai: 'https://platform.openai.com/api-keys',
  ChatVendor.kimi: 'https://platform.moonshot.cn/console/api-keys',
};

const Map<ChatDepth, String> _depths = {
  ChatDepth.off: '不思考，最快',
  ChatDepth.low: '浅一点',
  ChatDepth.medium: '适中',
  ChatDepth.high: '深一点',
  ChatDepth.max: '最深，最慢',
};

ChatVendor? vendorOf(String? preset) => ChatVendor.values.asNameMap()[preset];

/// 去哪拿 Key。对话模型看选的是哪一家，还没选就没有。
Uri? consoleOf(ServiceId id, Map<String, String> set) {
  final u = id == ServiceId.llm ? _vendorConsole[vendorOf(set['preset'])] : kServices[id]!.console;
  return u == null ? null : Uri.parse(u);
}

/// 这一行要填哪几项，现在填着什么。[set] 来自服务包，密钥已经只剩后 4 位。
/// [voices] 为空就不给选声音：没填百炼，或者偏好还没接上。
List<CredField> fieldsOf(
  ServiceId id,
  Map<String, String> set, {
  List<TtsVoice> voices = const [],
  String voice = '',
}) => [
  for (final f in id == ServiceId.llm ? _chatFields(vendorOf(set['preset'])) : kServices[id]!.fields)
    CredField(
      f.key,
      f.label,
      kind: f.kind,
      hint: f.hint,
      value: set[f.key] ?? f.value,
      required: f.required,
      choices: f.choices,
      advanced: f.advanced,
    ),
  if (id == ServiceId.bailian && voices.isNotEmpty)
    CredField(
      kVoiceField,
      '朗读的声音',
      kind: FieldKind.choice,
      hint: '念回复时用谁的声音',
      // 存着的那个官方可能已经下架，界面上的选择框不能停在一个没有的选项上。
      value: voices.any((v) => v.id == voice) ? voice : voices.first.id,
      choices: {for (final v in voices) v.id: v.desc.isEmpty ? v.name : '${v.name}（${v.desc}）'},
      advanced: true,
    ),
];

/// 选了哪一家，决定哪几项必填、默认用什么。[v] 为 null = 还没选。
List<CredField> _chatFields(ChatVendor? v) {
  final own = v == ChatVendor.custom;
  final known = v != null && !own;
  return [
    CredField(
      'preset',
      '用哪一家',
      kind: FieldKind.choice,
      hint: '选「${ChatVendor.custom.label}」可以接任何兼容 OpenAI 写法的服务',
      required: true,
      choices: {for (final v in ChatVendor.values) v.name: v.label},
    ),
    CredField(
      'api_key',
      'API Key',
      kind: FieldKind.secret,
      hint: switch (v) {
        null => '选百炼可以不填，别的要填那一家自己的',
        ChatVendor.bailian => '不填就用「${kServices[ServiceId.bailian]!.name}」那一把',
        ChatVendor.custom => '自己架的服务不要 Key 就不用填',
        _ => '去 ${v.label} 的控制台复制',
      },
      required: known && v != ChatVendor.bailian,
    ),
    CredField(
      'base_url',
      '地址',
      hint: known ? '不填就用 ${v.baseUrl}' : '选「${ChatVendor.custom.label}」才要填，多半以 /v1 结尾',
      required: own,
      advanced: !own,
    ),
    CredField(
      'model',
      '模型名',
      hint: switch (v) {
        null || ChatVendor.custom => '选「${ChatVendor.custom.label}」才要填，照服务商写的填',
        _ when v.fast == v.smart => '不填就用 ${v.fast}',
        _ => '不填就用 ${v.fast}，要细想的用 ${v.smart}',
      },
      required: own,
      advanced: !own,
    ),
    CredField(
      'depth',
      '思考深度',
      kind: FieldKind.choice,
      value: ChatDepth.off.name,
      hint: '只管整理纪要这类要细想的事。越深越慢，也越费钱',
      choices: {for (final d in ChatDepth.values) d.name: _depths[d]!},
      advanced: true,
    ),
  ];
}

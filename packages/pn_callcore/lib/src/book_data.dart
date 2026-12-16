import 'native.dart';

/// 配置簿当下的内容，改不动；要改走 `CallBook.edit()`。长度上限和取值范围都由 C 查，超了抛 `CoreError('too_long:…')` 这种。
final class BookData {
  const BookData({
    required this.settings,
    required this.scenes,
    required this.personas,
    required this.drafts,
    required this.people,
    required this.hotwords,
  });

  BookData.fromJson(Json j)
    : settings = BookSettings.fromJson(j['settings'] as Json? ?? const {}),
      scenes = [for (final e in j.maps('scenes')) BookScene.fromJson(e)],
      personas = [for (final e in j.maps('personas')) BookPersona.fromJson(e)],
      drafts = [for (final e in j.maps('persona_drafts')) BookDraft.fromJson(e)],
      people = [for (final e in j.maps('people')) BookPerson.fromJson(e)],
      hotwords = j.texts('hotwords');

  final BookSettings settings;

  /// 在用的在前，草稿在最后。全新的一份带四条。
  final List<BookScene> scenes;

  /// 自己建的；六个内置的在 `CallBook.builtinPersonas`。
  final List<BookPersona> personas;

  /// 通话后学到、等本人点头的人设改动，7 天不管就没了。
  final List<BookDraft> drafts;
  final List<BookPerson> people;

  /// 给语音识别的热词，最多 200 个。
  final List<String> hotwords;
}

/// 怎么跟对方说话。来电弹不弹屏、几秒后交给 AI 在协议的 `call_cfg` 里，这里没有。
final class BookSettings {
  const BookSettings({
    required this.mode,
    required this.typedWait,
    required this.polish,
    required this.salesMode,
    required this.salesMaxTurns,
    required this.interests,
    required this.persona,
    required this.voice,
    required this.opener,
    required this.learnMyCalls,
    required this.tellAddress,
    required this.ownerCall,
    required this.ownerName,
    required this.secrets,
  });

  BookSettings.fromJson(Json j)
    : mode = j.str('mode'),
      typedWait = Duration(seconds: j.whole('typed_wait_s')),
      polish = j.yes('polish'),
      salesMode = j.str('sales_mode'),
      salesMaxTurns = j.whole('sales_max_turns'),
      interests = j.str('interests'),
      persona = j.str('persona'),
      voice = j.str('voice'),
      opener = j.str('opener'),
      learnMyCalls = j.yes('learn_my_calls'),
      tellAddress = j.yes('tell_address'),
      ownerCall = j.str('owner_call'),
      ownerName = j.str('owner_name'),
      secrets = j.texts('private');

  /// auto AI 自己聊；typed 等本人打字；listen 只听不说
  final String mode;

  /// 打字模式等本人多久，5–60 秒。
  final Duration typedWait;

  /// 打的字先顺成口语再念；关 = 一字不改。
  final bool polish;

  /// probe 先听听卖什么；block 一句谢绝
  final String salesMode;
  final int salesMaxTurns;

  /// 关心的产品，推销电话拿它判断值不值得看。≤120 字
  final String interests;

  /// 没专门设人设的来电都用这个；空 = 按来电的是谁挑内置的。
  final String persona;

  /// 合成音色名；空 = 宿主的默认。
  final String voice;

  /// 第一句，≤40 字；空 = 内置的。
  final String opener;

  /// 从本人说的话里学口头禅和常备指令。
  final bool learnMyCalls;

  /// 常备指令里的地址（[BookScene.address]）能不能告诉对方。开了也要等他报了平台名或单号；默认关。
  final bool tellAddress;

  /// 跟对方提到本人时怎么叫：「林工」；空 = 「他」。
  final String ownerCall;

  /// 本人全名，AI 不说出口。
  final String ownerName;

  /// 别的不许说出口的原文（住址、证件号），最多 8 条。
  final List<String> secrets;
}

/// 常备指令：给某类来电留的话。
final class BookScene {
  const BookScene({
    this.id = '',
    this.name = '',
    this.intent = '',
    this.keywords = const [],
    required this.instruction,
    this.preference = '',
    this.address = '',
    this.sayExample = '',
    this.status = confirmed,
    this.by = '',
    this.callId = '',
    this.learnedAt,
    this.uses = 0,
    this.lastUsed,
  });

  BookScene.fromJson(Json j)
    : id = j.str('id'),
      name = j.str('name'),
      intent = j.str('intent'),
      keywords = j.texts('keywords'),
      instruction = j.str('instruction'),
      preference = j.str('preference'),
      address = j.str('address'),
      sayExample = j.str('say_example'),
      status = j.str('status'),
      by = (j['source'] as Json? ?? const {}).str('by'),
      callId = (j['source'] as Json? ?? const {}).str('call_id'),
      learnedAt = (j['source'] as Json? ?? const {}).at('learned_at'),
      uses = j.whole('uses'),
      lastUsed = j.at('last_used');

  static const confirmed = 'confirmed';
  static const off = 'off';

  /// 通话里学到的，等本人点头。
  static const draft = 'draft';

  /// 空 = 新建。
  final String id;
  final String name;

  /// delivery express sales work friend scam other；空 = 从名字和关键词里猜。
  final String intent;
  final List<String> keywords;

  /// 本人写的原话，≤120 字。里面带住址的话，C 会拆成下面两样。
  final String instruction;

  /// 对谁都能说的部分。
  final String preference;

  /// 住址。[BookSettings.tellAddress] 开着、对方又报了平台名或单号才说。
  final String address;
  final String sayExample;
  final String status;

  /// extract 通话里学的；typed 打字时说的；app 在手机上写的
  final String by;
  final String callId;
  final DateTime? learnedAt;
  final int uses;
  final DateTime? lastUsed;

  /// 改了 [instruction] 就要重新拆哪些能说，旧的 [preference] [address] 不跟着走。
  BookScene copyWith({
    String? name,
    String? intent,
    List<String>? keywords,
    String? instruction,
    String? sayExample,
    String? status,
  }) {
    final same = instruction == null || instruction == this.instruction;
    return BookScene(
      id: id,
      name: name ?? this.name,
      intent: intent ?? this.intent,
      keywords: keywords ?? this.keywords,
      instruction: instruction ?? this.instruction,
      preference: same ? preference : '',
      address: same ? address : '',
      sayExample: sayExample ?? this.sayExample,
      status: status ?? this.status,
      by: by,
      callId: callId,
      learnedAt: learnedAt,
      uses: uses,
      lastUsed: lastUsed,
    );
  }

  Json toJson() => {
    'id': id,
    'name': name,
    'intent': intent,
    'keywords': keywords,
    'instruction': instruction,
    'preference': preference,
    'address': address,
    'say_example': sayExample,
    'source': {'by': by, 'call_id': callId, 'learned_at': epochOf(learnedAt)},
    'status': status,
  };
}

/// 人设：对某个人怎么说话。空的字段从 [base] 指的内置模板补。
final class BookPersona {
  const BookPersona({
    this.id = '',
    this.name = '',
    this.numbers = const [],
    this.notes = const [],
    this.relation = '',
    this.base = '',
    this.callThem = '',
    this.selfName = '',
    this.tone = '',
    this.phrases = const [],
    this.examples = const [],
    this.greeting = '',
    this.voice = '',
    this.mode = '',
    this.ring,
    this.disclose = '',
    this.learned = const [],
    this.updated,
  });

  BookPersona.fromJson(Json j)
    : id = j.str('id'),
      name = j.str('name'),
      numbers = (j['match'] as Json? ?? const {}).texts('numbers'),
      notes = (j['match'] as Json? ?? const {}).texts('notes'),
      relation = j.str('relation'),
      base = j.str('base'),
      callThem = j.str('call_them'),
      selfName = j.str('self_name'),
      tone = j.str('tone'),
      phrases = j.texts('phrases'),
      examples = j.texts('examples'),
      greeting = j.str('greeting'),
      voice = j.str('voice'),
      mode = (j['answer'] as Json? ?? const {}).str('mode'),
      ring = switch ((j['answer'] as Json? ?? const {})['ring_sec']) {
        final num s => Duration(seconds: s.toInt()),
        _ => null,
      },
      disclose = j.str('disclose'),
      learned = [
        for (final e in j.maps('learned'))
          (text: e.str('text'), callId: e.str('call_id'), at: e.at('at'), hits: e.whole('hits')),
      ],
      updated = j.at('updated');

  /// 空 = 新建。
  final String id;

  /// 只给自己看，不念出来。
  final String name;

  /// 按号码认人，最多 4 个。
  final List<String> numbers;

  /// 按手机电话本里的名字认人，最多 4 个。
  final List<String> notes;

  /// friend family work service stranger
  final String relation;

  /// warm friend work brisk neutral calm
  final String base;

  /// 怎么叫对方。
  final String callThem;
  final String selfName;
  final String tone;
  final List<String> phrases;
  final List<String> examples;

  /// 第一句，可以带 `{caller}`。
  final String greeting;
  final String voice;

  /// auto typed listen；空 = 跟默认设置。
  final String mode;

  /// 先响多久再交给 AI；null = 跟默认设置。
  final Duration? ring;

  /// status 可以说他在忙；none 什么都不说
  final String disclose;

  /// 自动学到的口头禅：能删，不能加。
  final List<({String text, String callId, DateTime? at, int hits})> learned;
  final DateTime? updated;

  Json toJson() => {
    'id': id,
    'name': name,
    'match': {'numbers': numbers, 'notes': notes},
    'relation': relation,
    'base': base,
    'call_them': callThem,
    'self_name': selfName,
    'tone': tone,
    'phrases': phrases,
    'examples': examples,
    'greeting': greeting,
    'voice': voice,
    'answer': {'mode': mode, if (ring != null) 'ring_sec': ring!.inSeconds},
    'disclose': disclose,
    'learned': [
      for (final l in learned) {'text': l.text, 'call_id': l.callId, 'at': epochOf(l.at), 'hits': l.hits},
    ],
  };
}

/// 学到的人设改动。`CallBook` 的 `acceptDraft(id)` 采用，`removePersona(id)` 忽略。
final class BookDraft {
  BookDraft.fromJson(Json j)
    : id = j.str('id'),
      kind = j.str('kind'),
      personaId = j.str('persona_id'),
      number = j.str('number'),
      callThem = j.str('call_them'),
      tone = j.str('tone'),
      callId = j.str('call_id'),
      created = j.at('created');

  final String id;

  /// call_them 改称呼；tone 改语气；new 给没见过的号码建一条
  final String kind;
  final String personaId;
  final String number;
  final String callThem;
  final String tone;
  final String callId;
  final DateTime? created;
}

/// 名单里的一个人。号码和名字至少给一个：iPhone 的来电通知对存过的人只给名字。
final class BookPerson {
  const BookPerson({
    this.number = '',
    this.name = '',
    this.note = '',
    this.tier = '',
    this.calls = 0,
    this.deliveries = 0,
    this.scams = 0,
    this.last,
  });

  BookPerson.fromJson(Json j)
    : number = j.str('number'),
      name = j.str('name'),
      note = j.str('note'),
      tier = j.str('tier'),
      calls = (j['seen'] as Json? ?? const {}).whole('calls'),
      deliveries = (j['seen'] as Json? ?? const {}).whole('deliveries'),
      scams = (j['seen'] as Json? ?? const {}).whole('scams'),
      last = (j['seen'] as Json? ?? const {}).at('last');

  static const vip = 'vip';
  static const known = 'known';
  static const service = 'service';
  static const block = 'block';

  final String number;
  final String name;

  /// 只给 AI 认人，不说出口。≤20 字
  final String note;

  /// 本人指定的；空 = 按来往记录猜。
  final String tier;
  final int calls;
  final int deliveries;

  /// 按诈骗收的尾有几次。≥1 又没重新指定过，下次直接拦下。
  final int scams;
  final DateTime? last;

  Json toJson() => {'number': number, 'name': name, 'note': note, 'tier': tier};
}

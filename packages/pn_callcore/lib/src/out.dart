import 'native.dart';

/// 会话要宿主做的事、要上屏的东西。`phase` `by` `reason` `who` 的取值和协议一样，直接 `ECallPhase.parse()`。
sealed class OutEvent {
  const OutEvent();
}

/// 屏上的状态变了（对应协议的 call_put）。
final class OutState extends OutEvent {
  const OutState({
    required this.phase,
    required this.by,
    required this.reason,
    required this.name,
    required this.number,
    required this.label,
    required this.can,
    required this.tier,
    required this.repeat,
    required this.demo,
    required this.mode,
    required this.risk,
    required this.listening,
    required this.started,
    required this.dur,
    required this.handoffIn,
  });
  final String phase;
  final String by;
  final String reason;
  final String name;

  /// 归一过的完整号码。
  final String number;

  /// 「像是快递 · 不急」「又来一通」。
  final String label;

  /// 现在能按什么，位的含义见 docs/02-协议.md 第 10 节。
  final int can;

  /// stranger service known vip block
  final String tier;

  /// 3 分钟内第几次打来。
  final int repeat;

  /// 模拟来电：屏上的「演示」两个字不能关。
  final bool demo;

  /// auto typed listen；不在 AI 阶段为空。
  final String mode;

  /// 判成诈骗嫌疑的原因；没有为空。
  final String risk;

  /// 本人在讲、背夹开着旁听。
  final bool listening;

  /// 接通时间，没接通为 null。
  final DateTime? started;

  /// 结束时给，没接通是 0。
  final Duration? dur;

  /// 还有多久交给 AI；不倒数为 null。
  final Duration? handoffIn;
}

/// 一句话。同一个 [seq] 再来就是更新；[text] 空 = 撤掉那一行。
final class OutLine extends OutEvent {
  const OutLine(this.seq, this.who, this.text, {this.partial = false, this.status = ''});
  final int seq;
  final String who;
  final String text;
  final bool partial;

  /// 本人打的字才有：queued rewriting speaking spoken failed cancelled。
  final String status;
}

/// 打字模式在等本人。[left] = null 是不等了；[options] 可能晚一点才有，同一个 [turn] 再来一次。
final class OutOptions extends OutEvent {
  const OutOptions(this.turn, this.options, this.left);
  final int turn;
  final List<String> options;
  final Duration? left;
}

/// 对方有急事，请本人接。[left] = null 是撤掉。
final class OutAlert extends OutEvent {
  const OutAlert(this.reason, this.left);
  final String reason;
  final Duration? left;
}

/// 一条命令的结果（对应协议的 call_cmd_done）。
final class OutCmdDone extends OutEvent {
  const OutCmdDone(this.cmd, {this.err, this.seq, this.cid});
  final String cmd;
  bool get ok => err == null;

  /// no_call call_ending call_ended busy（上一次反着按的还没办完） too_long queue_full bad_arg not_supported late timeout no_mem，
  /// 或者宿主报上来的原因。
  final String? err;

  /// 打字代说：它是第几行，念到哪了看那一行的 [OutLine.status]。
  final int? seq;
  final String? cid;
}

/// 提示本人的一句话，写好了可以直接显示。[code]：rejected op_failed hangup_failed handoff_failed link_down still_on can_end
/// model_failed tts_failed silent。
final class OutTip extends OutEvent {
  const OutTip(this.code, this.text);
  final String code;
  final String text;
}

/// 合成并念给对方听，念完（或没念成）报 `said(id)`。
final class OutSay extends OutEvent {
  const OutSay(this.id, this.text, {required this.voice, required this.who, required this.kind});
  final int id;
  final String text;

  /// 空 = 宿主的默认音色。
  final String voice;

  /// ai owner（本人打的字）
  final String who;

  /// greeting reply wait hold idle owner bye
  final String kind;
}

/// 别念了（不用再报 `said`）。
final class OutStopSay extends OutEvent {
  const OutStopSay(this.id);
  final int id;
}

/// 问一次模型，回来调 `modelReply(id, text)`，没成调 `modelFailed(id)`。
final class OutAsk extends OutEvent {
  const OutAsk({
    required this.id,
    required this.kind,
    required this.smart,
    required this.messages,
    required this.maxTokens,
    required this.temperature,
    required this.timeout,
    required this.backup,
  });
  final int id;

  /// reply rewrite suggest extract
  final String kind;

  /// 用聪明的那个模型（整理纪要）；别的用快的。
  final bool smart;

  /// role：system user assistant。一律要求模型只回一个 JSON 对象。
  final List<({String role, String text})> messages;
  final int maxTokens;
  final double temperature;
  final Duration timeout;

  /// 上一次没成，有备用模型就换一个。
  final bool backup;
}

final class OutCancelAsk extends OutEvent {
  const OutCancelAsk(this.id);
  final int id;
}

enum PhoneOp { answer, reject, handoff, hangup, takeover, speaker, listen }

/// 对电话做一个动作，做完调 `phoneDone(op, ok: …)`。
final class OutPhone extends OutEvent {
  const OutPhone(this.op, {this.on = true, this.drop = false, this.sms});
  final PhoneOp op;

  /// speaker、listen：开还是关。
  final bool on;

  /// handoff：AI 只说一句就挂。
  final bool drop;

  /// reject：本人选的那句短信。
  final String? sms;
}

/// 通话里抽出来的待办（对应协议的 ctodo）。
final class OutTodo {
  const OutTodo({
    required this.idx,
    required this.kind,
    required this.title,
    required this.detail,
    required this.due,
    required this.who,
    required this.number,
    required this.auto,
  });
  final int idx;

  /// urgent_callback decide callback do inform
  final String kind;
  final String title;
  final String detail;
  final DateTime? due;
  final String who;
  final String number;

  /// 不用本人点头就进待办。
  final bool auto;
}

/// 推销电话值不值得看。
final class OutReport {
  const OutReport({
    required this.product,
    required this.price,
    required this.terms,
    required this.pros,
    required this.cons,
    required this.fit,
    required this.verdict,
    required this.oneLine,
  });
  final String product;
  final String price;
  final String terms;
  final String pros;
  final String cons;

  /// 0–5
  final int fit;

  /// 推荐 可考虑 不需要
  final String verdict;
  final String oneLine;
}

/// 挂断后的要点和待办。先来一份规则拼的（[isFinal] = false），模型整理完再来一份。
final class OutSummary extends OutEvent {
  const OutSummary({
    required this.isFinal,
    required this.name,
    required this.number,
    required this.label,
    required this.outcome,
    required this.lines,
    required this.todos,
    required this.dur,
    required this.intent,
    required this.risk,
    required this.report,
    required this.transcript,
    required this.stats,
    required this.ops,
  });
  final bool isFinal;
  final String name;
  final String number;
  final String label;

  /// 未接通 已拒接 已拦截 没转成 对方挂断 AI 挂断 本人挂断 本人接听 转给本人 已在手机上处理 通话断了
  final String outcome;

  /// 最多三句，每句 ≤40 字。
  final List<String> lines;
  final List<OutTodo> todos;
  final Duration dur;
  final String intent;
  final String risk;
  final OutReport? report;

  /// 没念出去的不在里面。
  final List<({int seq, Duration at, String who, String text})> transcript;

  /// 只有次数，没有通话内容，可以进埋点。
  final Map<String, int> stats;

  /// 要记进配置簿的：交给 `CallBook.record()`。演示的通话是空的。
  final List<Json> ops;
}

/// 可以收了。还想接「挂断后说一句」就先别 dispose。
final class OutOver extends OutEvent {
  const OutOver();
}

/* ---- 从 C 给的 JSON 来 ---- */

Duration? _left(Json j, String k) => j.whole(k) > 0 ? j.ms(k) : null;

OutEvent parseOut(Json j) => switch (j.str('do')) {
  'state' => OutState(
    phase: j.str('phase'),
    by: j.str('by'),
    reason: j.str('reason'),
    name: j.str('name'),
    number: j.str('number'),
    label: j.str('label'),
    can: j.whole('can'),
    tier: j.str('tier'),
    repeat: j.whole('repeat'),
    demo: j.yes('demo'),
    mode: j.str('mode'),
    risk: j.str('risk'),
    listening: j.yes('listening'),
    started: j.at('started'),
    dur: j.containsKey('dur_ms') ? j.ms('dur_ms') : null,
    handoffIn: j.containsKey('handoff_ms') ? j.ms('handoff_ms') : null,
  ),
  'line' => OutLine(
    j.whole('seq'),
    j.str('who'),
    j.str('text'),
    partial: j.yes('partial'),
    status: j.str('st'),
  ),
  'options' => OutOptions(j.whole('turn'), j.texts('options'), _left(j, 'deadline_ms')),
  'alert' => OutAlert(j.str('reason'), _left(j, 'deadline_ms')),
  'cmd_done' => OutCmdDone(
    j.str('cmd'),
    err: j['err'] as String?,
    seq: (j['seq'] as num?)?.toInt(),
    cid: j['cid'] as String?,
  ),
  'tip' => OutTip(j.str('code'), j.str('text')),
  'say' => OutSay(
    j.whole('id'),
    j.str('text'),
    voice: j.str('voice'),
    who: j.str('who'),
    kind: j.str('kind'),
  ),
  'stop_say' => OutStopSay(j.whole('id')),
  'ask' => OutAsk(
    id: j.whole('id'),
    kind: j.str('kind'),
    smart: j.str('tier') == 'smart',
    messages: [for (final m in j.maps('messages')) (role: m.str('role'), text: m.str('text'))],
    maxTokens: j.whole('max_tokens'),
    temperature: (j['temperature'] as num?)?.toDouble() ?? 0,
    timeout: j.ms('timeout_ms'),
    backup: j.yes('backup'),
  ),
  'cancel_ask' => OutCancelAsk(j.whole('id')),
  'phone' => OutPhone(
    PhoneOp.values.byName(j.str('op')),
    on: j['on'] != false,
    drop: j.yes('drop'),
    sms: j['sms'] as String?,
  ),
  'summary' => _summary(j),
  'done' => const OutOver(),
  final String other => throw StateError('不认识的输出 $other'),
};

OutSummary _summary(Json j) {
  final r = j['report'] as Json?;
  return OutSummary(
    isFinal: j.yes('final'),
    name: j.str('name'),
    number: j.str('number'),
    label: j.str('label'),
    outcome: j.str('outcome'),
    lines: j.texts('lines'),
    todos: [
      for (final t in j.maps('todos'))
        OutTodo(
          idx: t.whole('idx'),
          kind: t.str('kind'),
          title: t.str('title'),
          detail: t.str('detail'),
          due: t.at('due'),
          who: t.str('who'),
          number: t.str('number'),
          auto: t.yes('auto'),
        ),
    ],
    dur: j.ms('dur_ms'),
    intent: j.str('intent'),
    risk: j.str('risk'),
    report: r == null
        ? null
        : OutReport(
            product: r.str('product'),
            price: r.str('price'),
            terms: r.str('terms'),
            pros: r.str('pros'),
            cons: r.str('cons'),
            fit: r.whole('fit'),
            verdict: r.str('verdict'),
            oneLine: r.str('one_line'),
          ),
    transcript: [
      for (final l in j.maps('transcript'))
        (seq: l.whole('seq'), at: l.ms('at_ms'), who: l.str('who'), text: l.str('text')),
    ],
    stats: {for (final e in (j['stats'] as Json? ?? const {}).entries) e.key: (e.value as num? ?? 0).toInt()},
    ops: j.maps('ops'),
  );
}

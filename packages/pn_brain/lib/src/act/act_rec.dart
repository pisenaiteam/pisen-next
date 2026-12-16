/// 存盘的一件事，以及收进来、报出去之前怎么收拾内容。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../cards/card_rec.dart' show cardIdOk;
import '../ids.dart';

// 各字段最多几个字节，抄自 protocol.json 的 act_do、act_put、btn、action。多出来的背夹会自己截掉（pn_proto_gen.c），
// 这里先截好，手机上记的和背夹上显示的才是同一句话。
const int _titleMax = 96;
const int _textMax = 240;
const int _shortMax = 24;
const int _argMax = 64;
const int _errMax = 48;
const int _stepsMax = 5;
const int _chipsMax = 4;

/// 有结果了。「去手机上点一下」「要再确认一次」也算：这一次到此为止，后面的是新的一次。
bool actOver(EActSt st) => st != EActSt.accepted && st != EActSt.running;

/// 这一边该做的都做完了。
bool actDone(EActSt st) => st == EActSt.handedOff || st == EActSt.submitted || st == EActSt.success;

String? _opt(String? s, int max) {
  final t = s == null ? '' : cut(s, max);
  return t.isEmpty ? null : t;
}

ClipButton? _button(ClipButton? b) {
  final label = _opt(b?.label, _shortMax);
  if (b == null || label == null) return null;
  final d = b.do_;
  return ClipButton(
    label: label,
    run: b.run,
    do_: d == null
        ? null
        : ClipAction(type: d.type, label: _opt(d.label, _shortMax), arg: _opt(d.arg, _argMax)),
    arg: _opt(b.arg, _argMax),
  );
}

/// 截到背夹肯收的长度。
ActPutReq tidyPut(ActPutReq p) {
  final steps = p.steps?.take(_stepsMax).map((s) => cut(s, _shortMax)).toList();
  return ActPutReq(
    actId: p.actId,
    cardId: p.cardId,
    run: p.run,
    st: p.st,
    step: p.step?.clamp(0, steps?.length ?? 255),
    steps: steps == null || steps.isEmpty ? null : steps,
    title: _opt(p.title, _titleMax),
    text: _opt(p.text, _textMax),
    yes: _button(p.yes),
    no: _button(p.no),
    err: _opt(p.err, _errMax),
  );
}

/// 背夹发来的有没有走样。返回 null = 编号、长度不对，不能办：猜错一个编号，取消的就是另一辆车。
PushActDo? tidyDo(PushActDo p) {
  String? some(String? s) => s == null || s.isEmpty ? null : s;
  bool fits(String? s, int max) => s == null || utf8.encode(s).length <= max;
  final card = some(p.cardId), ref = some(p.ref), arg = some(p.arg), chips = p.chips;
  if (card != null && !cardIdOk(card) || ref != null && !cardIdOk(ref) || !fits(arg, _argMax)) return null;
  if (chips != null && (chips.length > _chipsMax || chips.any((c) => !fits(c, _shortMax)))) return null;
  return PushActDo(
    actId: p.actId,
    run: p.run,
    cardId: card,
    ref: ref,
    arg: arg,
    chips: chips,
    confirmed: p.confirmed,
    at: p.at,
  );
}

/// 一件事，和它办到哪了。
final class ActRec {
  ActRec(this.req, {required this.phone, required this.at, ActPutReq? put, this.sent = false})
    : put = put ?? ActPutReq(actId: req.actId, cardId: req.cardId, run: req.run, st: EActSt.accepted);

  final PushActDo req;

  /// 在手机上点的，不是背夹发来的。
  final bool phone;

  /// 最近一次有动静是什么时候，秒，手机的钟：刚来、背夹又问一遍、办的人报了进度。太久以前的不补报。
  int at;

  /// 最后一次进度。
  ActPutReq put;

  /// [put] 背夹确认收到了，或者不用报了。
  bool sent;

  // 下面几样只在这次运行里有用，不存盘。

  /// 同一件事已经在办：不另外办，跟着它报。
  ActRec? lead;

  /// 太久没动静就响。
  Timer? quiet;

  /// 第一次有结果时完成。
  final Completer<void> done = Completer();

  String get id => req.actId;
  bool get over => actOver(put.st);

  /// 写一条这件事的进度，走到第几步照旧。
  ActPutReq say(
    EActSt st, {
    String? title,
    String? text,
    ClipButton? yes,
    ClipButton? no,
    String? err,
    int? step,
    List<String>? steps,
  }) => ActPutReq(
    actId: id,
    cardId: req.cardId,
    run: req.run,
    st: st,
    // 换了一套步骤又没说第几步，就从头算。
    step: step ?? (steps == null ? put.step : null),
    steps: steps ?? put.steps,
    title: title,
    text: text,
    yes: yes,
    no: no,
    err: err,
  );

  Map<String, dynamic> toJson() => {
    'req': req.toJson(),
    'phone': phone,
    'at': at,
    'put': put.toJson(),
    'sent': sent,
  };

  /// 读坏了的返回 null，别的照常。
  static ActRec? tryParse(Object? v) {
    try {
      final j = v! as Map<String, dynamic>;
      final req = PushActDo.fromJson(j['req'] as Map<String, dynamic>);
      final put = ActPutReq.fromJson(j['put'] as Map<String, dynamic>);
      if (!cardIdOk(req.actId) || put.actId != req.actId) return null;
      return ActRec(req, phone: j['phone'] as bool, at: j['at'] as int, put: put, sent: j['sent'] as bool);
    } on Object {
      return null;
    }
  }
}

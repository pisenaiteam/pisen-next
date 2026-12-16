/// 存盘的一张推送卡，以及发给背夹之前怎么收拾内容。
library;

import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../ids.dart';

// 各字段最多几个字节，抄自 protocol.json 的 card、chip、tl。多出来的背夹会自己截掉（pn_proto_gen.c），
// 这里先截好，手机上记的和背夹上显示的才是同一句话。
const int _headMax = 96;
const int _sayMax = 160;
const int _srcMax = 48;
const int _btnMax = 24;
const int _doneMax = 48;
const int _offMax = 120;
const int _chipLabelMax = 48;
const int _tlMax = 3;

/// 背夹不收比这早的时间（pn_types.h 的 PN_EPOCH_MIN，2025-01-01）和 400 天以后的（pn_card.c 的 FAR_S）。
const int kTimeMin = 1735689600;
const int _farS = 400 * 86400;

/// 一张卡上记几条处理过的 card_ack。背夹没收到「收到」才会重发，隔不了几条。
const int _acksKept = 8;

/// 编号只许这些字符，和背夹的 pn_id_ok 一致。
final RegExp _idOk = RegExp(r'^[0-9A-Za-z_:-][0-9A-Za-z_:.-]{0,31}$');

bool cardIdOk(String id) => _idOk.hasMatch(id);

/// 当地第几天，用来比「是不是同一天」。
int dayOf(DateTime t) =>
    DateTime.utc(t.year, t.month, t.day).millisecondsSinceEpoch ~/ Duration.millisecondsPerDay;
int dayOfSec(int s) => dayOf(fromSec(s));

/// 把主人给的卡收拾到背夹肯收的样子：截长度、丢掉空的和多出来的。show_at 的 0（马上）由调用方换成真的时刻。
///
/// 编号、先后不对是写卡的模块算错了，截短只会发出一张错卡，所以直接抛错，让它在测试里就露出来。
PushCard tidyCard(PushCard c, int nowS) {
  if (!cardIdOk(c.id)) throw ArgumentError.value(c.id, 'id', '卡的编号要 1–32 个字母、数字或 -_:.');
  final ref = c.ref ?? '';
  if (ref.isNotEmpty && !cardIdOk(ref)) throw ArgumentError.value(ref, 'ref', '编号写法不对');
  bool timeOk(int t) => t >= kTimeMin && t <= nowS + _farS;
  if (c.showAt != 0 && !timeOk(c.showAt)) throw ArgumentError('卡 ${c.id} 的 show_at 不对：${c.showAt}');
  // 0 = 不过期。写得特别远的也是这个意思，背夹不收 400 天以后的时间。
  final expire = c.expireAt > nowS + _farS ? 0 : c.expireAt;
  if (expire != 0 && (expire < kTimeMin || expire <= c.showAt)) {
    throw ArgumentError('卡 ${c.id} 的 expire_at 不对：$expire，show_at=${c.showAt}');
  }
  String? opt(String? s, int max) {
    final t = s == null ? '' : cut(s, max);
    return t.isEmpty ? null : t;
  }

  final pill = opt(c.pill, _headMax);
  final title = opt(c.title, _headMax);
  if (pill == null && title == null) throw ArgumentError('卡 ${c.id} 的 pill 和 title 都是空的，背夹不收');
  final chips = <String, CardChip>{
    for (final h in c.chips ?? const <CardChip>[])
      if (cut(h.key, _btnMax).isNotEmpty) cut(h.key, _btnMax): h,
  };
  final tl = [
    for (final t in c.tl ?? const <Tl>[])
      if (timeOk(t.at)) Tl(at: t.at, label: cut(t.label, _btnMax)),
  ];
  return PushCard(
    id: c.id,
    kind: c.kind,
    pri: c.pri.clamp(0, 255),
    showAt: c.showAt,
    dueAt: c.dueAt != null && timeOk(c.dueAt!) ? c.dueAt : null,
    expireAt: expire,
    loud: c.loud,
    pill: pill ?? title!,
    title: title ?? pill!,
    body: opt(c.body, Lim.bodyMax),
    facts: opt(c.facts, _headMax),
    say: opt(c.say, _sayMax),
    tl: tl.isEmpty ? null : tl.take(_tlMax).toList(),
    src: opt(c.src, _srcMax),
    yes: cut(c.yes, _btnMax),
    no: opt(c.no, _btnMax),
    chips: chips.isEmpty
        ? null
        : [
            for (final e in chips.entries.take(Lim.chipsMax))
              CardChip(key: e.key, label: cut(e.value.label, _chipLabelMax), sel: e.value.sel),
          ],
    yesRun: c.yesRun,
    noRun: c.noRun,
    doneText: opt(c.doneText, _doneMax),
    offText: opt(c.offText, _offMax),
    ref: ref.isEmpty ? null : ref,
    rev: c.rev,
  );
}

/// 内容一样不一样，不看 rev。
bool sameCard(PushCard a, PushCard b) =>
    jsonEncode(a.copyWith(rev: 0).toJson()) == jsonEncode(b.copyWith(rev: 0).toJson());

/// 一张卡的全部底细。背夹、主人、用户三方各自走到哪一步，都只看这里，不另外记。
class CardRec {
  CardRec(this.card);

  /// 主人最近一次给的内容。rev 是现在该在背夹上的第几版。
  PushCard card;

  /// 背夹确认收下的是第几版。null = 没送到过，或者背夹上没有了。
  int? sent;

  /// 第一次送到的时刻，Unix 秒。和 show_at 比，谁晚就算什么时候推的。
  int? sentAt;

  /// 现在这个提醒时刻是从第几版开始的。用户按的可能是改期以前的旧版，靠它分辨他拍的是哪一次。
  int round = 0;

  /// 盖在事实句和正文上的一句话：「正在重新估价…」，或者没改成的原因。
  String? note;

  /// 没改成的原因留到什么时候，Unix 秒。到点换回原来的内容。
  int? noteTill;

  /// 正在改条件。存盘里还是 true = 改到一半 App 被杀了。
  bool editing = false;

  /// 正在改的那颗小标签。背夹点下去时自己先翻了过来，过渡版要跟着翻，不然看着像没点上。
  String? flip;

  /// 拍了什么板：yes、no、expire。「先放着」不算拍板。
  PushCardAck? done;

  /// 用户按过、还没告诉主人的，按先后。
  final List<PushCardAck> untold = [];

  /// 主人要撤，还没告诉背夹。值是原因。
  String? drop;

  /// 处理过的 card_ack。
  final List<String> acks = [];

  // 下面几个只管这一次运行，不存盘。

  /// 背夹说什么都不收的那一版，别反复发。
  int? refused;

  /// 用户正等着看改好的卡，插到最前面发。
  bool urgent = false;

  /// 正在告诉主人。
  bool telling = false;

  /// 一张卡同时只改一个条件，后点的排队。
  Future<void> editTail = Future.value();

  String get id => card.id;

  /// 还等着用户拍板。
  bool get alive => done == null && drop == null;
  bool get dirty => sent != card.rev && refused != card.rev;
  bool expired(int nowS) => card.expireAt != 0 && card.expireAt <= nowS;

  /// 在背夹上弹出来过：送到了，也到了点。没到点就被办掉、收走的不算。
  bool shown(int nowS) => sentAt != null && card.showAt <= (done?.at ?? nowS);

  /// 算哪一天推的。没送到的，最早也是今天。
  int day(int nowS) {
    final at = sentAt ?? nowS;
    return dayOfSec(card.showAt > at ? card.showAt : at);
  }

  /// 换内容。rev 用 Unix 秒和上一版 +1 里大的：手机存盘丢了、重装了也不会比背夹上的旧。
  void renew(PushCard c, int nowS) {
    final next = card.rev + 1;
    final rev = nowS > next ? nowS : next;
    if (c.showAt != card.showAt) round = rev;
    card = c.copyWith(rev: rev);
  }

  void clearNote() {
    note = null;
    noteTill = null;
    flip = null;
    editing = false;
  }

  static String _sig(PushCardAck a) => '${a.key.wire} ${a.rev} ${a.at} ${a.chip ?? ''}';

  bool seen(PushCardAck a) => acks.contains(_sig(a));
  void see(PushCardAck a) {
    acks.add(_sig(a));
    if (acks.length > _acksKept) acks.removeAt(0);
  }

  void unsee(PushCardAck a) => acks.remove(_sig(a));

  /// 真正发出去的样子。主页的气泡只显示事实句，点开的卡只显示正文，所以说明两处都写。
  PushCard get wire {
    final n = note;
    if (n == null) return card;
    if (!editing) {
      return card.copyWith(facts: cut(n, _headMax), body: cut('$n ${card.body ?? ''}', Lim.bodyMax));
    }
    return card.copyWith(
      facts: cut(n, _headMax),
      body: n,
      chips: card.chips == null
          ? null
          : [for (final h in card.chips!) h.key == flip ? h.copyWith(sel: !(h.sel ?? false)) : h],
    );
  }

  Map<String, dynamic> toJson() => {
    'card': card.toJson(),
    if (sent != null) 'sent': sent,
    if (sentAt != null) 'sent_at': sentAt,
    if (round != 0) 'round': round,
    if (note != null) 'note': note,
    if (noteTill != null) 'note_till': noteTill,
    if (editing) 'editing': true,
    if (done != null) 'done': done!.toJson(),
    if (untold.isNotEmpty) 'untold': [for (final a in untold) a.toJson()],
    if (drop != null) 'drop': drop,
    if (acks.isNotEmpty) 'acks': acks,
  };

  /// 存盘里读出来的。缺了要紧的字段返回 null，丢掉这一张，别连累其余的。
  static CardRec? tryParse(Object? v) {
    if (v is! Map<String, dynamic> || v['card'] is! Map<String, dynamic>) return null;
    final card = PushCard.fromJson(v['card'] as Map<String, dynamic>);
    if (!cardIdOk(card.id) || card.rev <= 0) return null;
    int? n(String k) => v[k] is int ? v[k] as int : null;
    String? s(String k) => v[k] is String ? v[k] as String : null;
    final r = CardRec(card)
      ..sent = n('sent')
      ..sentAt = n('sent_at')
      ..round = n('round') ?? 0
      ..note = s('note')
      ..noteTill = n('note_till')
      ..editing = v['editing'] == true
      ..drop = s('drop');
    if (v['done'] case final Map<String, dynamic> d) r.done = PushCardAck.fromJson(d);
    if (v['untold'] case final List<dynamic> l) {
      r.untold.addAll(l.whereType<Map<String, dynamic>>().map(PushCardAck.fromJson));
    }
    if (v['acks'] case final List<dynamic> l) r.acks.addAll(l.whereType<String>());
    return r;
  }
}

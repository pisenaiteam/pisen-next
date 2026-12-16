/// 把一句话的进展和结果告诉背夹：边说边出的字、还在想、结果、没撤成。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'entry.dart';
import 'limits.dart';

/// 背夹明确说不收的，再发多少遍也一样。
const _refused = {
  ClipErr.badField,
  ClipErr.badJson,
  ClipErr.badOp,
  ClipErr.tooBig,
  ClipErr.denied,
  ClipErr.notFound,
  ClipErr.notSupported,
};

class Teller {
  Teller(this.k, this.book);
  final Kernel k;
  final TalkBook book;

  /// 同一句话的几条回话按先后送：结果不能被前面迟到的「还在想」盖掉。
  final _sending = <String, Future<void>>{};

  /// 排在这句话前一条回话的后面送，返回没送到的原因。
  Future<BrainError?> _put(Entry e, AiPutReq r) {
    final out = (_sending[e.id] ?? Future.value()).then((_) async {
      try {
        await k.clip.call(r);
        return null;
      } on BrainError catch (err) {
        return err;
      }
    });
    _sending[e.id] = out;
    unawaited(
      out.whenComplete(() {
        if (identical(_sending[e.id], out)) _sending.remove(e.id);
      }),
    );
    return out;
  }

  /// 边说边出的字。送到了才返回，调用的人照它来控制多久发一次。
  Future<void> partial(Entry e, String words) =>
      _put(e, AiPutReq(reqId: e.reqId!, phase: EAiPhase.partial, say: _tail(words, Lim.bodyMax)));

  /// 听清了，正在想。[head] 是等久了才说的那句。
  void thinking(Entry e, [String head = '']) => _meanwhile(e, EAiPhase.thinking, head);

  /// 到了必须说点什么的时候还没办完。[AiPutReq.keep]：先别收，真正的结果一到就换上去。
  void stillDoing(Entry e) => _meanwhile(e, EAiPhase.result, '还在办，好了告诉你', keep: true);

  /// 没送到就算了，后面还有结果。
  void _meanwhile(Entry e, EAiPhase phase, String head, {bool? keep}) {
    if (!k.clip.ready.value) return;
    unawaited(
      _put(e, AiPutReq(reqId: e.reqId!, phase: phase, say: _opt(e.heard), head: _opt(head), keep: keep)),
    );
  }

  /// 把结果送过去。没送到的记在 [Entry.owed]，连上再补。
  /// [first] = 还没送到过：留进「记录」、自动亮名片只算一次，重复送不能再来一遍。
  Future<void> deliver(Entry e, {bool first = false, ClipAction? auto}) async {
    if (!e.fromClip) return;
    final err = await _put(e, _cardOf(e, first: first, auto: auto));
    if (!book.all.contains(e)) return;
    k.trace(TraceName.pttReply, ok: err == null, s: err == null ? e.id : err.code);
    final owed = err != null && !_refused.contains(err.code);
    if (owed == e.owed) return;
    e.owed = owed;
    await book.save();
  }

  /// 背夹上那张可能还开着，换成现在的样子。没连着就算了：它自己也会收。
  Future<void> refresh(Entry e) async {
    if (e.fromClip && k.clip.ready.value) await _put(e, _cardOf(e, first: false));
  }

  AiPutReq _cardOf(Entry e, {required bool first, ClipAction? auto}) => AiPutReq(
    reqId: e.reqId!,
    phase: switch (e.st) {
      TalkSt.needConfirm => EAiPhase.needConfirm,
      TalkSt.failed => EAiPhase.fail,
      _ => EAiPhase.result,
    },
    say: _opt(e.heard),
    kicker: _opt(e.kicker, 48),
    head: _opt(e.head, 96),
    body: _opt(e.body),
    btns: e.buttons.isEmpty ? null : [for (final b in e.buttons.take(Lim.actsMax)) buttonFor(b)],
    link: e.link == null ? null : buttonFor(e.link!),
    keep: e.st == TalkSt.needConfirm ? true : null,
    undo: book.canUndo(e) ? true : null,
    record: first && e.st == TalkSt.done ? e.record : null,
    auto: auto,
    err: e.st == TalkSt.failed ? _opt(e.err, 48) : null,
  );

  /// 没撤成，说清楚去哪改。事情还是原来的样子，所以不动那条对话。
  Future<void> notUndone(String reqId, String why) async {
    try {
      await k.clip.call(
        AiPutReq(reqId: reqId, phase: EAiPhase.fail, head: '没撤成', body: cut(why, Lim.bodyMax), err: 'undo'),
      );
    } on BrainError {
      // 背夹没连着就算了，什么都没变。
    }
  }

  /// 没连手机时说的备注，写回背夹上的那个时间点。没写成的记在 [Entry.markOwed]，连上再补。
  Future<void> mark(Entry e) async {
    try {
      await k.clip.call(
        MarkPutReq(id: e.recId!, ms: e.recMs, kind: EMarkKind.note, text: cut(e.heard, Lim.lineMax)),
      );
    } on BrainError catch (err) {
      // 那场录音在背夹上已经删了，就不用写了。
      if (!_refused.contains(err.code)) return;
    }
    e.markOwed = false;
    await book.save();
  }

  /// 连上了，把欠着的补上。
  Future<void> catchUp(Iterable<Entry> all) async {
    for (final e in [...all]) {
      if (e.markOwed) await mark(e);
      if (!e.owed) continue;
      // 时间可能往回拨过，只看差多远。
      if (k.now().difference(e.doneAt ?? e.at).abs() <= kLateReply) {
        await deliver(e, first: true);
      } else {
        // 人早走开了，这时候弹出来只会吓一跳。对话里看得到。
        e.owed = false;
        await book.save();
      }
    }
  }
}

String? _opt(String s, [int max = Lim.bodyMax]) => s.isEmpty ? null : cut(s, max);

/// 太长的只留后面：边说边出字时，最新说的那几个字才要紧。
String _tail(String text, int maxBytes) {
  if (utf8.encode(text).length <= maxBytes) return text;
  var room = maxBytes - 3;
  final out = <int>[];
  for (final r in text.runes.toList().reversed) {
    room -= utf8.encode(String.fromCharCode(r)).length;
    if (room < 0) break;
    out.add(r);
  }
  return '…${String.fromCharCodes(out.reversed)}';
}

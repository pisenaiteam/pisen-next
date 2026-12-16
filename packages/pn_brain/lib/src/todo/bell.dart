/// 到点提醒。背夹到点自己弹（docs/07 第 16 节的 rm- 卡），手机不重复弹；背夹没绑定，或者超过一天没连上，
/// 才由手机来弹。不管谁弹，「今天」页都放一张卡。
///
/// 手机上的是 App 自己的定时器，App 被系统关掉就不响了：host.dart 还没有「让系统到点弹」的口子。
library;

import 'dart:async';
import 'dart:math';

import '../api.dart';
import '../fmt.dart';
import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'db.dart';
import 'fields.dart';

/// 多久没连上背夹，手机就接过来提醒（交办时定的一天）。过点超过一天的也不再补弹，列表里能看到。
const int _kAloneS = 86400;

/// 连着的时候多久记一次「还连着」。App 被突然关掉时，最多差这么久。
const int _kSeenS = 3600;

/// 定时器最长睡多久：手机的钟被拨过、跨了时区，也能及时发现。
const int _kNapS = 600;

/// 「今天」页上最多放几条待办，别的去列表里看。待样机定。
const int _kCards = 3;

/// 提醒卡、通知的编号，和背夹自己生成的那张一样。
String remindId(String todoId) => 'rm-${todoId.length > 24 ? todoId.substring(0, 24) : todoId}';

String todoRoute(String id) => '/records/todo?id=$id';

final class Bell {
  /// [act]：点了「今天」卡上的哪颗按钮（done、later）。
  Bell(this._k, this._db, {required Future<void> Function(String id, String key) act}) : _act = act;
  final Kernel _k;
  final TodoDb _db;
  final Future<void> Function(String id, String key) _act;

  Timer? _timer;
  bool _ringing = false, _again = false, _stopped = false;

  /// 「今天」页上现在有的：待办编号 → 卡上写的。重启后是空的，都会再放一遍，不然按钮没人接。
  final _shown = <String, String>{};

  void stop({bool clear = false}) {
    _stopped = true;
    _timer?.cancel();
    if (clear) _shown.keys.map(remindId).forEach(_k.today.del);
  }

  /// 主库变了、连上或断开了、回到 App、定时到了：看看有没有到点的。
  void poke() {
    if (_stopped) return;
    _cards();
    _arm();
    if (_ringing) {
      _again = true;
    } else {
      unawaited(_ring());
    }
  }

  Future<void> _ring() async {
    _ringing = true;
    try {
      await _ringDue();
    } on BrainError {
      // 存不下：没记上「提醒过了」就不弹，免得反复弹。定时器过一会儿再来。
    } finally {
      _ringing = false;
      if (_again) {
        _again = false;
        poke();
      }
    }
  }

  void _arm() {
    _timer?.cancel();
    if (_stopped) return;
    final now = toSec(_k.now());
    final next = [
      for (final r in _db.book.rows.values)
        if (r.open)
          if (ringAt(r.t) case final at? when at > now) at,
    ];
    final wait = next.isEmpty ? _kNapS : min(next.reduce(min) - now, _kNapS);
    _timer = Timer(Duration(seconds: max(wait, 1)), poke);
  }

  Future<void> _ringDue() async {
    final now = toSec(_k.now()), b = _db.book, gap = now - b.seen;
    if (_k.clip.ready.value) {
      if (gap.abs() >= _kSeenS) await _db.write((b) => b.copyWith(seen: now));
      return;
    }
    // 上次连着是「将来」：手机的钟往回拨过。从现在重新算一天。
    if (gap < 0) {
      await _db.write((b) => b.copyWith(seen: now));
      return;
    }
    // 他关了待办提醒，是不想被提醒，不是只不想在背夹上看到。
    if (gap <= _kAloneS || _k.clip.settings.value.pushTodo == false) return;
    // 接手以前到点的，背夹当时自己弹过了。
    final from = max(b.seen + _kAloneS, now - _kAloneS);
    final due = [
      for (final r in b.rows.values)
        if (r.open)
          if (ringAt(r.t) case final at? when at <= now && at > from && (r.t.remindedAt ?? 0) < at) r,
    ]..sort(TodoBook.byWhen);
    if (due.isEmpty) return;
    // 先记下「提醒过了」再弹。反过来的话，弹完没记上，重启又弹一遍。
    await _db.write(
      (b) => b.put([
        for (final r in due)
          if (b.rows[r.t.id] case final cur?) cur.withTodo(cur.t.copyWith(remindedAt: now)),
      ]),
    );
    final one = due.length == 1;
    await _k.acts.notify(
      one ? remindId(due.single.t.id) : 'rm-many',
      NoteKind.confirm,
      one ? '待办到点了' : '${due.length} 条待办到点了',
      due.take(_kCards).map((r) => cut(r.t.title, 120)).join('、'),
      route: one ? todoRoute(due.single.t.id) : '/records/todos',
    );
  }

  /// 今天到了点、还没做的，放到「今天」页；做完、推迟、删掉的收走。
  void _cards() {
    final now = _k.now(), s = toSec(now), day = toSec(DateTime(now.year, now.month, now.day));
    final due = [
      for (final r in _db.book.rows.values)
        if (r.open)
          if (ringAt(r.t) case final at? when at >= day && at <= s) r,
    ]..sort((a, b) => ringAt(b.t)!.compareTo(ringAt(a.t)!));
    final want = {for (final r in due.take(_kCards)) r.t.id: r.t};
    for (final id in [..._shown.keys]) {
      if (want.containsKey(id)) continue;
      _shown.remove(id);
      _k.today.del(remindId(id));
    }
    want.forEach((id, t) {
      final at = fromSec(ringAt(t)!), note = cut(t.note ?? '', 120), face = '$at ${t.title} $note';
      if (_shown[id] == face) return;
      _shown[id] = face;
      _k.today.put(
        TodayCard(
          id: remindId(id),
          kind: TodayKind.todo,
          kicker: '待办 · 到点了',
          title: cut(t.title, 120),
          lines: [if (note.isNotEmpty) note else '定在 ${fmtClock(at)}'],
          level: Level.warn,
          at: at,
          actions: const [TodayAction('done', '做完了', primary: true), TodayAction('later', '一小时后再说')],
          route: todoRoute(id),
        ),
        onAction: (key) => _act(id, key),
      );
    });
  }
}

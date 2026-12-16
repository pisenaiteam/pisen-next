/// 演示大脑的测试工具：固定的「现在」、快进着等结果、收集界面上看得到的每一句话。
library;

import 'dart:async';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/demo.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:test/test.dart';

/// 周四下午，和原型（data.js）同一个时刻。
final DateTime kNow = DateTime(2026, 11, 26, 14, 5);

Duration ms(int v) => Duration(milliseconds: v);
Duration sec(int v) => Duration(seconds: v);

typedef Body = void Function(DemoBrain b, FakeAsync t);

/// 一个测试：时间跟着 [FakeAsync] 走，结束时退出演示，并且不许留下定时器。
void demo(String name, Body body, {DemoScene scene = DemoScene.normal, DateTime? at}) {
  test(name, () {
    fakeAsync((t) {
      final b = DemoBrain(scene: scene, now: () => (at ?? kNow).add(t.elapsed));
      body(b, t);
      unawaited(b.close());
      t.flushMicrotasks();
      expect(t.pendingTimers, isEmpty, reason: 'close() 后还留着定时器');
    });
  });
}

extension Wait on FakeAsync {
  /// 快进到 [f] 有结果。没办成就把那个错误抛出来。
  T get<T>(Future<T> f, {Duration max = const Duration(minutes: 2)}) {
    T? out;
    Object? err;
    var done = false;
    f.then(
      (v) {
        out = v;
        done = true;
      },
      onError: (Object e) {
        err = e;
        done = true;
      },
    );
    flushMicrotasks();
    for (final end = elapsed + max; !done && elapsed < end;) {
      elapse(ms(50));
    }
    if (!done) fail('等了 $max 还没办完');
    if (err != null) throw err!;
    return out as T;
  }

  /// 快进到 [f] 被拒绝，返回那句给用户看的话。
  BrainError refused(Future<Object?> f) {
    try {
      get(f);
    } on BrainError catch (e) {
      expect(e.text, isNotEmpty);
      return e;
    }
    fail('本来该被拒绝，却办成了');
  }
}

/// 把 [live] 从现在起的每次变化记下来。
List<T> watch<T>(Live<T> live) {
  final out = <T>[];
  live.changes.listen(out.add);
  return out;
}

/// 把一条流程的每一步记下来，[done] 看它结束了没有。
final class Steps<T> {
  Steps(Stream<T> s) {
    _sub = s.listen(got.add, onDone: () => done = true);
  }
  final got = <T>[];
  bool done = false;
  late final StreamSubscription<T> _sub;

  /// 不等了。
  void giveUp() => unawaited(_sub.cancel());
}

/// 界面上看得到的每一句话。键是在哪一块，出错时好找。
Map<String, String> allText(DemoBrain b) {
  final out = <String, String>{};
  void put(String where, Iterable<String?> texts) {
    var i = 0;
    for (final t in texts) {
      if (t != null && t.isNotEmpty) out['$where#${i++}'] = t;
    }
  }

  final clip = b.clip.view.value;
  put('clip', [clip.title, clip.hint, clip.account.text, clip.pairing.text, clip.notify.text, clip.deviceId]);
  for (final c in b.today.cards.value) {
    put('card ${c.id}', [c.kicker, c.title, ...c.lines, for (final a in c.actions) a.label]);
  }
  for (final k in b.today.tracks.value) {
    put('track ${k.id}', [k.title, k.hint, k.act?.label]);
  }
  for (final e in b.agenda.events.value) {
    put('event ${e.id}', [e.raw.title, e.raw.place, e.raw.organizer, e.hint]);
  }
  for (final s in b.agenda.sources.value) {
    put('source ${s.source}', [s.name, s.text]);
  }
  for (final t in [...b.todos.items.value, ...b.todos.deleted.value]) {
    put('todo ${t.todo.id}', [t.todo.title, t.todo.note, t.from, t.remoteText]);
  }
  for (final r in b.records.rows.value) {
    final d = b.records.detail(r.id).value!;
    put('rec ${r.id}', [
      r.title,
      r.status,
      r.line,
      ...d.lines,
      for (final t in d.todos) ...[t.title, t.who],
      for (final t in d.text) t.text,
      ...d.speakers.values,
      d.body,
      ...d.facts,
      d.engine,
    ]);
  }
  for (final t in b.talk.entries.value) {
    put('talk ${t.id}', [t.heard, t.kicker, t.head, t.body, for (final x in t.buttons) x.label]);
  }
  for (final a in b.calls.abilities.value) {
    put('ability ${a.key}', [a.name, a.text]);
  }
  for (final p in b.calls.personas) {
    put('persona ${p.id}', [p.name, p.desc]);
  }
  for (final s in b.calls.scripts) {
    put('script ${s.id}', [s.title, s.desc]);
  }
  put('call cfg', b.calls.config.value.sms ?? const []);
  final set = b.calls.setup.value;
  put('call setup', [
    set.owner,
    set.opening,
    for (final r in set.rules) ...[r.when, r.say],
    for (final c in set.contacts) ...[c.match, c.name, c.note],
  ]);
  final call = b.calls.live.value;
  if (call != null) {
    put('call', [
      call.name,
      call.number,
      call.label,
      call.alert,
      ...call.options,
      for (final l in call.lines) l.text,
    ]);
  }
  put('relay', [b.calls.relay.value.text]);
  final my = b.badge.mine.value;
  put('badge', [my.name, my.org, my.title, my.phone, my.email, my.note, my.webText]);
  for (final p in b.badge.peers.value) {
    put('peer ${p.id}', [p.name, p.org, p.title, p.phone, p.email, p.note, p.eventTitle]);
  }
  for (final s in b.connect.services.value) {
    put('service ${s.id.name}', [
      s.name,
      s.gives,
      s.without,
      s.state.text,
      s.state.tail,
      for (final f in s.fields) ...[f.label, f.hint, f.value, ...f.choices.values],
    ]);
  }
  final who = b.account.view.value;
  put('account', [
    who.who,
    who.text,
    for (final d in who.devices) ...[d.id, d.phone, d.text],
  ]);
  put('ota', [b.ota.view.value.text, b.ota.view.value.notes]);
  final d = b.diag.view.value;
  put('diag', [
    d.verdict,
    for (final r in d.rows) ...[r.title, r.group, r.why],
  ]);
  for (final c in b.diag.chains.value) {
    put('chain ${c.id}', [c.title, c.text, for (final s in c.steps) s.name]);
  }
  put('banner', [b.banner.value?.title, b.banner.value?.text]);
  return out;
}

/// 换词表（调研 01 第 0.4 节）和 docs/08 第 12 节里不许出现的说法。
const List<String> kBanned = ['小光', '工牌', '约车', 'AI 代接', '首屏', '首页', '圆键', '长条键', '飞书'];

/// 没有一句犯忌，也没有一个打得通的号码。
void expectClean(DemoBrain b, {String why = ''}) {
  // 前后不挨着别的字符的 11 位手机号、带区号的座机、400 电话。
  final phone = RegExp(r'(?<![\d\w])(1[3-9]\d{9}|0\d{2,3}-?\d{7,8}|400-?\d{3}-?\d{4})(?!\d)');
  allText(b).forEach((where, t) {
    for (final w in kBanned) {
      expect(t, isNot(contains(w)), reason: '$why $where');
    }
    expect(phone.hasMatch(t), isFalse, reason: '$why $where：$t');
  });
}

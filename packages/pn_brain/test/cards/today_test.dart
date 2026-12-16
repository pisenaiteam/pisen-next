import 'dart:async';
import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/cards/cards.dart';
import 'package:pn_brain/src/cards/today.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

final DateTime _t0 = DateTime(2026, 11, 26, 14);

TodayCard _card(
  String id, {
  TodayKind kind = TodayKind.ride,
  int min = 0,
  String title = '快车 · 约 ¥38',
  List<String> lines = const ['去虹桥站'],
  Level level = Level.plain,
  List<TodayAction> actions = const [],
}) => TodayCard(
  id: id,
  kind: kind,
  kicker: '打车 · 滴滴',
  title: title,
  lines: lines,
  level: level,
  at: _t0.add(Duration(minutes: min)),
  actions: actions,
  route: '/records',
);

const List<TodayAction> _ok = [TodayAction('order', '确认叫车', primary: true), TodayAction('no', '先不叫')];
const List<TodayAction> _minor = [TodayAction('again', '再打开一次')];

Future<void> _nop(String _) async {}

(FakeWorld, TodayBoard) _open(FakeAsync t, {FakeWorld? old, bool locked = false}) {
  final w = FakeWorld(at: old?.now() ?? _t0, real: {'cards', 'today'});
  if (old != null) w.store.files.addAll(old.store.files);
  w.store.locked = locked;
  final m = CardsModule(w.k);
  w.k.cards = m;
  w.k.today = m.today;
  m.start();
  t.flushMicrotasks();
  return (w, m.today);
}

List<String> _ids(TodayBoard b) => [for (final c in b.cards.value) c.id];

void _test(String name, void Function(FakeAsync t) body) => test(name, () => fakeAsync(body));

void main() {
  _test('手机重启后还没解锁过、存盘读不出来：新放的先显示着，不写盘；解锁后和早先存的合在一起', (t) {
    final (w, b) = _open(t);
    b
      ..put(_card('mt', title: '评审会'))
      ..put(_card('cr', title: '快车 · 约 ¥38'));
    t.flushMicrotasks();
    final left = utf8.decode(w.store.files['today.json']!);
    final (w2, b2) = _open(t, old: w, locked: true);
    b2.put(_card('cr', title: '司机已接单', min: 1));
    t.elapse(const Duration(minutes: 1));
    expect(_ids(b2), ['cr']);
    expect(utf8.decode(w2.store.files['today.json']!), left);
    w2.store.locked = false;
    t.elapse(const Duration(seconds: 4));
    expect(b2.cards.value.map((c) => c.title), ['司机已接单', '评审会']);
    final (_, b3) = _open(t, old: w2);
    expect(b3.cards.value.map((c) => c.title), ['司机已接单', '评审会']);
  });

  _test('停掉以后再放卡：不写盘，也不定闹钟', (t) {
    final (w, b) = _open(t);
    b.put(_card('cr'));
    t.flushMicrotasks();
    final left = utf8.decode(w.store.files['today.json']!);
    (w.k.cards as CardsModule).stop();
    b.put(_card('cr', title: '晚到的'));
    t.flushMicrotasks();
    expect(t.pendingTimers, isEmpty);
    expect(utf8.decode(w.store.files['today.json']!), left);
  });

  _test('要你处理的在前（有主按钮、出了问题），其余从新到旧', (t) {
    final (_, b) = _open(t);
    b
      ..put(
        _card('mt', kind: TodayKind.meeting, min: 5, actions: _minor),
        onAction: _nop,
      )
      ..put(_card('cr', min: -20, actions: _ok), onAction: _nop)
      ..put(_card('mn', kind: TodayKind.minutes, min: -60))
      ..put(_card('nt', kind: TodayKind.notice, min: -10, level: Level.warn));
    expect(_ids(b), ['nt', 'cr', 'mt', 'mn']);
    b.put(
      _card('cr', title: '司机已接单', min: 1, actions: _minor),
      onAction: _nop,
    );
    expect(_ids(b), ['nt', 'mt', 'cr', 'mn']);
    b.del('nt');
    expect(_ids(b), ['mt', 'cr', 'mn']);
  });

  _test('内容没变不通知界面，变了才通知', (t) {
    final (_, b) = _open(t);
    final seen = <int>[];
    b.cards.changes.listen((l) => seen.add(l.length));
    b
      ..put(_card('a'))
      ..put(_card('a'));
    t.flushMicrotasks();
    expect(seen, [1]);
    b.put(_card('a', title: '换了'));
    t.flushMicrotasks();
    expect(seen, [1, 1]);
  });

  _test('过了 0 点自己收起，今天的留着', (t) {
    final (_, b) = _open(t);
    b
      ..put(_card('a', actions: _ok), onAction: _nop)
      ..put(_card('b', min: 60 * 10 + 5));
    t.elapse(const Duration(hours: 9, minutes: 59));
    expect(_ids(b), ['a', 'b']);
    t.elapse(const Duration(minutes: 1));
    expect(_ids(b), ['b']);
    t.elapse(const Duration(days: 1));
    expect(_ids(b), isEmpty);
  });

  _test('手机睡过了 0 点：回到前台时补着收', (t) {
    final (w, b) = _open(t);
    b.put(_card('a'));
    w.skew = const Duration(days: 1);
    w.host.frontC.add(true);
    t.flushMicrotasks();
    expect(_ids(b), isEmpty);
  });

  _test('时间往回跳：卡不丢', (t) {
    final (w, b) = _open(t);
    b.put(_card('a'));
    w.skew = const Duration(days: -2);
    b.put(_card('b', min: 1));
    w.host.frontC.add(true);
    t.flushMicrotasks();
    expect(_ids(b), ['b', 'a']);
  });

  _test('重启后还在；按钮等主人重新放一次才回来，不留点了没反应的按钮', (t) {
    final (w, b) = _open(t);
    b.put(
      _card('a', actions: _ok, level: Level.busy),
      onAction: _nop,
    );
    t.flushMicrotasks();
    final (_, b2) = _open(t, old: w);
    final c = b2.cards.value.single;
    expect(
      (c.title, c.kicker, c.lines.single, c.level, c.route),
      ('快车 · 约 ¥38', '打车 · 滴滴', '去虹桥站', Level.busy, '/records'),
    );
    expect(c.at, _t0);
    expect(c.actions, isEmpty);
    b2.put(
      _card('a', actions: _ok, level: Level.busy),
      onAction: _nop,
    );
    expect(b2.cards.value.single.actions.map((a) => a.label), ['确认叫车', '先不叫']);
  });

  _test('昨天存的，今天打开就不显示了', (t) {
    final (w, b) = _open(t);
    b
      ..put(_card('a'))
      ..put(_card('b', min: 60 * 24));
    t.flushMicrotasks();
    w.skew = const Duration(days: 1);
    final (_, b2) = _open(t, old: w);
    expect(_ids(b2), ['b']);
  });

  _test('别的模块起得早，读盘前就放了卡：以新的为准，也不冲掉别人早先存的', (t) {
    final (w, b) = _open(t);
    b
      ..put(_card('a', title: '早先的'))
      ..put(_card('b', min: 1, title: '早先的'));
    t.flushMicrotasks();
    final w2 = FakeWorld(at: w.now(), real: {'cards', 'today'});
    w2.store.files.addAll(w.store.files);
    final m = CardsModule(w2.k);
    w2.k.cards = m;
    w2.k.today = m.today;
    m.today.put(_card('b', min: 1, title: '新的'));
    t.flushMicrotasks();
    m.start();
    t.flushMicrotasks();
    expect(m.today.cards.value.map((c) => (c.id, c.title)), [('b', '新的'), ('a', '早先的')]);
    final (_, b3) = _open(t, old: w2);
    expect(b3.cards.value.map((c) => (c.id, c.title)), [('b', '新的'), ('a', '早先的')]);

    // 读盘前就撤掉的，读出来也不要，盘上也没了。
    final w5 = FakeWorld(at: w.now(), real: {'cards', 'today'});
    w5.store.files.addAll(w.store.files);
    final m5 = CardsModule(w5.k);
    m5.today.del('a');
    m5.start();
    t.flushMicrotasks();
    expect(_ids(m5.today), ['b']);
    final (_, b6) = _open(t, old: w5);
    expect(_ids(b6), ['b']);

    // 正在读盘时清空：读到的不要。
    final w4 = FakeWorld(at: w.now(), real: {'cards', 'today'});
    w4.store.files.addAll(w.store.files);
    final m4 = CardsModule(w4.k)
      ..start()
      ..wipe();
    t.flushMicrotasks();
    expect(m4.today.cards.value, isEmpty);
  });

  _test('早先划掉的，重开后主人抢在读盘前又放进来：原样的不显示，内容变了的显示', (t) {
    final (w, b) = _open(t);
    b
      ..put(_card('a'))
      ..put(_card('b', min: 1))
      ..dismiss('a')
      ..dismiss('b');
    t.flushMicrotasks();
    final w2 = FakeWorld(at: w.now(), real: {'cards', 'today'});
    w2.store.files.addAll(w.store.files);
    final m = CardsModule(w2.k);
    m.today
      ..put(_card('a'))
      ..put(_card('b', min: 1, title: '司机到了'));
    m.start();
    t.flushMicrotasks();
    expect(_ids(m.today), ['b']);
  });

  _test('没说谁来办的卡，按钮不显示；删掉的重启也不回来', (t) {
    final (w, b) = _open(t);
    b
      ..put(_card('a', actions: _ok))
      ..put(_card('b', actions: _ok), onAction: _nop);
    expect(b.cards.value.map((c) => (c.id, c.actions.length)), [('b', 2), ('a', 0)]);
    t.flushMicrotasks();
    b.del('a');
    t.flushMicrotasks();
    final (_, b2) = _open(t, old: w);
    expect(_ids(b2), ['b']);
  });

  _test('点按钮：交给主人；连点两下只办一次，办完才能再点', (t) {
    final (_, b) = _open(t);
    final got = <String>[];
    final done = Completer<void>();
    b.put(
      _card('a', actions: _ok),
      onAction: (k) {
        got.add(k);
        return done.future;
      },
    );
    var ends = 0;
    b.run('a', 'order').then((_) => ends++);
    b.run('a', 'order').then((_) => ends++);
    t.flushMicrotasks();
    expect((got.length, ends), (1, 0));
    done.complete();
    t.flushMicrotasks();
    expect(ends, 2);
    b.run('a', 'order');
    b.run('a', 'no');
    t.flushMicrotasks();
    expect(got, ['order', 'order', 'no']);
  });

  _test('点了已经没有的卡、没有的按钮：说清楚；主人出错也给大白话', (t) {
    final (_, b) = _open(t);
    final errs = <BrainError>[];
    void tap(String id, String key) {
      b.run(id, key).then<void>((_) {}, onError: (Object e) => errs.add(e as BrainError));
      t.flushMicrotasks();
    }

    tap('zz', 'order');
    b.put(_card('a', actions: _ok), onAction: (_) async => throw StateError('内部细节'));
    tap('a', '没有这个');
    tap('a', 'order');
    b.put(
      _card('a', actions: _ok),
      onAction: (_) async => throw const BrainError('滴滴没回应，过一会儿再试。', code: 'timeout'),
    );
    tap('a', 'order');
    expect(errs.map((e) => e.text), ['这张卡已经过期了，看看最新的。', '这张卡已经过期了，看看最新的。', '没办成。再试一次。', '滴滴没回应，过一会儿再试。']);
  });

  _test('划掉：原样再送来不显示，重启也记得；内容变了或换了一天才重新出现', (t) {
    final (w, b) = _open(t);
    b
      ..put(_card('a', actions: _ok), onAction: _nop)
      ..dismiss('a');
    expect(_ids(b), isEmpty);
    b.put(_card('a', min: 3, actions: _ok), onAction: _nop);
    expect(_ids(b), isEmpty);
    t.flushMicrotasks();
    final (_, b2) = _open(t, old: w);
    b2.put(_card('a', min: 3, actions: _ok), onAction: _nop);
    expect(_ids(b2), isEmpty);
    b2.put(_card('a', title: '司机到了'));
    expect(_ids(b2), ['a']);
    b2.dismiss('a');
    t.elapse(const Duration(hours: 11));
    b2.put(_card('a', title: '司机到了', min: 60 * 11));
    expect(_ids(b2), ['a']);
  });

  _test('第三方内容太长、行数太多：截短；卡太多：丢最旧的', (t) {
    final (w, b) = _open(t);
    b.put(
      _card('a', title: '标\n题' * 400, lines: [for (var i = 0; i < 40; i++) '第 $i 行\u0007${'长' * 900}', '  ']),
    );
    final c = b.cards.value.single;
    expect(c.title, isNot(contains('\n')));
    expect(utf8.encode(c.title).length, lessThanOrEqualTo(240));
    expect(c.lines, hasLength(12));
    expect(c.lines.map((l) => utf8.encode(l).length), everyElement(lessThanOrEqualTo(600)));
    for (var i = 1; i <= 60; i++) {
      b.put(_card('n$i', min: i));
    }
    expect(b.cards.value, hasLength(50));
    expect(_ids(b), isNot(contains('a')));
    // 丢了就是丢了，盘上也不留：空出位置来也不会冒出旧的。
    b.del('n60');
    expect(b.cards.value, hasLength(49));
    t.flushMicrotasks();
    final j = jsonDecode(utf8.decode(w.store.files['today.json']!)) as Map<String, dynamic>;
    expect(j['cards'], hasLength(49));
  });

  _test('「助理在跟进」直接用 plan 合好的那份', (t) {
    final (w, b) = _open(t);
    final seen = <int>[];
    b.tracks.changes.listen((l) => seen.add(l.length));
    w.k.tracks.value = const [TrackItem(id: 'tk-1', title: '晚饭', hint: '18:20 出发正好')];
    t.flushMicrotasks();
    expect(b.tracks.value.single.title, '晚饭');
    expect(seen, [1]);
  });

  _test('存盘坏了或写不进去：照常显示', (t) {
    final (w, b) = _open(t);
    w.store.broken = true;
    b.put(_card('a'));
    t.flushMicrotasks();
    expect(_ids(b), ['a']);
    w.store.broken = false;
    w.store.files['today.json'] = utf8.encode(
      '{"cards":[7,{"id":1},{"id":"x","kind":"没有","title":"","at":1}],"hidden":3}',
    );
    final (_, b2) = _open(t, old: w);
    expect(_ids(b2), isEmpty);
    b2.put(_card('b'));
    expect(_ids(b2), ['b']);
  });

  _test('清空：页面空了，文件不再写回来，之后照常用', (t) {
    final w = FakeWorld(at: _t0, real: {'cards', 'today'});
    final m = CardsModule(w.k);
    w.k.cards = m;
    w.k.today = m.today;
    m.start();
    t.flushMicrotasks();
    m.today.put(_card('a', actions: _ok), onAction: _nop);
    m.wipe();
    w.store.wipe();
    t.elapse(const Duration(days: 2));
    expect(_ids(m.today), isEmpty);
    expect(w.store.files, isEmpty);
    m.today.put(_card('b', min: 60 * 48));
    expect(_ids(m.today), ['b']);
  });
}

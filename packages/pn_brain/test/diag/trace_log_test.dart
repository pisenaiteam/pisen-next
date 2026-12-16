/// 埋点的环形存盘：留 2000 条、写盘不频繁、断电不丢不重、背夹没对过时的换算。
library;

import 'dart:convert';

import 'package:pn_brain/src/diag/trace_log.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

final now = DateTime(2026, 11, 26, 14);
final nowMs = now.millisecondsSinceEpoch;
TraceEvt app(int i) => TraceEvt(t: nowMs + i, up: 0, n: 'card.make', ok: true, a: i);
TraceEvt fw(String n, int up, {int t = 0}) => TraceEvt(t: t, up: up, n: n, ok: true);

void main() {
  late MemStore store;
  late TraceLog log;
  Future<TraceLog> open() async {
    final l = TraceLog(store, () => now);
    await l.load();
    return l;
  }

  setUp(() async {
    store = MemStore();
    log = await open();
  });

  test('只留最近 2000 条出头，分文件放，旧文件跟着删', () async {
    for (var i = 0; i < 5000; i++) {
      log.add(app(i));
      if (i % 30 == 29) await log.flush();
    }
    await log.flush();
    expect(log.length, inInclusiveRange(kTraceKeep, kTraceKeep + kTraceChunk));
    expect(log.rows.last.e.a, 4999);
    expect(store.files.keys.where((n) => n.startsWith('trace/')), hasLength(9));
    final again = await open();
    expect([for (final r in again.rows) r.e.a], [for (final r in log.rows) r.e.a]);
  });

  test('写满的文件只写一次，之后再怎么加也不动它', () async {
    for (var i = 0; i < kTraceChunk + 5; i++) {
      log.add(app(i));
    }
    await log.flush();
    final first = store.files.keys.first;
    final was = store.files[first];
    store.writes = 0;
    log.add(app(9));
    await log.flush();
    expect(store.writes, 1);
    expect(identical(store.files[first], was), isTrue);
  });

  test('读盘之前打的点（别的模块先启动）不丢，接在后面', () async {
    log.add(app(1));
    await log.flush();
    final l = TraceLog(store, () => now)..add(app(2));
    await l.load();
    expect([for (final r in l.rows) r.e.a], [1, 2]);
    expect(l.unsaved, 1);
  });

  test('坏了一个文件，别的照读', () async {
    for (var i = 0; i < kTraceChunk + 5; i++) {
      log.add(app(i));
    }
    await log.flush();
    final names = store.files.keys.toList()..sort();
    store.files[names.first] = utf8.encode('{坏的');
    final l = await open();
    expect(l.length, 5);
  });

  test('手机满了写不进去：不抛错，能写了再补上', () async {
    log.add(app(1));
    store.broken = true;
    await log.flush();
    expect(store.files, isEmpty);
    store.broken = false;
    await log.flush();
    expect((await open()).length, 1);
  });

  test('换文件那一刻写不进去：写满的那个，以后也要补上', () async {
    for (var i = 0; i < kTraceChunk - 5; i++) {
      log.add(app(i));
    }
    await log.flush();
    store.broken = true;
    for (var i = 0; i < 20; i++) {
      log.add(app(i));
    }
    await log.flush();
    store.broken = false;
    await log.flush();
    expect((await open()).length, kTraceChunk + 15);
  });

  group('收背夹的记录', () {
    test('重复的、重叠的只收一次；重启后从存盘的地方接着认', () async {
      log.addClip(10, [fw('boot.start', 5), fw('boot.cfg', 9)]);
      log.addClip(10, [fw('boot.start', 5), fw('boot.cfg', 9)]);
      log.addClip(11, [fw('boot.cfg', 9), fw('boot.ui', 30)]);
      expect([for (final r in log.rows) r.q], [10, 11, 12]);
      expect(log.cursor, 13);
      await log.flush();
      final l = await open();
      expect(l.cursor, 13);
      l.addClip(12, [fw('boot.ui', 30), fw('boot.ready', 40)]);
      expect([for (final r in l.rows) r.q], [10, 11, 12, 13]);
    });

    test('名字不像样、时间为负的丢掉，序号照走；s 不收', () {
      log.addClip(0, [
        fw('张三的会', 1),
        fw('x' * 40, 2),
        fw('boot.ui', -1),
        TraceEvt(t: 0, up: 3, n: 'boot.ready', s: '13800138000'),
      ]);
      expect(log.rows.single.e.n, 'boot.ready');
      expect(log.rows.single.e.s, isNull);
      expect(log.cursor, 4);
    });

    test('钟跑飞的（1970 年、2099 年）当没对过时', () {
      log.addClip(0, [
        fw('boot.start', 5, t: 1000),
        fw('boot.cfg', 9, t: DateTime(2099).millisecondsSinceEpoch),
      ]);
      expect([for (final r in log.rows) r.e.t], [0, 0]);
    });
  });

  group('没对过时的换算', () {
    test('同一次开机里有一条对过时的，整段都按它算；上一次开机不受影响', () {
      log.addClip(0, [
        fw('boot.start', 100),
        fw('boot.ready', 900),
        fw('boot.start', 50), // 又开了一次机
        fw('boot.ready', 700),
        fw('time.set', 5000, t: nowMs),
      ]);
      expect([for (final e in log.timeline()) e.t], [0, 0, nowMs - 4950, nowMs - 4300, nowMs]);
    });

    test('整次开机都没对过时：按收到那一刻和开机时长估', () {
      log.addClip(0, [
        fw('boot.start', 100),
        fw('boot.ready', 900),
        fw('boot.start', 50),
        fw('boot.ready', 700),
      ]);
      log.anchor(nowMs - 60000, 60000);
      expect([for (final e in log.timeline()) e.t], [0, 0, nowMs - 59950, nowMs - 59300]);
    });

    test('「开机」那条被冲掉了：开机时长往回掉，照样分得出是两次开机', () {
      log.addClip(0, [fw('boot.ready', 500000), fw('boot.cfg', 900), fw('boot.ready', 1000)]);
      log.anchor(nowMs - 2000, 2000);
      expect([for (final e in log.timeline()) e.t], [0, nowMs - 1100, nowMs - 1000]);
    });

    test('估过的，后来有了准的就用准的', () {
      log.addClip(0, [fw('boot.start', 50)]);
      log.anchor(nowMs - 61500, 61500);
      log.addClip(1, [fw('time.set', 62000, t: nowMs + 500)]);
      expect(log.timeline().first.t, nowMs + 500 - 62000 + 50);
    });

    test('估的时间存得住', () async {
      log.addClip(0, [fw('boot.start', 50)]);
      log.anchor(nowMs - 1000, 1000);
      await log.flush();
      expect((await open()).timeline().single.t, nowMs - 950);
    });

    test('手机打的点夹在中间，不影响背夹那一段', () {
      log.addClip(0, [fw('boot.start', 50)]);
      log.add(app(1));
      log.addClip(1, [fw('time.set', 1000, t: nowMs)]);
      final t = log.timeline();
      expect([for (final e in t) e.n], ['boot.start', 'card.make', 'time.set']);
      expect(t.first.t, nowMs - 950);
    });
  });

  test('最近的在前；没有时间的挨着它前面那条', () {
    log.add(app(0));
    log.addClip(0, [fw('boot.start', 50)]);
    log.add(app(1000));
    log.addClip(1, [fw('store.err', 60)]);
    expect([for (final e in log.recent(10)) e.n], ['store.err', 'card.make', 'boot.start', 'card.make']);
    expect(log.recent(2), hasLength(2));
  });

  test('解绑：背夹的清掉，手机自己的留着；下一台从头拿', () async {
    log.add(app(1));
    log.addClip(5, [fw('boot.start', 50)]);
    log.fwSeen = nowMs;
    await log.flush();
    await log.dropClip();
    final l = await open();
    expect([for (final r in l.rows) r.e.n], ['card.make']);
    expect((l.cursor, l.fwSeen), (0, 0));
  });

  test('清空那一刻正写到一半：剩下的不再写，不会删完又冒出来', () async {
    for (var i = 0; i < kTraceChunk * 3; i++) {
      log.add(app(i));
    }
    final writing = log.flush();
    log.clear();
    await store.wipe();
    await writing;
    expect(store.files.length, lessThanOrEqualTo(1));
    expect(log.length, 0);
  });
}

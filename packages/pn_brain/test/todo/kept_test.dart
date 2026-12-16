/// 存盘的那一层：读完才存、锁着时不冲掉原来的、清空以后谁再写都不算。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/todo/kept.dart';
import 'package:pn_brain/src/todo/todo.dart';
import 'package:pn_brain/testing.dart';
import 'package:test/test.dart';

import 'rig.dart';

Kept<List<String>> box(Store s, {bool blank = false}) => Kept(
  s,
  'x.json',
  const [],
  read: (j) => (j['l'] as List).cast<String>(),
  show: (v) => {'l': v},
  blank: blank,
);

void main() {
  test('还没读就来存：先把盘上的读完，原来的不丢', () async {
    final s = MemStore();
    await s.putJson('x.json', {
      'l': ['旧的'],
    });
    final b = box(s);
    expect(await b.write((v) => [...v, '新的']), ['旧的', '新的']);
  });

  test('待办：App 刚打开、存盘还没读完就有人加了一条，原来的都在', () {
    fakeAsync((t) {
      final old = Rig(t)..add('原来的');
      final w = FakeWorld(real: {'todos'});
      w.store.files.addAll(old.w.store.files);
      final m = TodoModule(w.k);
      w.k.todos = m;
      m.start();
      m.add(const TodoDraft('刚加的'));
      t.flushMicrotasks();
      expect({for (final x in m.all) x.title}, {'原来的', '刚加的'});
    });
  });

  test('锁着读不出来：存不了，说清楚怎么办，盘上原来的一个字不动；解锁以后接着用', () async {
    final s = MemStore();
    await s.putJson('x.json', {
      'l': ['旧的'],
    });
    s.locked = true;
    final b = box(s);
    final locked = throwsA(
      isA<BrainError>()
          .having((e) => e.code, 'code', 'locked')
          .having((e) => e.text, 'text', '手机上存的内容暂时读不出来。解锁一次手机，再打开 App。'),
    );
    await expectLater(b.load(), locked);
    await expectLater(b.write((v) => [...v, '新的']), locked);
    expect(b.value, isEmpty);
    expect(s.writes, 1);
    s.locked = false;
    expect(await b.write((v) => [...v, '新的']), ['旧的', '新的']);
  });

  test('盘上那份坏了：从空的开始，叫一声；存过新的、本来就没存过的不叫', () async {
    final s = MemStore();
    var told = 0;
    Kept<List<String>> open() => box(s)..onBroken = () => told++;
    await open().load();
    expect(told, 0);
    await s.putBytes('x.json', Uint8List.fromList([1, 2, 3]));
    final b = open();
    await b.load();
    expect((b.value.length, told), (0, 1));
    await b.write((_) => ['甲']);
    await open().load();
    expect(told, 1);
  });

  test('存不下：报错，内存里也还是原来的', () async {
    final s = MemStore(), b = box(s);
    await b.write((_) => ['甲']);
    s.broken = true;
    await expectLater(b.write((_) => ['乙']), throwsA(isA<BrainError>().having((e) => e.code, 'code', 'io')));
    expect(b.value, ['甲']);
  });

  test('关掉时正写着的那一次：不换上，也不叫人来看', () async {
    final s = MemStore(), b = box(s);
    var told = 0;
    b.onChange = () => told++;
    final w = b.write((_) => ['甲']);
    while (s.writes == 0) {
      await null;
    }
    await b.close();
    await w;
    expect((b.value.length, told), (0, 0));
  });

  test('关掉以后再写不算；刚清空的那份不去读马上要删的旧文件', () async {
    final s = MemStore(), b = box(s);
    await b.write((_) => ['甲']);
    unawaited(b.write((_) => ['乙']));
    await b.close();
    await b.write((_) => ['丙']);
    expect(await s.json('x.json'), {
      'l': ['甲'],
    }, reason: '排着还没轮到的也不算');
    expect(await box(s, blank: true).write((v) => [...v, '丁']), ['丁']);
  });
}

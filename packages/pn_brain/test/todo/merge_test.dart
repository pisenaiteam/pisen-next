/// 合并和重复待办：跑固件那边生成的同一份样本，一条都不能差。
library;

import 'dart:convert';
import 'dart:io';

import 'package:pn_brain/src/todo/merge.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

void main() {
  final fx =
      jsonDecode(File('../../protocol/fixtures/todo_merge.json').readAsStringSync()) as Map<String, dynamic>;
  Todo? todo(Object? j) => j == null ? null : Todo.fromJson(j as Map<String, dynamic>);
  List<Map<String, dynamic>> list(String k) => (fx[k] as List).cast<Map<String, dynamic>>();

  test('样本没有变少，对时的界线和这边一样', () {
    expect(list('cases').length, greaterThanOrEqualTo(78));
    expect(list('repeat').length, greaterThanOrEqualTo(26));
    expect(fx['epoch_min'], kClockMin);
  });

  group('合并', () {
    for (final c in list('cases')) {
      test(c['name'], () {
        final base = todo(c['base']), clip = todo(c['clip']), phone = todo(c['phone']);
        expect(mergeTodo(base: base, clip: clip, phone: phone)?.toJson(), c['expect']);
      });
    }
  });

  group('重复', () {
    for (final c in list('repeat')) {
      test(c['name'], () {
        expect(nextTodo(todo(c['todo'])!, c['now'] as int, c['tz'] as int)?.toJson(), c['next']);
      });
    }
  });

  test('合并过一次再合一次，结果不变', () {
    for (final c in list('cases')) {
      final t = todo(c['expect']);
      if (t == null) continue;
      expect(
        mergeTodo(base: t, clip: t, phone: t)?.toJson(),
        t.toJson(),
        reason: '${c['name']}',
      );
    }
  });

  test('两边都改过的有几处', () {
    const t0 = 1797213600;
    const base = Todo(
      id: 'td-1',
      title: '甲',
      state: ETodoState.open,
      createdAt: t0,
      updatedAt: t0,
      gText: t0,
      gTime: t0,
      gState: t0,
    );
    final clip = base.copyWith(state: ETodoState.done, gState: t0 + 9, gTime: t0 + 8);
    expect(bothChanged(base: base, clip: clip, phone: base), 0);
    expect(
      bothChanged(
        base: base,
        clip: clip,
        phone: base.copyWith(gText: t0 + 5),
      ),
      0,
    );
    expect(
      bothChanged(
        base: base,
        clip: clip,
        phone: base.copyWith(gTime: t0 + 5),
      ),
      1,
    );
    expect(
      bothChanged(
        base: base,
        clip: clip,
        phone: clip.copyWith(gState: t0 + 5),
      ),
      2,
    );
    expect(
      bothChanged(clip: clip, phone: base),
      0,
      reason: '不知道以前的样子时，没改过的一边不算',
    );
    expect(bothChanged(clip: clip), 0);
  });

  test('比内容时不看版本号和最后改动时间，缺字段和写了假值算不一样', () {
    const a = Todo(id: 'td-1', title: '甲', state: ETodoState.open, createdAt: 1, updatedAt: 1);
    expect(sameTodo(a, a.copyWith(rev: 9, updatedAt: 99)), isTrue);
    expect(sameTodo(a, a.copyWith(allDay: false)), isFalse);
    expect(sameTodo(a, a.copyWith(src: const TodoSrc(type: ESrcType.voice))), isFalse);
  });
}

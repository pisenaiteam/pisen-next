/// 和背夹对账：全量、增量、对不上、断线、丢应答、背夹上的七种改动。核对发出去的内容和背夹最后的样子。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:math';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/todo/fields.dart';
import 'package:pn_brain/src/todo/merge.dart';
import 'package:pn_brain/src/todo/todo.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  void go(String name, void Function(FakeAsync t, Rig r) f) =>
      test(name, () => fakeAsync((t) => f(t, Rig(t))));

  String brief(TodoSyncReq q) => [
    q.full ? '整份' : '增量',
    for (final id in q.del ?? const <String>[]) '删$id',
    for (final x in q.items) x.title,
  ].join(' ');

  /// 背夹上的和手机上该有的一模一样，而且手机也这么认为。
  void agree(Rig r) {
    final b = r.api.sync.value;
    expect(b.waiting, 0);
    expect([for (final i in r.api.items.value) i.onClip], everyElement(isTrue));
    final mine = {for (final t in r.m.all.take(Lim.todosMax)) t.id: wireTodo(t)};
    expect(r.clip.have.keys.toSet(), mine.keys.toSet());
    for (final e in mine.entries) {
      expect(
        sameTodo(r.clip.have[e.key]!, e.value),
        isTrue,
        reason: '${r.clip.have[e.key]!.toJson()}\n${e.value.toJson()}',
      );
    }
  }

  Todo touch(Todo t, {ETodoState? state, int? later, int? at, int? doneAt, int? reminded}) => t.copyWith(
    state: state,
    doneAt: doneAt ?? (state == ETodoState.done ? at : null),
    gState: state == null ? null : at,
    snoozeUntil: later,
    gTime: later == null ? null : at,
    remindedAt: reminded,
    updatedAt: at,
  );

  group('手机 → 背夹', () {
    go('新背夹（版本 0）：整份分批发，第一批、最后一批标清楚，同一个版本号', (t, r) {
      for (var i = 0; i < 20; i++) {
        r.add('第 $i 条');
      }
      expect(r.api.sync.value.waiting, 0, reason: '从没连过背夹，没有「还没到背夹」');
      r.up();
      final s = r.syncs;
      expect(
        [for (final q in s) (q.full, q.first, q.more, q.items.length)],
        [(true, true, true, 8), (true, false, true, 8), (true, false, false, 4)],
      );
      expect({for (final q in s) q.rev}, hasLength(1));
      expect(r.w.bus.sent<TodoPullReq>(), isEmpty, reason: '它那里什么都没有，不用读');
      agree(r);
      expect(r.api.sync.value.at, isNotNull);
    });
    go('一条都没有也发一批空的，把背夹清干净', (t, r) {
      r.up();
      expect([for (final q in r.syncs) (q.full, q.first, q.more, q.items.length)], [(true, true, false, 0)]);
    });
    go('改一条只发一条；几处一起改只发一次；再连上没变就不发', (t, r) {
      final a = r.add('甲'), b = r.add('乙');
      r.up();
      r.w.bus.log.clear();
      r.run(() => r.api.edit(a, const TodoDraft('甲二')));
      r.run(() => r.api.setDone(b, true));
      expect(r.api.sync.value.waiting, 2);
      expect(r.item(a).onClip, isFalse);
      t.elapse(const Duration(seconds: 1));
      final q = r.syncs.single;
      expect((q.full, q.first, q.more, q.del), (false, true, false, null));
      expect({for (final x in q.items) x.title}, {'甲二', '乙'});
      agree(r);
      r.w.bus.log.clear();
      r
        ..down()
        ..up();
      expect(r.syncs, isEmpty);
      expect(r.w.bus.sent<TodoPullReq>(), isEmpty);
    });
    go('删掉的发编号；没连着时改的，连上补发', (t, r) {
      final a = r.add('甲');
      r.add('乙');
      r
        ..up()
        ..down();
      r.w.bus.log.clear();
      r.run(() => r.api.remove(a));
      r.add('丙');
      expect(r.api.sync.value.waiting, 2);
      r.up();
      expect(r.syncs.map(brief), ['增量 删$a', '增量 丙'], reason: '先删后加，腾出地方');
      agree(r);
    });
    go('发出去的都截到协议长度，手机上还是全文', (t, r) {
      final id = r.add('会' * 150, note: '注' * 900);
      r.up();
      final x = r.clip.have[id]!;
      expect((utf8.encode(x.title).length, utf8.encode(x.note!).length), (120, 360));
      expect((r.item(id).todo.title.length, r.item(id).todo.note!.length), (150, 900));
      agree(r);
    });
    go('一批不超过一条消息的上限：全是引号的也算得准', (t, r) {
      for (var i = 0; i < 8; i++) {
        r.run(
          () => r.m.add(
            TodoDraft('"' * 120, note: r'\' * 360),
            id: 'td-$i',
            src: TodoSrc(type: ESrcType.call, ref: '${'"' * 47}$i', who: '"' * 48),
          ),
        );
      }
      r.up();
      expect(r.syncs.length, greaterThan(1));
      for (final q in r.syncs) {
        expect(utf8.encode(jsonEncode(q.toJson())).length, lessThan(Lim.ctlMax));
      }
      agree(r);
    });
    go('超过 300 条：没做完的先占位置，再放刚做完的；做完一条，背夹上也跟着换', (t, r) {
      for (var i = 0; i < 310; i++) {
        r.run(() => r.m.add(TodoDraft('第 $i 条'), id: 'td-$i'));
        if (i < 12) r.run(() => r.api.setDone('td-$i', true));
        t.elapse(const Duration(seconds: 1));
      }
      r.up();
      expect(r.clip.have, hasLength(300));
      expect(
        [
          for (final i in [0, 9, 10, 11]) r.clip.have.containsKey('td-$i'),
        ],
        [false, false, true, true],
      );
      expect(r.syncs, hasLength(38));
      expect(r.api.sync.value.waiting, 0);
      r.run(() => r.api.remove('td-100'));
      t.elapse(const Duration(seconds: 1));
      expect(r.clip.have, hasLength(300));
      expect((r.clip.have.containsKey('td-100'), r.clip.have.containsKey('td-9')), (false, true));
    });
  });

  group('断线、丢应答、版本对不上', () {
    go('整份发到一半断了：背夹还是旧的，下次从头发', (t, r) {
      for (var i = 0; i < 20; i++) {
        r.add('第 $i 条');
      }
      var n = 0;
      r.w.bus.on_<TodoSyncReq>((q) {
        if (++n == 2) throw BrainError.noClip;
        return r.clip.sync(q);
      });
      r.up();
      expect(r.clip.have, isEmpty);
      expect(r.api.sync.value.waiting, 20);
      final r2 = r.restart()..up();
      expect((r2.syncs.first.full, r2.syncs.first.first, r2.syncs.length), (true, true, 3));
      agree(r2);
    });
    go('发到了但应答丢了：重连只补发那一条，不整份重来', (t, r) {
      final id = r.add('甲');
      for (var i = 0; i < 10; i++) {
        r.add('第 $i 条');
      }
      r.up();
      r.w.bus.on_<TodoSyncReq>((q) {
        r.clip.sync(q);
        throw BrainError.noClip;
      });
      r.run(() => r.api.edit(id, const TodoDraft('甲二')));
      t.elapse(const Duration(seconds: 1));
      r.down();
      expect(r.item(id).onClip, isFalse, reason: '没等到应答就不说已经到了');
      final r2 = r.restart()..up();
      expect(r2.syncs.map(brief), ['增量 甲二']);
      agree(r2);
    });
    go('背夹一时忙：5 秒后自己再发', (t, r) {
      r.up();
      var busy = true;
      r.w.bus.on_<TodoSyncReq>(
        (q) => busy ? throw const BrainError('背夹正忙', code: ClipErr.busy) : r.clip.sync(q),
      );
      r.add('甲');
      t.elapse(const Duration(seconds: 3));
      expect(r.clip.have, isEmpty);
      busy = false;
      t.elapse(const Duration(seconds: 4));
      agree(r);
    });
    go('一直不行也不猛发', (t, r) {
      r.up();
      r.w.bus.log.clear();
      r.w.bus.on_<TodoSyncReq>((q) => throw const BrainError('背夹正忙', code: ClipErr.busy));
      r.add('甲');
      t.elapse(const Duration(minutes: 10));
      expect(r.syncs.length, inInclusiveRange(8, 14));
    });
    go('背夹退回一条：查出是哪条，别的照发；它标着没到', (t, r) {
      for (var i = 0; i < 12; i++) {
        r.add('第 $i 条');
      }
      final bad = r.add('坏的');
      r.w.bus.on_<TodoSyncReq>(
        (q) => q.items.any((x) => x.title == '坏的')
            ? throw const BrainError('没听懂', code: ClipErr.badField)
            : r.clip.sync(q),
      );
      r.up();
      expect(r.clip.have, hasLength(12));
      expect((r.item(bad).onClip, r.api.sync.value.waiting), (false, 1));
      r.w.bus.log.clear();
      r.add('后来的');
      t.elapse(const Duration(seconds: 1));
      expect(r.clip.have, hasLength(13), reason: '一条坏的不堵别的');
      r.run(() => r.api.edit(bad, const TodoDraft('改好了')));
      t.elapse(const Duration(seconds: 1));
      agree(r);
    });
    go('背夹什么都退：试几条就停，不会没完没了', (t, r) {
      for (var i = 0; i < 100; i++) {
        r.add('第 $i 条');
      }
      r.w.bus.on_<TodoSyncReq>(
        (q) => q.items.isEmpty ? r.clip.sync(q) : throw const BrainError('没听懂', code: ClipErr.badField),
      );
      r.up();
      t.elapse(const Duration(minutes: 5));
      expect(r.syncs.length, lessThan(60));
      expect(r.api.sync.value.waiting, 100);
    });
    go('App 重装了，背夹上还有：先读回来合并，再整份发', (t, r) {
      for (var i = 0; i < 20; i++) {
        final s = sec(r.now) - i;
        final x = Todo(
          id: 'td-$i',
          title: '老的 $i',
          state: ETodoState.open,
          createdAt: s,
          updatedAt: s,
          gText: s,
          gTime: s,
          gState: s,
        );
        r.clip.have[x.id] = x;
      }
      r.clip.rev = 57;
      r.add('新的');
      r.up();
      expect([for (final q in r.w.bus.sent<TodoPullReq>()) (q.cursor, q.limit)], hasLength(3));
      expect(r.titles, hasLength(21));
      expect(r.syncs.first.rev, greaterThan(57));
      expect(r.w.bus.busyBy, isEmpty);
      agree(r);
    });
    go('手机上的存档坏了（docs/06 的 APP-16）：说一声，记一笔，连上后从背夹补回来', (t, r) {
      r
        ..add('甲')
        ..add('乙')
        ..up()
        ..down();
      r.w.store.files['todo.json'] = utf8.encode('{"rows":[{"t"');
      final r2 = r.restart();
      expect(r2.titles, isEmpty);
      final b = r2.w.k.banner.value!;
      expect(
        (b.title, b.text, b.level, b.route),
        ('待办打不开了', '手机上存的那份坏了。绑着背夹的话，连上以后会从背夹上补回来。', Level.warn, '/records/todos'),
      );
      final s = r2.w.trace.steps.single;
      expect((s.step, s.ok, s.s), ('app.part', false, 'todo'));
      r2.up();
      expect(r2.titles.toSet(), {'甲', '乙'});
      agree(r2);
    });
    go('读背夹那份时它一直给同一页：不会转圈', (t, r) {
      r.clip.rev = 9;
      r.w.bus.on_<TodoPullReq>((q) => const TodoPullRsp(items: [], next: 'td-1'));
      r.up();
      expect(r.w.bus.sent<TodoPullReq>().length, lessThan(4));
      agree(r);
    });
    go('背夹恢复过出厂（版本回到 0）：整份重发，手机上的不少', (t, r) {
      r.add('甲');
      r.up();
      r.clip
        ..have = {}
        ..rev = 0;
      r
        ..down()
        ..up();
      expect(r.titles, ['甲']);
      agree(r);
    });
    go('解绑以后换一台：从头来；没绑的时候不说「没到背夹」', (t, r) {
      r.add('甲');
      r
        ..up()
        ..down();
      r.run(r.m.unbound);
      r.add('乙');
      expect((r.api.sync.value.waiting, r.api.sync.value.at), (0, null));
      r.clip
        ..have = {}
        ..rev = 0;
      r.w.bus.log.clear();
      r.up();
      expect(r.syncs.single.full, isTrue);
      agree(r);
    });
  });

  group('背夹 → 手机', () {
    /// 一条都对上了的待办，背夹连着。
    (String, Todo) one(Rig r) {
      final id = r.add('给王敏发合同', due: DateTime(2026, 11, 26, 18));
      r.up();
      r.w.bus.log.clear();
      r.w.trace.steps.clear();
      r.t.elapse(const Duration(minutes: 1));
      return (id, r.clip.have[id]!);
    }

    for (final (what, f, check) in <(String, Todo Function(Todo, int), bool Function(Rig, String))>[
      (
        'done',
        (x, s) => touch(x, state: ETodoState.done, at: s),
        (r, id) => r.item(id).todo.state == ETodoState.done && r.item(id).todo.doneAt == sec(r.now) - 2,
      ),
      ('later', (x, s) => touch(x, later: s + 3600, at: s), (r, id) => r.item(id).todo.snoozeUntil != null),
      (
        'del',
        (x, s) => touch(x, state: ETodoState.deleted, at: s),
        (r, id) => r.api.items.value.isEmpty && r.api.deleted.value.single.todo.id == id,
      ),
      (
        'reminded',
        (x, s) => touch(x, reminded: s, at: s),
        (r, id) => r.item(id).todo.remindedAt != null && r.item(id).todo.state == ETodoState.open,
      ),
      ('edit', (x, s) => x.copyWith(title: '改过的', gText: s), (r, id) => r.item(id).todo.title == '改过的'),
    ]) {
      go('$what：合并、存盘、应答；结果和它手里的一样就不再发', (t, r) {
        final (id, x) = one(r);
        r.clip.edit(f(x, sec(r.now)), what);
        r.flush();
        expect(check(r, id), isTrue);
        expect(r.clip.outbox, isEmpty);
        expect(r.syncs, isEmpty);
        agree(r);
        expect(
          [for (final s in r.w.trace.steps.where((s) => s.step.startsWith('todo.'))) (s.step, s.ok, s.s)],
          [(TraceName.todoRecv, true, id), (TraceName.todoMerge, true, id), (TraceName.todoBack, true, id)],
        );
        expect(check(r.restart(), id), isTrue);
      });
    }
    go('reopen：做完又点开', (t, r) {
      final (id, x) = one(r);
      r.clip.edit(touch(x, state: ETodoState.done, at: sec(r.now)), 'done');
      r.flush();
      final done = r.clip.have[id]!;
      final open = Todo.fromJson({
        ...done.toJson()..remove('done_at'),
        'state': 'open',
        'g_state': sec(r.now),
      });
      r.clip.edit(open, 'reopen');
      r.flush();
      expect((r.item(id).todo.state, r.item(id).todo.doneAt), (ETodoState.open, null));
      agree(r);
    });
    go('add：背夹上新建的进主库，带着来源', (t, r) {
      r.up();
      final s = sec(r.now);
      r.clip.edit(
        Todo(
          id: 'mt-261126-1400-7f3a-0',
          title: '补测试报告',
          state: ETodoState.open,
          createdAt: s,
          updatedAt: s,
          gText: s,
          gTime: s,
          gState: s,
          src: const TodoSrc(type: ESrcType.minutes, ref: 'r261126-1400-7f3a'),
        ),
        'add',
      );
      r.flush();
      final i = r.item('mt-261126-1400-7f3a-0');
      expect((i.todo.title, i.from, i.fromRoute), ('补测试报告', '会议纪要', '/records/minutes?id=r261126-1400-7f3a'));
      agree(r);
    });

    go('同一条推两遍只算一次：中间手机上改过的不会被第二遍冲掉，还会补发给背夹', (t, r) {
      final (id, x) = one(r);
      r.clip.edit(touch(x, state: ETodoState.done, at: sec(r.now)), 'done');
      r.flush(loseAck: true);
      // 背夹以为还没送到，手机这时发过去的它不收。
      r.run(() => r.api.setDone(id, false));
      t.elapse(const Duration(seconds: 1));
      expect(r.clip.have[id]!.state, ETodoState.done);
      final r2 = r.restart()..up();
      r2.flush();
      expect(r2.clip.outbox, isEmpty, reason: '第二遍也要应答，不然它一直发');
      expect(r2.item(id).todo.state, ETodoState.open);
      expect(r2.clip.have[id]!.state, ETodoState.open);
      agree(r2);
    });
    go('同一条推两遍，中间什么都没发过：第二遍不写盘、不再发', (t, r) {
      final (_, x) = one(r);
      r.clip.edit(touch(x, state: ETodoState.done, at: sec(r.now)), 'done');
      r.flush(loseAck: true);
      final writes = r.w.store.writes;
      r.flush();
      expect((r.clip.outbox.length, r.syncs.length, r.w.store.writes), (0, 0, writes));
      expect(r.traces(TraceName.todoMerge), hasLength(1));
      agree(r);
    });
    go('存不下就不应答，背夹会再发；腾出地方以后照样算', (t, r) {
      final (id, x) = one(r);
      final op = r.clip.edit(touch(x, state: ETodoState.done, at: sec(r.now)), 'done');
      r.w.store.broken = true;
      expect(r.run(() => r.w.bus.push(op)), isFalse);
      expect(r.item(id).todo.state, ETodoState.open);
      expect(
        (r.traces(TraceName.todoMerge).single.ok, r.traces(TraceName.todoMerge).single.s),
        (false, 'io'),
      );
      r.w.store.broken = false;
      expect(r.run(() => r.w.bus.push(op)), isTrue);
      expect(r.item(id).todo.state, ETodoState.done);
    });
    go('坏的待办收下丢掉，不堵后面的；也不进埋点', (t, r) {
      r.up();
      final s = sec(r.now);
      for (final x in [
        Todo(id: '../etc', title: '甲', state: ETodoState.open, createdAt: s, updatedAt: s),
        Todo(id: 'td-1', title: '  ', state: ETodoState.open, createdAt: s, updatedAt: s),
      ]) {
        expect(
          r.run(() => r.w.bus.push(PushTodoOp(opId: 'op-${x.id.length}', todo: x, what: 'add'))),
          isTrue,
        );
      }
      expect(r.api.items.value, isEmpty);
      expect([
        for (final e in r.traces(TraceName.todoRecv)) (e.ok, e.layer, e.s),
      ], List.filled(2, (false, ELayer.firmware, ClipErr.badField)));
    });
    go('超长的、时间离谱的，收拾好再进主库，并把收拾过的发回去', (t, r) {
      r.up();
      final s = sec(r.now);
      r.clip.edit(
        Todo(
          id: 'td-1',
          title: '会' * 99,
          due: 99999999999,
          state: ETodoState.open,
          createdAt: s,
          updatedAt: s,
          gText: s,
          gTime: s,
          gState: s,
        ),
        'add',
      );
      r.flush();
      expect((r.item('td-1').todo.title.length, r.item('td-1').todo.due), (40, null));
    });

    go('两边都改了：手机改标题、背夹勾完成，都留着，合好的发回去', (t, r) {
      final (id, x) = one(r);
      r.down();
      r.clip.edit(touch(x, state: ETodoState.done, at: sec(r.now)), 'done');
      r.run(() => r.api.edit(id, TodoDraft('换了标题', due: DateTime(2026, 11, 26, 18))));
      r
        ..up()
        ..flush();
      expect((r.item(id).todo.title, r.item(id).todo.state), ('换了标题', ETodoState.done));
      agree(r);
      expect(r.traces(TraceName.todoMerge).last.a, 0);
      final back = r.traces(TraceName.todoBack).last;
      expect((back.ok, back.s), (true, id));
    });
    go('背夹推迟在先、手机推迟在后：手机的赢；埋点记着有一处两边都改过', (t, r) {
      final (id, x) = one(r);
      r.down();
      r.clip.edit(touch(x, later: sec(r.now) + 600, at: sec(r.now)), 'later');
      t.elapse(const Duration(seconds: 30));
      r.run(() => r.api.later(id, TodoLater.tomorrow));
      r
        ..up()
        ..flush();
      expect(r.item(id).todo.snoozeUntil, sec(DateTime(2026, 11, 27, 9)));
      expect(r.traces(TraceName.todoMerge).last.a, 1);
      agree(r);
    });
    go('手机删了、背夹勾了：删除赢，最近删除里能找回', (t, r) {
      final (id, x) = one(r);
      r.down();
      r.run(() => r.api.remove(id));
      r.clip.edit(touch(x, state: ETodoState.done, at: sec(r.now) + 30), 'done');
      r
        ..up()
        ..flush();
      expect(r.api.items.value, isEmpty);
      expect(r.api.deleted.value.single.todo.id, id);
      expect(r.clip.have, isEmpty);
    });
    go('背夹断线时勾的，用的是旧标题；手机后来改的新标题不会被盖回去', (t, r) {
      final (id, x) = one(r);
      r.down();
      final op = r.clip.edit(touch(x, state: ETodoState.done, at: sec(r.now)), 'done');
      r.run(() => r.api.edit(id, TodoDraft('新标题', due: DateTime(2026, 11, 26, 18))));
      // 手机的先到了背夹，背夹攒的那条才发出来，里面还是旧标题。
      r.clip.outbox.clear();
      r.up();
      r.clip.outbox.add(op);
      r.flush();
      expect((r.item(id).todo.title, r.item(id).todo.state), ('新标题', ETodoState.done));
      agree(r);
    });
    go('送回去没成：记下原因，连上以后补上并改记成功', (t, r) {
      final (id, x) = one(r);
      r.down();
      r.run(() => r.api.edit(id, TodoDraft('换了标题', due: DateTime(2026, 11, 26, 18))));
      r.clip.edit(touch(x, state: ETodoState.done, at: sec(r.now)), 'done');
      r.up();
      r.w.bus.on_<TodoSyncReq>((q) => throw const BrainError('背夹没回话', code: ClipErr.timeout));
      r.flush();
      expect(
        (r.traces(TraceName.todoBack).last.ok, r.traces(TraceName.todoBack).last.s),
        (false, ClipErr.timeout),
      );
      r.down();
      r.w.bus.on_<TodoSyncReq>(r.clip.sync);
      r.up();
      final last = r.traces(TraceName.todoBack).last;
      expect((last.ok, last.s, last.a), (true, id, r.clip.rev));
      agree(r);
    });
  });

  group('背夹没对过时', () {
    Todo blank(String id, {ETodoState state = ETodoState.open, ERepeat? repeat}) => Todo(
      id: id,
      title: '没对时的',
      state: state,
      createdAt: 0,
      updatedAt: 0,
      gText: 0,
      gTime: 0,
      gState: 0,
      repeat: repeat,
    );

    go('新建的、做完的都不丢，补上手机的时间再发回去', (t, r) {
      r.up();
      r.clip.edit(blank('td-1'), 'add');
      r.clip.edit(blank('td-1', state: ETodoState.done), 'done');
      r.flush();
      final x = r.item('td-1').todo, s = sec(DateTime(2026, 11, 26, 14));
      expect(x.state, ETodoState.done);
      expect([x.createdAt, x.doneAt, x.gText, x.gState], everyElement(greaterThanOrEqualTo(s)));
      agree(r);
    });
    go('补时间以前它又改了标题、也改得到', (t, r) {
      r.up();
      r.clip.edit(blank('td-1'), 'add');
      r.clip.edit(blank('td-1').copyWith(title: '改过的', gText: sec(r.now) - 1), 'edit');
      r.flush();
      expect(r.item('td-1').todo.title, '改过的');
      agree(r);
    });
    go('重复的做完了，背夹算不出下一次是哪天，手机来建', (t, r) {
      r.up();
      r.clip.edit(blank('td-1', repeat: ERepeat.daily), 'add');
      r.clip.edit(blank('td-1', state: ETodoState.done, repeat: ERepeat.daily), 'done');
      r.flush();
      expect(r.item('td-1-20261127').todo.state, ETodoState.open);
      agree(r);
    });
    go('手机改过的文字和时间赢', (t, r) {
      final id = r.add('手机的', due: DateTime(2026, 11, 26, 18));
      r.up();
      final x = r.clip.have[id]!;
      r.clip.edit(x.copyWith(title: '背夹的', snoozeUntil: 5, gText: 0, gTime: 0), 'edit');
      r.flush();
      expect((r.item(id).todo.title, r.item(id).todo.snoozeUntil), ('手机的', null));
      agree(r);
    });
  });

  go('重复的在背夹上做完，它自己建了下一次：手机不再多建一条', (t, r) {
    r.run(
      () => r.m.add(
        TodoDraft('喝水', due: DateTime(2026, 11, 26, 13), repeat: ERepeat.daily),
        id: 'td-water',
      ),
    );
    r.up();
    final x = r.clip.have['td-water']!, s = sec(r.now);
    r.clip
      ..edit(touch(x, state: ETodoState.done, at: s), 'done')
      ..edit(nextTodo(x, s, r.now.timeZoneOffset.inMinutes)!, 'add');
    r.flush();
    expect([for (final i in r.api.items.value) i.todo.id], ['td-water-20261127', 'td-water']);
    agree(r);
  });

  go('手机的钟往回跳一个月：两边的改动照样送得到，不会当成旧的', (t, r) {
    final id = r.add('甲');
    r.up();
    r.w.skew = const Duration(days: -30);
    r.run(() => r.api.edit(id, const TodoDraft('乙')));
    r.run(() => r.api.later(id, TodoLater.tomorrow));
    t.elapse(const Duration(seconds: 1));
    expect(r.clip.have[id]!.title, '乙');
    // 背夹跟着对了时，戳比手机上那份旧。
    final s = sec(r.now);
    r.clip.edit(touch(r.clip.have[id]!, later: s + 600, at: s), 'later');
    r.flush();
    expect(r.item(id).todo.snoozeUntil, s + 600);
    r.clip.edit(touch(r.clip.have[id]!, state: ETodoState.done, at: s), 'done');
    r.flush();
    expect(r.item(id).todo.state, ETodoState.done);
    agree(r);
  });

  group('正好赶在一起', () {
    go('手机的刚发出去，背夹自己改的也到了：背夹没收手机那份，合好以后要再发一次', (t, r) {
      final id = r.add('甲', due: DateTime(2026, 11, 26, 18));
      r.up();
      final s = sec(r.now);
      final op = r.clip.edit(touch(r.clip.have[id]!, later: s + 600, at: s + 1), 'later');
      t.elapse(const Duration(seconds: 5));
      r.w.bus.on_<TodoSyncReq>((q) {
        final a = r.clip.sync(q);
        // 手机还没看到应答，背夹那条先到了。
        if (r.clip.outbox.isNotEmpty) r.w.bus.push(op).then((ok) => r.clip.acked(op)).ignore();
        return a;
      });
      r.run(() => r.api.later(id, TodoLater.tomorrow));
      t.elapse(const Duration(seconds: 2));
      expect(r.clip.have[id]!.snoozeUntil, sec(DateTime(2026, 11, 27, 9)), reason: '手机后改的，手机的赢');
      agree(r);
    });
    go('发到一半断了，马上又连上：按新的连接从头来，不用多等 5 秒', (t, r) {
      r.up();
      r.add('甲');
      var once = true;
      r.w.bus.on_<TodoSyncReq>((q) {
        if (!once) return r.clip.sync(q);
        once = false;
        throw BrainError.noClip;
      });
      // 正好卡在发出去了、还没回话的时候。
      Timer(const Duration(milliseconds: 500), () async {
        r.w.bus.down();
        for (var i = 0; i < 5; i++) {
          await null;
        }
        await r.w.bus.up(r.clip.state());
      });
      t.elapse(const Duration(seconds: 1));
      expect(once, isFalse);
      agree(r);
    });
    test('一轮刚要收尾时又改了一条，不会漏到下一次', () {
      for (var n = 0; n < 40; n++) {
        fakeAsync((t) {
          final r = Rig(t)..up();
          var once = true;
          r.w.bus.on_<TodoSyncReq>((q) {
            if (once) {
              once = false;
              () async {
                for (var i = 0; i < n; i++) {
                  await null;
                }
                await r.api.add(const TodoDraft('赶上的'));
              }();
            }
            return r.clip.sync(q);
          });
          r.add('甲');
          t.elapse(const Duration(seconds: 3));
          expect({for (final x in r.clip.have.values) x.title}, {'甲', '赶上的'}, reason: '隔 $n 步');
        });
      }
    });
  });

  test('随便乱来：两边乱改、发到一半又来改动、断线、丢应答、App 重启，静下来以后两边一模一样', () {
    for (var seed = 0; seed < 200; seed++) {
      fakeAsync((t) {
        final rnd = Random(seed);
        var r = Rig(t);
        var rough = false;
        Object? Function(TodoSyncReq) answer(Rig r) => (q) {
          final a = r.clip.sync(q);
          if (!rough) return a;
          // 一批一批发的空当里，背夹把攒着的推过来。
          if (r.clip.outbox.isNotEmpty && rnd.nextInt(3) == 0) {
            final op = r.clip.outbox.first, loseAck = rnd.nextBool();
            Future<void> push() async {
              if (await r.w.bus.push(op) && !loseAck) r.clip.acked(op);
            }

            // 有时抢在应答前面，有时在后面。
            rnd.nextBool() ? push().ignore() : scheduleMicrotask(push);
          }
          if (rnd.nextInt(6) == 0) throw const BrainError('没回话', code: ClipErr.timeout);
          if (rnd.nextInt(12) == 0) {
            r.w.bus.down();
            throw BrainError.noClip;
          }
          return a;
        };
        r.w.bus.on_<TodoSyncReq>(answer(r));
        T pick<T>(List<T> l) => l[rnd.nextInt(l.length)];
        if (seed.isEven) {
          for (var i = 0; i < 25; i++) {
            r.add('原有 $i');
          }
        }
        for (var step = 0; step < 40; step++) {
          final mine = r.m.all, theirs = r.clip.have.values.toList(), s = sec(r.now);
          final open = [
            for (final x in mine)
              if (x.state == ETodoState.open) x.id,
          ];
          switch (rnd.nextInt(12)) {
            case 0 || 1:
              final due = rnd.nextBool() ? null : r.now.add(Duration(hours: rnd.nextInt(50)));
              r.add('手机 $step', due: due, repeat: pick(ERepeat.values));
            case 2 when mine.isNotEmpty:
              final x = pick(mine);
              final d = TodoDraft(
                '改 $step',
                due: fromSecOrNull(x.due),
                allDay: x.allDay ?? false,
                repeat: x.repeat ?? ERepeat.none,
              );
              r.run(() => r.api.edit(x.id, d));
            case 3 when mine.isNotEmpty:
              r.run(() => r.api.setDone(pick(mine).id, rnd.nextBool()));
            case 4 when open.isNotEmpty:
              r.run(() => r.api.later(pick(open), pick(TodoLater.values)));
            case 5 when mine.isNotEmpty:
              r.run(() => r.api.remove(pick(mine).id));
            case 6:
              r.run(r.api.undo);
            case 7 when theirs.isNotEmpty:
              final x = pick(theirs);
              r.clip.edit(
                pick([
                  touch(x, state: ETodoState.done, at: s),
                  touch(x, later: s + 900, at: s),
                  touch(x, state: ETodoState.deleted, at: s),
                  touch(x, reminded: s),
                ]),
                'edit',
              );
            case 8:
              r.clip.edit(
                Todo(
                  id: 'ck-$seed-$step',
                  title: '背夹 $step',
                  state: ETodoState.open,
                  createdAt: s,
                  updatedAt: s,
                  gText: s,
                  gTime: s,
                  gState: s,
                ),
                'add',
              );
            case 9:
              r.w.bus.ready.value ? r.down() : r.up();
            case 10:
              if (r.w.bus.ready.value) r.flush(loseAck: rnd.nextBool());
            case 11 when rnd.nextInt(3) == 0:
              r.down();
              r = r.restart();
              r.w.bus.on_<TodoSyncReq>(answer(r));
          }
          rough = rnd.nextBool();
          t.elapse(Duration(seconds: rnd.nextInt(40)));
        }
        rough = false;
        r
          ..down()
          ..up()
          ..flush();
        t.elapse(const Duration(minutes: 2));
        agree(r);
        agree(r.restart());
      });
    }
  });

  test('模块没装好背夹时也能用', () {
    fakeAsync((t) {
      final w = FakeWorld(real: {'todos'});
      final m = TodoModule(w.k);
      w.k.todos = m;
      expect(m.all, isEmpty);
      expect(m.byId('x'), isNull);
    });
  });
}

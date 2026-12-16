/// 到点提醒：什么时候该手机弹、什么时候不该；「今天」页上的卡；背夹那张到点卡按了、改了怎么办。
library;

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/todo/bell.dart';
import 'package:pn_brain/src/todo/todo.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  void go(String name, void Function(FakeAsync t, Rig r) f) =>
      test(name, () => fakeAsync((t) => f(t, Rig(t))));
  DateTime at(int h, [int m = 0, int d = 26]) => DateTime(2026, 11, d, h, m);

  group('手机弹不弹', () {
    go('没绑过背夹：到点弹一次，写着标题，点开到那一条；重启不再弹', (t, r) {
      final id = r.add('给王敏发合同', due: at(15));
      t.elapse(const Duration(minutes: 59));
      expect(r.w.acts.notes, isEmpty);
      t.elapse(const Duration(minutes: 2));
      expect(r.w.acts.notes, [
        (
          id: remindId(id),
          kind: NoteKind.confirm,
          title: '待办到点了',
          text: '给王敏发合同',
          route: '/records/todo?id=$id',
        ),
      ]);
      expect(r.item(id).todo.remindedAt, isNotNull);
      t.elapse(const Duration(hours: 5));
      final r2 = r.restart();
      t.elapse(const Duration(hours: 5));
      expect((r.w.acts.notes.length, r2.w.acts.notes.length), (1, 0));
    });
    go('另外定了提醒时间的按提醒时间；只有日子的按早上九点', (t, r) {
      r
        ..add('甲', due: at(18), remindAt: at(16))
        ..add('乙', due: at(0, 0, 27), allDay: true);
      t.elapse(const Duration(hours: 2, minutes: 1));
      expect(r.w.acts.notes.map((n) => n.text), ['甲']);
      t.elapse(const Duration(hours: 16, minutes: 58));
      expect(r.w.acts.notes.map((n) => n.text), ['甲']);
      t.elapse(const Duration(minutes: 2));
      expect(r.w.acts.notes.map((n) => n.text), ['甲', '乙']);
    });
    go('几条一起到点：合成一条，点开看列表', (t, r) {
      for (var i = 1; i < 6; i++) {
        r.add('第 $i 条', due: at(15));
      }
      t.elapse(const Duration(hours: 2));
      expect(r.w.acts.notes, [
        (
          id: 'rm-many',
          kind: NoteKind.confirm,
          title: '5 条待办到点了',
          text: '第 1 条、第 2 条、第 3 条',
          route: '/records/todos',
        ),
      ]);
    });
    go('背夹连着：手机不弹，由它弹', (t, r) {
      r
        ..add('甲', due: at(15))
        ..up();
      t.elapse(const Duration(hours: 3));
      expect(r.w.acts.notes, isEmpty);
    });
    go('背夹不在身边不到一天：还是它弹，手机不弹', (t, r) {
      r
        ..add('甲', due: at(15))
        ..add('乙', due: at(13, 0, 27))
        ..up()
        ..down();
      t.elapse(const Duration(hours: 23, minutes: 50));
      expect(r.w.acts.notes, isEmpty);
    });
    go('超过一天没连上：手机接过来；接手以前到点的不补弹；连上以后又不弹了', (t, r) {
      r
        ..add('早就到点的', due: at(13, 0, 27))
        ..add('接手以后的', due: at(15, 0, 27))
        ..add('连上以后的', due: at(17, 0, 27))
        ..up()
        ..down();
      t.elapse(const Duration(hours: 25, minutes: 10));
      expect(r.w.acts.notes.map((n) => n.text), ['接手以后的']);
      r.up();
      t.elapse(const Duration(hours: 5));
      expect(r.w.acts.notes, hasLength(1));
      expect(r.clip.have.values.where((x) => x.remindedAt != null).map((x) => x.title), [
        '接手以后的',
      ], reason: '背夹也知道提醒过了');
    });
    go('一直连着再断开：一天从断开时算，不从连上时算', (t, r) {
      r.up();
      t.elapse(const Duration(hours: 20));
      r
        ..down()
        ..add('甲', due: at(15, 0, 27));
      t.elapse(const Duration(hours: 10));
      expect(r.w.acts.notes, isEmpty);
    });
    go('关了待办提醒的：哪边都不弹', (t, r) {
      r.w.bus.settings.value = const ClipSettings(pushTodo: false);
      r.add('甲', due: at(15));
      t.elapse(const Duration(hours: 5));
      expect(r.w.acts.notes, isEmpty);
    });
    go('推迟过的，到新的时间再弹一次；做完的不弹', (t, r) {
      final a = r.add('甲', due: at(15)), b = r.add('乙', due: at(15, 30));
      t.elapse(const Duration(minutes: 61));
      r.run(() => r.api.later(a, TodoLater.hour));
      r.run(() => r.api.setDone(b, true));
      t.elapse(const Duration(minutes: 58));
      expect(r.w.acts.notes, hasLength(1));
      t.elapse(const Duration(minutes: 3));
      expect(r.w.acts.notes.map((n) => n.text), ['甲', '甲']);
    });
    go('App 关着时过了点：一天以内的补弹，再久的不弹', (t, r) {
      r
        ..add('甲', due: at(15))
        ..add('乙', due: at(20, 0, 27));
      r.m.stop();
      r.w.skew = const Duration(days: 1, hours: 12);
      final r2 = r.restart();
      t.elapse(const Duration(minutes: 1));
      expect(r2.w.acts.notes.map((n) => n.text), ['乙']);
    });
    go('存不下：记不上「提醒过了」就先不弹，免得反复弹；能存了再弹', (t, r) {
      r
        ..add('甲', due: at(15))
        ..w.store.broken = true;
      t.elapse(const Duration(hours: 2));
      expect(r.w.acts.notes, isEmpty);
      r.w.store.broken = false;
      t.elapse(const Duration(minutes: 11));
      expect(r.w.acts.notes, hasLength(1));
    });
    go('手机的钟往回跳：不把「上次连着」当成将来，过一天照样接手', (t, r) {
      r
        ..up()
        ..down();
      r.w.skew = const Duration(days: -10);
      r.add('甲', due: at(16, 0, 18));
      t.elapse(const Duration(days: 2, hours: 3));
      expect(r.w.acts.notes.map((n) => n.text), ['甲']);
    });
    go('手机的钟往前拨过了点：十分钟里发现', (t, r) {
      r.add('甲', due: at(20));
      r.w.skew = const Duration(hours: 7);
      t.elapse(const Duration(minutes: 11));
      expect(r.w.acts.notes, hasLength(1));
    });
    go('解绑以后马上由手机接手', (t, r) {
      r
        ..add('甲', due: at(15))
        ..up()
        ..down();
      r.run(r.m.unbound);
      t.elapse(const Duration(hours: 2));
      expect(r.w.acts.notes, hasLength(1));
    });
    go('标题再长也截到通知放得下', (t, r) {
      r.add('会' * 150, due: at(15));
      t.elapse(const Duration(hours: 2));
      expect(r.w.acts.notes.single.text.length, 40);
    });
  });

  group('「今天」页', () {
    go('到点放一张卡；做完就收走', (t, r) {
      final id = r.add('给王敏发合同', due: at(15), note: '带上附件');
      expect(r.w.today.cards, isEmpty);
      t.elapse(const Duration(hours: 1, minutes: 1));
      final c = r.w.today.cards[remindId(id)]!;
      expect(
        (c.kind, c.kicker, c.title, c.level, c.at, c.route),
        (TodayKind.todo, '待办 · 到点了', '给王敏发合同', Level.warn, at(15), '/records/todo?id=$id'),
      );
      expect(c.lines, ['带上附件']);
      expect(
        [for (final a in c.actions) (a.key, a.label, a.primary)],
        [('done', '做完了', true), ('later', '一小时后再说', false)],
      );
      r.run(() => r.w.today.tap(c.id, 'done'));
      expect(r.item(id).todo.state, ETodoState.done);
      expect(r.w.today.cards, isEmpty);
    });
    go('点「一小时后再说」：收走，一小时后再来', (t, r) {
      final id = r.add('甲', due: at(15));
      t.elapse(const Duration(hours: 1, minutes: 1));
      expect(r.w.today.cards[remindId(id)]!.lines, ['定在 15:00']);
      r.run(() => r.w.today.tap(remindId(id), 'later'));
      expect(r.w.today.cards, isEmpty);
      t.elapse(const Duration(minutes: 61));
      expect(r.w.today.cards[remindId(id)]!.at.difference(at(16, 1)).inMinutes, 0);
    });
    go('背夹弹的也放；最多三张，后到点的先放；过了今天就不放了', (t, r) {
      r.up();
      for (var i = 1; i < 6; i++) {
        r.add('第 $i 条', due: at(15, i));
      }
      t.elapse(const Duration(hours: 2));
      expect({for (final c in r.w.today.cards.values) c.title}, {'第 5 条', '第 4 条', '第 3 条'});
      t.elapse(const Duration(hours: 9));
      expect(r.w.today.cards, isEmpty);
    });
    go('重启以后还在，按钮也还管用；改了标题跟着变', (t, r) {
      final id = r.add('甲', due: at(15));
      t.elapse(const Duration(hours: 2));
      final r2 = r.restart();
      r2.run(() => r2.api.edit(id, TodoDraft('乙', due: at(15))));
      expect(r2.w.today.cards[remindId(id)]!.title, '乙');
      r2.run(() => r2.w.today.tap(remindId(id), 'done'));
      expect(r2.item(id).todo.state, ETodoState.done);
    });
    go('清空手机数据：卡也收走', (t, r) {
      r.add('甲', due: at(15));
      t.elapse(const Duration(hours: 2));
      expect(r.w.today.cards, hasLength(1));
      r.run(r.m.wipe);
      expect(r.w.today.cards, isEmpty);
    });
  });

  group('背夹上那张到点卡', () {
    PushCard card(Rig r, String id) {
      final s = sec(r.now);
      return PushCard(
        id: remindId(id),
        kind: ECardKind.todo,
        pri: 2,
        showAt: s,
        dueAt: s,
        expireAt: s + 1800,
        pill: '待办到点了',
        title: r.item(id).todo.title,
        yes: '做完了',
        no: '晚点说',
        rev: 1,
      );
    }

    (Rig, String, PushCard) one(FakeAsync t, Rig r) {
      final id = r.add('给王敏发合同', due: at(15));
      t.elapse(const Duration(hours: 1));
      return (r, id, card(r, id));
    }

    void press(Rig r, PushCard c, ECardKey key) =>
        r.run(() => r.m.onKey(c, PushCardAck(id: c.id, rev: c.rev, key: key, at: 0, via: EVia.key)));

    go('待办模块是这类卡的主人', (t, r) => expect(r.w.cards.owners[ECardKind.todo], same(r.m)));
    go('左键：做完', (t, r) {
      final (_, id, c) = one(t, r);
      press(r, c, ECardKey.yes);
      expect(r.item(id).todo.state, ETodoState.done);
    });
    go('晚点说：一小时后', (t, r) {
      final (_, id, c) = one(t, r);
      press(r, c, ECardKey.later);
      expect(r.item(id).todo.snoozeUntil, sec(at(16)));
    });
    go('右键、过期：卡收走，待办不动', (t, r) {
      final (_, id, c) = one(t, r);
      press(r, c, ECardKey.no);
      press(r, c, ECardKey.expire);
      expect((r.item(id).todo.state, r.item(id).todo.snoozeUntil), (ETodoState.open, null));
    });
    go('待办已经没有了：按了没事', (t, r) {
      final (_, id, c) = one(t, r);
      r.run(() => r.api.remove(id));
      press(r, c, ECardKey.yes);
      expect(r.api.items.value, isEmpty);
    });
    go('按住说改时间：待办推迟，卡也跟着到那时再弹', (t, r) {
      final (_, id, c) = one(t, r);
      final e = r.run(() => r.m.onEdit(c, words: '改到明天上午十点'));
      final s = sec(at(10, 0, 27));
      expect(r.item(id).todo.snoozeUntil, s);
      expect((e.card!.showAt, e.card!.dueAt, e.card!.expireAt, e.text), (s, s, s + 3600, '好，明天 10:00 再提醒你。'));
    });
    go('没听懂、时间过了：说清楚怎么说，什么都不改', (t, r) {
      final (_, id, c) = one(t, r);
      final a = r.run(() => r.m.onEdit(c, words: '随便吧'));
      expect((a.card, a.text), (null, '没听懂改到什么时候。可以说「改到明天上午九点」。'));
      final b = r.run(() => r.m.onEdit(c, words: '改到今天上午八点'));
      expect(b.card, isNull);
      expect(b.text, isNotEmpty);
      expect(r.item(id).todo.snoozeUntil, isNull);
    });
    go('要改的那条已经删了', (t, r) {
      final (_, id, c) = one(t, r);
      r.run(() => r.api.remove(id));
      final e = r.run(() => r.m.onEdit(c, words: '改到明天上午十点'));
      expect((e.card, e.text), (null, '这条待办已经不在了。'));
    });
  });

  test('停掉以后不再弹，也不留定时器', () {
    fakeAsync((t) {
      final w = FakeWorld(real: {'todos'});
      final m = TodoModule(w.k);
      w.k.todos = m;
      m.start();
      t.flushMicrotasks();
      m.add(TodoDraft('甲', due: at(15)));
      t.flushMicrotasks();
      m.stop();
      t.flushMicrotasks();
      expect(t.pendingTimers, isEmpty);
      t.elapse(const Duration(hours: 3));
      expect(w.acts.notes, isEmpty);
    });
  });
}

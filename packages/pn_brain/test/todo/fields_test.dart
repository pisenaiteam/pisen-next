/// 字段怎么收拾、推迟到几点、出处去哪一页。
library;

import 'dart:convert';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/todo/fields.dart';
import 'package:pn_brain/src/todo/merge.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

final now = DateTime(2026, 11, 26, 14); // 周四
int bytes(String? s) => utf8.encode(s ?? '').length;

Todo make(TodoDraft d) => newTodo(d, now, id: 'td-1');

void main() {
  group('推迟四种，按当地时间', () {
    DateTime at(TodoLater w, DateTime n) => laterAt(w, n);
    test('下午两点', () {
      expect(at(TodoLater.hour, now), DateTime(2026, 11, 26, 15));
      expect(at(TodoLater.tonight, now), DateTime(2026, 11, 26, 20));
      expect(at(TodoLater.tomorrow, now), DateTime(2026, 11, 27, 9));
      expect(at(TodoLater.nextWeek, now), DateTime(2026, 11, 30, 9));
    });
    test('已经过了今晚八点，「今晚」就是再过一小时，不会落在过去', () {
      for (final n in [DateTime(2026, 11, 26, 20), DateTime(2026, 11, 26, 22, 30)]) {
        expect(at(TodoLater.tonight, n), n.add(const Duration(hours: 1)));
      }
    });
    test('凌晨两点说「明早」，是几个小时以后', () {
      final n = DateTime(2026, 11, 27, 2);
      expect(at(TodoLater.tomorrow, n), DateTime(2026, 11, 27, 9));
      expect(at(TodoLater.tonight, n), DateTime(2026, 11, 27, 3), reason: '昨晚八点早过了');
    });
    test('周日、周一、月底、年底说「下周」', () {
      expect(at(TodoLater.nextWeek, DateTime(2026, 11, 29, 10)), DateTime(2026, 11, 30, 9));
      expect(at(TodoLater.nextWeek, DateTime(2026, 11, 30, 10)), DateTime(2026, 12, 7, 9));
      expect(at(TodoLater.nextWeek, DateTime(2026, 12, 31, 10)), DateTime(2027, 1, 4, 9));
      expect(at(TodoLater.tomorrow, DateTime(2026, 12, 31, 10)), DateTime(2027, 1, 1, 9));
      expect(at(TodoLater.nextWeek, DateTime(2026, 11, 30, 2)), DateTime(2026, 11, 30, 9), reason: '周日夜里');
    });
  });

  group('手机上写的', () {
    test('没写提醒就到点提醒；只有日子的早上九点提醒；都没写就不提醒', () {
      final due = DateTime(2026, 11, 27, 16, 30);
      expect(make(TodoDraft('甲', due: due)).remindAt, toSec(due));
      final day = make(TodoDraft('甲', due: due, allDay: true));
      expect(
        (day.due, day.allDay, day.remindAt),
        (toSec(DateTime(2026, 11, 27)), true, toSec(DateTime(2026, 11, 27, 9))),
      );
      expect(make(const TodoDraft('甲')).remindAt, isNull);
    });
    test('今天到期、早上九点已经过了的，不存一个刚存下就响的提醒', () {
      expect(make(TodoDraft('甲', due: now, allDay: true)).remindAt, isNull);
    });
    test('三组时间戳都是现在；不重要、不重复的不写出来', () {
      final t = make(const TodoDraft('甲'));
      expect(TodoGroup.values.map((g) => g.of(t)), everyElement(toSec(now)));
      expect(t.toJson().keys, isNot(anyElement(isIn(['pri', 'repeat', 'all_day', 'note', 'due']))));
    });
    test('备注留着换行，去掉别的控制符', () {
      expect(make(const TodoDraft('甲', note: ' 一\r\n二\t三\x07 ')).note, '一\n二 三');
    });
    test('模型写得太长的备注截到整字，换行还在', () {
      final n = make(TodoDraft('甲', note: List.filled(60, '会' * 30).join('\n'))).note!;
      expect(bytes(n), lessThanOrEqualTo(kNoteBytes));
      expect(bytes(n), greaterThan(kNoteBytes - 10));
      expect(n, contains('\n'));
      expect(n, isNot(contains('�')));
    });

    Matcher err(String code, String words) => throwsA(
      isA<BrainError>().having((e) => e.code, 'code', code).having((e) => e.text, 'text', contains(words)),
    );
    test('空的、太长的、提醒时间过了的，当场说清楚', () {
      expect(() => checkDraft(const TodoDraft(' \n '), now), err('empty_title', '写一句要做什么'));
      expect(() => checkDraft(TodoDraft('会' * 201), now), err('too_long', '标题最多 200 个字'));
      expect(() => checkDraft(TodoDraft('会', note: '会' * 1001), now), err('too_long', '备注最多 1000 个字'));
      expect(() => checkDraft(TodoDraft('会', remindAt: now), now), err('past_time', '已经过了'));
      checkDraft(TodoDraft('会' * 200, note: '会' * 1000), now);
    });
    test('改别的字段时，没动过的旧提醒时间不拦', () {
      final at = now.subtract(const Duration(hours: 1));
      final old = make(const TodoDraft('甲')).copyWith(remindAt: toSec(at));
      checkDraft(TodoDraft('乙', remindAt: at), now, old: old);
    });
  });

  group('改一条', () {
    final t = make(
      TodoDraft('甲', due: DateTime(2026, 11, 27, 16)),
    ).copyWith(snoozeUntil: toSec(DateTime(2026, 11, 27, 20)));
    final later = now.add(const Duration(minutes: 5));
    test('只改标题，时间那一组不动，推迟过的也还在', () {
      final n = editTodo(t, TodoDraft('乙', due: DateTime(2026, 11, 27, 16)), later);
      expect((n.title, n.gText), ('乙', toSec(later)));
      expect((n.gTime, n.snoozeUntil, n.gState), (t.gTime, t.snoozeUntil, t.gState));
    });
    test('改了时间，原来的推迟不算了，文字那一组不动', () {
      final n = editTodo(t, TodoDraft('甲', due: DateTime(2026, 11, 28, 10)), later);
      expect(
        (n.due, n.remindAt, n.snoozeUntil),
        (toSec(DateTime(2026, 11, 28, 10)), toSec(DateTime(2026, 11, 28, 10)), null),
      );
      expect((n.gTime, n.gText), (toSec(later), t.gText));
    });
    test('去掉时间、备注、重要，是真的没有了', () {
      final full = make(
        TodoDraft('甲', note: '注', due: DateTime(2026, 11, 27, 16), important: true, repeat: ERepeat.daily),
      );
      final n = editTodo(full, const TodoDraft('甲'), later).toJson();
      expect(n.keys, isNot(anyElement(isIn(['note', 'due', 'remind_at', 'pri', 'repeat']))));
    });
    test('什么都没变就还是原来那一份', () {
      expect(identical(editTodo(t, TodoDraft('甲', due: DateTime(2026, 11, 27, 16)), later), t), isTrue);
      final day = make(TodoDraft('甲', due: now, allDay: true));
      expect(identical(editTodo(day, TodoDraft('甲', due: now, allDay: true), later), day), isTrue);
    });
    test('手机的钟往回跳过，时间戳也只会变大', () {
      final n = editTodo(t, const TodoDraft('乙'), now.subtract(const Duration(days: 40)));
      expect(n.gText, t.gText! + 1);
      expect(withState(t, ETodoState.done, 1800000000 - 90 * 86400).gState, t.gState! + 1);
    });
  });

  group('背夹和手机之间', () {
    test('发给背夹的都在协议的字节数以内，截在整字上', () {
      final t = Todo(
        id: 'td-1',
        title: '会😀' * 100,
        note: '注"\n' * 400,
        state: ETodoState.open,
        createdAt: 1,
        updatedAt: 1,
        src: TodoSrc(type: ESrcType.call, ref: 'p' * 80, who: '王' * 30),
        assignee: '李' * 30,
        action: ClipAction(type: EActionType.callback, label: '回' * 20, arg: '1' * 99),
      );
      final w = wireTodo(t);
      expect(bytes(w.title), inInclusiveRange(117, 120));
      expect(bytes(w.note), inInclusiveRange(350, 360));
      expect(w.note, isNot(contains('\n')));
      expect([bytes(w.src!.ref), bytes(w.src!.who), bytes(w.assignee)], everyElement(lessThanOrEqualTo(48)));
      expect((bytes(w.action!.label), bytes(w.action!.arg)), (24, 64));
      expect(sameTodo(wireTodo(w), w), isTrue, reason: '截过的再截一次不变');
    });
    test('背夹发来的：编号、标题坏的整条不要', () {
      Todo t(String id, String title) =>
          Todo(id: id, title: title, state: ETodoState.open, createdAt: 1, updatedAt: 1);
      for (final id in ['', '../x', 'a b', '中文', 'x' * 33, '.a']) {
        expect(tidyTodo(t(id, '甲')), isNull, reason: id);
      }
      expect(tidyTodo(t('td-1', ' \x00 ')), isNull);
      expect(tidyTodo(t('td-1', '甲')), isNotNull);
    });
    test('背夹发来的：时间离谱的当没有，别的照收', () {
      final t = tidyTodo(
        const Todo(
          id: 'td-1',
          title: '甲\n乙',
          due: 99999999999,
          allDay: true,
          remindAt: -5,
          snoozeUntil: 1000,
          state: ETodoState.done,
          doneAt: -1,
          createdAt: -7,
          updatedAt: 1800000000,
          pri: 200,
          repeat: ERepeat.none,
          gText: 1800000000,
          gTime: 99999999999,
        ),
      )!;
      expect(t.title, '甲 乙');
      expect((t.due, t.allDay, t.remindAt, t.snoozeUntil), (null, null, null, null));
      expect((t.doneAt, t.createdAt, t.updatedAt), (0, 0, 1800000000));
      expect((t.gText, t.gTime, t.gState, t.pri, t.repeat), (1800000000, 0, null, 1, null));
    });
    test('背夹没对过时建的，补上手机的时间；没带时间戳的那组跟着建的时间', () {
      final s = toSec(now);
      final t = fillStamps(
        const Todo(
          id: 'td-1',
          title: '甲',
          state: ETodoState.done,
          doneAt: 0,
          createdAt: 0,
          updatedAt: 0,
          gState: 0,
        ),
        s,
      );
      expect((t.createdAt, t.updatedAt, t.doneAt, t.gText, t.gTime, t.gState), (s, s, s, s, s, s));
      final ok = Todo(id: 'td-1', title: '甲', state: ETodoState.open, createdAt: s - 9, updatedAt: s - 9);
      expect((fillStamps(ok, s).gText, fillStamps(ok, s).gState), (s - 9, s - 9));
      expect(fillStamps(t, 0), same(t), reason: '手机自己也不知道几点就别补');
    });
  });

  test('从哪来、点了去哪一页', () {
    String? to(String? ref) => fromRoute(TodoSrc(type: ESrcType.minutes, ref: ref));
    expect(to('r261126-1400-7f3a'), '/records/minutes?id=r261126-1400-7f3a');
    expect(to('meeting:r261126-1400-7f3a'), '/records/minutes?id=r261126-1400-7f3a');
    expect(to('m261126-1400-7f3a'), '/records/memo?id=m261126-1400-7f3a');
    expect(to('c261126-1400-7f3a'), '/records/talk?id=c261126-1400-7f3a');
    expect(to('call:p261126-1400-7f3a'), '/records/call?id=p261126-1400-7f3a');
    expect(to('cal:ev-0123456789abcdef'), '/today/event?id=ev-0123456789abcdef');
    for (final bad in [null, '', 'http://x', 'cal:../x', 'r261126&x=1', 'msg:1']) {
      expect(to(bad), isNull, reason: '$bad');
    }
    expect(fromText(const TodoSrc(type: ESrcType.minutes), '产品评审'), '产品评审');
    expect(fromText(const TodoSrc(type: ESrcType.minutes), ''), '会议纪要');
    expect(fromText(const TodoSrc(type: ESrcType.call, who: '王敏'), ''), '和王敏的通话');
    expect(fromText(const TodoSrc(type: ESrcType.call), ''), '通话');
    expect(fromText(const TodoSrc(type: ESrcType.manual), ''), '');
    expect(fromText(null, ''), '');
  });
}

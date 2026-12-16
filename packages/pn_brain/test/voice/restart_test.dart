/// App 随时会被系统杀掉：同一份存盘，再建一个说话模块，看它怎么接着来。
library;

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  test(
    '听到一半被杀：声音只在内存里，没了。告诉背夹再说一遍',
    () => rig((a) {
      final id = a.hold();
      a.t.elapse(const Duration(seconds: 1));
      final b = a.restart();
      b.t.elapse(const Duration(seconds: 2));
      final p = b.puts(id).single;
      expect((p.phase, p.head, p.body), (EAiPhase.fail, '没听完整', '说到一半断开了。靠近手机，再说一遍。'));
      expect(b.list, isEmpty);
      expect(b.w.bus.busyBy, isEmpty);
    }),
  );

  group('说完了，还没识别完就被杀', () {
    test(
      '一分钟内打开：拿存着的声音接着识别、接着办，只办一次',
      () => rig((a) {
        a.hears('加个待办买鸡蛋');
        a.stt.took = const Duration(seconds: 10);
        final id = a.hold();
        a.voice(id);
        a.letGo(id);
        a.t.elapse(const Duration(seconds: 2));
        final ogg = a.stt.got.single;
        final b = a.restart()..hears('加个待办买鸡蛋');
        b.t.elapse(const Duration(seconds: 4));
        expect(b.stt.got.single, ogg);
        expect((b.puts(id).last.phase, b.puts(id).last.head), (EAiPhase.result, '买鸡蛋'));
        expect(b.todos.all.where((t) => t.title == '买鸡蛋'), hasLength(1));
        expect((b.top.id, b.top.st), (id, TalkSt.done));
      }),
    );
    test(
      '隔久了：不替他做主，也不往背夹上弹；声音还在，能再办一次',
      () => rig((a) {
        a.stt.took = const Duration(seconds: 10);
        final id = a.hold();
        a.voice(id);
        a.letGo(id);
        a.t.elapse(const Duration(seconds: 2));
        final b = a.restart(after: const Duration(hours: 3));
        b.t.elapse(const Duration(seconds: 3));
        expect(
          (b.top.st, b.top.head, b.top.body),
          (TalkSt.failed, '刚才没办完', '手机上的 App 被关掉过。再说一遍，或者在手机上点「再办一次」。'),
        );
        expect(b.puts(), isEmpty);
        b.hears('加个待办买鸡蛋');
        b.run(() => b.m.again(id));
        b.t.elapse(const Duration(seconds: 2));
        expect((b.top.id, b.top.st, b.top.head), (id, TalkSt.done, '买鸡蛋'));
      }, before: (r) => r.stt.answers[0] = '加个待办买鸡蛋'),
    );
    test(
      '闪记和备注只是存下来：隔多久都要存上',
      () => rig((a) {
        a.stt.took = const Duration(seconds: 10);
        final memo = a.hold(kind: EVoiceKind.memo);
        a.voice(memo);
        a.letGo(memo);
        final note = a.hold(kind: EVoiceKind.note, recId: 'r261126-1400-0001', recMs: 5000);
        a.voice(note);
        a.letGo(note);
        a.t.elapse(const Duration(milliseconds: 500));
        final b = a.restart(after: const Duration(hours: 5), connect: false)..hears('客户说合同下周给');
        b.t.elapse(const Duration(seconds: 5));
        expect(b.records.saved.single.body, '客户说合同下周给');
        expect(b.records.notes.single, ('r261126-1400-0001', const Duration(seconds: 5), '客户说合同下周给'));
      }),
    );
  });

  group('正在办的时候被杀', () {
    test(
      '其实已经加好了：认出来，不加第二条，照样能撤',
      () => rig((a) {
        a.todos.mute = true;
        final id = a.hold();
        a
          ..hears('明天三点交报告')
          ..voice(id)
          ..letGo(id);
        a.t.elapse(const Duration(seconds: 2));
        expect(a.todos.all, hasLength(4));
        final b = a.restart();
        b.t.elapse(const Duration(seconds: 2));
        expect((b.top.st, b.top.kicker, b.top.head), (TalkSt.done, '办好了', '交报告'));
        expect((b.puts(id).last.head, b.puts(id).last.undo), ('交报告', true));
        expect(b.todos.drafts, isEmpty);
        b.undoOnClip(id);
        expect(b.todos.all, hasLength(3));
      }),
    );
    test(
      '没来得及加：说没办完。再办一次还是同一条，不会变成两条',
      () => rig((a) {
        a.todos.took = const Duration(seconds: 30);
        final id = a.hold();
        a
          ..hears('明天三点交报告')
          ..voice(id)
          ..letGo(id);
        a.t.elapse(const Duration(seconds: 2));
        final b = a.restart();
        b.t.elapse(const Duration(seconds: 2));
        expect((b.top.st, b.top.head), (TalkSt.failed, '刚才没办完'));
        expect((b.puts(id).last.phase, b.puts(id).last.head), (EAiPhase.fail, '刚才没办完'));
        expect(b.todos.all, hasLength(3));
        b.run(() => b.m.again(id));
        b.t.elapse(const Duration(seconds: 2));
        expect(b.todos.all, hasLength(4));
        expect(b.stt.got, isEmpty, reason: '字已经听出来了，不用再识别');
      }),
    );
    test(
      '在手机上按了「确认叫车」后被杀：钱可能花了，绝不自己重来',
      () => rig((a) {
        a.trips.after = ride(ERideSt.estimate, direct: true);
        a.say('帮我打个车去虹桥机场');
        a.acts.on(ERun.rideOrder, (x) => Future<void>.delayed(const Duration(minutes: 5)));
        a.m.press('rq-1', 0);
        a.t.elapse(const Duration(seconds: 1));
        final b = a.restart();
        b.t.elapse(const Duration(seconds: 5));
        expect((b.top.st, b.top.head, b.top.body), (TalkSt.failed, '说不准办成没有', '先到手机上看一眼，别急着再办一次。'));
        expect(b.top.canAgain, isFalse);
        expect(b.fail(() => b.m.again('rq-1')).code, 'no_again');
        expect(b.acts.runs, isEmpty);
        expect(b.trips.rides, hasLength(1), reason: '也不重新估价');
      }),
    );
  });

  group('等着确认的时候被杀', () {
    Rig waiting(Rig a) {
      a.trips.after = ride(ERideSt.estimate, direct: true);
      a.say('帮我打个车去虹桥机场');
      return a;
    }

    test(
      '五分钟内打开：按钮还在，还能按；剩多久接着算',
      () => rig((a) {
        final b = waiting(a).restart(after: const Duration(minutes: 3));
        b.t.elapse(const Duration(seconds: 2));
        expect((b.top.st, b.top.buttons.first.label), (TalkSt.needConfirm, '确认叫车'));
        b.run(() => b.m.press('rq-1', 0));
        expect((b.acts.runs.single.run, b.acts.runs.single.confirmed), (ERun.rideOrder, true));
      }),
    );
    test(
      '到点照样作废',
      () => rig((a) {
        final b = waiting(a).restart(after: const Duration(minutes: 3));
        b.t.elapse(const Duration(minutes: 2));
        expect(b.top.st, TalkSt.undone);
        expect(b.fail(() => b.m.press('rq-1', 0)).code, 'stale');
      }),
    );
    test(
      '过了五分钟才打开：已经作废',
      () => rig((a) {
        final b = waiting(a).restart(after: const Duration(hours: 1));
        b.t.elapse(const Duration(seconds: 2));
        expect((b.top.st, b.top.body), (TalkSt.undone, '没确认，没有办。'));
      }),
    );
    test(
      '关着的时候手机时间被往回拨：当成隔了很久，不给按',
      () => rig((a) {
        waiting(a).w.skew = const Duration(hours: -2);
        final b = a.restart();
        b.t.elapse(const Duration(seconds: 2));
        expect(b.top.st, TalkSt.undone);
      }),
    );
  });

  group('撤销', () {
    test(
      '按了撤销、还没撤完就被杀：重启后接着撤',
      () => rig((a) {
        a.say('加个待办买鸡蛋');
        a.todos.took = const Duration(seconds: 30);
        a.w.bus.push(const PushAiUndo(reqId: 'rq-1'));
        a.t.elapse(const Duration(seconds: 1));
        expect((a.row('rq-1')['undo_due'], a.todos.all.length), (true, 4));
        final b = a.restart();
        b.t.elapse(const Duration(seconds: 2));
        expect(b.todos.all, hasLength(3));
        expect((b.top.st, b.top.body), (TalkSt.undone, '待办删掉了。'));
        expect(b.board['rq-1']!.undone, isTrue);
      }),
    );
    test(
      '还在十秒内：能接着撤，到点就不给了',
      () => rig((a) {
        a.say('加个待办买鸡蛋', wait: const Duration(seconds: 2));
        final b = a.restart();
        b.t.elapse(const Duration(seconds: 2));
        expect(b.top.canUndo, isTrue);
        b.t.elapse(const Duration(seconds: 8));
        expect(b.top.canUndo, isFalse);
        expect(b.fail(() => b.m.undo('rq-1')).code, ClipErr.expired);
      }),
    );
  });

  group('欠着没做完的', () {
    test(
      '没存进「记录」的：重启后补上，用的还是同一个编号',
      () => rig((a) {
        a.records.saveFail = const BrainError('手机空间满了。', code: 'disk');
        a.say('明天有什么会');
        expect(a.records.saved, isEmpty);
        final id = a.row('rq-1')['keep'];
        final b = a.restart();
        b.t.elapse(const Duration(seconds: 2));
        expect(b.records.saved.single.rec.id, id);
        expect(b.row('rq-1')['keep_owed'], isNull);
        final c = b.restart();
        c.t.elapse(const Duration(seconds: 2));
        expect(c.records.saved, hasLength(1));
      }),
    );
    test('没送到背夹的结果：两分钟内补，再晚只留在对话里', () {
      for (final (wait, want) in [(const Duration(seconds: 40), 1), (const Duration(minutes: 5), 0)]) {
        rig((a) {
          a.hears('明天有什么会');
          final id = a.hold();
          a
            ..voice(id)
            ..letGo(id)
            ..down();
          a.t.elapse(wait);
          final b = a.restart();
          expect(b.puts(id), hasLength(want));
          expect(b.board[id]!.head, '10:00 · 客户拜访');
          expect(b.row(id)['owed'], isNull);
        });
      }
    });
    test(
      '没写回背夹的备注：重启后接着欠，写成为止',
      () => rig((a) {
        a.hears('这里要补一张图');
        final id = a.hold(kind: EVoiceKind.note, recId: 'r-old', recMs: 5000);
        a
          ..voice(id)
          ..letGo(id)
          ..down();
        a.t.elapse(const Duration(seconds: 5));
        final b = a.restart();
        expect(
          (b.w.bus.sent<MarkPutReq>().single.ms, b.w.bus.sent<MarkPutReq>().single.text),
          (5000, '这里要补一张图'),
        );
        expect(b.row(id)['mark_owed'], isNull);
      }),
    );
  });
}

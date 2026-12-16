/// 说过的话：手机上打字问、存盘、同步到背夹主页、删、再办一次、别的模块说的话、存不下、清空、换背夹。
library;

import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 在手机上问 [n] 句，每句隔十秒。
void askMany(Rig r, int n) {
  for (var i = 0; i < n; i++) {
    r.type('现在几点', wait: const Duration(seconds: 10));
  }
}

void main() {
  group('手机上打字问', () {
    test(
      '没有背夹也能用，和按住说走同一条路',
      () => rig((r) {
        final e = r.type('明天三点交报告');
        expect((e.onPhone, e.heard, e.kicker, e.head, e.st), (true, '明天三点交报告', '已加待办', '交报告', TalkSt.done));
        expect(r.puts(), isEmpty);
        expect(
          [for (final s in r.w.trace.steps) (s.step, s.ok, s.s)],
          [(TraceName.talkAsk, true, e.id)],
          reason: '不经过背夹，不能混进按住说话那条链路里',
        );
      }, connect: false),
    );
    test(
      '问大模型没成，也只记「打字问」这一步',
      () => rig((r) {
        r.thinks((_) => throw svcErr(ServiceErr.offline, '手机没连上网。连上网再说一遍。'));
        final e = r.type('珠穆朗玛峰多高');
        expect((e.st, e.head, e.canAgain), (TalkSt.failed, '手机没连上网', true));
        expect(
          [for (final s in r.w.trace.steps) (s.step, s.ok, s.s)],
          [(TraceName.talkAsk, false, 'offline')],
        );
      }),
    );
    test(
      '空的、太长的不收，换行和控制符变空格',
      () => rig((r) {
        expect(r.fail(() => r.m.ask(' \n ')).code, 'empty');
        expect(r.fail(() => r.m.ask('长' * 501)).code, 'too_long');
        expect(r.list, isEmpty);
        expect(r.type('明天三点\n交报告\u0007').heard, '明天三点 交报告');
        expect(r.todos.drafts.single.title, '交报告');
      }),
    );
    test(
      '连着着的时候，问和答也上背夹的主页',
      () => rig((r) {
        final e = r.type('明天三点交报告');
        expect((r.board['${e.id}q']!.who, r.board['${e.id}q']!.text), (ETalkWho.me, '明天三点交报告'));
        expect((r.board[e.id]!.who, r.board[e.id]!.head), (ETalkWho.ai, '交报告'));
      }),
    );
  });

  group('存盘', () {
    test(
      '每走一步都先存再往下走',
      () => rig((r) {
        r.hears('明天三点交报告');
        final id = r.hold(page: 'home', eventId: 'e1');
        expect((r.row(id)['st'], r.row(id)['page'], r.row(id)['event']), ('hearing', 'home', 'e1'));
        r.voice(id);
        r.letGo(id);
        expect((r.row(id)['st'], r.row(id)['audio'], r.row(id)['ms']), ('thinking', true, 1800));
        expect(r.w.store.files.keys, contains('talk/$id.ogg'));
        r.todos.took = const Duration(seconds: 1);
        r.t.elapse(const Duration(milliseconds: 400));
        final mid = r.row(id);
        expect((mid['st'], mid['heard'], mid['acting'], mid['audio']), ('thinking', '明天三点交报告', true, null));
        expect((mid['undo'] as List).single, containsPair('kind', 'dropTodo'), reason: '动手之前先存好怎么撤');
        expect(r.todos.all, hasLength(3));
        r.t.elapse(const Duration(seconds: 2));
        final done = r.row(id);
        expect((done['st'], done['head'], done['acting'], done['owed']), ('done', '交报告', null, null));
        expect(r.w.store.files.keys.where((k) => k.startsWith('talk/')), isEmpty);
      }),
    );
    test(
      '存声音和存条目之间被杀掉，留下没主的声音：启动时清掉',
      () => rig(
        (r) {
          expect(r.w.store.files.keys, unorderedEquals(['talk/tk-9.ogg', 'talk.json']), reason: '有条目认得它的留着');
        },
        before: (r) {
          r.w.store.files['talk/tk-8.ogg'] = Uint8List(10);
          r.w.store.files['talk/tk-9.ogg'] = Uint8List(10);
          r.w.store.files['talk.json'] = utf8.encode(
            jsonEncode({
              'v': 1,
              'items': [
                {'id': 'tk-9', 'at': 1795672800000, 'st': 'failed', 'head': '没听清', 'audio': true},
              ],
            }),
          );
        },
      ),
    );
    test(
      '最多留 200 条，旧的让位',
      () => rig((r) {
        final first = r.type('今天几号').id;
        askMany(r, 200);
        expect(r.list, hasLength(200));
        expect(r.disk, hasLength(200));
        expect(r.list.any((e) => e.id == first), isFalse);
        expect(r.list.first.at.isAfter(r.list.last.at), isTrue, reason: '新的在前');
      }, connect: false),
    );
    test(
      '没听成的声音最多留 20 份',
      () => rig((r) {
        r.w.hub.stt = null;
        for (var i = 0; i < 25; i++) {
          r.say('');
        }
        expect(r.w.store.files.keys.where((k) => k.endsWith('.ogg')), hasLength(20));
        expect(r.list, hasLength(20), reason: '没有字也没有声音的，留着也没用');
        expect(r.list.every((e) => e.canAgain), isTrue);
      }),
    );
  });

  group('同步到背夹主页', () {
    test(
      '问一行、答一行，带着标题和入口',
      () => rig((r) {
        r.say('明天有什么会');
        expect(
          [for (final l in r.board.values) l.toJson()],
          [
            {'id': 'rq-1q', 'at': toSec(kNow), 'who': 'me', 'text': '明天有什么会'},
            {
              'id': 'rq-1',
              'at': toSec(kNow),
              'who': 'ai',
              'text': '明天就这一件。地点：南山智园。',
              'head': '10:00 · 客户拜访',
              'link': {'label': '看日程', 'run': 'open_phone', 'arg': 'event:e3'},
            },
          ],
        );
      }),
    );
    test(
      '最近 30 行，从早到晚，一次最多 8 行',
      () => rig((r) {
        askMany(r, 20);
        expect(r.w.bus.log, isEmpty);
        r.up();
        final sent = r.w.bus.sent<TalkPutReq>().toList();
        expect([for (final q in sent) q.items.length], [8, 8, 8, 6]);
        final all = [for (final q in sent) ...q.items];
        expect(all.last.id, r.top.id);
        for (var i = 1; i < all.length; i++) {
          expect(all[i].at, greaterThanOrEqualTo(all[i - 1].at));
        }
      }, connect: false),
    );
    test(
      '没变的不重发；背夹重启过、App 重启过就全部重发',
      () => rig((r) {
        askMany(r, 3);
        int lines(Rig r) => r.w.bus.sent<TalkPutReq>().fold(0, (n, q) => n + q.items.length);
        expect(lines(r), 6);
        r
          ..down()
          ..up();
        expect(lines(r), 6);
        r.down();
        r.w.bus.state = PushState.fromJson({...fakeState().toJson(), 'boot_id': 2});
        r.up();
        expect(lines(r), 12);
        expect(lines(r.restart()), 6);
      }),
    );
    test(
      '发到一半断了，连上接着补剩下的',
      () => rig((r) {
        askMany(r, 10);
        var n = 0;
        r.w.bus.on_<TalkPutReq>(
          (q) => ++n == 2 ? throw const BrainError('断了', code: ClipError.linkLost) : const Ack(),
        );
        r
          ..up()
          ..down()
          ..up();
        final sent = [for (final q in r.w.bus.sent<TalkPutReq>()) q.items.first.id];
        expect(sent, hasLength(4));
        expect(sent[1], sent[2], reason: '没送到的那一批重送，送到过的不重送');
      }, connect: false),
    );
    test(
      '还在想的不发，免得主页上多一句没有下文的',
      () => rig((r) {
        r.todos.took = const Duration(seconds: 5);
        r.type('明天三点交报告', wait: const Duration(seconds: 1));
        expect(r.board.values.where((l) => l.who == ETalkWho.ai), isEmpty);
        r.t.elapse(const Duration(seconds: 6));
        expect(r.board[r.top.id]!.head, '交报告');
      }),
    );
  });

  group('删一条', () {
    test(
      '「记录」里那份一起删，背夹上那行盖成「已删除」',
      () => rig((r) {
        r.say('明天有什么会');
        final kept = r.records.saved.single.rec.id;
        r.run(() => r.m.remove('rq-1'));
        expect(r.list, isEmpty);
        expect(r.disk, isEmpty);
        expect(r.records.removed, [kept]);
        for (final id in ['rq-1', 'rq-1q']) {
          expect((r.board[id]!.who, r.board[id]!.text, r.board[id]!.head), (ETalkWho.sys, '已删除', null));
        }
        r.run(() => r.m.remove('rq-1'));
        expect(r.fail(() => r.m.press('rq-1', 0)).code, 'gone');
      }),
    );
    test(
      '没连着时删的：App 重启过，连上照样盖掉',
      () => rig((r) {
        r.say('明天有什么会');
        r.down();
        r.run(() => r.m.remove('rq-1'));
        final again = r.restart();
        expect(again.board['rq-1']!.text, '已删除');
        final n = again.w.bus.log.length;
        again
          ..down()
          ..up();
        expect(again.w.bus.log, hasLength(n), reason: '盖过一次就够了');
      }),
    );
    test(
      '闪记是另一样东西，删对话不删它',
      () => rig((r) {
        r.say('记一下客户说合同下周给');
        r.run(() => r.m.remove('rq-1'));
        expect(r.records.removed, isEmpty);
        expect(r.records.saved, hasLength(1));
      }),
    );
    test(
      '正在想的时候删：后面不办了，也不会又冒出来',
      () => rig((r) {
        r.calls([
          ('add_todo', {'title': '交材料'}),
        ]);
        final id = r.run(() => r.m.ask('材料那个你给我盯着点要交的'));
        r.t.elapse(const Duration(milliseconds: 100));
        r.run(() => r.m.remove(id));
        r.t.elapse(const Duration(seconds: 5));
        expect(r.list, isEmpty);
        expect(r.disk, isEmpty);
        expect(r.todos.drafts, isEmpty);
        expect(r.w.bus.busyBy, isEmpty);
      }),
    );
  });

  group('再办一次', () {
    test(
      '没办成的在原地重来',
      () => rig((r) {
        r.thinks((_) => throw svcErr(ServiceErr.offline, '手机没连上网。连上网再说一遍。'));
        r.say('给我讲讲下午那摊子事');
        final n = r.puts().length;
        r.calls([
          ('ask_agenda', {'day_words': '下午'}),
        ]);
        r.run(() => r.m.again('rq-1'));
        r.t.elapse(const Duration(seconds: 2));
        expect([for (final e in r.list) (e.id, e.st, e.head)], [('rq-1', TalkSt.done, '14:30 · 产品评审')]);
        expect(r.puts(), hasLength(n), reason: '在手机上按的，只在手机上看');
        expect(r.board['rq-1']!.head, '14:30 · 产品评审', reason: '主页的对话还是要跟着变');
      }),
    );
    test(
      '办成过的另起一条，原来那条留着',
      () => rig((r) {
        r.say('明天有什么会');
        r.w.agenda.events.value = const [];
        r.run(() => r.m.again('rq-1'));
        r.t.elapse(const Duration(seconds: 2));
        expect([for (final e in r.list) e.head], ['明天没有日程', '10:00 · 客户拜访']);
        expect(r.list[0].id, isNot(r.list[1].id));
        expect(r.list[0].heard, r.list[1].heard);
      }),
    );
    test(
      '正在办、等着确认的不给',
      () => rig((r) {
        r.trips.after = ride(ERideSt.estimate, direct: true);
        r.say('帮我打个车去虹桥机场');
        expect(r.top.canAgain, isFalse);
        expect(r.fail(() => r.m.again('rq-1')).code, 'no_again');
      }),
    );
    test(
      '声音文件没了：说清楚要重说',
      () => rig((r) {
        r.w.hub.stt = null;
        r.say('');
        r.w.store.files.remove('talk/rq-1.ogg');
        r.run(() => r.m.again('rq-1'));
        r.t.elapse(const Duration(seconds: 1));
        expect(r.row('rq-1')['head'], '声音已经不在了');
      }),
    );
  });

  group('别的模块说的话', () {
    test(
      '手机和背夹上都有，按入口能去',
      () => rig((r) {
        r.run(
          () => r.w.k.talk.say(
            '明天 08:00 出发。',
            head: '已叫车去虹桥机场',
            link: const ClipButton(label: '看录音', run: ERun.openPhone, arg: 'rec:r1'),
          ),
        );
        expect(
          (r.top.head, r.top.body, r.top.st, r.top.canAgain),
          ('已叫车去虹桥机场', '明天 08:00 出发。', TalkSt.done, false),
        );
        expect((r.board[r.top.id]!.who, r.board[r.top.id]!.head), (ETalkWho.ai, '已叫车去虹桥机场'));
        r.run(() => r.m.press(r.top.id, 0));
        expect((r.acts.runs.single.run, r.acts.runs.single.arg), (ERun.openPhone, 'rec:r1'));
      }),
    );
    test(
      '打不开就说为什么；要在背夹上按的说清楚',
      () => rig((r) {
        r.acts.on(ERun.openPhone, (a) => a.put(EActSt.failed, text: '这条录音已经删掉了。'));
        r.run(
          () => r.w.k.talk.say(
            '好了',
            link: const ClipButton(label: '看录音', run: ERun.openPhone, arg: 'rec:r1'),
          ),
        );
        expect(r.fail(() => r.m.press(r.top.id, 0)).text, '这条录音已经删掉了。');
        r.run(
          () => r.w.k.talk.say(
            '来看看',
            link: const ClipButton(
              label: '翻到那页',
              do_: ClipAction(type: EActionType.none),
            ),
          ),
        );
        expect(r.fail(() => r.m.press(r.top.id, 0)).code, 'on_clip');
      }),
    );
    test(
      '空的不记；太长的截短',
      () => rig((r) {
        r.run(() => r.w.k.talk.say(' \n'));
        expect(r.list, isEmpty);
        r.run(() => r.w.k.talk.say('长' * 2000, head: '头' * 200));
        expect(r.board[r.top.id]!.text.length, 120);
      }),
    );
  });

  group('存不下、存坏了', () {
    test(
      '手机空间满了：照样办，说一声；腾出来以后一起补存',
      () => rig((r) {
        r.w.store.broken = true;
        expect(r.say('明天三点交报告').head, '交报告');
        expect(r.say('明天有什么会').head, '10:00 · 客户拜访');
        expect(r.list, hasLength(2));
        expect(r.disk, isEmpty);
        expect((r.w.k.banner.value!.title, r.w.k.banner.value!.level), ('刚才的对话没存上', Level.warn));
        r.w.k.banner.value = null;
        r.say('明天有什么会');
        expect(r.w.k.banner.value, isNull, reason: '连着说几句不用弹几次');
        r.w.store.broken = false;
        r.say('明天有什么会');
        expect(r.disk, hasLength(4));
      }),
    );
    test('整个文件是乱的：当没有，接着能用', () {
      for (final junk in ['', 'not json', '[]', '{"items": 3}', '{"items": {}, "shown": 1, "gone": []}']) {
        rig((r) {
          expect(r.list, isEmpty);
          expect(r.say('明天三点交报告').head, '交报告');
          expect(r.disk, hasLength(1));
        }, before: (r) => r.w.store.files['talk.json'] = utf8.encode(junk));
      }
    });
    test('有几条是乱的：看得懂的留着', () {
      const good = {'id': 'tk-1', 'at': 1795672800000, 'st': 'done', 'heard': '明天有什么会', 'head': '没有'};
      rig(
        (r) {
          expect([for (final e in r.list) e.heard], ['明天有什么会', '明天有什么会']);
          expect(r.list[1].buttons, isEmpty);
        },
        before: (r) => r.w.store.files['talk.json'] = utf8.encode(
          jsonEncode({
            'v': 1,
            'items': [
              good,
              null,
              3,
              'x',
              {},
              {...good, 'id': '../../etc/passwd'},
              {...good, 'id': 'tk-2', 'at': '昨天'},
              {...good, 'id': 'tk-3', 'st': '没见过的状态'},
              {
                ...good,
                'id': 'tk-4',
                'btns': ['x', 3],
                'undo': [
                  {'kind': '没见过'},
                  'x',
                ],
                'link': 5,
                'done_at': 'x',
              },
            ],
          }),
        ),
      );
    });
  });

  test(
    '手机时间往回跳一小时：顺序不乱，刚加的照样能撤',
    () => rig((r) {
      r.say('明天有什么会');
      r.say('加个待办买鸡蛋', wait: const Duration(seconds: 1));
      r.w.skew = const Duration(hours: -1);
      r.t.elapse(const Duration(seconds: 1));
      expect(r.top.canUndo, isTrue);
      r.run(() => r.m.undo(r.top.id));
      expect(r.todos.all, hasLength(3));
      r.say('今天几号');
      expect([for (final e in r.list) e.heard], ['今天几号', '加个待办买鸡蛋', '明天有什么会']);
    }),
  );

  group('清空手机数据', () {
    test(
      '盘上、内存里、路上的都没了，还能接着用',
      () => rig((r) {
        r.w.hub.stt = null;
        r.say('');
        r.w.hub.stt = r.stt;
        r.say('明天三点交报告');
        r.hears('明天有什么会');
        final id = r.hold();
        r.voice(id);
        r.letGo(id);
        // 还在识别的时候按了清空。
        r.run(r.m.wipe);
        r.run(r.w.store.wipe);
        final sent = r.w.bus.log.length;
        r.t.elapse(const Duration(minutes: 10));
        expect(r.list, isEmpty);
        expect(r.w.store.files, isEmpty, reason: '后到的结果不能又写回去');
        expect(r.w.bus.log, hasLength(sent));
        expect(r.w.bus.busyBy, isEmpty);
        r.restart();
        expect(r.say('明天三点交报告').head, '交报告');
        expect(r.disk, hasLength(1));
      }),
    );
    test(
      '倒计时也停了：等确认的不会五分钟后又冒出来',
      () => rig((r) {
        r.trips.after = ride(ERideSt.estimate, direct: true);
        r.say('帮我打个车去虹桥机场');
        r.run(r.m.wipe);
        r.run(r.w.store.wipe);
        r.t.elapse(const Duration(minutes: 6));
        expect(r.w.store.files, isEmpty);
        expect(r.list, isEmpty);
      }),
    );
  });

  test(
    '解绑：听到一半的不要了，在办的办完；换一台背夹从头同步',
    () => rig((r) {
      r.say('明天有什么会');
      r.todos.took = const Duration(seconds: 3);
      r.hears('加个待办买鸡蛋');
      final a = r.hold();
      r.voice(a);
      r.letGo(a);
      r.t.elapse(const Duration(seconds: 1));
      final b = r.hold();
      final before = r.puts().length;
      // link 模块先断开，再挨个叫 unbound()。
      r.down();
      r.run(r.m.unbound);
      r.t.elapse(const Duration(seconds: 10));
      expect(r.todos.all.last.title, '买鸡蛋');
      expect(r.puts(), hasLength(before), reason: '没有背夹可告诉了');
      expect(r.entry(a).st, TalkSt.done);
      expect(r.list.any((e) => e.id == b), isFalse);
      expect(r.w.bus.busyBy, isEmpty);

      final n = r.w.bus.sent<TalkPutReq>().length;
      r.up();
      expect(r.puts(), hasLength(before), reason: '上一台欠着的不补给新的');
      expect(
        [for (final q in r.w.bus.sent<TalkPutReq>().skip(n)) ...q.items.map((l) => l.id)],
        ['rq-1q', 'rq-1', '${a}q', a],
      );
    }),
  );

  test(
    '停掉以后不留定时器',
    () => rig((r) {
      r.trips.after = ride(ERideSt.estimate, direct: true);
      r.say('帮我打个车去虹桥机场');
      r.say('加个待办买鸡蛋', wait: const Duration(seconds: 1));
      r.hold();
      r.m.stop();
      r.t.flushMicrotasks();
      expect(r.t.pendingTimers, isEmpty);
    }),
  );

  test(
    '别人塞进来的怪东西撑不坏：超长的标题、编号、页名',
    () => rig((r) {
      r.w.agenda.events.value = [event('e1', '会' * 5000, DateTime(2026, 11, 26, 15), place: '楼' * 5000)];
      r.w.bus.push(
        PushAiBegin(
          reqId: '怪' * 300,
          stream: 1,
          kind: EVoiceKind.ask,
          page: 'p' * 5000,
          cardId: 'c' * 5000,
          eventId: '',
          at: -5,
        ),
      );
      r.hears('今天有什么会');
      r.w.bus.voices[1]!.add(Uint8List(4000));
      for (var i = 0; i < 30; i++) {
        r.w.bus.voices[1]!.add(Uint8List(60));
      }
      r.w.bus.voices[1]!.close();
      r.letGo('怪' * 300, ms: 1 << 30);
      r.t.elapse(const Duration(seconds: 3));
      expect(r.top.head, startsWith('15:00 · 会会会'));
      expect(utf8.encode(r.puts().last.head!).length, lessThanOrEqualTo(96));
      expect(r.row(r.top.id)['page'], hasLength(16));
      expect(r.row(r.top.id)['card'], isNull);
      expect(r.row(r.top.id)['ms'], lessThanOrEqualTo(61000));
    }),
  );
}

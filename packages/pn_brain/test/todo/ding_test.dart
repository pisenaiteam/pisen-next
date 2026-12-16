/// 另存到钉钉：什么时候写、写什么、写不成怎么办、那边改了怎么办、列表上怎么说。
library;

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/todo/names.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

const _on = Prefs(todoWriter: TodoWriter.dingtalk);

void main() {
  void go(String name, void Function(FakeAsync t, Rig r, Ding d) f, {Prefs prefs = _on}) => test(
    name,
    () => fakeAsync((t) {
      final r = Rig(t, prefs: prefs), d = Ding();
      r.w.hub
        ..todos = d
        ..changed(ServiceId.dingtalk);
      t.flushMicrotasks();
      f(t, r, d);
    }),
  );
  (Level, String) face(Rig r, String id) => (r.item(id).remoteLevel, r.item(id).remoteText);
  const linked = (Level.ok, '已写进钉钉');

  group('写出去', () {
    go('标题、截止、重要不重要照写；写好以前是「正在写」；结果存了盘', (t, r, d) {
      final id = r.add('给王敏发合同', due: DateTime(2026, 11, 26, 18), important: true);
      expect(face(r, id), (Level.busy, '正在写进钉钉'));
      expect(r.item(id).remote, TodoWriter.dingtalk);
      t.elapse(const Duration(seconds: 2));
      expect(d.made, [(title: '给王敏发合同', due: DateTime(2026, 11, 26, 18), priority: 30)]);
      expect(face(r, id), linked);
      expect(face(r.restart(), id), linked);
    });
    go('只有日子的写到那天 23:59，没有时间的不带时间，普通的是 20', (t, r, d) {
      r
        ..add('甲', due: DateTime(2026, 11, 27), allDay: true)
        ..add('乙');
      t.elapse(const Duration(seconds: 3));
      expect(d.made.map((m) => (m.title, m.due, m.priority)), [
        ('甲', DateTime(2026, 11, 27, 23, 59), 20),
        ('乙', null, 20),
      ]);
    });
    go('会议里来的：标题原样写，不带来源', (t, r, d) {
      final src = TodoSrc(type: ESrcType.minutes, ref: 'r261126-1400-7f3a');
      r.run(() => r.m.add(const TodoDraft('补测试报告'), id: 'mt-261126-1400-7f3a-0', src: src, from: '产品评审'));
      t.elapse(const Duration(seconds: 2));
      expect(d.made.single.title, '补测试报告');
      expect(r.item('mt-261126-1400-7f3a-0').from, '产品评审');
    });
    go('背夹上新建的也写', (t, r, d) {
      r.up();
      final s = sec(r.now);
      r.clip.edit(
        Todo(
          id: 'td-1',
          title: '背夹上说的',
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
      expect(d.made.single.title, '背夹上说的');
    });
    go('没开另存的不写，也不说什么；打开以后，新加的才写', (t, r, d) {
      final a = r.add('以前的');
      expect((r.item(a).remote, r.item(a).remoteText), (null, ''));
      r.w.k.prefs.value = _on;
      t.flushMicrotasks();
      r.add('后来的');
      t.elapse(const Duration(minutes: 5));
      expect(d.made.map((m) => m.title), ['后来的']);
      expect(r.item(a).remote, isNull);
    }, prefs: const Prefs());
    go('没写出去就做完、删掉的，不写了', (t, r, d) {
      d.failCreate.add(svcErr(ServiceErr.upstream));
      final a = r.add('甲');
      t.elapse(const Duration(seconds: 3));
      r.run(() => r.api.setDone(a, true));
      final b = r.add('乙');
      r.run(() => r.api.remove(b));
      t.elapse(const Duration(hours: 2));
      expect(d.made, isEmpty);
      expect(face(r, a), (Level.plain, ''));
    });
    go('后来改了标题，钉钉那边跟不过去，照实说；改回来就不说了', (t, r, d) {
      final id = r.add('甲');
      t.elapse(const Duration(seconds: 2));
      r.run(() => r.api.edit(id, const TodoDraft('乙')));
      expect(face(r, id), (Level.plain, '已写进钉钉，后来改的没跟过去'));
      r.run(() => r.api.edit(id, const TodoDraft('甲')));
      expect(face(r, id), linked);
      t.elapse(const Duration(minutes: 5));
      expect(d.made, hasLength(1));
    });
    go('埋点：步骤名、用了多久、待办编号；没有标题', (t, r, d) {
      final id = r.add('给王敏发合同');
      t.elapse(const Duration(seconds: 2));
      final s = r.traces(TraceName.todoCloud).single;
      expect((s.ok, s.s, s.a! >= 100), (true, id, true));
      expect('${r.w.trace.steps}', isNot(contains('王敏')));
    });
  });

  group('写不成', () {
    go('隔 1、5、30 分钟再试；列表上说「还没写进钉钉」；成了就改过来', (t, r, d) {
      d.failCreate.addAll([for (var i = 0; i < 3; i++) svcErr(ServiceErr.upstream)]);
      final id = r.add('甲');
      int left() => d.failCreate.length;
      t.elapse(const Duration(seconds: 2));
      expect((left(), face(r, id)), (2, (Level.warn, '还没写进钉钉')));
      t.elapse(const Duration(seconds: 57));
      expect(left(), 2);
      t.elapse(const Duration(seconds: 5));
      expect(left(), 1);
      t.elapse(const Duration(minutes: 4, seconds: 50));
      expect(left(), 1);
      t.elapse(const Duration(seconds: 15));
      expect(left(), 0);
      t.elapse(const Duration(minutes: 29, seconds: 40));
      expect(d.made, isEmpty);
      t.elapse(const Duration(seconds: 30));
      expect((d.made.length, face(r, id)), (1, linked));
      final bad = r.traces(TraceName.todoCloud).first;
      expect((bad.ok, bad.s), (false, 'upstream'));
    });
    go('一条写坏了不耽误别的', (t, r, d) {
      d.failCreate.add(svcErr(ServiceErr.badRequest));
      final a = r.add('甲'), b = r.add('乙');
      t.elapse(const Duration(seconds: 5));
      expect((face(r, a), face(r, b)), ((Level.warn, '还没写进钉钉'), linked));
    });
    go('断网：整个歇着，不一条一条去碰；回到 App 马上再试', (t, r, d) {
      d.failCreate.addAll([for (var i = 0; i < 9; i++) svcErr(ServiceErr.offline)]);
      for (var i = 0; i < 5; i++) {
        r.add('第 $i 条');
      }
      t.elapse(const Duration(seconds: 30));
      expect(d.failCreate, hasLength(8));
      d.failCreate.clear();
      r.w.host.frontC.add(true);
      t.elapse(const Duration(seconds: 10));
      expect(d.made, hasLength(4), reason: '碰过壁的那一条自己还要等满 1 分钟');
      t.elapse(const Duration(minutes: 1));
      expect(d.made, hasLength(5));
    });
    go('一直断网一天：次数有限，不猛试', (t, r, d) {
      d.failCreate.addAll([for (var i = 0; i < 500; i++) svcErr(ServiceErr.offline)]);
      r.add('甲');
      t.elapse(const Duration(days: 1));
      expect(500 - d.failCreate.length, inInclusiveRange(45, 60));
    });
    go('授权过期：列表里说清去哪里；重新授权后自己接着写', (t, r, d) {
      final a = r.add('甲');
      t.elapse(const Duration(seconds: 2));
      r.w.hub.states[ServiceId.dingtalk] = const ServiceState(ServicePhase.needAuth);
      r.w.hub.changed(ServiceId.dingtalk);
      final b = r.add('乙'), looks = d.lists;
      t.elapse(const Duration(hours: 3));
      expect(face(r, b), (Level.warn, '钉钉授权过期了，去「连接与授权」重新连上'));
      expect(face(r, a), linked, reason: '写进去了的还是写进去了');
      expect((d.made.length, d.lists), (1, looks), reason: '过期了就别再去碰');
      r.w.hub.states[ServiceId.dingtalk] = const ServiceState(ServicePhase.ok);
      r.w.hub.changed(ServiceId.dingtalk);
      t.elapse(const Duration(seconds: 3));
      expect((d.made.length, face(r, b)), (2, linked));
    });
    test('钉钉还没连：先留在手机里；连上以后补写', () {
      fakeAsync((t) {
        final r = Rig(t, prefs: _on), d = Ding();
        final id = r.add('甲');
        t.elapse(const Duration(hours: 1));
        expect(face(r, id), (Level.plain, '还没连钉钉，先留在手机里'));
        r.w.hub
          ..todos = d
          ..changed(ServiceId.dingtalk);
        t.elapse(const Duration(seconds: 3));
        expect((d.made.length, face(r, id)), (1, linked));
      });
    });
    go('中途关掉另存：没写的停下，写过的说清楚不再跟着变；再打开接着写', (t, r, d) {
      final a = r.add('甲');
      t.elapse(const Duration(seconds: 2));
      d.failCreate.add(svcErr(ServiceErr.upstream));
      final b = r.add('乙');
      t.elapse(const Duration(seconds: 2));
      final looks = d.lists;
      r.w.k.prefs.value = const Prefs();
      t.elapse(const Duration(hours: 2));
      expect((face(r, a), r.item(b).remote), ((Level.plain, '已写进钉钉，之后不再跟着变'), null));
      expect((d.made.length, d.lists), (1, looks));
      r.w.k.prefs.value = _on;
      t.elapse(const Duration(seconds: 5));
      expect(face(r, b), linked);
    });
  });

  group('发出去了没等到回话', () {
    go('建成了的：先去找，找到就认下来，不再建第二条', (t, r, d) {
      d.loseReply = true;
      final id = r.add('甲', due: DateTime(2026, 11, 26, 18));
      t.elapse(const Duration(seconds: 2));
      expect((d.items.length, face(r, id)), (1, (Level.busy, '正在写进钉钉')));
      t.elapse(const Duration(minutes: 2));
      expect((d.made.length, face(r, id)), (1, linked));
      r.run(() => r.api.setDone(id, true));
      t.elapse(const Duration(seconds: 15));
      expect(d.ticks, [('rt1', true)], reason: '认下来的编号是对的');
    });
    go('没建成的：找不到再建一次', (t, r, d) {
      d.failCreate.add(
        const ServiceException(ServiceId.dingtalk, ServiceErr.timeout, '钉钉没回话', maybeDone: true),
      );
      final id = r.add('甲');
      t.elapse(const Duration(minutes: 3));
      expect((d.made.length, face(r, id)), (1, linked));
    });
    go('标题一样的两条都没等到回话：各认各的', (t, r, d) {
      final a = r.add('喝水');
      d.loseReply = true;
      t.elapse(const Duration(seconds: 2));
      d.loseReply = true;
      final b = r.add('喝水');
      t.elapse(const Duration(minutes: 8));
      expect((d.made.length, face(r, a), face(r, b)), (2, linked, linked));
      expect(
        {
          for (final i in [a, b]) (r.row(i)['ding'] as Map)['id'],
        },
        {'rt1', 'rt2'},
      );
    });
    go('那边条数太多，找不全：不再建，请用户自己看一眼', (t, r, d) {
      d
        ..loseReply = true
        ..others = 500;
      final id = r.add('甲');
      // 找的时候它不在前 500 条里。
      t.elapse(const Duration(seconds: 2));
      d.items.clear();
      t.elapse(const Duration(hours: 3));
      expect((d.made.length, face(r, id)), (1, (Level.warn, '不确定写没写进钉钉，打开钉钉看一眼')));
    });
    test('发到一半 App 被系统关了：重启后先找再说', () {
      fakeAsync((t) {
        final r = Rig(t, prefs: _on), d = Ding();
        r.w.hub
          ..todos = d
          ..changed(ServiceId.dingtalk);
        final id = r.add('甲');
        // 一秒后发出去，还没回话就关掉。
        t.elapse(const Duration(milliseconds: 1050));
        expect((r.row(id)['ding'] as Map)['state'], 'asking');
        final r2 = r.restart();
        t.elapse(const Duration(minutes: 3));
        expect((d.made.length, d.items.length, face(r2, id)), (1, 1, linked));
      });
    });
  });

  group('勾选', () {
    go('手机上做完：等能撤销的 10 秒过了再告诉钉钉；点开也告诉', (t, r, d) {
      final id = r.add('甲');
      t.elapse(const Duration(seconds: 2));
      r.run(() => r.api.setDone(id, true));
      expect(face(r, id), (Level.busy, '正在告诉钉钉'));
      t.elapse(const Duration(seconds: 9));
      expect(d.ticks, isEmpty);
      t.elapse(const Duration(seconds: 3));
      expect(d.ticks, [('rt1', true)]);
      expect(face(r, id), linked);
      r.run(() => r.api.setDone(id, false));
      t.elapse(const Duration(seconds: 3));
      expect(d.ticks.last, ('rt1', false));
    });
    go('10 秒内撤销：钉钉那边什么都没发生', (t, r, d) {
      final id = r.add('甲');
      t.elapse(const Duration(seconds: 2));
      r.run(() => r.api.setDone(id, true));
      t.elapse(const Duration(seconds: 5));
      r.run(r.api.undo);
      t.elapse(const Duration(minutes: 1));
      expect(d.ticks, isEmpty);
      expect(face(r, id), linked);
    });
    go('告诉不到：说清楚哪边没变，过一会儿再试', (t, r, d) {
      final id = r.add('甲');
      t.elapse(const Duration(seconds: 2));
      d.failTick.add(svcErr(ServiceErr.upstream));
      r.run(() => r.api.setDone(id, true));
      t.elapse(const Duration(seconds: 15));
      expect(face(r, id), (Level.warn, '钉钉那边还没勾上'));
      t.elapse(const Duration(seconds: 65));
      expect((d.items['rt1']!.done, face(r, id)), (true, linked));
      d.failTick.add(svcErr(ServiceErr.upstream));
      r.run(() => r.api.setDone(id, false));
      t.elapse(const Duration(seconds: 5));
      expect(face(r, id), (Level.warn, '钉钉那边还没改回来'));
    });
    go('那边说没有这一条：不再试', (t, r, d) {
      final id = r.add('甲');
      t.elapse(const Duration(seconds: 2));
      d.failTick.addAll([svcErr(ServiceErr.notFound), svcErr(ServiceErr.notFound)]);
      r.run(() => r.api.setDone(id, true));
      t.elapse(const Duration(hours: 5));
      expect((d.failTick.length, face(r, id)), (1, (Level.plain, '钉钉里已经没有这条了')));
    });
    go('重复的：下一次也写一条新的', (t, r, d) {
      final id = r.add('喝水', due: DateTime(2026, 11, 26, 15), repeat: ERepeat.daily);
      t.elapse(const Duration(seconds: 2));
      r.run(() => r.api.setDone(id, true));
      t.elapse(const Duration(seconds: 15));
      expect(d.made.map((m) => m.due), [DateTime(2026, 11, 26, 15), DateTime(2026, 11, 27, 15)]);
      expect(d.ticks, [('rt1', true)]);
    });
  });

  group('那边改了', () {
    /// 写好一条，再过 [m] 分钟。
    String one(FakeAsync t, Rig r, {int m = 3, ERepeat repeat = ERepeat.none}) {
      final id = r.add('甲', due: DateTime(2026, 11, 27, 15), repeat: repeat);
      t.elapse(Duration(minutes: m));
      return id;
    }

    go('在钉钉里勾了：一刻钟内拉回来；背夹也跟着变；不再反过来告诉钉钉', (t, r, d) {
      r.up();
      final id = one(t, r);
      d.tick('rt1', true);
      t.elapse(const Duration(minutes: 16));
      expect(r.item(id).todo.state, ETodoState.done);
      expect(r.clip.have[id]!.state, ETodoState.done);
      expect(face(r, id), linked);
      t.elapse(const Duration(hours: 1));
      expect(d.ticks, isEmpty);
    });
    go('又在钉钉里取消了：也拉回来', (t, r, d) {
      final id = one(t, r);
      d.tick('rt1', true);
      t.elapse(const Duration(minutes: 16));
      d.tick('rt1', false);
      t.elapse(const Duration(minutes: 16));
      expect((r.item(id).todo.state, r.item(id).todo.doneAt), (ETodoState.open, null));
    });
    go('重复的在钉钉里勾了：手机照样建下一次，也写过去', (t, r, d) {
      final id = one(t, r, repeat: ERepeat.daily);
      d.tick('rt1', true);
      t.elapse(const Duration(minutes: 17));
      expect(
        [for (final i in r.api.items.value) (i.todo.id, i.todo.state)],
        [('$id-20261128', ETodoState.open), (id, ETodoState.done)],
      );
      expect(d.made, hasLength(2));
    });
    go('回到 App 马上看一次，一分钟里只看一次', (t, r, d) {
      final id = one(t, r);
      final before = d.lists;
      d.tick('rt1', true);
      for (var i = 0; i < 5; i++) {
        r.w.host.frontC.add(true);
        t.elapse(const Duration(seconds: 2));
      }
      expect((d.lists - before, r.item(id).todo.state), (1, ETodoState.done));
    });
    go('手机刚写过的两分钟内，查回来的旧样子不算数', (t, r, d) {
      final id = one(t, r, m: 20);
      r.run(() => r.api.setDone(id, true));
      t.elapse(const Duration(seconds: 12));
      expect(d.ticks, hasLength(1));
      // 钉钉的清单还没更新。
      d.tick('rt1', false);
      r.w.host.frontC.add(true);
      t.elapse(const Duration(seconds: 3));
      expect(r.item(id).todo.state, ETodoState.done);
    });
    go('查的时候手机正好也勾了：以手机刚勾的为准', (t, r, d) {
      final id = one(t, r);
      r.run(() => r.api.setDone(id, true));
      r.w.host.frontC.add(true);
      t.elapse(const Duration(seconds: 3));
      expect(r.item(id).todo.state, ETodoState.done, reason: '那边没勾不等于那边取消了');
      t.elapse(const Duration(seconds: 12));
      expect(d.items['rt1']!.done, isTrue);
    });
    go('那边删了：连着两次没找到才算；手机上的还在；又出现了就接上', (t, r, d) {
      final id = one(t, r);
      final kept = d.items.remove('rt1')!;
      t.elapse(const Duration(minutes: 15));
      expect(face(r, id), linked);
      t.elapse(const Duration(minutes: 16));
      expect(face(r, id), (Level.plain, '钉钉里已经没有这条了'));
      expect(r.item(id).todo.state, ETodoState.open);
      r.run(() => r.api.setDone(id, true));
      t.elapse(const Duration(minutes: 1));
      expect(d.ticks, isEmpty);
      d.items['rt1'] = kept;
      r.add('乙');
      t.elapse(const Duration(minutes: 16));
      expect(face(r, id), linked);
      expect(d.ticks, [('rt1', true)]);
    });
    go('清单没拉全（到了 500 条）：找不到不算删', (t, r, d) {
      final id = one(t, r);
      d.items.remove('rt1');
      d.others = 500;
      t.elapse(const Duration(hours: 2));
      expect(face(r, id), linked);
    });
    go('手机上删了：钉钉删不掉，「最近删除」里说清楚', (t, r, d) {
      final id = one(t, r);
      r.run(() => r.api.remove(id));
      final x = r.api.deleted.value.single;
      expect((x.remoteLevel, x.remoteText), (Level.plain, '钉钉里那条还在，要去钉钉里删'));
      t.elapse(const Duration(hours: 1));
      expect(d.ticks, isEmpty);
      r.run(() => r.api.restore(id));
      expect((d.made.length, face(r, id)), (1, linked), reason: '找回来接着用那一条');
    });
    go('看不成：记一笔，歇一会儿再看；手机上的不动', (t, r, d) {
      final id = one(t, r);
      d.failList.addAll([for (var i = 0; i < 9; i++) svcErr(ServiceErr.timeout)]);
      t.elapse(const Duration(hours: 1));
      expect(9 - d.failList.length, inInclusiveRange(3, 5));
      expect(r.item(id).todo.state, ETodoState.open);
      final s = r.traces(kTracePull).first;
      expect((s.ok, s.s), (false, 'timeout'));
    });
    go('做完三天以上的不再去看', (t, r, d) {
      final id = one(t, r);
      r.run(() => r.api.setDone(id, true));
      t.elapse(const Duration(days: 4));
      final n = d.lists;
      t.elapse(const Duration(days: 1));
      expect(d.lists, n);
    });
    go('手机的钟往回跳：过一会儿照样写、照样看', (t, r, d) {
      one(t, r);
      r.w.skew = const Duration(days: -30);
      r.add('乙');
      t.elapse(const Duration(seconds: 3));
      expect(d.made, hasLength(2));
      final n = d.lists;
      d.tick('rt1', true);
      t.elapse(const Duration(hours: 1));
      expect(d.lists, greaterThan(n));
      expect(r.api.items.value.where((i) => i.todo.state == ETodoState.done), hasLength(1));
    });
  });

  go('清空手机数据：正在写的写完就算了，不会冒出来', (t, r, d) {
    r.add('甲');
    t.elapse(const Duration(milliseconds: 1050));
    r.run(r.m.wipe);
    r.w.store.files.clear();
    t.elapse(const Duration(hours: 1));
    expect(r.api.items.value, isEmpty);
    expect(r.w.store.files, isEmpty);
    r.add('新的');
    t.elapse(const Duration(seconds: 3));
    expect(r.titles, ['新的']);
    expect(d.made.last.title, '新的');
  });
}

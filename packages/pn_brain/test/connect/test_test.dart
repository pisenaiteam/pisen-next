import 'dart:async';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

/// 每一步隔多久。
const _step = Duration(milliseconds: 400);

/// 一步步来的测试；[ran] 记真的做到了第几步。
Stream<TestStep> slowly(List<TestStep> steps, List<String> ran) async* {
  for (final s in steps) {
    ran.add(s.name);
    await Future<void>.delayed(_step);
    yield s;
  }
}

void main() {
  test('一步一条地报；全过了记一笔：用了多久、是哪一家', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub), ran = <String>[], got = <TestStep>[];
      hub.onTest = (_) =>
          slowly(const [TestStep('对话', true, detail: '能回话', ms: 300), TestStep('听写', true)], ran);
      var over = false;
      r.m.test(ServiceId.bailian).listen(got.add, onDone: () => over = true);
      t.elapse(_step);
      expect(got.map((s) => s.name), ['对话']);
      expect(over, isFalse);
      t.elapse(_step);
      expect(got.map((s) => s.name), ['对话', '听写']);
      expect(got.first.detail, '能回话');
      expect(over, isTrue);
      final e = r.w.trace.steps.single;
      expect((e.step, e.ok, e.a, e.s), (TraceName.svcTest, true, 800, 'bailian'));
    });
  });

  test('没过的那一步：哪一步、为什么、怎么改都有；埋点写第一个原因，算配置的事', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub), got = <TestStep>[];
      hub.onTest = (_) => slowly(const [
        TestStep('对话', false, detail: '百炼的 Key 不对', ms: 120),
        TestStep('听写', false, detail: '手机连不上网'),
      ], []);
      r.m.test(ServiceId.bailian).listen(got.add);
      t.elapse(const Duration(seconds: 2));
      expect(got.first.name, '对话');
      expect(got.first.ms, 120);
      expect(got.first.detail, '百炼的 Key 不对。去百炼控制台的「API Key」里重新复制。DeepSeek 的 Key 和它长得一样，看看是不是贴混了。');
      final e = r.w.trace.steps.single;
      expect((e.step, e.ok, e.s, e.layer), (TraceName.svcTest, false, 'auth', ELayer.config));
    });
  });

  test('没见过的说法：也给一条出路，原因记 unknown', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub), got = <TestStep>[];
      hub.onTest = (_) => Stream.value(const TestStep('查一个固定地点', false, detail: '一种新毛病'));
      r.m.test(ServiceId.didi).listen(got.add);
      t.flushMicrotasks();
      expect(got.single.detail, '一种新毛病。再测一次；还不行就断开，重新填一次。');
      expect(r.w.trace.steps.single.s, 'unknown');
    });
  });

  test('中途不听了：后面的步骤不再做，也不记埋点', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub), ran = <String>[], got = <TestStep>[];
      hub.onTest = (_) => slowly([for (var i = 1; i <= 5; i++) TestStep('第 $i 步', true)], ran);
      final sub = r.m.test(ServiceId.bailian).listen(got.add);
      t.elapse(_step * 1.5);
      expect(ran, ['第 1 步', '第 2 步']);
      unawaited(sub.cancel());
      t.elapse(const Duration(seconds: 30));
      expect(ran, ['第 1 步', '第 2 步'], reason: '正在做的那一步收不回来，下一步不许再开始');
      expect(got.map((s) => s.name), ['第 1 步']);
      expect(r.w.trace.steps, isEmpty);
    });
  });

  test('测到一半自己出错：最后一条一定是「没过」，流正常结束，不往外抛', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub), got = <TestStep>[];
      hub.onTest = (_) async* {
        yield const TestStep('对话', true);
        throw StateError('带着 $kBailianKey 的错');
      };
      var over = false;
      r.m.test(ServiceId.llm).listen(got.add, onDone: () => over = true, onError: (Object e) => fail('抛出来了'));
      t.flushMicrotasks();
      expect(over, isTrue);
      expect(got.last.ok, isFalse);
      expect(got.last.detail, '没测完。再测一次；还不行就断开，重新填一次。');
      expect(r.w.trace.steps.single.s, 'unknown');
    });
  });

  test('没填就点测试：说先填上', () {
    fakeAsync((t) {
      final r = Rig.real(t), got = <TestStep>[];
      r.m.test(ServiceId.amap).listen(got.add);
      t.flushMicrotasks();
      expect(got.single.ok, isFalse);
      expect(got.single.detail, '还没填，先填上再测。');
      expect(r.w.trace.steps.single.s, 'notConfigured');
    });
  });

  group('云端', () {
    List<TestStep> run(FakeAsync t, Rig r) {
      final got = <TestStep>[];
      r.m.test(ServiceId.cloud).listen(got.add);
      t.flushMicrotasks();
      return got;
    }

    test('只读一下名下的背夹', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        r.w.cloud
          ..on = true
          ..rsp['GET /v1/me/devices'] = <String, dynamic>{'devices': <Object>[]};
        final s = run(t, r).single;
        expect((s.ok, s.detail), (true, '登录有效'));
        expect(r.w.cloud.log.map((e) => e.$1), ['GET /v1/me/devices'], reason: '测试只许读');
        expect(r.w.trace.steps.single.s, 'cloud');
      });
    });

    test('没登录：不去问，指到「账号」', () {
      fakeAsync((t) {
        final r = Rig.real(t), s = run(t, r).single;
        expect((s.ok, s.detail), (false, '还没登录云端。到「账号」里登录。'));
        expect(r.w.cloud.log, isEmpty);
        expect(r.w.trace.steps.single.s, 'notConfigured');
      });
    });

    test('没网、登录过期：照云端那边的话说，原因分得清', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        r.w.cloud.on = true;
        for (final (code, kind, layer) in [
          ('offline', 'offline', ELayer.network),
          ('no_login', 'auth', ELayer.config),
        ]) {
          r.w.cloud.rsp['GET /v1/me/devices'] = BrainError('云端说的话。', code: code);
          expect(run(t, r).single.detail, '云端说的话。');
          expect((r.w.trace.steps.last.s, r.w.trace.steps.last.layer), (kind, layer));
        }
      });
    });
  });
}

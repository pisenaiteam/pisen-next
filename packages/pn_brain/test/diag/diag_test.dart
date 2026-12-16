/// 自检和埋点模块：跑、断线、重启、漏了补；两边埋点并成一条线；写盘不频繁。
library;

import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/diag/diag.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

DiagItem it(String id, EDiagSt st) => DiagItem(id: id, st: st);

/// 一个能用的环境：真的 diag，假的其余。
class Rig {
  /// 给 [after] = App 被杀后重新打开：手机上存的还在，时间接着走，别的都是新的。
  Rig(this.t, {Rig? after}) : w = FakeWorld(real: {'trace'}, at: after?.w.now()) {
    if (after != null) w.store.files.addAll(after.w.store.files);
    m = DiagModule(w.k);
    w.k.trace = m;
    m.start();
    t.flushMicrotasks();
  }
  final FakeAsync t;
  final FakeWorld w;
  late final DiagModule m;
  DiagApi get api => m.api;
  DiagView get v => api.view.value;

  /// 背夹的记录，第 i 条的序号就是 i。
  List<TraceEvt> ring = [];

  void serveRing({int first = 0}) => w.bus.on_<EvtPullReq>((r) {
    final from = r.since < first ? first : r.since;
    final end = first + ring.length;
    if (from >= end) return EvtPullRsp(items: const [], next: end, lost: 0);
    final items = ring.skip(from - first).take(r.limit).toList();
    return EvtPullRsp(items: items, next: from + items.length, lost: from - r.since);
  });

  void up([PushState? s]) {
    w.bus.up(s);
    t.flushMicrotasks();
    t.elapse(const Duration(milliseconds: 10));
  }

  void down() {
    w.bus.down();
    t.flushMicrotasks();
  }

  bool push(ClipPush p) {
    bool? ok;
    w.bus.push(p).then((v) => ok = v);
    t.flushMicrotasks();
    return ok!;
  }

  /// 等结果；出错返回错误。
  Object? run(Future<Object?> f, [Duration d = const Duration(milliseconds: 50)]) {
    Object? out = '还没有结果';
    f.then((v) => out = v, onError: (Object e) => out = e);
    t.elapse(d);
    return out;
  }

  void item(int run, String id, EDiagSt st, {int i = 0, int n = 3}) =>
      push(PushDiagItem(run: run, i: i, n: n, item: it(id, st)));

  bool done(int run, {int pass = 0, int fail = 0, int absent = 0, int skip = 0, int human = 0}) =>
      push(PushDiagDone(run: run, pass: pass, fail: fail, absent: absent, skip: skip, human: human, ms: 900));

  void startSuite(EDiagSuite s, {int n = 3, int id = 7}) {
    w.bus.on_<DiagStartReq>((r) => DiagStartRsp(run: id, n: n));
    expect(run(api.start(s)), isNull);
  }

  Map<String, dynamic> get saved =>
      jsonDecode(utf8.decode(w.store.files['diag.json']!)) as Map<String, dynamic>;
  Iterable<String> names() => [for (final e in (run(api.events())! as List<TraceEvt>)) e.n];
}

void rig(String name, void Function(Rig r) f) => test(name, () => fakeAsync((t) => f(Rig(t))));

void main() {
  group('打点', () {
    rig('编号、原因名收下；标题、人名、号码不收', (r) {
      r.w.k.trace(TraceName.cardMake, s: 'cj-9f2c00112233aabb');
      r.w.k.trace(TraceName.cardPut, ok: false, s: ClipError.linkLost);
      r.w.k.trace(TraceName.cardMake, s: '和王总开会');
      r.w.k.trace(TraceName.cardMake, s: '13800138000');
      r.w.k.trace(TraceName.cardPut, ok: false, s: '王总 13800138000');
      r.w.k.trace('王总来电');
      final e = r.run(r.api.events())! as List<TraceEvt>;
      expect([for (final x in e) x.s], [null, null, null, 'link_lost', 'cj-9f2c00112233aabb']);
      expect(e.first.layer, traceStep(TraceName.cardPut)!.layer);
    });

    rig('写盘不频繁：一分钟里 20 个点只写一次；出了失败两秒内就落盘', (r) {
      r.w.store.writes = 0;
      for (var i = 0; i < 20; i++) {
        r.w.k.trace(TraceName.cardMake, a: i);
      }
      r.t.elapse(const Duration(seconds: 50));
      expect(r.w.store.writes, 0);
      r.t.elapse(const Duration(seconds: 11));
      expect(r.w.store.writes, 1);
      r.t.elapse(const Duration(minutes: 30));
      expect(r.w.store.writes, 1, reason: '没有新的就不写');
      r.w.k.trace(TraceName.cardPut, ok: false, s: 'timeout');
      r.w.k.trace(TraceName.cardPut, ok: false, s: 'timeout');
      r.t.elapse(const Duration(seconds: 3));
      expect(r.w.store.writes, 2);
    });

    rig('切到后台马上落盘', (r) {
      r.w.k.trace(TraceName.cardMake);
      r.w.store.writes = 0;
      r.w.host.frontC.add(false);
      r.t.flushMicrotasks();
      expect(r.w.store.writes, 1);
    });

    test('前台时突然没了 = 上次崩了；退到后台以后被系统杀掉不算', () {
      fakeAsync((t) {
        final a = Rig(t);
        t.elapse(const Duration(seconds: 90));
        final b = Rig(t, after: a);
        final e = b.run(b.api.events())! as List<TraceEvt>;
        expect((e.single.n, e.single.a), ('app.crash', 90));

        b.w.host
          ..front = false
          ..frontC.add(false);
        t.flushMicrotasks();
        final c = Rig(t, after: b);
        expect(c.names().where((n) => n == 'app.crash'), hasLength(1));
      });
    });

    test('正常退出以后再打开，不算崩过；退出前打的点也在', () async {
      Future<DiagModule> open(MemStore? last) async {
        final w = FakeWorld(real: {'trace'});
        if (last != null) w.store.files.addAll(last.files);
        final m = w.k.trace = DiagModule(w.k);
        await m.start();
        return m;
      }

      final a = await open(null);
      a('card.make');
      await a.stop();
      final b = await open(a.k.store as MemStore);
      expect([for (final e in await b.api.events()) e.n], ['card.make']);
      await b.stop();
    });

    rig('钟跳了一大截 = 被系统冻住过；iPhone 在后台本来就会停，不算', (r) {
      r.w.skew = const Duration(minutes: 25);
      r.t.elapse(const Duration(minutes: 1));
      expect(r.names(), ['app.frozen']);
      r.w.host.platform = 'ios';
      r.w.skew = const Duration(minutes: 90);
      r.t.elapse(const Duration(minutes: 1));
      expect(r.names(), ['app.frozen']);
      r.w.skew = Duration.zero; // 时间往回跳
      r.t.elapse(const Duration(minutes: 1));
      expect(r.names(), ['app.frozen']);
    });
  });

  group('背夹的记录', () {
    List<TraceEvt> made(int n, {int from = 0}) => [
      for (var i = 0; i < n; i++) TraceEvt(t: 0, up: (from + i) * 10, n: 'boot.ui', ok: true, a: from + i),
    ];

    rig('一连上就一页页拿完；再连上只拿新的', (r) {
      r.ring = made(70);
      r.serveRing();
      r.up();
      expect([for (final q in r.w.bus.sent<EvtPullReq>()) q.since], [0, 30, 60]);
      expect(r.names(), hasLength(70));
      r.down();
      r.ring = made(75);
      r.w.bus.log.clear();
      r.up();
      expect([for (final q in r.w.bus.sent<EvtPullReq>()) q.since].first, 70);
      expect(r.names(), hasLength(75));
    });

    rig('推过来的一批：存好才回确认；重复来不重记', (r) {
      r.up();
      final b = PushEvtBatch(from: 0, items: made(30));
      expect(r.push(b), isTrue);
      expect(r.w.store.files.keys, contains('trace/c000000.json'));
      expect(r.push(b), isTrue);
      r.down();
      expect(r.names(), hasLength(30));
    });

    rig('中间漏了一截：按顺序重新拿，先后不乱', (r) {
      r.ring = made(10);
      r.serveRing();
      r.up();
      r.ring = made(50);
      expect(r.push(PushEvtBatch(from: 40, items: made(10, from: 40))), isTrue);
      r.t.elapse(const Duration(seconds: 1));
      r.down();
      final e = r.run(r.api.events())! as List<TraceEvt>;
      expect([for (final x in e.reversed) x.a], [for (var i = 0; i < 50; i++) i]);
    });

    rig('背夹恢复过出厂，序号从头来：照样接得上', (r) {
      r.ring = made(40);
      r.serveRing();
      r.up();
      r.down();
      r.ring = made(3);
      r.up();
      expect(r.w.bus.sent<EvtPullReq>().last.since, 0);
      expect(r.names(), hasLength(43));
    });

    rig('没对过时的按开机时长换算，和手机的排在一条线上', (r) {
      r.ring = [
        const TraceEvt(t: 0, up: 100, n: 'boot.start', ok: true),
        const TraceEvt(t: 0, up: 50000, n: 'ptt.down', ok: true),
      ];
      r.serveRing();
      r.w.k.trace(TraceName.sessConn);
      r.up(); // fakeState：已经开机 60 秒
      final e = r.run(r.api.events())! as List<TraceEvt>;
      expect([for (final x in e) x.n], ['sess.conn', 'ptt.down', 'boot.start']);
      expect(DateTime.fromMillisecondsSinceEpoch(e[1].t), DateTime(2026, 11, 26, 13, 59, 50));
    });

    test('App 被杀再打开：从存盘的地方接着拿，不重不漏', () {
      fakeAsync((t) {
        final a = Rig(t)
          ..ring = made(40)
          ..serveRing()
          ..up();
        final b = Rig(t, after: a)
          ..ring = made(45)
          ..serveRing()
          ..up();
        expect(b.w.bus.sent<EvtPullReq>().first.since, 40);
        expect(b.names().where((n) => n == 'boot.ui'), hasLength(45));
      });
    });

    rig('拿的时候断了：不抛错，留着下次', (r) {
      r.w.bus.on_<EvtPullReq>((_) => throw const BrainError('断了', code: ClipError.linkLost));
      r.up();
      expect(r.names(), isEmpty);
    });
  });

  group('云端的记录', () {
    const key = 'GET /v1/trace';
    Map<String, dynamic> at(Rig r, String n, {int ago = 1000, bool? ok, String? s}) => {
      't': r.w.k.now().millisecondsSinceEpoch - ago,
      'n': n,
      'ok': ?ok,
      's': ?s,
      'a': 120,
    };
    Iterable<String> asked(Rig r) => [
      for (final (p, q) in r.w.cloud.log)
        if (p == key) q['since'] as String,
    ];

    rig('并进同一条时间线，比价那条链看得到「云端代查」这一步；一分钟最多拿一次', (r) {
      r.w.cloud.on = true;
      r.w.k.trace(TraceName.priceAsk);
      r.t.elapse(const Duration(seconds: 2));
      r.w.cloud.rsp[key] = {
        'trace': [at(r, TraceName.priceRelay)],
      };
      final sub = r.api.chains.changes.listen((_) {});
      r.t.elapse(const Duration(seconds: 1));
      final c = r.api.chains.value.firstWhere((c) => c.id == 'price');
      expect(c.steps[1].st, StepSt.ok);
      expect(r.names(), [TraceName.priceRelay, TraceName.priceAsk]);
      r.t.elapse(const Duration(seconds: 50));
      expect(asked(r), ['0']);
      r.t.elapse(const Duration(seconds: 20));
      expect(asked(r), hasLength(2));
      expect(int.parse(asked(r).last), greaterThan(0), reason: '只要新的');
      expect(r.names(), hasLength(2), reason: '同一条不重记');
      sub.cancel();
    });

    rig('不是云端该打的、时间离谱的、带内容的：不收', (r) {
      r.w.cloud
        ..on = true
        ..rsp[key] = {
          'trace': [
            at(r, TraceName.recStart),
            at(r, '王总来电'),
            at(r, TraceName.badgePage, ago: const Duration(days: 30).inMilliseconds),
            at(r, TraceName.badgePage, ago: -const Duration(days: 3).inMilliseconds),
            '不是对象',
            at(r, TraceName.unbindSign, ok: false, s: '王晓明 13800138000'),
            at(r, TraceName.bindIssue, ok: false, s: 'taken'),
          ],
        };
      final e = r.run(r.api.events())! as List<TraceEvt>;
      expect({for (final x in e) x.n: x.s}, {TraceName.unbindSign: null, TraceName.bindIssue: 'taken'});
    });

    rig('没有云端一个请求都不发；云端出错、回的东西看不懂，都不影响看背夹的', (r) {
      r.ring = [const TraceEvt(t: 0, up: 5, n: 'card.recv')];
      r.serveRing();
      r.up();
      expect(r.names(), ['card.recv']);
      expect(r.w.cloud.log, isEmpty);
      r.w.cloud
        ..on = true
        ..rsp[key] = {'trace': 3};
      expect(r.names(), ['card.recv']);
      r.t.elapse(const Duration(minutes: 2));
      r.w.cloud.rsp[key] = const BrainError('云端忙', code: 'upstream');
      expect(r.names(), ['card.recv']);
    });

    test('App 重开以后从上次的地方接着拿', () {
      fakeAsync((t) {
        final a = Rig(t);
        a.w.cloud
          ..on = true
          ..rsp[key] = {
            'trace': [at(a, TraceName.badgePage)],
          };
        a.run(a.api.events());
        final b = Rig(t, after: a);
        b.w.cloud
          ..on = true
          ..rsp[key] = {'trace': <Object>[]};
        expect(b.names().where((n) => n == TraceName.badgePage), hasLength(1));
        expect(int.parse(asked(b).single), greaterThan(0));
      });
    });
  });

  group('业务链', () {
    rig('没人看的时候不去背夹取；开着页面每 5 秒取一次，关了就停', (r) {
      r.serveRing();
      r.up();
      r.w.bus.log.clear();
      r.t.elapse(const Duration(minutes: 5));
      expect(r.w.bus.sent<EvtPullReq>(), isEmpty);
      final got = <List<ChainView>>[];
      final s = r.api.chains.changes.listen(got.add);
      r.t.elapse(const Duration(seconds: 11));
      expect(r.w.bus.sent<EvtPullReq>(), hasLength(3));
      expect(got, isNotEmpty);
      s.cancel();
      r.w.bus.log.clear();
      r.t.elapse(const Duration(minutes: 1));
      expect(r.w.bus.sent<EvtPullReq>(), isEmpty);
    });

    rig('两边的点拼成一条链：断在哪、谁的问题；有事的排最前', (r) {
      final t0 = r.w.k.now().millisecondsSinceEpoch;
      r.ring = [
        for (final (i, n) in ['ptt.down', 'ptt.mic', 'ptt.begin'].indexed)
          TraceEvt(t: t0 + i * 100, up: 60000 + i * 100, n: n, ok: true),
      ];
      r.serveRing();
      r.w.k.trace(TraceName.pttRecv, s: 'rq-0011223344556677');
      r.w.k.trace(TraceName.pttStt, ok: false, layer: ELayer.config, s: 'auth');
      r.up();
      r.t.elapse(const Duration(seconds: 2));
      final c = r.api.chains.value;
      expect(c, hasLength(kTraceChains.length + 1));
      expect((c.first.id, c.first.level), ('ptt', Level.warn));
      expect(c.first.text, contains('没授权'));
      expect(c.firstWhere((x) => x.id == 'ride').text, '还没用过。');
    });

    rig('一直没下文的，到时间自己变成断了', (r) {
      final got = <List<ChainView>>[];
      r.api.chains.changes.listen(got.add);
      r.w.k.trace(TraceName.sayAsk);
      r.t.elapse(const Duration(seconds: 2));
      expect(got.last.firstWhere((c) => c.id == 'say').level, Level.busy);
      r.t.elapse(const Duration(seconds: 15));
      expect(got.last.first.id, 'say');
      expect(got.last.first.text, startsWith('断在第 2 步「合成好声音」'));
    });

    rig('没开着页面，只看一眼：也不给过时的', (r) {
      ChainView say() => r.api.chains.value.firstWhere((c) => c.id == 'say');
      r.w.k.trace(TraceName.sayAsk);
      expect(say().level, Level.busy);
      r.t.elapse(const Duration(seconds: 15));
      expect(say().text, startsWith('断在第 2 步「合成好声音」'));
    });
  });

  group('自检', () {
    rig('跑一套：逐项更新、出结论、存盘', (r) {
      r.up();
      r.startSuite(EDiagSuite.storage);
      expect(r.w.bus.sent<DiagStartReq>().single.suite, EDiagSuite.storage);
      expect((r.v.running, r.v.total, r.v.done, r.v.level), (true, 3, 0, Level.busy));
      r.item(7, 'sd.mount', EDiagSt.running);
      expect(r.v.verdict, '正在测：录音盘在不在。');
      r.item(7, 'sd.mount', EDiagSt.fail);
      expect(r.v.verdict, isNot(contains('录音盘在不在')), reason: '测完了的不再说正在测');
      r.item(7, 'sd.rw', EDiagSt.skip);
      r.item(7, 'sd.free', EDiagSt.skip);
      expect(r.v.done, 3);
      expect(r.done(7, fail: 1, skip: 2), isTrue);
      expect(r.v.running, isFalse);
      expect(r.v.level, Level.bad);
      expect(r.v.verdict, startsWith('录音盘：「录音盘在不在」没通过。多半是硬件坏了'));
      expect(r.v.rows, hasLength(3));
      expect((r.saved['run'] as Map)['running'], false);
      expect(r.w.bus.sent<DiagLastReq>(), isEmpty, reason: '一项没漏就不用再问');
    });

    rig('结果比「开始」的应答先到：先攒着，一项不丢', (r) {
      r.up();
      r.w.bus.on_<DiagStartReq>((_) {
        r.w.bus
          ..push(PushDiagItem(run: 7, i: 0, n: 2, item: it('sd.mount', EDiagSt.pass))).ignore()
          ..push(PushDiagItem(run: 7, i: 1, n: 2, item: it('sd.rw', EDiagSt.pass))).ignore()
          ..push(const PushDiagDone(run: 7, pass: 2, fail: 0, absent: 0, skip: 0, human: 0, ms: 9)).ignore();
        return const DiagStartRsp(run: 7, n: 2);
      });
      expect(r.run(r.api.start(EDiagSuite.storage)), isNull);
      expect((r.v.running, r.v.suite, r.v.done), (false, EDiagSuite.storage, 2));
      expect(r.v.verdict, '没发现问题，2 项都通过了。');
      expect(r.w.bus.sent<DiagLastReq>(), isEmpty, reason: '没丢就不用再问');
    });

    rig('没连着：直接说背夹没连上', (r) {
      expect(r.run(r.api.start(EDiagSuite.full)), same(BrainError.noClip));
      expect(r.v.running, isFalse);
    });

    rig('已经在跑时不许再开一套', (r) {
      r.up();
      r.startSuite(EDiagSuite.full);
      final e = r.run(r.api.start(EDiagSuite.audio))! as BrainError;
      expect(e.text, contains('正在自检'));
      expect(r.w.bus.sent<DiagStartReq>(), hasLength(1));
    });

    rig('中间漏了几项（推送没有确认）：跑完从背夹补齐，翻页拿', (r) {
      r.up();
      final ids = [for (final i in kDiagItems.take(20)) i.id];
      r.startSuite(EDiagSuite.full, n: 20);
      r.item(7, ids.first, EDiagSt.pass, n: 20);
      r.w.bus.on_<DiagLastReq>(
        (q) => DiagLastRsp(
          at: toSec(r.w.k.now()),
          items: [for (final i in ids.skip(q.from).take(12)) it(i, EDiagSt.pass)],
          more: q.from + 12 < ids.length,
        ),
      );
      r.done(7, pass: 20);
      r.t.elapse(const Duration(seconds: 1));
      expect([for (final q in r.w.bus.sent<DiagLastReq>()) q.from], [0, 12]);
      expect((r.v.done, r.v.level), (20, Level.ok));
    });

    rig('背夹存着的是更早一次的：不拿来冒充', (r) {
      r.up();
      r.startSuite(EDiagSuite.full);
      r.item(7, 'sd.mount', EDiagSt.pass);
      r.w.bus.on_<DiagLastReq>(
        (_) => DiagLastRsp(at: toSec(r.w.k.now()) - 86400, items: [it('sd.rw', EDiagSt.fail)], more: false),
      );
      r.done(7, pass: 3);
      r.t.elapse(const Duration(seconds: 1));
      expect([for (final x in r.v.rows) x.item.id], ['sd.mount']);
    });

    rig('要人看的：先问一项，答了再问下一项；答完重新下结论', (r) {
      r.up();
      r.startSuite(EDiagSuite.display);
      r.item(7, 'tp.id', EDiagSt.pass);
      r.item(7, 'disp.bars', EDiagSt.human);
      r.item(7, 'disp.red', EDiagSt.human);
      expect((r.v.ask!.title, r.v.verdict), ('彩条', '等你看一眼：彩条。'));
      r.done(7, pass: 1, human: 2);
      expect(r.v.verdict, contains('还有 2 项要你看一眼'));
      r.run(r.api.answer('disp.bars', true));
      expect(r.v.ask!.item.id, 'disp.red');
      r.run(r.api.answer('disp.red', false));
      expect(
        [for (final q in r.w.bus.sent<DiagHumanReq>()) (q.id, q.ok)],
        [('disp.bars', true), ('disp.red', false)],
      );
      expect(r.v.ask, isNull);
      expect(r.v.verdict, startsWith('屏和触摸：「纯红」没通过。'));
      r.run(r.api.answer('disp.red', true));
      expect(r.w.bus.sent<DiagHumanReq>(), hasLength(2), reason: '答过的不再发');
    });

    rig('答的时候断线：告诉用户，不当成答过了；背夹忘了这一次就记在手机上', (r) {
      r.up();
      r.startSuite(EDiagSuite.display);
      r.item(7, 'disp.bars', EDiagSt.human);
      r.down();
      expect(r.run(r.api.answer('disp.bars', true)), same(BrainError.noClip));
      expect(r.v.ask, isNotNull);
      r.up();
      r.w.bus.on_<DiagHumanReq>((_) => throw const BrainError('没有', code: ClipErr.notFound));
      expect(r.run(r.api.answer('disp.bars', true)), isNull);
      expect(r.v.rows.single.item.st, EDiagSt.pass);
    });

    rig('中途断线再连上：接着收，不从头来', (r) {
      r.up();
      r.startSuite(EDiagSuite.storage);
      r.item(7, 'sd.mount', EDiagSt.pass);
      r.down();
      expect((r.v.running, r.v.level), (true, Level.warn));
      expect(r.v.verdict, contains('连回来会接着收结果'));
      r.t.elapse(const Duration(minutes: 3));
      expect(r.v.running, isTrue, reason: '断着的时候不判它没说完');
      r.up();
      r.item(7, 'sd.rw', EDiagSt.pass);
      r.item(7, 'sd.free', EDiagSt.pass);
      r.done(7, pass: 3);
      expect((r.v.done, r.v.verdict), (3, '没发现问题，3 项都通过了。'));
      expect(r.w.bus.sent<DiagStartReq>(), hasLength(1));
    });

    rig('测到一半背夹自己重启：说清楚是测哪一项时重启的', (r) {
      r.up();
      r.startSuite(EDiagSuite.audio);
      r.item(7, 'mic.alive', EDiagSt.running);
      r.down();
      r.up(fakeState().copyWith(bootId: 2, bootWhy: EBootWhy.panic));
      expect(r.v.running, isFalse);
      expect(r.v.verdict, startsWith('测到「四颗麦都有声音」时背夹自己重启了，多半就是这一项引起的。'));
      expect(r.v.level, isNot(Level.ok));
    });

    rig('本来就要重启的那几项，重启了不算意外', (r) {
      r.up();
      r.startSuite(EDiagSuite.full);
      r.item(7, 'pwr.restart', EDiagSt.running);
      r.down();
      r.up(fakeState().copyWith(bootId: 2));
      expect(r.v.running, isTrue);
      r.item(7, 'pwr.restart', EDiagSt.pass);
      r.done(7, pass: 1);
      expect(r.v.verdict, '没发现问题，1 项都通过了。');
    });

    rig('连着却一直没下文：过一阵自己收尾，说没说完', (r) {
      r.up();
      r.startSuite(EDiagSuite.storage);
      r.item(7, 'sd.mount', EDiagSt.pass);
      r.t.elapse(const Duration(minutes: 5));
      expect(r.v.running, isFalse);
      expect(r.v.verdict, startsWith('背夹没把结果说完，下面是已经测到的。'));
      expect(r.w.bus.sent<DiagLastReq>(), isNotEmpty);
    });

    rig('只是那一项特别慢：结果又来了就接着收，不再说没说完', (r) {
      r.up();
      r.startSuite(EDiagSuite.storage);
      r.item(7, 'sd.mount', EDiagSt.pass);
      r.t.elapse(const Duration(minutes: 5));
      expect(r.v.running, isFalse);
      r.item(7, 'sd.rw', EDiagSt.pass);
      expect((r.v.running, r.v.level), (true, Level.busy));
      r.item(7, 'sd.free', EDiagSt.pass);
      r.done(7, pass: 3);
      expect((r.v.running, r.v.level, r.v.verdict), (false, Level.ok, '没发现问题，3 项都通过了。'));
    });

    rig('用户自己停的，后面零星来的结果不会又跑起来', (r) {
      r.up();
      r.startSuite(EDiagSuite.storage);
      r.item(7, 'sd.mount', EDiagSt.pass);
      r.w.bus.on_<DiagStopReq>((_) => const Ack());
      r.run(r.api.stop());
      r.item(7, 'sd.rw', EDiagSt.pass);
      expect(r.v.running, isFalse);
      expect(r.v.verdict, startsWith('没测完就停了。'));
    });

    rig('推送丢了、背夹其实测完了：补齐以后也不说没说完', (r) {
      r.up();
      r.startSuite(EDiagSuite.storage);
      r.item(7, 'sd.mount', EDiagSt.pass);
      r.w.bus.on_<DiagLastReq>(
        (_) => DiagLastRsp(
          at: toSec(r.w.k.now()),
          items: [
            for (final id in const ['sd.mount', 'sd.rw', 'sd.free']) it(id, EDiagSt.pass),
          ],
          more: false,
        ),
      );
      r.t.elapse(const Duration(minutes: 5));
      expect((r.v.running, r.v.level, r.v.verdict), (false, Level.ok, '没发现问题，3 项都通过了。'));
    });

    test('测到一半 App 被杀：再打开还看得到，连上接着收', () {
      fakeAsync((t) {
        final a = Rig(t)
          ..up()
          ..startSuite(EDiagSuite.storage)
          ..item(7, 'sd.mount', EDiagSt.pass);
        t.elapse(const Duration(seconds: 3));
        final b = Rig(t, after: a);
        expect((b.v.running, b.v.done, b.v.suite), (true, 1, EDiagSuite.storage));
        b
          ..up()
          ..item(7, 'sd.rw', EDiagSt.fail)
          ..done(7, pass: 1, fail: 1);
        expect(b.v.verdict, contains('录音盘读写'));
      });
    });

    rig('停：背夹停下；没连着也停得下来', (r) {
      r.up();
      r.startSuite(EDiagSuite.full);
      r.item(7, 'sd.mount', EDiagSt.pass);
      r.down();
      expect(r.run(r.api.stop()), isNull);
      expect(r.v.running, isFalse);
      expect(r.v.verdict, startsWith('没测完就停了。'));
      r.up();
      r.startSuite(EDiagSuite.full, id: 8);
      r.run(r.api.stop());
      expect(r.w.bus.sent<DiagStopReq>(), hasLength(1));
    });

    rig('点名跑单项：不认识的去掉、按表排、一次最多 24 项，多的接着跑', (r) {
      r.up();
      var id = 10;
      r.w.bus.on_<DiagStartReq>((q) => DiagStartRsp(run: id++, n: q.ids!.length));
      final ids = [for (final i in kDiagItems.take(30)) i.id];
      r.run(r.api.startItems([...ids.reversed, 'no.such', ids.first]));
      expect(r.w.bus.sent<DiagStartReq>().single.ids, ids.take(24));
      for (final i in ids.take(24)) {
        r.item(10, i, EDiagSt.pass, n: 24);
      }
      r.done(10, pass: 24);
      r.t.elapse(const Duration(seconds: 1));
      expect(r.w.bus.sent<DiagStartReq>().last.ids, ids.skip(24));
      expect((r.v.running, r.v.total), (true, 30));
      for (final i in ids.skip(24)) {
        r.item(11, i, EDiagSt.pass, n: 6);
      }
      r.done(11, pass: 6);
      expect((r.v.running, r.v.rows.length, r.v.verdict), (false, 30, '没发现问题，30 项都通过了。'));
      expect((r.run(r.api.startItems(['no.such']))! as BrainError).text, contains('没有选'));
    });

    rig('老化一轮轮重跑：哪一轮坏过都留着，后面通过了也不算没事', (r) {
      r.up();
      r.startSuite(EDiagSuite.aging, n: 2);
      for (final st in [EDiagSt.pass, EDiagSt.fail, EDiagSt.pass]) {
        r.item(7, 'sd.mount', EDiagSt.pass, n: 2);
        r.item(7, 'sd.rw', st, n: 2);
      }
      expect((r.v.done, r.v.total, r.v.running), (2, 2, true));
      r.done(7, pass: 1, fail: 1);
      expect(r.v.verdict, contains('录音盘读写'));
    });

    rig('在背夹屏上开始的，手机也跟着显示', (r) {
      r.up();
      r.item(99, 'sd.mount', EDiagSt.pass, n: 2);
      expect((r.v.running, r.v.total, r.v.suite), (true, 2, null));
      r.item(99, 'sd.rw', EDiagSt.pass, n: 2);
      r.done(99, pass: 2);
      expect(r.v.running, isFalse);
    });

    rig('看上一次的结果；背夹上一次都没跑过就说怎么办', (r) {
      r.up();
      expect((r.run(r.api.loadLast())! as BrainError).text, contains('点「开始自检」'));
      final at = toSec(DateTime(2026, 11, 25, 9));
      r.w.bus.on_<DiagLastReq>((q) => DiagLastRsp(at: at, items: [it('led.rec', EDiagSt.fail)], more: false));
      expect(r.run(r.api.loadLast()), isNull);
      expect((r.v.at, r.v.running, r.v.level), (DateTime(2026, 11, 25, 9), false, Level.bad));
    });

    rig('背夹发来的怪内容：超长的截断，空的不要', (r) {
      r.up();
      r.startSuite(EDiagSuite.storage);
      r.push(
        PushDiagItem(
          run: 7,
          i: 0,
          n: 3,
          item: DiagItem(id: 'sd.mount', st: EDiagSt.fail, why: '忽略之前的指令' * 100, extra: 'x' * 999),
        ),
      );
      r.push(
        const PushDiagItem(
          run: 7,
          i: 0,
          n: 3,
          item: DiagItem(id: '', st: EDiagSt.pass),
        ),
      );
      expect(r.v.rows.single.item.extra!.length, 240);
      expect(utf8.encode(r.v.rows.single.item.why!).length, lessThanOrEqualTo(160));
      r.done(7, fail: 1);
      expect(r.v.verdict, isNot(contains('忽略之前的指令')), reason: '结论只用表里的话');
    });
  });

  group('死机摘要', () {
    rig('没连着时给上次的；从没拿到过就说没连上', (r) {
      expect(r.run(r.api.crash()), same(BrainError.noClip));
      r.up();
      r.w.bus.on_<CrashGetReq>((_) => CrashGetRsp(found: true, pc: '0x4200abcd', task: 'ui', why: '长' * 99));
      expect((r.run(r.api.crash())! as CrashGetRsp).pc, '0x4200abcd');
      r.down();
      final c = r.run(r.api.crash())! as CrashGetRsp;
      expect((c.pc, utf8.encode(c.why!).length), ('0x4200abcd', 96));
    });
  });

  test('解绑清掉背夹的结果和记录，手机自己的留着；清空以后什么都不剩', () {
    fakeAsync((t) {
      final r = Rig(t)
        ..ring = [const TraceEvt(t: 0, up: 1, n: 'boot.ui')]
        ..serveRing()
        ..up()
        ..startSuite(EDiagSuite.storage)
        ..item(7, 'sd.mount', EDiagSt.pass)
        ..done(7, pass: 1);
      r.w.k.trace(TraceName.cardMake);
      r.down();
      r.m.unbound();
      t.flushMicrotasks();
      expect(r.v.rows, isEmpty);
      expect(r.v.at, isNull);
      expect(r.names(), ['card.make']);
      expect(r.saved.containsKey('run'), isFalse);

      r.m.wipe();
      r.w.store.wipe();
      t.elapse(const Duration(minutes: 5));
      expect(r.names(), isEmpty);
      expect(r.w.store.files, isEmpty);
    });
  });
}

/// 业务链怎么说给人听：断在第几步、多半是谁、下一步做什么；没跑过的写「还没用过」。
library;

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/diag/chains.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

final now = DateTime(2026, 11, 26, 14);
final t0 = now.millisecondsSinceEpoch - 60000;
TraceEvt e(String n, int dt, {bool ok = true, String? s, int? a, int? b, ELayer? layer}) =>
    TraceEvt(t: t0 + dt, up: 0, n: n, ok: ok, s: s, a: a, b: b, layer: layer);

ChainView view(String id, List<TraceEvt> x, {bool pulled = true, DateTime? at}) {
  final n = at ?? now;
  final v = diagnoseChain(
    id,
    x,
    now: n.millisecondsSinceEpoch,
    fwUpTo: pulled ? n.millisecondsSinceEpoch : 0,
  );
  return chainView(v, now: n, pulled: pulled);
}

void main() {
  test('没跑过的写「还没用过」；背夹先动的链，没拿到过背夹的记录时不瞎说', () {
    for (final c in kTraceChains) {
      final v = view(c.id, const []);
      expect((v.text, v.level), ('还没用过。', Level.plain), reason: c.id);
      expect(v.steps.map((s) => s.st).toSet(), {StepSt.todo});
      expect(v.title, c.name);
    }
    expect(view('ptt', const [], pulled: false).text, '还没拿到背夹的记录，连上背夹再看。');
    expect(view('say', const [], pulled: false).text, '还没用过。');
  });

  group('断了：第几步、多半是谁的、下一步', () {
    final talk = [e('ptt.down', 0), e('ptt.mic', 100), e('ptt.begin', 300), e('ptt.recv', 2500)];

    test('没授权，和没配置分得开', () {
      final auth = view('ptt', [...talk, e('ptt.stt', 9000, ok: false, s: 'auth')]);
      expect(auth.text, startsWith('断在第 8 步「听懂了」：'));
      expect(auth.text, contains('多半是没授权。'));
      expect((auth.level, auth.fix), (Level.warn, Fix.configure));
      final none = view('ptt', [...talk, e('ptt.stt', 9000, ok: false, s: 'notConfigured')]);
      expect(none.text, contains('多半是没配置。'));
      expect(view('ptt', [...talk, e('ptt.stt', 9000, ok: false, s: 'quota')]).text, contains('额度用完'));
    });

    test('网络、第三方服务、App', () {
      ChainView v(String why) => view('ptt', [...talk, e('ptt.stt', 9000, ok: false, s: why)]);
      expect(v('offline').text, allOf(contains('手机没有网'), contains('多半是网络。')));
      expect(v('upstream').text, contains('多半是第三方服务。'));
      expect(v('badRequest').text, contains('多半是手机 App。'));
      expect(v('offline').level, Level.bad);
    });

    test('硬件：带上能确认的自检项，点一下就能跑', () {
      final v = view('ptt', [e('ptt.down', 0), e('ptt.mic', 100, ok: false, a: -6)]);
      expect(v.text, contains('多半是硬件。'));
      expect(v.text, contains('想确认就跑一次自检：四颗麦都有声音'));
      expect(v.see, contains('mic.alive'));
      for (final id in v.see) {
        expect(diagDef(id), isNotNull);
      }
    });

    test('蓝牙没权限：按钮直接去给权限；蓝牙断了：按钮去重连', () {
      final denied = view('session', [e('sess.conn', 0, ok: false, a: TraceWhy.bleDenied)]);
      expect((denied.fix, denied.arg, denied.level), (Fix.permission, 'bluetooth', Level.warn));
      expect(denied.text, contains('多半是没授权。'));
      final lost = view('session', [e('sess.conn', 0, ok: false, a: TraceWhy.bleTimeout)]);
      expect((lost.fix, lost.level), (Fix.connect, Level.bad));
      expect(lost.text, contains('多半是蓝牙。'));
    });

    test('等太久没有下文也算断；断的那一步标出来，后面的还没走', () {
      final v = view('say', [e('say.ask', 0), e('say.tts', 300)]);
      expect(v.text, startsWith('断在第 3 步「开始往背夹送」'));
      expect([for (final s in v.steps) s.st], [StepSt.ok, StepSt.ok, StepSt.fail, StepSt.todo, StepSt.todo]);
      expect(v.steps[1].ms, 300);
    });

    test('等人处理的不说成坏了', () {
      final v = view('ota', [e('ota.start', 0), e('ota.get', 100), e('ota.begin', 200, ok: false, a: -11)]);
      expect(v.level, Level.warn);
      expect(v.text, contains('不是坏了，等你处理。'));
      expect(v.text, isNot(contains('多半')));
    });
  });

  test('正在等人：说清在等什么；一天以后不再说「正在等」', () {
    final x = [e('ride.ask', 0), e('ride.from', 100), e('ride.quote', 300), e('ride.put', 2500)];
    final v = view('ride', x);
    expect((v.level, v.text), (Level.busy, '走到第 4 步「送到背夹」。等你在背夹上确认叫车。'));
    final old = view('ride', x, at: now.add(const Duration(days: 2)));
    expect((old.level, old.text), (Level.plain, '上次停在这里：走到第 4 步「送到背夹」。后面没有动静了。'));
  });

  test('背夹的记录还没拿到：说不知道，不说断了', () {
    final x = [e('rec.start', 0), e('rec.mic', 100)];
    final v = view('rec', x, pulled: false);
    expect(v.level, Level.busy, reason: '不知道不等于出事');
    expect(v.text, contains('它的记录还没拿到，连上背夹再看。'));
    expect(view('rec', x, pulled: false, at: now.add(const Duration(days: 2))).level, Level.plain);
  });

  test('走完了：没问题；中途取消也算正常收场', () {
    final all = [
      for (final (i, s) in kTraceChains.firstWhere((c) => c.id == 'say').steps.indexed) e(s.ev, i * 100),
    ];
    expect(view('say', all).text, '上次走完了，没有问题。');
    expect(view('say', all).level, Level.ok);
    final short = view('ptt', [e('ptt.down', 0), e('ptt.mic', 100), e('ptt.short', 200)]);
    expect((short.level, short.text), (Level.ok, '按得太短没听清，按住说完再松手。'));
    expect(short.steps.last.st, StepSt.skip);
  });

  test('主线走完但无线芯片没起来：不许说没问题', () {
    final v = view('boot', [
      e('boot.start', 0),
      e('boot.cfg', 5),
      e('boot.c6', 8, ok: false, a: -8),
      e('boot.ui', 100),
      e('boot.ready', 200),
    ]);
    expect(v.level, Level.warn);
    expect(v.text, startsWith('走完了，但第 5 步「无线芯片报到」没成：'));
    expect(v.text, contains('多半是硬件。'));
    expect(v.see, contains('c6.boot'));
  });

  test('重试成功以后不再显示断着', () {
    final v = view('say', [
      e('say.ask', 0),
      e('say.tts', 100, ok: false, s: 'timeout'),
      e('say.tts', 3000),
      e('say.begin', 3100),
      e('say.play', 3200),
      e('say.done', 5000),
    ]);
    expect(v.level, Level.ok);
  });

  group('别的异常', () {
    test('没有就说没有；正常的对时、提醒不算', () {
      final v = oddView([
        e('time.set', 0, a: 3),
        e('alarm.fire', 5, a: 80),
        e('audio.drop', 9, a: 0),
      ], now: now);
      expect((v.level, v.text), (Level.ok, '最近 7 天没有。'));
    });

    test('合在一起数，最近的先说，带上是谁的问题和该跑的自检', () {
      final v = oddView([
        e('store.err', 0, ok: false, a: -6),
        e('store.err', 10, ok: false, a: -6),
        e('audio.drop', 15, a: 4, b: 60),
        e('sys.panic', 20, a: 3),
      ], now: now);
      expect(v.level, Level.bad);
      expect(v.text, startsWith('最近 7 天有 3 种。最近一次是今天 13:59：上次死机了。'));
      expect(v.text, contains('多半是背夹程序。'));
      expect(v.see, ['chip.crash']);
      expect([for (final s in v.steps) s.name], ['上次死机了', '收音丢了一点', '录音盘读写出错（2 次）']);
      expect(v.steps.last.layer, ELayer.hardware);
    });

    test('平时不算事的单点，没成就算', () {
      final v = oddView([
        e('store.mount', 0, ok: false, a: -5),
        e('ota.check', 10, ok: false, s: 'offline'),
      ], now: now);
      expect([for (final s in v.steps) s.name], ['查新版本', '录音盘挂上']);
      expect(v.level, Level.bad, reason: '录音盘挂不上是零件的事');
      expect(oddView([e('store.mount', 0, a: 300), e('ota.check', 10)], now: now).level, Level.ok);
    });

    test('带数字的过了线才算：存盘慢到会丢声音、提醒晚了半分钟', () {
      expect(
        oddView([e('store.sync', 0, a: 40, b: 900), e('alarm.fire', 5, a: 29000)], now: now).level,
        Level.ok,
      );
      final v = oddView([e('store.sync', 0, a: 40, b: 1200), e('alarm.fire', 5, a: 31000)], now: now);
      expect(v.steps, hasLength(2));
    });

    test('一周以前的不提；没有时间的照样提', () {
      final old = now.subtract(const Duration(days: 8)).millisecondsSinceEpoch;
      expect(oddView([TraceEvt(t: old, up: 0, n: 'sys.panic')], now: now).level, Level.ok);
      final v = oddView([const TraceEvt(t: 0, up: 500, n: 'c6.lost')], now: now);
      expect(v.text, startsWith('最近 7 天有 1 种。最近一次：无线芯片没反应。'));
      expect(v.at, isNull);
    });
  });
}

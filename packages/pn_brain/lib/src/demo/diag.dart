/// 演示的自检和诊断：照生成的自检表一项一项跑，业务链从编出来的埋点里算。
/// 结论、每一项的说法、断在哪一步，直接用 diag 目录里的纯函数，和真的一字不差。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../diag/chains.dart';
import '../diag/selftest.dart';
import '../fmt.dart';
import '../live.dart';
import 'scene.dart';
import 'world.dart';

/* 一项跑多久照表里写的，太快的看不清、太慢的等不起，夹在中间。 */
const int _kMinMs = 40;
const int _kMaxMs = 600;

/// 要人看的那几项等多久，没人答就跳过。待样机定。
const int _kAskS = 30;

/// 埋点页最多给这么多条。
const int _kMaxEvents = 200;

/// 诊断报告里附最近这么多条，够客服看出断在哪。
const int _kReportEvents = 40;

/// 编出来的读数。没写的由上下限推一个中间的。
const Map<String, double> _kMeasured = {
  'chip.rev': 301, 'chip.temp': 38.4, 'mem.heap': 214, 'pwr.vbat': 3920, 'pwr.ext': 0, 'pwr.batt_in': 12, //
  'sd.mount': 483, 'sd.speed_w': 9.6, 'sd.speed_r': 18.2, 'sd.sync': 34, 'sd.free': 301, //
  'c6.boot': 640, 'c6.heap': 128, 'c6.temp': 33.1, 'mic.pair12': 214, 'mic.pair34': 198, //
  'mic.ch1.noise': -91.2, 'mic.ch2.noise': -90.6, 'mic.ch3.noise': -90.9, 'mic.ch4.noise': -91.0, //
  'mic.balance': 1.8, 'mic.sens': 0.9, 'spk.loop': 41, 'spk.linear': 1.1, 'spk.thd': -38, 'spk.delay': 86, //
  'motor.run': 24, 'key.left': 120, 'key.right': 110, 'key.ai': 130, 'tp.raw': 3.2, //
  'rf.ble': -54, 'rf.wifi': -52, 'conn.rtt': 180, 'conn.rssi': -49, 'conn.tput': 72, 'conn.lan': 1900, //
  'clk.freq': 32768.4, 'clk.drift': 21, 'pwr.adc': 6, 'pwr.charge': 18, 'pwr.kill': 210, //
  'age.temp': 41.5, 'age.leak': 3, 'rail.1v1': 1.1, 'rail.1v8': 1.8,
};

/// 报告「发给客服」以后给的编号，写死的，截图才每次一样。
const String _kTicket = 'DEMO-2607';

/// 「声音」这一套里故意有一项没过，好看出没过是什么样。
const Map<String, double> _kBadMic = {'mic.ch3.noise': -71.5};

final class DemoDiag implements DiagApi {
  DemoDiag(this.w) {
    if (w.scene.hasClip) {
      _seedLast();
      _events = _seedEvents();
    }
    publish();
  }

  final DemoWorld w;
  DiagView? _last;
  String _ticket = '';

  /// 旧的在前，[diagnoseChain] 要这个次序。
  List<TraceEvt> _events = const [];

  @override
  final Cell<DiagView> view = Cell(const DiagView());
  @override
  final Cell<List<ChainView>> chains = Cell(const []);

  /* ---------------- 自检 ---------------- */

  /* 眼下这一轮：要测哪些、已经有结果的、什么时候开始的。 */
  List<DiagDef> _queue = const [];
  Map<String, DiagItem> _got = const {};
  EDiagSuite? _suite;
  DateTime? _at;
  bool _running = false;

  /// 没测完就停的，结论前面先说为什么停。
  String _note = '';
  Timer? _next;

  /// 接下来测哪一项。
  DiagDef? get _cur => _queue.where((d) => !_got.containsKey(d.id)).firstOrNull;

  static List<DiagDef> _of(EDiagSuite s) => [
    for (final d in kDiagItems)
      if (d.suites.contains(s)) d,
  ];

  /// 机器能量的那些项：读数，和过没过。
  DiagItem _measure(DiagDef d) {
    final bad = _suite == EDiagSuite.audio ? _kBadMic[d.id] : null;
    if (bad != null) return DiagItem(id: d.id, st: EDiagSt.fail, val: bad, ms: d.ms);
    if (d.id == 'sd.free' && w.scene == DemoScene.storageFull) {
      return DiagItem(id: d.id, st: EDiagSt.fail, val: 0, ms: d.ms);
    }
    final lo = d.lo, hi = d.hi;
    final mid = lo != null && hi != null ? (lo + hi) / 2 : lo ?? hi;
    return DiagItem(id: d.id, st: EDiagSt.pass, val: _kMeasured[d.id] ?? mid, ms: d.ms);
  }

  /// 昨天晚上测过一次，人看的几项当时都点了「正常」。
  void _seedLast() {
    _suite = EDiagSuite.full;
    _queue = _of(EDiagSuite.full);
    _at = w.plan.at(-1, 21, 14);
    _got = {
      for (final d in _queue)
        d.id: d.by == DiagBy.human ? DiagItem(id: d.id, st: EDiagSt.pass, ms: d.ms) : _measure(d),
    };
    _show();
    _last = view.value;
  }

  void _show() {
    final rows = diagRows(_got);
    final ask = rows.where((r) => r.item.st == EDiagSt.human).firstOrNull;
    final end = judgeSelfTest(_got.values);
    final (text, level) = _running
        ? (ask == null ? progressText(_cur) : '等你看一眼：${ask.title}。', Level.busy)
        : ('$_note${end.text}', _note.isNotEmpty && end.level == Level.ok ? Level.warn : end.level);
    view.value = DiagView(
      running: _running,
      suite: _suite,
      done: _got.length,
      total: _queue.length,
      rows: rows,
      ask: ask,
      verdict: text,
      level: level,
      at: _at,
      sent: _ticket,
    );
  }

  @override
  Future<void> start(EDiagSuite suite) async => _run(suite, _of(suite));

  @override
  Future<void> startItems(List<String> ids) async {
    final list = [
      for (final d in kDiagItems)
        if (ids.contains(d.id)) d,
    ];
    if (list.isEmpty) throw const BrainError('没有选要测的项。', code: 'bad_field');
    _run(null, list);
  }

  void _run(EDiagSuite? suite, List<DiagDef> list) {
    w.clip.needClip();
    if (_running) throw const BrainError('正在自检。等它跑完，或者先点「停」。', code: 'busy');
    if (w.records.live.value != null) throw const BrainError('背夹正在录音。先停下录音，再自检。', code: 'recording');
    _suite = suite;
    _queue = list;
    _got = const {};
    _note = '';
    _at = w.now();
    _running = true;
    _go();
  }

  void _go() {
    final d = _cur;
    if (d == null) return _finish();
    // 靠它才能测的那一项没过，这一项就不测了。
    if (upstreamOf(d.id).any((u) => _got[u]?.st == EDiagSt.fail)) {
      return _put(DiagItem(id: d.id, st: EDiagSt.skip));
    }
    if (d.by != DiagBy.human) {
      _show();
      _next = w.after(ms(d.ms.clamp(_kMinMs, _kMaxMs)), () => _put(_measure(d)));
      return;
    }
    _got = {..._got, d.id: DiagItem(id: d.id, st: EDiagSt.human)};
    _show();
    _next = w.after(const Duration(seconds: _kAskS), () => _put(DiagItem(id: d.id, st: EDiagSt.skip)));
  }

  void _put(DiagItem i) {
    _got = {..._got, i.id: i};
    w.clip.connected ? _go() : _finish('背夹断开了，下面是已经测到的。');
  }

  void _finish([String note = '']) {
    w.cancel(_next);
    _running = false;
    _note = note;
    _show();
    _last = view.value;
  }

  @override
  Future<void> stop() async {
    if (!_running) return;
    // 正等人看的那一项没看成，不算测过。
    _got = {..._got}..removeWhere((_, i) => i.st == EDiagSt.human);
    _finish('没测完就停了。');
  }

  @override
  Future<void> answer(String id, bool ok) async {
    if (_got[id]?.st != EDiagSt.human) return;
    w.cancel(_next);
    _put(DiagItem(id: id, st: ok ? EDiagSt.pass : EDiagSt.fail));
  }

  @override
  Future<void> loadLast() async {
    w.clip.needClip();
    if (_running) return;
    await w.pause(kQuick);
    if (_last == null) throw const BrainError('背夹上还没有自检结果。点「开始自检」跑一次。', code: 'not_found');
    _show();
  }

  /* ---------------- 业务链 ---------------- */

  List<TraceEvt> _seedEvents() {
    final now = w.plan.now;
    final out = <TraceEvt>[];
    void walk(String id, Duration ago, {int? until, String? s, TraceEvt? Function(int t, int up)? last}) {
      final c = kTraceChains.firstWhere((c) => c.id == id);
      final at = {0: now.subtract(ago).millisecondsSinceEpoch};
      var t = at[0]!;
      for (final step in c.steps) {
        // 取消、中途放弃那几步不走；可选步里别的都走到。
        if (step.end) continue;
        if (until != null && step.n > until) break;
        t = step.n == 1 ? t : (at[step.prev] ?? t) + step.ms.clamp(20, 90000);
        at[step.n] = t;
        final up = t - now.millisecondsSinceEpoch + const Duration(hours: 26).inMilliseconds;
        out.add(
          (step.n == until ? last?.call(t, up) : null) ??
              TraceEvt(t: t, up: up, n: step.ev, layer: step.layer, ok: true, s: s),
        );
      }
    }

    walk('boot', const Duration(hours: 26));
    if (w.scene == DemoScene.lowBatt) {
      out.add(
        TraceEvt(
          t: now.subtract(const Duration(minutes: 9)).millisecondsSinceEpoch,
          up: const Duration(hours: 25, minutes: 51).inMilliseconds,
          n: TraceName.linkReject,
          layer: ELayer.user,
          ok: true,
          a: 2,
        ),
      );
    }
    if (w.scene == DemoScene.storageFull) {
      out.add(
        TraceEvt(
          t: now.subtract(const Duration(minutes: 31)).millisecondsSinceEpoch,
          up: const Duration(hours: 25, minutes: 29).inMilliseconds,
          n: TraceName.storeFull,
          layer: ELayer.user,
          ok: true,
          a: 0,
        ),
      );
    }
    walk('session', const Duration(hours: 3, minutes: 2));
    walk('badge', const Duration(hours: 2, minutes: 58));
    walk('todo', const Duration(minutes: 63), s: 'td-bom');
    // 原型里「结构件排期沟通」还在转写，这条链就停在那一步。
    walk(
      'rec',
      const Duration(minutes: 22),
      until: 11,
      s: 'r-demo',
      last: (t, up) =>
          TraceEvt(t: t, up: up, n: TraceName.recText, layer: ELayer.cloud, ok: false, s: 'timeout'),
    );
    walk('cal', const Duration(minutes: 4));
    walk('ptt', const Duration(minutes: 4, seconds: 20), s: 'rq-08');
    walk('say', const Duration(minutes: 4));
    walk('price', const Duration(minutes: 3), until: 6, s: 'cp-trip');
    walk('card', const Duration(minutes: 2), until: 4, s: 'cp-trip');
    return out..sort((a, b) => a.t.compareTo(b.t));
  }

  void publish() {
    final now = w.now();
    final all = [
      oddView(_events, now: now),
      for (final c in kTraceChains)
        chainView(
          diagnoseChain(c.id, _events, now: now.millisecondsSinceEpoch),
          now: now,
          pulled: _events.isNotEmpty,
        ),
    ];
    // 有事的排前面，次序和真的一样。
    const order = [Level.bad, Level.warn, Level.busy, Level.ok, Level.plain];
    chains.value = [for (final l in order) ...all.where((c) => c.level == l)];
  }

  @override
  Future<List<TraceEvt>> events({int limit = _kMaxEvents}) async {
    await w.pause(kQuick);
    return _events.reversed.take(limit.clamp(0, _kMaxEvents)).toList();
  }

  @override
  Future<CrashGetRsp> crash() async {
    w.clip.needClip();
    await w.pause(kQuick);
    return const CrashGetRsp(found: false);
  }

  /* ---------------- 报告 ---------------- */

  @override
  Future<String> report() async {
    await w.pause(kSlow);
    final now = w.now();
    final fw = w.clip.state?.fw;
    final d = _last;
    final text = [
      'PISEN Next 诊断报告（演示数据）',
      '生成时间：${now.year}年${now.month}月${now.day}日 ${fmtClock(now)}',
      '背夹程序：${fw == null ? '没有背夹' : '主控 ${fw.p4}，无线芯片 ${fw.c6}，字库 ${fw.res}'}',
      '',
      '自检：${d == null ? '没有测过' : '${kDiagSuites[d.suite]?.$1 ?? '单项'}，${d.verdict}'}',
      for (final r in d?.rows ?? const <DiagRow>[])
        if (r.item.st != EDiagSt.pass)
          '  ${r.item.id}  ${r.item.st.wire}  ${r.item.val ?? ''}${r.item.unit ?? ''}',
      '',
      '业务：',
      for (final c in chains.value) '  ${c.title}：${c.text}',
      '',
      '最近的埋点：',
      for (final e in _events.reversed.take(_kReportEvents))
        '  ${e.t}  ${e.n}  ${e.ok == false ? '没成' : '成了'}',
      '',
      '这份报告不含日程、人名、号码和录音文字。',
      '',
    ].join('\n');
    return w.write('PISEN 诊断报告 演示', 'txt', text);
  }

  @override
  Future<void> upload() async {
    if (!w.account.view.value.signedIn) {
      throw const BrainError('现在没有云端，发不过去。点「导出报告」，把文件发给客服。', code: 'no_cloud');
    }
    w.needNet();
    await w.pause(kSlow);
    _ticket = _kTicket;
    _last == null && !_running ? view.value = DiagView(sent: _ticket) : _show();
    w.say('这是演示', '真的用起来，这里会把诊断报告发给客服，再给你一个编号。');
  }

  /// 解绑以后，上次的结果说的是别的背夹了。
  void detach() {
    w.cancel(_next);
    _running = false;
    _last = null;
    view.value = DiagView(sent: _ticket);
  }

  void wipe() {
    _ticket = '';
    detach();
    _events = const [];
    publish();
  }
}

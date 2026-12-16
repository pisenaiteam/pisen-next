/// 业务链走到哪、断在哪。「断在哪一步、算谁的」由 pn_protocol 的 [diagnoseChain] 判，这里只管怎么说给人听。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';

/// 还停在等人那一步、又过了这么久的，不再说「正在等」。
const Duration kChainStale = Duration(hours: 24);

/// 「别的异常」看最近几天。
const Duration kOddWindow = Duration(days: 7);

/// 到点提醒晚了多少毫秒算不正常。待样机定。
const int _lateAlarmMs = 30000;

/// 最慢一次存盘超过这个数会丢声音（docs/05 第 8 节 store.sync）。
const int _slowSyncMs = 1000;

/// 早于这个时刻的都是没对过时的。
final int _saneMs = DateTime.utc(2026).millisecondsSinceEpoch;

DateTime? _at(int ms) => ms < _saneMs ? null : DateTime.fromMillisecondsSinceEpoch(ms);

String _dot(String s) => s.isEmpty || RegExp(r'[。！？]$').hasMatch(s) ? s : '$s。';

/// 多半是谁的问题。没配置这一层里分得更细：没授权、额度、绑定，下一步要做的事不一样。
String blameText(ELayer l, {String? why}) => switch (l) {
  ELayer.config => switch (why) {
    'auth' || 'denied' => '没授权',
    'quota' => '额度用完了',
    'refused' || 'no_bond' || 'not_bound' || 'bad_sig' || 'bad_clip' => '绑定对不上了',
    _ => '没配置',
  },
  _ => kLayers[l]?.name ?? '',
};

/// 断了以后，旁边那颗按钮去哪。
(Fix, String?) _fixFor(ELayer l, TraceStep s, String? why) => switch (l) {
  ELayer.link => (Fix.connect, null),
  ELayer.config when s.codes == 'ble' && why == 'denied' => (Fix.permission, 'bluetooth'),
  ELayer.config when s.codes == 'svc' => (Fix.configure, null),
  ELayer.app when why == 'bad_reply' || why == 'bad_op' || why == 'bad_field' || why == 'bad_json' => (
    Fix.upgrade,
    null,
  ),
  _ => (Fix.none, null),
};

/// 一条链的诊断结果 → 界面上的一条。[pulled] 背夹的记录有没有拿到过。
ChainView chainView(TraceVerdict v, {required DateTime now, required bool pulled}) {
  final c = v.chain;
  final reached = v.last?.n ?? 0;
  final fail = v.state == TraceState.broken ? v.step : null;

  StepSt stOf(TraceStep s) {
    final h = v.hits[s.n];
    if (h != null) return h.ok ? StepSt.ok : StepSt.fail;
    if (s.n == fail?.n) return StepSt.fail;
    // 后面的都到了，自己却没有：可选的没发生，或者漏打了点，都不是断在这里。
    final over = v.state == TraceState.done && s.n > (v.step?.n ?? 0);
    return s.n < reached || over ? StepSt.skip : StepSt.todo;
  }

  int? msOf(TraceStep s) {
    final h = v.hits[s.n], p = v.hits[s.prev];
    return h == null || p == null || h.at < p.at ? null : h.at - p.at;
  }

  final steps = [
    for (final s in c.steps)
      ChainStep(
        s.name,
        s.n == fail?.n ? v.layer : _layerOf(v.hits[s.n]) ?? s.layer,
        stOf(s),
        at: _at(v.hits[s.n]?.at ?? 0),
        ms: msOf(s),
      ),
  ];
  final at = _at(v.startMs);
  ChainView out(Level l, String text, {List<String> see = const [], Fix fix = Fix.none, String? arg}) =>
      ChainView(c.id, c.name, steps, level: l, text: text, at: at, see: see, fix: fix, arg: arg);

  final was = v.last == null ? '刚开始。' : '走到第 ${v.last!.n} 步「${v.last!.name}」。';
  final old = at != null && now.difference(at) > kChainStale;
  switch (v.state) {
    case TraceState.none:
      final fw = c.steps.first.who == TraceWho.fw;
      return out(Level.plain, fw && !pulled ? '还没拿到背夹的记录，连上背夹再看。' : '还没用过。');

    case TraceState.running:
      if (old) return out(Level.plain, '上次停在这里：$was后面没有动静了。');
      return out(Level.busy, v.user.isEmpty ? '$was正在等「${v.step!.name}」。' : '$was${_dot(v.user)}');

    case TraceState.unknown:
      // 不知道不等于出事：升级时背夹重启的那一分钟就是这样，不能标成警告。
      return out(old ? Level.plain : Level.busy, '$was下一步由背夹记，它的记录还没拿到，连上背夹再看。');

    case TraceState.done:
      // 主线走完了，但有一步没成、后来也没补上：例如无线芯片没起来，开机照样算完。
      final left = v.fails.where((h) => v.hits[h.step.n] == h).firstOrNull;
      if (left == null) return out(Level.ok, v.user.isEmpty ? '上次走完了，没有问题。' : _dot(v.user));
      final layer = _layerOf(left) ?? left.step.layer;
      final say = left.why?.user ?? '';
      return out(
        Level.warn,
        '走完了，但第 ${left.step.n} 步「${left.step.name}」没成：'
        '${_dot(say.isEmpty || left.why!.weak ? left.step.user : say)}${_guess(layer, left.why?.name)}${_seeText(layer, left.step.see)}',
        see: left.step.see,
      );

    case TraceState.broken:
      final s = v.step!, why = v.hits[s.n]?.why?.name;
      final (fix, arg) = _fixFor(v.layer, s, why);
      final mine = v.layer == ELayer.user;
      return out(
        mine || v.layer == ELayer.config ? Level.warn : Level.bad,
        '断在第 ${s.n} 步「${s.name}」：${_dot(v.user)}${_guess(v.layer, why)}${_seeText(v.layer, s.see)}',
        see: s.see,
        fix: fix,
        arg: arg,
      );
  }
}

ELayer? _layerOf(TraceHit? h) {
  if (h == null || h.ok) return null;
  final own = h.evt.layer;
  return h.why?.layer ?? (own == null || own == ELayer.none ? h.step.layer : own);
}

String _guess(ELayer l, String? why) => switch (l) {
  ELayer.user => '不是坏了，等你处理。',
  ELayer.none => '',
  _ => '多半是${blameText(l, why: why)}。',
};

/// 断在背夹这边的，自检能说清是不是零件坏了。
String _seeText(ELayer l, List<String> see) {
  if (see.isEmpty || (l != ELayer.hardware && l != ELayer.firmware && l != ELayer.link)) return '';
  return '想确认就跑一次自检：${see.take(3).map((id) => diagDef(id)?.name ?? id).join('、')}。';
}

/// 不成链的单点里，哪些出现了就说明有事。没失败的「对了一次时」「提醒响过了」不算。
bool isOdd(TraceEvt e) {
  if (e.ok == false) return true;
  return switch (e.n) {
    TraceName.linkBadFrame ||
    TraceName.linkAuthFail ||
    TraceName.timeLost ||
    TraceName.sysPanic ||
    TraceName.sysBrownout ||
    TraceName.sysHot ||
    TraceName.memLow ||
    TraceName.c6Lost ||
    TraceName.storeErr ||
    TraceName.storeRemount ||
    TraceName.storeRecover ||
    TraceName.storeFull ||
    TraceName.offStuck ||
    TraceName.appCrash ||
    TraceName.appFrozen => true,
    TraceName.storeSync => (e.b ?? 0) > _slowSyncMs,
    TraceName.audioDrop || TraceName.audioUnderrun => (e.a ?? 0) > 0,
    TraceName.alarmFire => (e.a ?? 0) > _lateAlarmMs,
    _ => false,
  };
}

final Map<String, TraceStep> _points = {for (final p in kTracePoints) p.ev: p};

/// 不属于哪条业务、但出现了就该看一眼的事，合成一条：死机、掉电、录音盘出错、无线芯片没反应……
/// [evts] 是换算过时间的时间线。
ChainView oddView(List<TraceEvt> evts, {required DateTime now}) {
  final from = now.subtract(kOddWindow).millisecondsSinceEpoch;
  final n = <String, int>{};
  final last = <String, TraceEvt>{};
  for (final e in evts) {
    // 没有时间的也算：背夹一直没对过时，正是要查的时候。
    if (!_points.containsKey(e.n) || !isOdd(e) || (e.t > 0 && e.t < from)) continue;
    n[e.n] = (n[e.n] ?? 0) + 1;
    last[e.n] = e;
  }
  final found = last.values.toList()..sort((a, b) => b.t.compareTo(a.t));
  if (found.isEmpty) return const ChainView('odd', '别的异常', [], level: Level.ok, text: '最近 7 天没有。');
  ELayer layer(TraceEvt e) => _layerOf(TraceHit(e.t, _points[e.n]!, e)) ?? _points[e.n]!.layer;
  final top = found.first, p = _points[top.n]!, when = fromSecOrNull(top.t ~/ 1000);
  final hard = found.any((e) => layer(e) == ELayer.hardware || layer(e) == ELayer.firmware);
  return ChainView(
    'odd',
    '别的异常',
    [
      for (final e in found)
        ChainStep(
          n[e.n] == 1 ? _points[e.n]!.name : '${_points[e.n]!.name}（${n[e.n]} 次）',
          layer(e),
          StepSt.fail,
          at: _at(e.t),
        ),
    ],
    level: hard ? Level.bad : Level.warn,
    text:
        '最近 7 天有 ${found.length} 种。最近一次${when == null ? '' : '是${fmtWhen(when, now)}'}：${p.name}。'
        '${_dot(p.user)}${_guess(layer(top), null)}${_seeText(layer(top), p.see)}',
    at: _at(top.t),
    see: p.see,
  );
}

// 用假埋点测「断在哪一步」。不依赖任何包，直接 dart 跑。
import 'dart:io';

import '../../../packages/pn_protocol/lib/src/gen/diag.g.dart';
import '../../../packages/pn_protocol/lib/src/gen/messages.g.dart';

const T = 1765900000000; // 随便一个对过时的时刻
int _checks = 0;
final _bad = <String>[];

void eq(String what, Object? got, Object? want) {
  _checks++;
  if ('$got' != '$want') _bad.add('$what：得到 $got，应为 $want');
}

void has(String what, String got, String part) {
  _checks++;
  if (!got.contains(part)) _bad.add('$what：「$got」里没有「$part」');
}

/// ms = 从 T 起多少毫秒。
TraceEvt e(String n, int ms, {bool ok = true, int? a, int? b, String? s, ELayer? layer, int? up}) =>
    TraceEvt(t: T + ms, up: up ?? 100000 + ms, n: n, ok: ok, a: a, b: b, s: s, layer: layer);

/// 背夹还没对过时的埋点。
TraceEvt e0(String n, int up, {bool ok = true, int? a}) => TraceEvt(t: 0, up: up, n: n, ok: ok, a: a);

List<TraceEvt> ptt(int from, {int upTo = 11}) => [
      for (final (i, n) in ['ptt.down', 'ptt.mic', 'ptt.begin', 'ptt.recv', 'ptt.stt', 'ptt.think', 'ptt.reply', 'ptt.show'].indexed)
        if (traceStep(n)!.n <= upTo) e(n, from + i * 500),
    ];

void hand() {
  var v = diagnoseChain('ptt', const [], now: T);
  eq('没发生过', v.state, TraceState.none);

  v = diagnoseChain('ptt', ptt(0), now: T + 4000);
  eq('走完', v.state, TraceState.done);
  eq('走完停在', v.step!.ev, 'ptt.show');
  eq('走完没有断层', v.layer, ELayer.none);
  eq('走完没漏点', v.missed.length, 0);

  // 外部服务的错。照 Kernel.svc() 的写法：a 是耗时、s 是原因名、layer 是它自己分的
  List<TraceEvt> stt(String? why, {int ms = 0, ELayer? layer}) => [...ptt(0, upTo: 7), e('ptt.stt', 2500, ok: false, a: ms, s: why, layer: layer)];
  v = diagnoseChain('ptt', stt('offline', layer: ELayer.network), now: T + 2600);
  eq('没网 状态', v.state, TraceState.broken);
  eq('没网 断点', v.step!.n, 8);
  eq('没网 算网络的', v.layer, ELayer.network);
  has('没网 对用户说', v.user, '手机没有网');
  has('没网 给工程师', v.eng, '原因 offline：手机没网');
  v = diagnoseChain('ptt', stt('notConfigured', ms: 1, layer: ELayer.config), now: T + 2600);
  eq('没填密钥算没配置', v.layer, ELayer.config);
  has('耗时不许当成原因码', v.user, '还没设置好这项服务');
  v = diagnoseChain('ptt', stt('upstream', ms: 900, layer: ELayer.cloud), now: T + 2600);
  eq('对方报错算第三方', v.layer, ELayer.cloud);
  v = diagnoseChain('ptt', stt('badRequest', layer: ELayer.cloud), now: T + 2600);
  eq('码表比打点的人分得细', v.layer, ELayer.app);
  v = diagnoseChain('ptt', stt(null), now: T + 2600);
  eq('没写原因用步骤的层', v.layer, ELayer.cloud);
  has('只有耗时，不许当成序号', v.eng, '原因没认出来：a = 0');
  v = diagnoseChain('ptt', [...ptt(0, upTo: 7), e('ptt.stt', 2500, ok: false)], now: T + 2600);
  has('什么都没写就直说', v.eng, '没写原因');


  // 背夹拒绝：BrainError.code 是协议的错误名
  v = diagnoseChain('ota', [e('ota.start', 0), e('ota.get', 9000), e('ota.begin', 9500, ok: false, a: -11)], now: T + 9600);
  eq('背夹的编号不认层就用步骤的', v.layer, ELayer.user);
  v = diagnoseChain('card', [e('card.make', 0, s: 'ck-1'), e('card.put', 300, ok: false, s: 'no_space')], now: T + 400);
  eq('背夹存满了算等人', v.layer, ELayer.user);
  has('背夹存满了 对用户说', v.user, '存满了');
  v = diagnoseChain('card', [e('card.make', 0, s: 'ck-1'), e('card.put', 300, ok: false, s: 'brand_new', layer: ELayer.firmware)], now: T + 400);
  eq('固件比 App 新，不认识的原因听打点的人', v.layer, ELayer.firmware);
  eq('不认识的原因用步骤的话', v.user, traceStep('card.put')!.user);
  has('不认识的原因照写', v.eng, '原因没认出来：s = brand_new');
  // 没有原因码的步骤也不许因为乱写了 s 就把失败藏起来
  v = diagnoseChain('rec', [for (final (i, n) in ['rec.start', 'rec.mic', 'rec.enc', 'rec.disk', 'rec.seal', 'rec.stop'].indexed) e(n, i * 100),
    e('rec.got', 9000, s: 'r-a'), e('rec.text', 12000, s: 'r-a'), e('rec.sum', 13000, s: 'r-a'), e('rec.todo', 13100, ok: false, s: 'oops')], now: T + 14000);
  eq('乱写的 s 不当编号', '${v.state.name} ${v.step!.ev}', 'broken rec.todo');
  eq('前面的记录还在', v.hits[10]?.evt.s, 'r-a');

  // 花钱、隐私的事：笼统的原因不许盖掉这一步自己的提醒
  final ride = [for (final (i, n) in ['ride.ask', 'ride.from', 'ride.quote', 'ride.put', 'ride.yes'].indexed) e(n, i * 1000, s: 'ar-1')];
  v = diagnoseChain('ride', [...ride, e('ride.order', 19000, ok: false, a: 15000, s: 'timeout')], now: T + 20000);
  eq('下单超时 断点', v.step!.ev, 'ride.order');
  eq('下单超时 算第三方', v.layer, ELayer.cloud);
  has('下单超时不劝人重来', v.user, '别急着再叫一次');
  v = diagnoseChain('ride', [...ride, e('ride.order', 4100, ok: false, s: 'expired')], now: T + 5000);
  has('报价过期就直说', v.user, '过期了');
  v = diagnoseChain('reset', [e('reset.hold', 0), e('reset.stop', 500), e('reset.wipe', 9000, ok: false, a: -6)], now: T + 9100);
  has('没清干净要提醒别给人', v.user, '别急着给别人用');
  v = diagnoseChain('rec', [e('rec.start', 0, ok: false, a: -6)], now: T + 100);
  eq('等人的步骤报读写错，算硬件', v.layer, ELayer.hardware);
  has('等人的步骤报读写错，用原因的话', v.user, '读写出错');

  // 硬件：麦没开起来
  v = diagnoseChain('ptt', [e('ptt.down', 0), e('ptt.mic', 100, ok: false, a: -6)], now: T + 200);
  eq('麦坏 断点', v.step!.ev, 'ptt.mic');
  eq('麦坏 算硬件', v.layer, ELayer.hardware);
  has('麦坏 用这一步自己的话', v.user, '麦克风没打开');
  has('麦坏 给工程师', v.eng, '原因 -6 IO');
  eq('麦坏 最后走到', v.last!.ev, 'ptt.down');
  eq('麦坏 建议自检', v.step!.see.first, 'mic.alive');

  // 没有失败也没有下文
  final upTo5 = ptt(0, upTo: 5);
  v = diagnoseChain('ptt', upTo5, now: T + 30000);
  eq('还没到时限', v.state, TraceState.running);
  eq('在等哪一步', v.step!.ev, 'ptt.recv');
  v = diagnoseChain('ptt', upTo5, now: T + 80000);
  eq('过了时限', v.state, TraceState.broken);
  eq('声音没到手机', v.step!.ev, 'ptt.recv');
  eq('算蓝牙的', v.layer, ELayer.link);
  has('写明等了多久', v.eng, '之后等了 79 秒');

  // 背夹的记录还没拿到：不许说成断了
  final app = ptt(0, upTo: 10);
  v = diagnoseChain('ptt', app, now: T + 60000, fwUpTo: T + 3200);
  eq('背夹记录没到', v.state, TraceState.unknown);
  eq('背夹记录没到 等的是', v.step!.ev, 'ptt.show');
  v = diagnoseChain('ptt', app, now: T + 60000);
  eq('背夹记录到了还是没有', v.state, TraceState.broken);
  eq('那就是背夹程序', v.layer, ELayer.firmware);

  // 正常收场
  v = diagnoseChain('ptt', [e('ptt.down', 0, a: 0), e('ptt.mic', 100), e('ptt.save', 4000, a: 1)], now: T + 500000);
  eq('没连手机先记下', v.state, TraceState.done);
  has('先记下 对用户说', v.user, '先记下了');
  v = diagnoseChain('ptt', [e('ptt.down', 0), e('ptt.mic', 100), e('ptt.short', 600, a: 600)], now: T + 500000);
  eq('说得太短', v.state, TraceState.done);

  // 重试成功
  v = diagnoseChain('ptt', [...stt('timeout'), e('ptt.stt', 5000, a: 1200), e('ptt.think', 7000), e('ptt.reply', 7200), e('ptt.show', 7400)], now: T + 8000);
  eq('重试成功算完成', v.state, TraceState.done);
  eq('失败过的留着', v.fails.length, 1);
  v = diagnoseChain('ptt', [...stt('timeout'), e('ptt.stt', 5000, a: 1200)], now: T + 6000);
  eq('重试成功接着走', v.state, TraceState.running);
  eq('重试成功接着等', v.step!.ev, 'ptt.think');

  // 没听清，手机把「没听清」送回背夹显示：后面几步都成功，仍然断在听懂那一步
  v = diagnoseChain('ptt', [...stt('upstream'), e('ptt.reply', 2700), e('ptt.show', 2900)], now: T + 9000);
  eq('背夹显示了没办成，不算办成', '${v.state.name} ${v.step!.ev}', 'broken ptt.stt');
  v = diagnoseChain('ptt', [...ptt(0), e('ptt.show', 9000, ok: false)], now: T + 9100);
  eq('走完以后又报失败，算断', '${v.state.name} ${v.step!.ev}', 'broken ptt.show');
  // 下单没回音，查单查到了，补打一次下单成功
  final found = [...ride, e('ride.order', 19000, ok: false, s: 'timeout'), e('ride.check', 20000, s: 'ar-1')];
  eq('查到了没补打', diagnoseChain('ride', found, now: T + 21000).step!.ev, 'ride.order');
  v = diagnoseChain('ride', [...found, e('ride.order', 20100, s: 'ar-1')], now: T + 21000);
  eq('查到了补打', '${v.state.name} ${v.step!.ev}', 'running ride.match');

  // 上一次断了，这一次好了；以及反过来
  v = diagnoseChain('ptt', [...stt('offline'), ...ptt(60000)], now: T + 64000);
  eq('只看最近一次（好）', v.state, TraceState.done);
  eq('从最近一次算起', v.startMs, T + 60000);
  eq('上一次的失败不带过来', v.fails.length, 0);
  v = diagnoseChain('ptt', [...ptt(0), e('ptt.down', 60000), e('ptt.mic', 60100, ok: false, a: -6)], now: T + 64000);
  eq('只看最近一次（坏）', v.step!.ev, 'ptt.mic');
  eq('旧的步骤不算数', v.hits.length, 2);

  // 漏打了点：业务没断
  v = diagnoseChain('ptt', [for (final x in ptt(0)) if (x.n != 'ptt.think') x], now: T + 64000);
  eq('漏点不算断', v.state, TraceState.done);
  eq('漏的是谁', v.missed.map((s) => s.ev).join(), 'ptt.think');

  // 可选步失败：继续走，但要看得见
  final boot = [e('boot.start', 0, a: 0), e('boot.cfg', 50), e('boot.c6', 6000, ok: false, a: -8), e('boot.ui', 6500, a: 0), e('boot.ready', 6800)];
  v = diagnoseChain('boot', boot, now: T + 9000);
  eq('无线芯片没起来也能开机', v.state, TraceState.done);
  eq('无线芯片的失败留着', v.fails.single.step.ev, 'boot.c6');

  // 没对过时：同一次开机里后来对了时，前面的跟着换算
  v = diagnoseChain('boot', [
    e0('boot.start', 10), e0('boot.cfg', 60), e0('boot.ui', 900), e0('boot.ready', 1200), // 上一次开机，一直没对时
    e0('boot.start', 12), e0('boot.cfg', 70), e0('boot.ui', 800), e('time.set', 20000, up: 30000), e('boot.ready', 20500, up: 30500),
  ], now: T + 21000);
  eq('没对时也能判', v.state, TraceState.done);
  eq('没对时的换算成真时间', v.startMs, T + 20000 - 30000 + 12);
  eq('两次开机不混', v.hits[1]!.evt.up, 12);
  eq('没对时的步骤也有时刻', v.hits[3]!.at - v.hits[1]!.at, 58);

  // 两边钟差 1.5 秒：背夹的第 2 步记得比手机的第 1 步还早
  final xf = [
    for (final from in [0, 60000])
      ...[e('xfer.open', from), e('xfer.start', from + 200 - 1500, a: 1), e('xfer.first', from + 500), e('xfer.last', from + 3000), e('xfer.crc', from + 3050)],
  ];
  v = diagnoseChain('xfer', xf, now: T + 70000);
  eq('钟差 完成', v.state, TraceState.done);
  eq('钟差 没漏', v.missed.length, 0);
  eq('钟差 背夹那步归这一次', v.hits[2]!.at, T + 60000 + 200 - 1500);

  // 一次推几张卡：最后一张没送到，别被前一张的「办完了」盖住
  final cards = [
    e('card.make', 0, s: 'ck-1'), e('card.put', 200, s: 'ck-1'), e('card.make', 300, s: 'ck-2'), e('card.put', 600, ok: false, s: 'timeout'),
    e('card.show', 900), e('card.yes', 5000, s: 'ck-1'), e('card.done', 6000, s: 'ck-1'),
  ];
  v = diagnoseChain('card', cards, now: T + 9000);
  eq('第二张断了', v.state, TraceState.broken);
  eq('第二张断在', v.step!.ev, 'card.put');
  has('第二张 对用户说', v.user, '背夹没回应');
  eq('第一张的不混进来', v.hits.containsKey(7), false);
  v = diagnoseChain('card', [...cards, e('card.put', 8000, s: 'ck-2'), e('card.show', 8200)], now: T + 9000);
  eq('第二张补上了，在等人按', '${v.state.name} ${v.step!.ev}', 'running card.yes');

  // 第二场会开录时，第一场还在转写
  List<TraceEvt> dev(int t, {bool stop = true}) => [
        e('rec.start', t), e('rec.mic', t + 100), e('rec.enc', t + 200), e('rec.disk', t + 2500),
        if (stop) ...[e('rec.seal', t + 60000), e('rec.stop', t + 90000)],
      ];
  final busy = [...dev(0), e('rec.got', 99000, s: 'r-a'), ...dev(100000, stop: false), e('rec.text', 110000, ok: false, s: 'quota')];
  v = diagnoseChain('rec', busy, now: T + 111000);
  eq('转写的错随时都要看得见', '${v.step!.ev} ${v.layer.name}', 'rec.text config');
  final ok1 = [...busy, e('rec.text', 120000, s: 'r-a'), e('rec.sum', 130000, s: 'r-a'), e('rec.todo', 130500, s: 'r-a'), e('rec.show', 131000, s: 'r-a')];
  v = diagnoseChain('rec', ok1, now: T + 132000);
  eq('第一场弄好了，第二场还在录', '${v.state.name} ${v.step!.ev}', 'running rec.seal');
  eq('第一场的失败也跟着走了', v.fails.length, 0);
  v = diagnoseChain('rec', [...ok1, e('rec.seal', 160000), e('rec.stop', 190000), e('rec.got', 199000, ok: false, s: 'link_lost')], now: T + 199100);
  eq('第二场没传过来', '${v.step!.ev} ${v.layer.name}', 'rec.got link');
  // 写得下编号的失败（没有原因码的步骤）只算在自己头上
  v = diagnoseChain('rec', [...busy.take(busy.length - 1), e('rec.todo', 110000, ok: false, s: 'r-a')], now: T + 111000);
  eq('第一场的待办没存上，不说成第二场断了', '${v.state.name} ${v.step!.ev}', 'running rec.seal');
  // 手机一直不在，回来后两场一起取
  v = diagnoseChain('rec', [...dev(0), ...dev(100000), e('rec.got', 500000, s: 'r-a'), e('rec.text', 520000, s: 'r-a'), e('rec.got', 530000, s: 'r-b')], now: T + 531000);
  eq('两场一起取，看后一场', '${v.state.name} ${v.step!.ev}', 'running rec.text');

  // 听记：录着、停了没传完、转写失败、恢复后从中间看起
  final rec = [e('rec.start', 0, a: 1), e('rec.mic', 100, a: 4), e('rec.enc', 200), e('rec.disk', 2500, a: 40), e('rec.seal', 60000, a: 1)];
  v = diagnoseChain('rec', rec, now: T + 7200000);
  eq('录两小时也不算断', v.state, TraceState.running);
  has('录着 对用户说', v.user, '还在录音');
  v = diagnoseChain('rec', [...rec, e('rec.stop', 90000, a: 90, b: 2)], now: T + 400000);
  eq('停了没传完', v.step!.ev, 'rec.got');
  eq('没传完算蓝牙', v.layer, ELayer.link);
  v = diagnoseChain('rec', [...rec, e('rec.stop', 90000), e('rec.got', 99000), e('rec.text', 120000, ok: false, s: 'quota')], now: T + 400000);
  eq('转写断在', v.step!.ev, 'rec.text');
  eq('额度用完算没配置', v.layer, ELayer.config);
  v = diagnoseChain('rec', [rec[0], rec[1], rec[2], e('rec.disk', 2500, ok: false, a: -7)], now: T + 3000);
  eq('存满了算等人', v.layer, ELayer.user);
  has('存满了 对用户说', v.user, '存满了');
  v = diagnoseChain('rec', [...rec, e('rec.cancel', 70000)], now: T + 900000);
  eq('不要了', v.state, TraceState.done);

  // 恢复出厂把前面的点清掉了，只剩后半截
  v = diagnoseChain('reset', [e('reset.wipe', 0, a: 30), e('reset.radio', 1500), e('reset.done', 2000)], now: T + 9000);
  eq('只剩后半截也认', v.state, TraceState.done);
  eq('前半截记成漏的', v.missed.map((s) => s.ev).join(' '), 'reset.hold reset.stop');

  // 绑定：背夹的点手机拿不到，缺了不算断
  final bind = ['bind.open', 'bind.found', 'bind.conn', 'bind.info', 'bind.token', 'bind.pair', 'bind.ok', 'bind.commit', 'bind.done'];
  v = diagnoseChain('bind', [for (final (i, n) in bind.indexed) e(n, i * 700)], now: T + 9000, fwUpTo: 0);
  eq('绑定不靠背夹的点', v.state, TraceState.done);
  eq('绑定没漏点', v.missed.length, 0);
  v = diagnoseChain('bind', [for (final (i, n) in bind.take(6).indexed) e(n, i * 700), e('bind.ok', 5000, ok: false, a: 4)], now: T + 9000);
  has('绑着别人 对用户说', v.user, '先在那台手机上解绑');
}

/// 每条链的每一步都试一遍：报失败、没下文，都要断在它自己身上。
void sweep() {
  for (final c in kTraceChains) {
    final must = [for (final s in c.steps) if (!s.opt) s];
    // 正常走一遍：每步花掉它的正常耗时
    final t = <int, int>{};
    for (final s in must) {
      t[s.n] = s.prev == 0 ? 0 : t[s.prev]! + (s.ms == 0 ? 1 : s.ms);
    }
    // 必经步的「上一步」也必须是必经步，不然时限没有起点
    for (final s in must) {
      eq('${s.ev} 的上一步是必经的', s.prev == 0 || !c.steps[s.prev - 1].opt, true);
    }
    final all = [for (final s in must) e(s.ev, t[s.n]!)];
    final end = T + t.values.reduce((a, b) => a > b ? a : b);
    var v = diagnoseChain(c.id, all, now: end + 1);
    eq('${c.id} 走完', v.state, TraceState.done);
    eq('${c.id} 走完没漏', v.missed.length, 0);
    for (final (i, s) in must.indexed) {
      final before = all.take(i).toList();
      v = diagnoseChain(c.id, [...before, e(s.ev, t[s.n]!, ok: false)], now: end + 1);
      eq('${s.ev} 报失败', '${v.state.name} ${v.step?.ev} ${v.layer.name}', 'broken ${s.ev} ${s.layer.name}');
      eq('${s.ev} 有话说', v.user.isNotEmpty && v.eng.isNotEmpty, true);
      for (final x in (kTraceCodes[s.codes] ?? const <String, TraceCode>{}).entries) {
        v = diagnoseChain(c.id, [...before, s.whyInS ? e(s.ev, t[s.n]!, ok: false, a: 1, s: x.key) : e(s.ev, t[s.n]!, ok: false, a: int.parse(x.key))], now: end + 1);
        eq('${s.ev} 原因 ${x.key}', '${v.step?.ev} ${v.layer.name}', '${s.ev} ${(x.value.layer ?? s.layer).name}');
        eq('${s.ev} 原因 ${x.key} 写进去了', v.eng.contains(x.value.eng), true);
        eq('${s.ev} 原因 ${x.key} 有话说', v.user.isNotEmpty, true);
      }
      if (i == 0) continue;
      v = diagnoseChain(c.id, before, now: end + 86400000);
      eq('${s.ev} 没下文', '${v.state.name} ${v.step?.ev}', '${s.timeoutMs == 0 ? 'running' : 'broken'} ${s.ev}');
      if (s.timeoutMs > 0) {
        final due = T + t[s.prev]! + s.timeoutMs;
        // 前面几步可能比它的上一步还晚，取晚的算不出「刚好到点」，只测上一步就是最后一步的
        if (must[i - 1].n == s.prev) {
          eq('${s.ev} 到点前', diagnoseChain(c.id, before, now: due).state, TraceState.running);
          eq('${s.ev} 一过点', diagnoseChain(c.id, before, now: due + 1).state, TraceState.broken);
        }
        if (s.who == TraceWho.fw) {
          eq('${s.ev} 背夹记录没到', diagnoseChain(c.id, before, now: end + 86400000, fwUpTo: T).state, TraceState.unknown);
        }
      }
    }
    // 提前结束的步骤
    for (final s in c.steps.where((s) => s.end)) {
      v = diagnoseChain(c.id, [for (final x in all) if (traceStep(x.n)!.n < s.n) x, e(s.ev, t.values.reduce((a, b) => a > b ? a : b) + 5)], now: end + 86400000);
      eq('${s.ev} 到此结束', '${v.state.name} ${v.step?.ev}', 'done ${s.ev}');
    }
  }
}

void tables() {
  eq('自检表有内容', kDiagItems.length > 100, true);
  eq('按 id 查', diagDef('pwr.vbat')!.lo, 3000.0);
  eq('查不到', diagDef('no.such'), null);
  eq('套件齐', kDiagSuites.length, EDiagSuite.values.length);
  eq('层齐', kLayers.length, ELayer.values.length - 1);
  for (final d in kDiagItems) {
    eq('${d.id} 的分组', kDiagGroups.containsKey(d.group), true);
    for (final n in d.needs) {
      eq('${d.id} 依赖', diagDef(n) != null, true);
    }
  }
  for (final s in [for (final c in kTraceChains) ...c.steps, ...kTracePoints]) {
    eq('${s.ev} 查得到', identical(traceStep(s.ev), s), true);
    eq('${s.ev} 的原因码表', s.codes == null || kTraceCodes.containsKey(s.codes), true);
    for (final x in s.see) {
      eq('${s.ev} 建议的自检', diagDef(x) != null, true);
    }
  }
  eq('手机用的名字', TraceName.pttStt, 'ptt.stt');
  eq('手机用的原因码', kTraceCodes['ble']!['${TraceWhy.bleNoBond}']!.name, 'no_bond');
}

void main() {
  tables();
  hand();
  sweep();
  print('$_checks 断言 ${_bad.length} 失败');
  for (final b in _bad.take(40)) {
    print('  $b');
  }
  exitCode = _bad.isEmpty ? 0 : 1;
}

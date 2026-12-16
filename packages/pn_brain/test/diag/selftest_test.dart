/// 自检结论的规则：找最上游、分清算谁的、没装不算坏、门限没定不说坏。
library;

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/diag/selftest.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

DiagItem d(String id, EDiagSt st, {ELayer? layer, String? why}) =>
    DiagItem(id: id, st: st, layer: layer, why: why);
const pass = EDiagSt.pass,
    fail = EDiagSt.fail,
    skip = EDiagSt.skip,
    absent = EDiagSt.absent,
    human = EDiagSt.human;

void main() {
  test('依赖一路往上找全，包括间接的；表里没有循环依赖', () {
    expect(upstreamOf('sd.speed_w'), {'sd.rw', 'sd.mount'});
    expect(upstreamOf('conn.gw'), containsAll(['conn.wifi', 'conn.wifi_cfg', 'c6.boot']));
    for (final i in kDiagItems) {
      expect(upstreamOf(i.id), isNot(contains(i.id)));
      for (final u in upstreamOf(i.id)) {
        expect(diagOrder(u), lessThan(diagOrder(i.id)), reason: '${i.id} 靠的 $u 要排在它前面');
      }
    }
  });

  test('几项一起没过：只怪最上游的那一项，别的提一句', () {
    final v = judgeSelfTest([
      d('mic.alive', fail),
      d('sd.speed_w', fail),
      d('sd.rw', fail),
      d('sd.mount', fail),
      d('chip.rev', pass),
    ]);
    expect(v.roots, ['sd.mount', 'mic.alive']);
    expect(v.level, Level.bad);
    expect(v.text, startsWith('录音盘：「录音盘在不在」没通过。多半是硬件坏了，把这份结果交给维修。'));
    expect(v.text, contains('U3'));
    expect(v.text, contains('后面 2 项也跟着没过或没测'));
    expect(v.text, contains('另外没通过的还有：麦克风。'));
  });

  test('先说硬件和程序，再说连接，最后才是差设置', () {
    final v = judgeSelfTest([
      d('conn.bound', fail),
      d('conn.wifi', fail),
      d('fw.parts', fail),
      d('motor.feel', fail),
    ]);
    expect(v.roots, ['motor.feel', 'fw.parts', 'conn.wifi', 'conn.bound']);
  });

  group('每一层的说法不一样，都说清下一步', () {
    void one(String id, Level level, List<String> say, {List<String> not = const []}) {
      test(id, () {
        final v = judgeSelfTest([d(id, fail)]);
        expect(v.level, level);
        for (final s in say) {
          expect(v.text, contains(s));
        }
        for (final s in not) {
          expect(v.text, isNot(contains(s)));
        }
      });
    }

    one('sd.mount', Level.bad, ['硬件坏了', '维修'], not: ['怎么办']);
    one('chip.crash', Level.bad, ['背夹程序', '不是零件坏', '升级固件']);
    one('conn.phone', Level.warn, ['蓝牙没连好', '不是零件坏', '靠近']);
    one('conn.session', Level.warn, ['手机 App', '不是背夹坏', '切到前台']);
    one('conn.wifi', Level.warn, ['网络的问题', '不是背夹坏', '手机热点']);
    one('conn.bound', Level.warn, ['还差一步设置', '不是坏了', '怎么办：在手机 App 里点「添加背夹」']);
    one('conn.ancs', Level.warn, ['还差一步设置', '共享系统通知']);
    one('sd.free', Level.warn, ['门限还没定', '录音快把盘占满了']);
  });

  test('没装不算坏：全过时照样说没问题，并列出没装的', () {
    final v = judgeSelfTest([d('sd.mount', pass), d('tp.id', absent), d('disp.dsi', skip)]);
    expect(v.level, Level.ok);
    expect(v.roots, isEmpty);
    expect(v.text, '没发现问题，1 项都通过了。有 1 项这次没测。没装的不算坏：屏和触摸。');
  });

  test('门限没定的：不说它坏了；但连累了别的项，是真没反应，照样直说', () {
    final alone = judgeSelfTest([d('chip.temp', fail), d('sd.mount', pass)]);
    expect(alone.level, Level.warn);
    expect(alone.text, contains('没过不等于坏了'));
    expect(alone.text, isNot(contains('硬件坏了')));

    final dead = judgeSelfTest([d('c6.boot', fail), d('c6.fw', skip), d('conn.phone', skip)]);
    expect(dead.level, Level.bad);
    expect(dead.text, contains('多半是硬件坏了'));
    expect(dead.text, contains('后面 2 项也跟着没过或没测'));
  });

  test('门限没定又没连累别人的，排在真坏的后面', () {
    expect(judgeSelfTest([d('chip.temp', fail), d('led.rec', fail)]).roots, ['led.rec', 'chip.temp']);
  });

  test('还有要人看的：先不说全好', () {
    final v = judgeSelfTest([d('sd.mount', pass), d('disp.bars', human), d('disp.red', human)]);
    expect(v.level, Level.plain);
    expect(v.text, '测过的都正常，还有 2 项要你看一眼。');
  });

  test('一项都没有', () {
    expect(judgeSelfTest(const []).text, '没有测到结果。');
    expect(judgeSelfTest(const []).level, Level.plain);
  });

  test('背夹比 App 新，多出来的项也不崩，说清楚 App 不认识', () {
    final v = judgeSelfTest([d('new.thing', fail, layer: ELayer.hardware)]);
    expect(v.text, contains('更新 App'));
    final r = diagRows({'new.thing': d('new.thing', fail)}).single;
    expect(r.title, 'new.thing');
    expect(r.group, '其他');
    expect(r.why, contains('更新 App'));
  });

  test('背夹给了更准的归因就听它的', () {
    expect(judgeSelfTest([d('sd.mount', fail, layer: ELayer.firmware)]).text, contains('背夹程序'));
    expect(judgeSelfTest([d('sd.mount', fail, layer: ELayer.none)]).text, contains('硬件坏了'));
  });

  test('结果列表：按表的先后；缺的上下限、单位、问题从表里补；每种结果的说明', () {
    final rows = diagRows({
      for (final x in [
        d('disp.bars', human),
        d('sd.speed_w', skip),
        d('sd.rw', fail),
        d('sd.mount', fail),
        d('key.left', skip),
        d('tp.id', absent),
        d('chip.rev', pass),
      ])
        x.id: x,
    });
    expect(rows.map((r) => r.item.id), [
      'chip.rev',
      'sd.mount',
      'sd.rw',
      'sd.speed_w',
      'key.left',
      'tp.id',
      'disp.bars',
    ]);
    DiagRow row(String id) => rows.firstWhere((r) => r.item.id == id);
    expect(row('chip.rev').item.lo, diagDef('chip.rev')!.lo);
    expect(row('chip.rev').why, isEmpty);
    expect(row('sd.mount').group, '录音盘');
    expect(row('sd.mount').why, allOf(contains('U3'), contains('怎么查：')));
    expect(row('sd.rw').why, startsWith('先看「录音盘在不在」：它没过'));
    expect(row('sd.speed_w').why, '「录音盘在不在」没过或没装，这一项没法测。');
    expect(row('key.left').why, startsWith('这次没测：10 秒没按'));
    expect(row('tp.id').why, '没装，不算坏。');
    expect(row('disp.bars').why, contains('彩条完整吗'));
    expect(row('disp.bars').item.ask, contains('彩条完整吗'));
  });

  test('接下来该测哪一项：套件按表的先后，点名的只在点名里找', () {
    final quick = [
      for (final i in kDiagItems)
        if (i.suites.contains(EDiagSuite.quick)) i.id,
    ];
    expect(nextItem(EDiagSuite.quick, const [], {})!.id, quick.first);
    expect(nextItem(EDiagSuite.quick, const [], {quick[0], quick[1]})!.id, quick[2]);
    expect(nextItem(EDiagSuite.quick, const [], quick.toSet()), isNull);
    expect(nextItem(null, const ['sd.rw', 'sd.mount'], {'sd.mount'})!.id, 'sd.rw');
  });

  test('正在测的时候，要用户动手的写出来；要人看的等背夹问了再说', () {
    expect(progressText(diagDef('key.left')), '正在测：左键。请按一下左键。');
    expect(progressText(diagDef('sd.mount')), '正在测：录音盘在不在。');
    expect(progressText(diagDef('disp.bars')), '正在测：彩条。');
    expect(progressText(null), '正在自检。');
  });

  test('文案：表里带过来的话和自己写的，都没有禁用的说法', () {
    final bad = RegExp('小光|工牌|约车|AI 代接|首屏|圆键|长条键');
    for (final i in kDiagItems) {
      final all = {i.id: d(i.id, fail)};
      expect(judgeSelfTest(all.values).text, isNot(matches(bad)), reason: i.id);
      expect(diagRows(all).single.why, isNot(matches(bad)), reason: i.id);
    }
  });
}

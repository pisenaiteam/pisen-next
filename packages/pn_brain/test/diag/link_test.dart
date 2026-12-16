/// 接上真的 link 和协议包的假背夹跑一次自检：逐项推送、断线、上次结果都走真的协议。
library;

import 'dart:async';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/diag/diag.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import '../link/rig.dart';

void main() {
  late DiagModule m;

  Future<Rig> ready(FakeAsync t) async {
    final r = Rig(t);
    r.clip.caps.remove('lan');
    await r.bound(
      setup: (_) {
        final k = r.phone.k;
        k.modules.add(m = DiagModule(k));
        unawaited(m.start());
      },
    );
    r.clip.calls.clear();
    return r;
  }

  DiagView v() => m.api.view.value;

  test('跑完一整套：一项一项出来，最后一句人话', () {
    inFake((t) async {
      final r = await ready(t);
      final seen = <int>{};
      m.api.view.changes.listen((x) => seen.add(x.done));
      await m.api.start(EDiagSuite.quick);
      while (v().running && v().ask == null) {
        await pass(ms * 50);
      }
      // 要人看的，一项一项答。
      while (v().ask != null) {
        await m.api.answer(v().ask!.item.id, true);
        await pass(ms * 50);
      }
      final quick = kDiagItems.where((d) => d.suites.contains(EDiagSuite.quick)).length;
      expect(v().running, isFalse);
      expect((v().done, v().total, v().rows.length), (quick, quick, quick));
      expect(v().level, Level.ok);
      expect(seen.length, greaterThan(1), reason: '不是最后一下子全出来');
      expect(r.clip.calls.map((c) => c.op), contains('diag_start'));
    });
  });

  test('跑到一半断线：说清楚断了，不当成零件坏了', () {
    inFake((t) async {
      final r = await ready(t);
      // 开始以后一项结果都不来，然后断开。
      r.clip.on['diag_start'] = (_) => {'run': 9, 'n': 5};
      await m.api.start(EDiagSuite.quick);
      await pass(sec);
      expect(v().running, isTrue);
      r.goAway();
      await pass(sec * 2);
      expect(v().verdict, contains('断'));
      expect(v().level, isNot(Level.bad));
    });
  });

  test('上次的结果从背夹上取回来', () {
    inFake((t) async {
      final r = await ready(t);
      await m.api.start(EDiagSuite.storage);
      await pass(sec * 3);
      await r.phone.k.store.remove('diag.json');
      await r.kill(
        setup: (_) {
          final k = r.phone.k;
          k.modules.add(m = DiagModule(k));
          unawaited(m.start());
        },
      );
      await r.phone.until(ClipPhase.ready);
      await m.api.loadLast();
      final n = kDiagItems.where((d) => d.suites.contains(EDiagSuite.storage)).length;
      expect(v().rows, hasLength(n));
    });
  });
}

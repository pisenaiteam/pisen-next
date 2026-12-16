/// 升级和诊断页合起来看：升到哪一步、断在哪、找谁。
library;

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:test/test.dart';

import 'clip_sim.dart';

void rig(String name, void Function(OtaRig r) f) =>
    test(name, () => fakeAsync((t) => f(OtaRig(t, diag: true))));

void main() {
  rig('两轮都升完：一路都不说断了，最后走到头', (r) {
    r
      ..tick =
          const Duration(seconds: 4) // 字库那一轮传两分钟，比「两边版本对上」的时限长也不许误报
      ..up();
    r.run(r.api.useFile(Kit().file));
    expect(r.chain.text, '还没用过。');
    r.run(r.api.start());
    for (var i = 0; i < 80 && r.v.phase != OtaPhase.done; i++) {
      r.t.elapse(const Duration(seconds: 10));
      expect(r.chain.level, anyOf(Level.busy, Level.ok), reason: '${r.v.phase} ${r.chain.text}');
    }
    expect(r.v.phase, OtaPhase.done);
    expect(r.chain.level, Level.ok);
    expect(r.chain.steps.map((s) => s.st), everyElement(StepSt.ok));
  });

  rig('新版本没启动成功：诊断页指着「新版本跑起来」，算背夹程序的，说已经退回', (r) {
    r
      ..sick = true
      ..up();
    r.run(r.api.useFile(Kit().file));
    r.run(r.api.start());
    r.t.elapse(const Duration(minutes: 6));
    expect(r.v.phase, OtaPhase.failed);
    expect(r.chain.level, Level.bad);
    expect(r.chain.text, startsWith('断在第 7 步「新版本跑起来」：新版本没启动成功，已经退回原来的版本，照常能用'));
    expect(r.chain.text, contains('多半是背夹程序。'));
    expect(r.chain.see, contains('fw.trial'));
  });

  rig('电量低被拦下：指着「背夹同意升级」，是等人做一件事，不是坏了', (r) {
    r
      ..change(fakeState(batt: 20))
      ..up();
    r.run(r.api.useFile(Kit().file));
    r.run(r.api.start());
    expect(r.chain.text, startsWith('断在第 3 步「背夹同意升级」：背夹现在不能升级：要接着电源或电量 30% 以上'));
  });

  rig('用户取消：说是自己取消的，不赖别人', (r) {
    r.up();
    r.run(r.api.useFile(Kit().file));
    r.run(r.api.start());
    r.t.elapse(const Duration(seconds: 1));
    r.run(r.api.cancel());
    expect(r.chain.text, contains('已取消'));
  });
}

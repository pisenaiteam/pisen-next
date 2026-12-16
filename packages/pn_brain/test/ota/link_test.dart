/// 接上真的 link 和协议包的假背夹升一次：分帧、断点、op_done、重启后重新核对身份都是真的。
library;

import 'dart:async';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/ota/ota.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import '../link/rig.dart';
import 'clip_sim.dart' show Kit;

void main() {
  late OtaModule m;

  void Function(Object) add(Rig r) => (_) {
    final k = r.phone.k
      ..cards = FakeCards()
      ..acts = FakeActs()
      ..calls = FakeCalls()
      ..today = FakeToday();
    k.modules.add(m = OtaModule(k));
    unawaited(m.start());
  };

  Future<Rig> ready(FakeAsync t) async {
    final r = Rig(t);
    // 局域网要真套接字，假时钟里开不了。
    r.clip
      ..caps.remove('lan')
      ..fw = '0.1.0';
    await r.bound(setup: add(r));
    r.clip.calls.clear();
    return r;
  }

  Future<OtaView> until(FakeAsync t, OtaPhase p) async {
    final end = t.elapsed + const Duration(minutes: 10);
    while (m.api.view.value.phase != p) {
      if (t.elapsed > end) fail('等不到 $p，停在 ${m.api.view.value.phase}：${m.api.view.value.text}');
      await pass(ms * 50);
    }
    return m.api.view.value;
  }

  List<String> ops(FakeClip c) => [
    for (final x in c.calls)
      if (x.op.startsWith('ota_')) x.op == 'ota_begin' ? '${x.op} ${x.req['target']}' : x.op,
  ];

  test('从头到尾：传、核对、装、重启回来版本对上', () {
    inFake((t) async {
      final r = await ready(t);
      final kit = Kit(res: '0.2.0');
      await m.api.useFile(kit.file);
      await m.api.start();
      final v = await until(t, OtaPhase.done);
      expect(v.text, '升级好了，现在是 0.2.0。');
      expect(ops(r.clip), ['ota_begin c6', 'ota_end', 'ota_begin p4', 'ota_end', 'ota_apply']);
      expect(r.clip.fw, '0.2.0');
    });
  });

  test('传到一半断线：连上从背夹写到的地方接着，不从头来', () {
    inFake((t) async {
      final r = await ready(t);
      var got = 0;
      r.clip.onRx = (c, f) {
        if (c == Chan.bulkRx && got >= 0 && (got += f.length) > 2500) {
          got = -1;
          scheduleMicrotask(() => r.clip.cut('lost:8'));
        }
        return [f];
      };
      await m.api.useFile(Kit(res: '0.2.0').file);
      await m.api.start();
      await until(t, OtaPhase.done);
      expect(got, -1, reason: '真的断过');
      // 先交的 c6 已经核对过，断在 p4 上，只重开 p4。
      expect(ops(r.clip), [
        'ota_begin c6',
        'ota_end',
        'ota_begin p4',
        'ota_begin p4',
        'ota_end',
        'ota_apply',
      ]);
      expect(r.clip.fw, '0.2.0');
    });
  });

  test('协议版本对不上、别的都办不了的时候，照样能升；升完就能用了', () {
    inFake((t) async {
      final r = await ready(t);
      r.goAway();
      await r.phone.until(ClipPhase.away);
      speakProto(r.clip, kProtoVersion - 1);
      r.come();
      await r.phone.until(ClipPhase.tooOld);
      expect(r.phone.link.ready.value, isFalse);

      await m.api.useFile(Kit(res: '0.2.0').file);
      await m.api.start();
      // 新固件说的就是新协议了。
      unawaited(() async {
        while (r.clip.fw != '0.2.0') {
          await pass(ms * 50);
        }
        r.clip.onTx = null;
      }());
      await until(t, OtaPhase.done);
      await r.phone.until(ClipPhase.ready);
      expect(r.clip.fw, '0.2.0');
    });
  });

  test('没电：背夹不收，说清楚等什么；接上电源自己接着升', () {
    inFake((t) async {
      final r = await ready(t);
      r.clip.batt = 12;
      await m.api.useFile(Kit(res: '0.2.0').file);
      await expectLater(m.api.start(), throwsA(isA<BrainError>().having((e) => e.code, '', ClipErr.lowBatt)));
      r.clip.extPower = true;
      await m.api.start();
      await until(t, OtaPhase.done);
    });
  });
}

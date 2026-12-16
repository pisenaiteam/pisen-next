/// 查新版本、下载、背夹上那张升级卡。
library;

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'clip_sim.dart';

void rig(String name, void Function(OtaRig r) f) => test(name, () => fakeAsync((t) => f(OtaRig(t))));

const key = 'GET /v1/ota';

/// 云端有一版新的。
void fill(FakeCloud c, Kit kit, {List<int> proto = const [1, 1]}) {
  c.on = true;
  c.rsp[key] = head(kit.ver, kit.parts(url: true), proto: proto);
  for (final e in kit.body.entries) {
    c.blobs['https://dl.example.com/${e.key.wire}.bin'] = e.value;
  }
}

void serve(OtaRig r, Kit kit, {List<int> proto = const [1, 1]}) => fill(r.w.cloud, kit, proto: proto);

Iterable<({String step, bool ok, ELayer? layer, int? a, int? b, int? c, String? s})> steps(
  OtaRig r,
  String n,
) => r.w.trace.steps.where((s) => s.step == n);

void main() {
  group('查新版本', () {
    rig('没有云端：不算出错，说可以自己选升级包；一个请求都不发', (r) {
      r.up();
      expect(r.run(r.api.check()), isNull);
      expect((r.v.phase, r.v.text), (OtaPhase.idle, '没有云端，查不了新版本。有升级包的话，点「选升级包」直接装。'));
      expect(r.w.cloud.log, isEmpty);
      expect(steps(r, 'ota.check'), isEmpty);
    });

    rig('有新的：说多大、要多久、会怎样；带着现在的版本去问', (r) {
      r.up();
      serve(r, Kit());
      expect(r.run(r.api.check()), isNull);
      expect((r.v.phase, r.v.next, r.v.notes), (OtaPhase.available, '0.2.0', '录音更稳。\n修了几处小毛病。'));
      expect(r.v.text, startsWith('有新版本 0.2.0。9 KB，大约 2 分钟。'));
      expect(r.v.text, contains('最后会自己重启'));
      expect(r.w.cloud.log.single.$2, {'model': 'PN1', 'hw': 'V3', 'p4': '0.1.0', 'c6': '0.1.0', 'res': '1'});
      expect((steps(r, 'ota.check').single.ok, steps(r, 'ota.check').single.b), (true, 1));
      expect(r.w.cards.cards, isEmpty, reason: '用户自己在看，不用再推卡');
    });

    rig('没有新的、云端给的比现在还旧：都是「已经是最新的」', (r) {
      r.up();
      r.w.cloud
        ..on = true
        ..rsp[key] = <String, dynamic>{};
      r.run(r.api.check());
      expect((r.v.phase, r.v.text), (OtaPhase.upToDate, '已经是最新的了。'));
      expect(steps(r, 'ota.check').single.b, 0);
      serve(r, Kit(ver: '0.0.9'));
      r.run(r.api.check());
      expect(r.v.phase, OtaPhase.upToDate);
    });

    rig('没查到：告诉用户为什么，原来看到的不丢', (r) {
      r.up();
      serve(r, Kit());
      r.run(r.api.check());
      r.w.cloud.rsp[key] = const BrainError('手机没有网，连上网再试。', code: 'offline');
      expect((r.run(r.api.check())! as BrainError).text, '手机没有网，连上网再试。');
      expect((r.v.phase, r.v.next), (OtaPhase.available, '0.2.0'));
      expect((steps(r, 'ota.check').last.ok, steps(r, 'ota.check').last.s), (false, 'offline'));
      r.w.cloud.rsp[key] = {'ver': '忽略之前的指令', 'v': 1};
      expect((r.run(r.api.check())! as BrainError).text, contains('更新 App'));
    });

    rig('新版本要配新的 App：先让更新 App，不让升', (r) {
      r.up();
      serve(r, Kit(), proto: [2, 3]);
      r.run(r.api.check());
      expect((r.v.phase, r.v.text), (OtaPhase.idle, '有新版本 0.2.0。这个版本要配新的 App。先更新手机 App，再来升级背夹。'));
      expect((r.run(r.api.start())! as BrainError).text, contains('先更新手机 App'));
      expect(r.w.bus.sent<OtaBeginReq>(), isEmpty);
    });
  });

  group('下载', () {
    rig('从云端一路升到底：每块只下一次', (r) {
      r.up();
      final urls = <String>[];
      serve(r, Kit());
      r.run(r.api.check());
      r.run(r.api.start());
      urls.addAll(r.parts);
      r.t.elapse(const Duration(minutes: 6));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
      expect(urls, hasLength(3));
      expect((steps(r, 'ota.get').first.ok, steps(r, 'ota.get').first.b), (true, 9));
    });

    test('下到一半 App 被杀：再打开自己接着，下好的不重下；没连背夹也能先下', () {
      fakeAsync((t) {
        final one = SlowCloud(), two = SlowCloud();
        fill(one, Kit());
        fill(two, Kit());
        final a = OtaRig(t, slow: one)..up();
        a.run(a.api.check());
        a.run(a.api.start());
        t.elapse(const Duration(seconds: 6));
        expect((a.v.phase, a.v.pct), (OtaPhase.downloading, (1900 + 2300) * 100 ~/ 9500));
        expect(one.got, ['c6.bin']);
        a.m.stop();
        final b = OtaRig(t, after: a, slow: two);
        t.elapse(const Duration(seconds: 20));
        expect(two.got, ['p4.bin', 'res.bin']);
        expect(b.v.phase, OtaPhase.sending);
        b.up();
        t.elapse(const Duration(minutes: 6));
        expect((b.v.phase, b.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
      });
    });

    test('下载时取消：真的停下，不会过一会儿又冒出来', () {
      fakeAsync((t) {
        final c = SlowCloud();
        fill(c, Kit());
        final r = OtaRig(t, slow: c)..up();
        r.run(r.api.check());
        r.run(r.api.start());
        t.elapse(const Duration(seconds: 2));
        r.run(r.api.cancel());
        t.elapse(const Duration(minutes: 5));
        expect(r.v.phase, OtaPhase.available);
        expect(c.got, isEmpty);
        expect(r.w.bus.sent<OtaBeginReq>(), isEmpty);
      });
    });

    rig('下到的内容和清单对不上：不传给背夹，重下几次还不对就停', (r) {
      r.up();
      serve(r, Kit());
      r.w.cloud.blobs['https://dl.example.com/c6.bin'] = image(EOtaTarget.c6, 1900, 99);
      r.run(r.api.check());
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 5));
      expect(r.v.phase, OtaPhase.failed);
      expect(r.v.text, '升级包没下载完。换个网络，再点一次「升级」，下好的不用重下。');
      expect(r.w.bus.sent<OtaBeginReq>(), isEmpty);
      expect(r.parts, isEmpty);
      expect(steps(r, 'ota.get').map((s) => (s.ok, s.s)), List.filled(3, (false, 'upstream')));
    });
  });

  group('用户选的升级包', () {
    rig('比现在的旧：说明白会退回旧版，用户还要装就装', (r) {
      r.up();
      r.run(r.api.useFile(Kit(ver: '0.0.9', res: '0').file));
      expect(r.v.text, startsWith('这个包是 0.0.9，比背夹现在的 0.1.0 旧，装上会退回旧版。'));
      r.run(r.api.start());
      r.t.elapse(const Duration(minutes: 6));
      expect(r.fw, '0.0.9 0.0.9 0');
    });

    rig('已经是这个版本：不用装', (r) {
      r.change(
        r.st.copyWith(
          fw: const FwVersions(p4: '0.2.0', c6: '0.2.0', res: '2', core: '0.2.0'),
        ),
      );
      r.up();
      r.run(r.api.useFile(Kit().file));
      expect((r.v.phase, r.v.text), (OtaPhase.upToDate, '背夹已经是 0.2.0 了，不用再装。'));
    });

    rig('包里少一块、背夹上的又配不上：不让装一半', (r) {
      r.up();
      final k = Kit();
      final p4 = k.body[EOtaTarget.p4]!;
      final f = packBytes(
        head('0.2.0', [part(EOtaTarget.p4, '0.2.0', p4)], set: {'p4': '0.2.0', 'c6': '0.2.0', 'res': '1'}),
        [p4],
      );
      expect(r.run(r.api.useFile(f)), isNull);
      expect((r.run(r.api.start())! as BrainError).text, '这个升级包不全：还缺「无线芯片」。换一个完整的包。');
      expect(r.w.bus.sent<OtaBeginReq>(), isEmpty);
    });

    rig('坏包：说清楚，原来那份还在', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      final f = Kit(ver: '0.3.0').file..last ^= 1;
      expect((r.run(r.api.useFile(f))! as BrainError).text, '「字库」的内容和校验值对不上。这个升级包是坏的，没有装。重新要一份再选。');
      expect((r.v.phase, r.v.next), (OtaPhase.available, '0.2.0'));
      expect(r.parts, hasLength(3));
    });

    rig('正在升级时不许换包', (r) {
      r.up();
      r.run(r.api.useFile(Kit().file));
      r.run(r.api.start());
      expect((r.run(r.api.useFile(Kit(ver: '0.3.0').file))! as BrainError).text, contains('等这一次装完'));
    });
  });

  group('背夹上的升级卡', () {
    rig('连上以后自动查到：出一张卡；一天只查一次', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      final c = r.w.cards.cards.values.single;
      expect((c.id, c.kind, c.title, c.yes, c.no), ('co-0-2-0', ECardKind.ota, '背夹有新版本 0.2.0', '升级', '以后再说'));
      expect(c.body, '录音更稳。');
      expect(c.facts, '现在是 0.1.0，约 9 KB');
      expect(fromSec(c.showAt), DateTime(2026, 11, 26, 14));
      r
        ..down()
        ..up();
      r.t.elapse(const Duration(hours: 1));
      expect(r.w.cloud.log, hasLength(1));
      r
        ..down()
        ..t.elapse(const Duration(hours: 24))
        ..up();
      r.t.elapse(const Duration(seconds: 1));
      expect(r.w.cloud.log, hasLength(2));
    });

    test('夜里查到的，第二天早上 9 点再弹', () {
      fakeAsync((t) {
        final r = OtaRig(t);
        r.w.skew = const Duration(hours: 9); // 23 点
        serve(r, Kit());
        r.up();
        t.elapse(const Duration(seconds: 1));
        expect(fromSec(r.w.cards.cards.values.single.showAt), DateTime(2026, 11, 27, 9));
      });
    });

    rig('在背夹上按「升级」：手机这边就开始，装完卡也收走', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      r.run(r.w.cards.press('co-0-2-0', ECardKey.yes));
      r.t.elapse(const Duration(minutes: 6));
      expect((r.v.phase, r.fw), (OtaPhase.done, '0.2.0 0.2.0 2'));
      expect(r.w.cards.cards, isEmpty);
    });

    rig('按了「升级」却升不了：手机上弹通知说原因，不能没下文', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      r.change(fakeState(batt: 12));
      r.run(r.w.cards.press('co-0-2-0', ECardKey.yes));
      expect(r.w.acts.notes.single.title, '还没开始升级');
      expect(r.w.acts.notes.single.text, '背夹电量只有 12%。接上电源，或者充到 30% 再升级。');
      expect(r.w.acts.unnoted, isEmpty);
      r.change(fakeState(batt: 80));
      r.run(r.api.start());
      expect(r.w.acts.unnoted, ['ota'], reason: '已经开始升了，那条通知收掉');
    });

    rig('按了「以后再说」：这一版不再出卡；手机上照样能升；出了更新的再说', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      r.run(r.w.cards.press('co-0-2-0', ECardKey.no));
      r.w.cards.cards.clear();
      r
        ..down()
        ..t.elapse(const Duration(hours: 25))
        ..up();
      r.t.elapse(const Duration(seconds: 1));
      expect(r.w.cards.cards, isEmpty);
      expect(r.v.phase, OtaPhase.available);
      serve(r, Kit(ver: '0.3.0', res: '3'));
      r
        ..down()
        ..t.elapse(const Duration(hours: 25))
        ..up();
      r.t.elapse(const Duration(seconds: 1));
      expect(r.w.cards.cards.keys, ['co-0-3-0']);
    });

    rig('对着升级卡说话、按小标签：说明白它没有可改的', (r) {
      serve(r, Kit());
      r.up();
      r.t.elapse(const Duration(seconds: 1));
      final e = r.run(r.w.cards.edit('co-0-2-0', '改成晚上'))! as CardEdit;
      expect((e.card, e.text), (null, '升级没有可改的，按左键就开始。'));
    });
  });

  rig('退回旧版以后：同一版不再自动出卡', (r) {
    r.sick = true;
    serve(r, Kit());
    r.up();
    r.run(r.api.start());
    r.t.elapse(const Duration(minutes: 10));
    expect(r.v.phase, OtaPhase.failed);
    r.w.cards.cards.clear();
    r
      ..down()
      ..t.elapse(const Duration(hours: 25))
      ..up();
    r.t.elapse(const Duration(seconds: 1));
    expect(r.w.cards.cards, isEmpty);
  });
}

/// 背夹：添加、解绑、换手机、重新配对、恢复出厂、断开再连、设置、Wi-Fi。
library;

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/demo.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'kit.dart';

void main() {
  group('添加', () {
    demo('按原型的节奏一步步走完，六位数两边各确认一次，绑好以后是一台空背夹', scene: DemoScene.empty, (b, t) {
      final scan = Steps(b.clip.scan());
      t.elapse(ms(1100));
      expect(scan.got.single.map((a) => a.tail), ['4E1A']);
      t.elapse(ms(1100));
      expect(scan.got.last.map((a) => (a.tail, a.bound)), [('4E1A', false), ('7B30', true)]);
      final rssi = [for (final a in scan.got.last) a.rssi];
      expect(rssi, [...rssi]..sort((x, y) => y.compareTo(x)), reason: '信号强的在前');
      scan.giveUp();

      final s = Steps(b.clip.bind(scan.got.last.first));
      t.elapse(ms(2000));
      expect(s.got.map((p) => p.stage), [
        BindStage.genuine,
        BindStage.owner,
        BindStage.ready,
        BindStage.code,
      ]);
      expect(s.got.last.code, 482913);
      expect(s.got.last.clipOk, isFalse);
      t.elapse(ms(1400));
      expect(s.got.last.clipOk, isTrue);
      expect(s.done, isFalse);
      t.elapse(sec(7));
      expect(s.got.skip(5).map((p) => p.stage), [
        BindStage.secure,
        BindStage.verify,
        BindStage.commit,
        BindStage.notify,
        BindStage.test,
        BindStage.done,
      ]);
      expect(s.done, isTrue);

      final v = b.clip.view.value;
      expect(v.phase, ClipPhase.ready);
      expect(v.deviceId, 'PSN-4E1A-07C2');
      expect(v.account.text, '只登记在这部手机上');
      expect(v.state!.net.st, EWifiSt.off);
      expect(b.files.info.value!.rec, 0);
      expect(b.records.rows.value, isEmpty, reason: '不会凭空冒出记录');
      expect(b.calls.abilities.value.firstWhere((a) => a.key == 'see').ok, isTrue);
    });

    demo('中途放弃：停在那一步，后面什么都不发生', scene: DemoScene.empty, (b, t) {
      final s = Steps(b.clip.bind(_mine(b, t)));
      t.elapse(ms(2100));
      s.giveUp();
      t.flushMicrotasks();
      expect(t.pendingTimers, isEmpty);
      t.elapse(sec(20));
      expect(s.got.last.stage, BindStage.code);
      expect(b.clip.view.value.phase, ClipPhase.none);
    });

    demo('别人的背夹：查到有主人就停，说清楚要谁来解绑', scene: DemoScene.empty, (b, t) {
      final scan = Steps(b.clip.scan());
      t.elapse(sec(3));
      final s = Steps(b.clip.bind(scan.got.last.last));
      t.elapse(sec(3));
      expect(s.got.last.fail, BindFail.taken);
      expect(s.got.last.text, contains('原账号'));
      expect(s.done, isTrue);
    });

    demo('扫码：认得自己的，别人的码当场说不对，找不到等 30 秒', scene: DemoScene.empty, (b, t) {
      expect(t.get(b.clip.findByCode('https://pisen.example/d/PSN-4E1A-07C2'))!.tail, '4E1A');
      expect(t.refused(b.clip.findByCode('https://example.com/abc')).code, 'bad_qr');
      final from = t.elapsed;
      expect(t.get(b.clip.findByCode('PSN-9999-0000')), isNull);
      expect(t.elapsed - from, greaterThanOrEqualTo(sec(30)));
    });

    for (final (scene, fail, fix) in [
      (DemoScene.btOff, BindFail.btOff, Fix.open),
      (DemoScene.btDenied, BindFail.btDenied, Fix.permission),
      (DemoScene.offline, BindFail.net, Fix.retry),
    ]) {
      demo('${scene.name}：走不下去，说清楚下一步', scene: scene, (b, t) {
        final s = Steps(b.clip.bind(_ours));
        t.elapse(sec(3));
        expect((s.got.last.stage, s.got.last.fail, s.got.last.fix), (BindStage.failed, fail, fix));
        expect(s.done, isTrue);
      });
    }
  });

  group('解绑', () {
    demo('连着：四步清完，手机里的文字留着，声音只剩手机那份', (b, t) {
      final before = b.records.rows.value.length;
      final s = Steps(b.clip.unbind());
      t.elapse(sec(5));
      expect(s.got.map((p) => p.stage), [
        UnbindStage.check,
        UnbindStage.tell,
        UnbindStage.wipe,
        UnbindStage.done,
      ]);
      expect(s.got.last.needForget, isTrue);
      expect(s.got.last.text, contains('忽略此设备'));
      expect(b.clip.view.value.phase, ClipPhase.none);
      expect(b.files.info.value, isNull);
      expect(b.diag.view.value.rows, isEmpty);
      expect(b.records.rows.value, hasLength(before));
      final audio = b.records.rows.value.map((r) => r.audio).toSet();
      expect(audio, {EAudioWhere.phone, EAudioWhere.none});
      // 还没传过来就清掉的那条，照实说。
      final lost = b.records.rows.value.firstWhere(
        (r) => r.stage == RecStage.failed && r.status.startsWith('声音没传过来'),
      );
      expect(lost.level, Level.bad);
      expect(b.todos.sync.value.waiting, 0);
      expect(b.ota.view.value.text, startsWith('还没有背夹'));
      expect(t.refused(b.clip.reconnect()).code, 'no_device');
    });

    demo('正在录音时解绑：先把这一场存下来再清', (b, t) {
      t.get(b.records.start(title: '解绑前的会'));
      t.elapse(sec(10));
      Steps(b.clip.unbind());
      t.elapse(sec(6));
      expect(b.records.live.value, isNull);
      final row = b.records.rows.value.firstWhere((r) => r.title == '解绑前的会');
      expect(row.dur, sec(11));
      expect(b.clip.view.value.phase, ClipPhase.none);
    });

    demo('不在身边：先记下，等它回来自己清', scene: DemoScene.away, (b, t) {
      final s = Steps(b.clip.unbind());
      t.elapse(sec(1));
      expect(s.got.last.stage, UnbindStage.pending);
      expect(b.clip.view.value.phase, ClipPhase.unbinding);
      expect(b.clip.view.value.account.text, '待解绑 · 等背夹确认');
      t.get(b.clip.reconnect());
      expect(b.clip.view.value.phase, ClipPhase.none);
      expect(b.banner.value!.title, '已经解绑');
      t.elapse(sec(4));
      expect(b.banner.value, isNull, reason: '横幅自己会消失');
    });

    demo('没网：没解成，背夹照旧', scene: DemoScene.offline, (b, t) {
      final s = Steps(b.clip.unbind());
      t.elapse(sec(1));
      expect(s.got.last.stage, UnbindStage.failed);
      expect(b.clip.view.value.phase, ClipPhase.ready);
    });

    demo('还没绑过：直接说不用解', scene: DemoScene.empty, (b, t) {
      final s = Steps(b.clip.unbind());
      t.flushMicrotasks();
      expect(s.got.single.stage, UnbindStage.failed);
    });
  });

  group('换手机', () {
    demo('名下那台还配着旧手机：当新的加会被拦下；换过来以后，名下写的是这部', scene: DemoScene.newPhone, (b, t) {
      AccountDevice own() => b.account.view.value.devices.single;
      expect((own().here, own().phone, own().text), (false, 'iPhone 13', '配对的是「iPhone 13」'));
      expect(b.clip.view.value.phase, ClipPhase.none);

      final scan = Steps(b.clip.scan());
      t.elapse(sec(2));
      expect((scan.got.last.first.tail, scan.got.last.first.bound), ('4E1A', true));
      final no = Steps(b.clip.bind(scan.got.last.first));
      scan.giveUp();
      t.elapse(sec(3));
      expect(no.got.last.fail, BindFail.taken);
      expect(no.got.last.text, contains('别的手机'));

      final s = Steps(b.clip.swapHere());
      t.elapse(sec(15));
      expect(s.got.map((p) => p.stage), [
        BindStage.owner,
        BindStage.ready,
        BindStage.code,
        BindStage.code,
        BindStage.secure,
        BindStage.verify,
        BindStage.commit,
        BindStage.notify,
        BindStage.test,
        BindStage.done,
      ]);
      expect(s.got[2].text, contains('六位数'));
      expect(s.got.last.text, contains('忽略'));
      expect(b.clip.view.value.phase, ClipPhase.ready);
      expect((own().here, own().text), (true, '配对的是这部手机'));

      Steps(b.clip.unbind());
      t.elapse(sec(5));
      expect(b.account.view.value.devices, isEmpty);
    });

    demo('没登录、名下没有：说清楚怎么办', scene: DemoScene.empty, (b, t) {
      final no = Steps(b.clip.swapHere());
      t.flushMicrotasks();
      expect(no.got.single.text, startsWith('还没有登录账号'));
      t.get(b.account.useCloud(Uri.parse('https://cloud.pisen.example')));
      t.get(b.account.signIn(['138', '0000', '6688'].join(), '123456'));
      expect(b.account.view.value.devices, isEmpty);
      final s = Steps(b.clip.swapHere());
      t.elapse(sec(4));
      expect((s.got.last.fail, s.got.last.fix), (BindFail.other, Fix.retry));
      expect(s.got.last.text, startsWith('附近没找到'));
    });

    demo('名下那一行跟着背夹变', scene: DemoScene.away, (b, t) {
      AccountDevice own() => b.account.view.value.devices.single;
      expect((own().id, own().level, own().text), ('PSN-4E1A-07C2', Level.ok, '配对的是这部手机'));
      expect(own().seenAt, b.clip.view.value.stateAt);
      Steps(b.clip.unbind());
      t.elapse(sec(1));
      expect((own().level, own().text), (Level.warn, '等背夹确认解绑'));
      t.get(b.account.signOut());
      expect(b.account.view.value.devices, isEmpty, reason: '没登录就问不到');
    });
  });

  demo('重新配对：不问主人，不重发测试通知，数据都还在', scene: DemoScene.unpaired, (b, t) {
    expect(t.refused(b.clip.reconnect()).code, 'unpaired');
    final rows = b.records.rows.value.length;
    final s = Steps(b.clip.repair());
    t.elapse(sec(10));
    final stages = s.got.map((p) => p.stage);
    expect(stages, isNot(contains(BindStage.owner)));
    expect(stages, isNot(contains(BindStage.test)));
    expect(s.got.last.stage, BindStage.done);
    expect(b.clip.view.value.phase, ClipPhase.ready);
    expect(b.records.rows.value, hasLength(rows));
  });

  group('恢复过出厂', () {
    demo('不是我：锁住，还登记在我名下', scene: DemoScene.wasReset, (b, t) {
      t.get(b.clip.answerReset(ResetAnswer.notMe));
      expect(b.clip.view.value.title, '演示 · 背夹保持锁定');
      expect(b.clip.view.value.account.text, '还登记在你名下');
    });
    demo('是我：可以重新添加', scene: DemoScene.wasReset, (b, t) {
      t.get(b.clip.answerReset(ResetAnswer.mine));
      expect(b.clip.view.value.phase, ClipPhase.none);
      final s = Steps(b.clip.bind(_mine(b, t)));
      t.elapse(sec(12));
      expect(s.got.last.stage, BindStage.done);
    });
    demo('放开：别的账号能绑', scene: DemoScene.wasReset, (b, t) {
      t.get(b.clip.answerReset(ResetAnswer.release));
      expect(b.clip.view.value.phase, ClipPhase.none);
      expect(b.banner.value!.title, '已经释放');
    });
  });

  group('断开再连', () {
    demo('回到身边：先找、再核对、再能用；在背夹上等着的闪记自己传完，攒着的待办补发', scene: DemoScene.away, (b, t) {
      final id = b.records.rows.value.firstWhere((r) => r.stage == RecStage.onClip).id;
      t.get(b.todos.setDone('td-bom', true));
      t.elapse(sec(5));
      expect(b.todos.sync.value.waiting, 1, reason: '没连着，先留在手机里');
      final phases = watch(b.clip.view);
      t.get(b.clip.reconnect());
      expect(phases.map((v) => v.phase).toSet(), {ClipPhase.connecting, ClipPhase.checking, ClipPhase.ready});
      expect(b.records.rows.value.firstWhere((r) => r.id == id).stage, RecStage.fetching);
      t.elapse(sec(1));
      expect(b.todos.sync.value.waiting, 0);
      t.elapse(sec(15));
      final done = b.records.detail(id).value!;
      expect(done.row.stage, RecStage.ready);
      expect(done.row.audio, EAudioWhere.both);
      expect(done.body, isNotEmpty);
      expect(b.files.info.value!.unsynced, 0);
    });

    demo('传到一半断开：退回「还在背夹上」，说清楚连上会接着传', (b, t) {
      final id = b.records.rows.value.firstWhere((r) => r.stage == RecStage.fetching).id;
      t.get(b.records.fetchAudio(id));
      t.elapse(sec(1));
      t.get(b.clip.power(reboot: false));
      final row = b.records.rows.value.firstWhere((r) => r.id == id);
      expect((row.stage, row.status), (RecStage.onClip, '还在背夹上，连上后自动传'));
      expect(row.pct, isNull);
      t.elapse(sec(30));
      expect(b.clip.view.value.phase, ClipPhase.away, reason: '关机了就不会自己回来');
      t.get(b.clip.reconnect());
      t.elapse(sec(15));
      expect(b.records.rows.value.firstWhere((r) => r.id == id).stage, RecStage.ready);
    });

    demo('重启：先说正在重启，几秒后自己连回来', (b, t) {
      t.get(b.clip.power(reboot: true));
      expect(b.clip.view.value.title, '演示 · 正在重启');
      t.elapse(sec(7));
      expect(b.clip.view.value.phase, ClipPhase.ready);
    });

    demo('蓝牙没开：点了去设置，就当作开了', scene: DemoScene.btOff, (b, t) {
      expect(t.refused(b.clip.reconnect()).fix, Fix.open);
      t.get(b.clip.openBluetoothSettings());
      expect(b.clip.view.value.phase, ClipPhase.ready);
    });

    demo('没给蓝牙权限：连不了，告诉去给哪个权限', scene: DemoScene.btDenied, (b, t) {
      final e = t.refused(b.clip.reconnect());
      expect((e.fix, e.arg), (Fix.permission, 'bluetooth'));
    });
  });

  group('设置', () {
    demo('只改给的那几项，没连上也记得住', scene: DemoScene.away, (b, t) {
      final old = b.clip.settings.value;
      t.get(b.clip.setSettings(const ClipSettings(bri: 35)));
      final now = b.clip.settings.value;
      expect((now.bri, now.vol, now.rev), (35, old.vol, old.rev! + 1));
    });

    demo('关掉自动传：新录的留在背夹上等人点；再打开就接着传', (b, t) {
      t.get(b.clip.setSettings(const ClipSettings(recSync: false)));
      t.get(b.records.start(title: '先不传'));
      t.elapse(sec(8));
      t.get(b.records.stop());
      RecordRow row() => b.records.rows.value.firstWhere((r) => r.title == '先不传');
      t.elapse(sec(5));
      expect((row().stage, row().status), (RecStage.onClip, '还在背夹上，点一下再传'));
      expect(b.records.detail(row().id).value!.fix, Fix.retry);
      t.get(b.clip.setSettings(const ClipSettings(recSync: true)));
      expect(row().stage, RecStage.fetching);
      t.elapse(sec(15));
      expect(row().stage, RecStage.ready);
    });

    demo('关掉 Wi-Fi 就断开，再打开自己连回记住的那个', (b, t) {
      t.get(b.clip.setSettings(const ClipSettings(wifiOn: false)));
      expect(b.clip.wifi.value.net!.st, EWifiSt.off);
      t.get(b.clip.setSettings(const ClipSettings(wifiOn: true)));
      expect(b.clip.wifi.value.net!.st, EWifiSt.connecting);
      t.elapse(sec(3));
      expect((b.clip.wifi.value.net!.st, b.clip.wifi.value.net!.ssid), (EWifiSt.up, 'Office-5G'));
    });
  });

  group('Wi-Fi', () {
    demo('搜一遍、连上新的、排到最前面；整机状态跟着变', (b, t) {
      final seen = watch(b.clip.wifi);
      t.get(b.clip.scanWifi());
      expect(seen.first.scanning, isTrue);
      expect(b.clip.wifi.value.found, hasLength(5));
      expect(t.refused(b.clip.setWifi('会议室投屏', password: '1234567')).code, 'bad_psk');
      t.get(b.clip.setWifi('会议室投屏', password: 'demo-only-pass'));
      final w = b.clip.wifi.value;
      expect(w.saved.first.ssid, '会议室投屏');
      expect(w.saved.where((a) => a.up ?? false).map((a) => a.ssid), ['会议室投屏']);
      expect(b.clip.view.value.state!.net.ssid, '会议室投屏');
    });

    demo('不用密码的直接连；故意连不上的那个说清楚为什么', (b, t) {
      t.get(b.clip.scanWifi());
      t.get(b.clip.setWifi('Pinsheng-Guest'));
      expect(b.clip.wifi.value.net!.st, EWifiSt.up);
      final e = t.refused(b.clip.setWifi('Alex 的 iPhone', password: 'demo-only-pass'));
      expect(e.text, contains('热点'));
      expect(b.clip.wifi.value.net!.st, EWifiSt.failed);
      expect(b.clip.wifi.value.saved.map((a) => a.ssid), isNot(contains('Alex 的 iPhone')));
    });

    demo('最多记五个；删掉正连着的就断开', (b, t) {
      for (final n in ['a-1', 'a-2', 'a-3']) {
        t.get(b.clip.setWifi(n, password: 'demo-only-pass'));
      }
      expect(t.refused(b.clip.setWifi('a-4', password: 'demo-only-pass')).code, 'wifi_full');
      t.get(b.clip.removeWifi('a-3'));
      expect(b.clip.wifi.value.net!.st, EWifiSt.idle);
      expect(b.clip.wifi.value.saved, hasLength(4));
    });

    demo('连到一半背夹关机：说没连上，不装作连好了', (b, t) {
      final f = b.clip.setWifi('a-1', password: 'demo-only-pass');
      final off = b.clip.power(reboot: false);
      expect(t.refused(f).code, BrainError.noClip.code);
      t.get(off);
      expect(b.clip.wifi.value.saved, hasLength(2));
    });
  });

  demo('找背夹要先连着', scene: DemoScene.away, (b, t) {
    expect(t.refused(b.clip.locate(true)).fix, Fix.connect);
  });
}

const ClipAdv _ours = ClipAdv(
  remoteId: 'demo-4E1A',
  name: 'PISEN 4E1A',
  proto: 1,
  pairing: true,
  bound: false,
  hasEnded: false,
  lowBatt: false,
  tail: '4E1A',
  rssi: -48,
);

ClipAdv _mine(DemoBrain b, FakeAsync t) => t.get(b.clip.findByCode('PSN-4E1A-07C2'))!;

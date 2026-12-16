/// 设置两头都能改；Wi-Fi 密码只过手。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/link/consts.dart';
import 'package:pn_brain/src/link/saved.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

Iterable<Map<String, dynamic>> sent(Rig r, String op) =>
    r.clip.calls.where((c) => c.op == op).map((c) => c.req);

Future<Map<String, dynamic>> file(Rig r) async => (await r.phone.store.json(kClipFile))!;

void main() {
  group('设置', () {
    test('连着改：界面马上变，只发改了的和版本号，背夹收下以后不再补', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        expect(p.link.settings.value.bri, 60, reason: '连上以后问过背夹');
        r.clip
          ..calls.clear()
          ..delay = ms * 500;
        final done = p.link.setSettings(const ClipSettings(bri: 30));
        await pass(ms * 50);
        expect(p.link.settings.value.bri, 30, reason: '不用等背夹应答');
        expect((await file(r))['pending'], {'bri': 30}, reason: '发之前先存盘');
        await done;
        expect(sent(r, 'settings_set').single['set'], {'bri': 30, 'rev': 0});
        expect(r.clip.settings['bri'], 30);
        expect(await file(r), isNot(contains('pending')));
        expect(p.link.settings.value.vol, 60);
        r.clip.delay = Duration.zero;

        r.clip.calls.clear();
        await p.link.setSettings(const ClipSettings(vol: 20));
        expect(sent(r, 'settings_set').single['set'], {'vol': 20, 'rev': 1});
        // 再连上，两边版本一样，什么都不用问
        r.clip.calls.clear();
        r.clip.cut('lost:8');
        await p.until(ClipPhase.ready);
        await pass(sec);
        expect(sent(r, 'settings_get'), isEmpty);
        expect(sent(r, 'settings_set'), isEmpty);
      });
    });

    test('没连着改：合并着记下，被杀了也不丢，连上补发一次', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.goAway();
        await pass(sec);
        await p.link.setSettings(const ClipSettings(bri: 10, vol: 40));
        await p.link.setSettings(const ClipSettings(bri: 20, caption: true));
        expect(p.link.settings.value.bri, 20);
        final q = await r.kill();
        expect(q.link.settings.value.bri, 20);
        r.clip.calls.clear();
        r.come();
        await q.until(ClipPhase.ready);
        await pass(sec);
        expect(sent(r, 'settings_set'), hasLength(1));
        expect(r.clip.settings, containsPair('bri', 20));
        expect(r.clip.settings, containsPair('vol', 40));
        expect(r.clip.settings, containsPair('caption', true));
        expect(await file(r), isNot(contains('pending')));
      });
    });

    test('背夹上改的：手机跟着变；离线时手机改过的同一项听后改的，别的照补', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        expect(await r.clip.push(const PushSettingsChg(set: ClipSettings(bri: 77, rev: 5))), isTrue);
        expect(p.link.settings.value.bri, 77);
        expect((await file(r))['set_rev'], 5);

        // 离线时手机改了两项。连上以后、还没来得及补发，用户又在背夹上改了其中一项
        r.goAway();
        await p.link.setSettings(const ClipSettings(bri: 11, vol: 12));
        r.clip
          ..calls.clear()
          ..delay = ms * 300;
        r.come();
        await p.until(ClipPhase.ready);
        r.clip.settings.addAll({'bri': 88, 'rev': 7});
        r.clip.push(const PushSettingsChg(set: ClipSettings(bri: 88, rev: 7))).ignore();
        await pass(sec * 5);
        expect(sent(r, 'settings_set').single['set'], {'vol': 12, 'rev': 7});
        expect(p.link.settings.value.bri, 88);
        expect(p.link.settings.value.vol, 12);
        expect(await file(r), isNot(contains('pending')));
      });
    });

    test('正在送的时候背夹上也改了同一项：听背夹裁决，晚到的应答不盖回去', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        // 固件的规矩：它也改过的那几项留自己的，推回来，其余照收
        r.clip.on['settings_set'] = (req) async {
          r.clip.settings.addAll({...req['set'] as Map<String, dynamic>, 'bri': 88, 'rev': 7});
          expect(await r.clip.push(const PushSettingsChg(set: ClipSettings(bri: 88, rev: 7))), isTrue);
          return {'rev': 7};
        };
        await p.link.setSettings(const ClipSettings(bri: 11, vol: 12));
        await pass(sec);
        expect(p.link.settings.value.bri, 88);
        expect(p.link.settings.value.vol, 12);
        expect(await file(r), isNot(contains('pending')));
        expect((await file(r))['set_rev'], 7);
      });
    });

    test('上一次还在路上又改了同一项：最后的那个值一定送到', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.delay = ms * 500;
        final a = p.link.setSettings(const ClipSettings(bri: 30));
        await pass(ms * 100);
        final b = p.link.setSettings(const ClipSettings(bri: 40));
        await pass(ms * 20);
        expect(p.link.settings.value.bri, 40);
        await a;
        expect(p.link.settings.value.bri, 40, reason: '前一次的应答不把它拉回 30');
        await b;
        expect(r.clip.settings['bri'], 40);
        expect(p.link.settings.value.bri, 40);
        expect(await file(r), isNot(contains('pending')));
      });
    });

    test('背夹不收：报错、改回来；说不准收没收的留着再送', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.on['settings_set'] = (_) => throw const FakeErr('bad_field:bri');
        await expectLater(p.link.setSettings(const ClipSettings(bri: 1)), throwsA(isA<BrainError>()));
        expect(p.link.settings.value.bri, 60);
        expect(await file(r), isNot(contains('pending')));

        r.clip.on.clear();
        r.clip.mute.add('settings_set');
        await p.link.setSettings(const ClipSettings(vol: 5));
        expect(p.link.settings.value.vol, 5);
        expect((await file(r))['pending'], {'vol': 5});
        r.clip
          ..mute.clear()
          ..cut('lost:8');
        await p.until(ClipPhase.ready);
        await pass(sec);
        expect(await file(r), isNot(contains('pending')));
        expect(r.clip.settings['vol'], 5);
      });
    });

    test('越界的收进来，背夹给的越界的那一项不要', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        await p.link.setSettings(const ClipSettings(bri: 900, vol: -3, lang: 'xx'));
        expect(sent(r, 'settings_set').last['set'], containsPair('bri', 100));
        expect(sent(r, 'settings_set').last['set'], containsPair('vol', 0));
        expect(sent(r, 'settings_set').last['set'], isNot(contains('lang')));
        await r.clip.push(const PushSettingsChg(set: ClipSettings(bri: 5000, vol: 9, rev: 9)));
        expect(p.link.settings.value.bri, 100);
        expect(p.link.settings.value.vol, 9);
      });
    });

    test('没有背夹、手机存不下：说清楚', () {
      inFake((t) async {
        final r = Rig(t);
        await r.phone.boot();
        await expectLater(
          r.phone.link.setSettings(const ClipSettings(bri: 1)),
          throwsA(brainError('no_device')),
        );
        await r.phone.link.bind(r.adv).toList();
        r.phone.store.broken = true;
        await expectLater(
          r.phone.link.setSettings(const ClipSettings(bri: 1)),
          throwsA(brainError('store', fix: Fix.retry)),
        );
        expect(r.phone.link.settings.value.bri, 60);
        // 没改成的，后来也不会自己冒出来
        r.phone.store.broken = false;
        r.clip.calls.clear();
        r.clip.cut('lost:8');
        await r.phone.until(ClipPhase.ready);
        await pass(sec);
        expect(sent(r, 'settings_set'), isEmpty);
        expect(r.phone.link.settings.value.bri, 60);
      });
    });

    test('背夹那边版本变了：连上以后重新问一遍', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.goAway();
        r.clip.settings
          ..['bri'] = 42
          ..['rev'] = 9;
        r.clip.revs = r.clip.revs.copyWith(set: 9);
        r.come();
        await p.until(ClipPhase.ready);
        await pass(sec);
        expect(p.link.settings.value.bri, 42);
      });
    });
  });

  group('Wi-Fi', () {
    test('连上以后知道存着哪几个；扫描去重、按信号排', () {
      inFake((t) async {
        final r = Rig(t);
        r.clip.wifi['老家'] = 'x';
        final p = await r.bound();
        expect(p.link.wifi.value.saved.single.ssid, '老家');
        r.clip.on['wifi_scan'] = (_) {
          Timer(sec, () {
            r.clip
                .push(
                  const PushWifiEvt(
                    net: WifiNet(st: EWifiSt.idle),
                    scan: [
                      WifiAp(ssid: 'A', rssi: -80),
                      WifiAp(ssid: '', rssi: -10),
                      WifiAp(ssid: 'B', rssi: -50, lock: true),
                      WifiAp(ssid: 'A', rssi: -60),
                      WifiAp(ssid: '一个长得离谱的名字一个长得离谱的名字', rssi: -20),
                    ],
                  ),
                )
                .ignore();
            r.clip.push(const PushOpDone(opId: 7, op: 'wifi_scan', ok: true)).ignore();
          });
          return {'op_id': 7};
        };
        final s = p.link.scanWifi();
        await pass(ms * 100);
        expect(p.link.wifi.value.scanning, isTrue);
        await s;
        expect(p.link.wifi.value.scanning, isFalse);
        expect(p.link.wifi.value.found.map((a) => (a.ssid, a.rssi)), [('B', -50), ('A', -60)]);
      });
    });

    test('连一个新的：等背夹说连上了才算；密码哪儿都不留', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        const psk = 'pa55word-秘密'; // 不合格：有中文
        await expectLater(p.link.setWifi('Home', password: psk), throwsA(brainError('bad_psk')));
        await p.link.setWifi('Home', password: 'correct-horse');
        expect(sent(r, 'wifi_set').single, containsPair('psk', 'correct-horse'));
        expect(p.link.wifi.value.net?.ssid, 'Home');
        expect(p.link.wifi.value.saved.single.up, isTrue);
        expect(p.traced(TraceName.wifiOk).single.a, -50);
        await pass(sec);
        for (final f in [
          ...p.store.files.values.map(utf8.decode),
          ...p.host.vault.m.values,
          '${p.trace.steps}',
        ]) {
          expect(f, isNot(contains('correct-horse')));
        }
      });
    });

    test('密码不对、找不到、一直没结果、背夹记满了：各说各的', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        Future<String> fails(Map<String, dynamic>? Function() then) async {
          r.clip.on['wifi_set'] = (_) => then();
          try {
            await p.link.setWifi('Home', password: 'wrong-pass');
            return '';
          } on BrainError catch (e) {
            expect(e.text, isNot(contains('wrong-pass')));
            return e.text;
          }
        }

        Map<String, dynamic>? evt(EWifiSt st, String err) {
          Timer(
            sec,
            () => r.clip
                .push(
                  PushWifiEvt(
                    net: WifiNet(st: st, ssid: 'Home', err: err),
                  ),
                )
                .ignore(),
          );
          return null;
        }

        expect(await fails(() => evt(EWifiSt.failed, 'psk')), contains('密码不对'));
        expect(await fails(() => evt(EWifiSt.failed, 'nofound')), contains('2.4 GHz'));
        expect(await fails(() => evt(EWifiSt.failed, 'no_ip')), contains('没给地址'));
        expect(await fails(() => evt(EWifiSt.failed, '??')), contains('再试一次'));
        final t0 = t.elapsed;
        expect(await fails(() => null), contains('还没连上'));
        expect(t.elapsed - t0, greaterThanOrEqualTo(kWifiJoin));
        expect(await fails(() => throw const FakeErr(ClipErr.noSpace)), contains('满了'));
        expect(p.traced(TraceName.wifiOk).map((s) => s.ok), everyElement(isFalse));
      });
    });

    test('等结果时来了别的网络的消息：不算数', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.on['wifi_set'] = (_) {
          for (final (at, net) in [
            (1, const WifiNet(st: EWifiSt.failed, ssid: 'Old', err: 'lost')),
            (2, const WifiNet(st: EWifiSt.up, ssid: 'Old')),
            (3, const WifiNet(st: EWifiSt.connecting, ssid: 'Home', err: 'psk')),
            (4, const WifiNet(st: EWifiSt.up, ssid: 'Home')),
          ]) {
            Timer(sec * at, () {
              r.clip.net = net;
              r.clip.push(PushWifiEvt(net: net)).ignore();
            });
          }
          return null;
        };
        final t0 = t.elapsed;
        await p.link.setWifi('Home', password: '12345678');
        expect(t.elapsed - t0, greaterThanOrEqualTo(sec * 4));
        expect(p.link.wifi.value.net?.ssid, 'Home');
      });
    });

    test('名字、密码先检查；没连着、没有 Wi-Fi 说清楚', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        await expectLater(p.link.setWifi('  '), throwsA(brainError('bad_ssid')));
        await expectLater(p.link.setWifi('名' * 11, password: '12345678'), throwsA(brainError('bad_ssid')));
        await expectLater(p.link.setWifi('Home'), throwsA(brainError('bad_psk')));
        await expectLater(p.link.setWifi('Home', password: '123'), throwsA(brainError('bad_psk')));
        // 扫到过没上锁的，不用密码
        await p.link.scanWifi();
        await p.link.setWifi('前台访客');
        expect(sent(r, 'wifi_set').last, isNot(contains('psk')));
        await p.link.removeWifi('前台访客');
        expect(p.link.wifi.value.saved, isEmpty);
        r.clip.on['wifi_del'] = (_) => throw const FakeErr(ClipErr.notFound);
        await p.link.removeWifi('早就没了');

        r.goAway();
        await pass(ms * 100);
        await expectLater(p.link.scanWifi(), throwsA(same(BrainError.noClip)));
        expect(p.link.wifi.value.found, isEmpty);

        r.clip
          ..on.clear()
          ..caps.remove('wifi');
        r.come();
        await p.until(ClipPhase.ready);
        await expectLater(p.link.scanWifi(), throwsA(brainError(ClipErr.notSupported)));
      });
    });

    test('等结果时断线：马上报，不傻等', () {
      inFake((t) async {
        final r = Rig(t);
        final p = await r.bound();
        r.clip.on['wifi_set'] = (_) => null;
        final w = expectLater(p.link.setWifi('Home', password: '12345678'), throwsA(same(BrainError.noClip)));
        await pass(sec);
        final t0 = t.elapsed;
        r.goAway();
        await w;
        expect(t.elapsed - t0, lessThan(sec));
      });
    });
  });
}

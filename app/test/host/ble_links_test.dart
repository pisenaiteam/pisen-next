import 'dart:async';

import 'package:flutter_blue_plus_platform_interface/flutter_blue_plus_platform_interface.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/host/app_host.dart';
import 'package:pisen_next/host/ble/adv.dart';
import 'package:pisen_next/host/ble/ble_link.dart';
import 'package:pn_brain/pn_brain.dart' show ClipAdv, RadioState;
import 'package:pn_protocol/pn_protocol.dart';

import '../support/fake_ble.dart';
import '../support/fake_native.dart';

const _remote = 'CLIP-A';

/// 版本 1、配对中 + 低电、尾号 4E1A、保留 2 字节。
const _maker = [1, 0x09, 0x4E, 0x1A, 0, 0];

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  final ble = FakeBle.it;
  setUpAll(() => FlutterBluePlusPlatform.instance = ble);

  // 插件只认第一次设置，所以「没授权不碰插件」必须排在最前面。
  test('没授权：插件一下都不碰，扫描和连接都说明原因', () async {
    final native = FakeNative();
    final host = await native.host();
    expect(host.ble.radio, RadioState.unauthorized);
    await expectLater(host.ble.scan(), emitsInOrder([emitsError(isA<LinkClosed>()), emitsDone]));
    await expectLater(
      host.ble.connect(_remote),
      throwsA(isA<LinkClosed>().having((e) => e.reason, 'reason', BleWhy.unauthorized)),
    );
    expect(await host.ble.isBonded(_remote), isNull);
    expect(ble.touched, 0);
  });

  group('授权以后', () {
    late AppHost host;
    setUp(() async {
      ble.adapter = BmAdapterStateEnum.on;
      host = await (FakeNative()..perms['bluetooth'] = 'granted').host();
      await pumpEventQueue();
    });

    test('插件不许打日志，并打开系统的状态恢复', () {
      expect(ble.logLevel, LogLevel.none);
      expect(ble.options!.restoreState, isTrue);
      expect(ble.options!.showPowerAlert, isFalse);
      expect(host.ble.radio, RadioState.on);
    });

    test('蓝牙开关变了会通知；关着时连接直接说明原因', () async {
      final seen = <RadioState>[];
      final sub = host.ble.radioChanges.listen(seen.add);
      ble.setAdapter(BmAdapterStateEnum.off);
      await pumpEventQueue();
      await expectLater(
        host.ble.connect(_remote),
        throwsA(isA<LinkClosed>().having((e) => e.reason, 'reason', BleWhy.radioOff)),
      );
      ble.setAdapter(BmAdapterStateEnum.on);
      await pumpEventQueue();
      expect(seen, [RadioState.off, RadioState.on]);
      await sub.cancel();
    });

    test('扫描：只出背夹，停止监听就停扫', () async {
      final got = <ClipAdv>[];
      final sub = host.ble.scan().listen(got.add);
      await pumpEventQueue();
      expect(ble.scanning, isTrue);
      ble
        ..advertise('OTHER', maker: _maker, services: const ['180f'])
        ..advertise(_remote, maker: _maker);
      await pumpEventQueue();
      expect([for (final a in got) a.remoteId], [_remote]);
      await sub.cancel();
      expect(ble.scanning, isFalse);
    });

    test('还没真正开始扫就取消：不会留下一个停不掉的扫描', () async {
      final sub = host.ble.scan().listen((_) {});
      unawaited(sub.cancel());
      await pumpEventQueue();
      expect(ble.scanning, isFalse);
    });

    test('同一台再连一次：先关掉上一条', () async {
      final clip = FakeClip(_remote);
      final first = await host.ble.connect(_remote);
      final second = await host.ble.connect(_remote);
      expect(first.state.phase, LinkPhase.down);
      expect(second.state.phase, LinkPhase.up);
      await host.ble.cancel(_remote);
      expect(second.state.phase, LinkPhase.down);
      expect(clip.connected, isFalse);
    });
  });

  group('广播', () {
    ClipAdv? parse({List<int>? maker = _maker, String name = 'PISEN 4E1A', List<String>? services}) =>
        parseClipAdv(
          remoteId: _remote,
          name: name,
          services: services ?? const ['5B793FC4-279B-451E-9F84-A4291D745151'],
          maker: {0xFFFF: ?maker},
          rssi: -61,
        );

    test('docs/02 第 1.1 节的每一位都认', () {
      final a = parse()!;
      expect((a.proto, a.tail, a.name, a.rssi), (1, '4E1A', 'PISEN 4E1A', -61));
      expect((a.pairing, a.bound, a.hasEnded, a.lowBatt), (true, false, false, true));
      final b = parse(maker: [2, 0x06, 0, 7])!;
      expect((b.pairing, b.bound, b.hasEnded, b.lowBatt), (false, true, true, false));
      expect(b.tail, '0007');
    });

    test('名字还没到：先用尾号拼一个', () => expect(parse(name: '')!.name, 'PISEN 4E1A'));

    test('不是背夹、没有厂商数据、数据不完整：都不要', () {
      expect(parse(services: const ['180f']), isNull);
      expect(parse(maker: null), isNull);
      expect(parse(maker: [1, 0, 0x4E]), isNull);
    });
  });
}

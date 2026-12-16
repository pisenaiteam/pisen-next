import 'dart:async';

import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/host/sim_links.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show SecretVault;

class _Vault implements SecretVault {
  final m = <String, String>{};
  @override
  Future<String?> read(String key) async => m[key];
  @override
  Future<void> write(String key, String value) async => m[key] = value;
  @override
  Future<void> delete(String key) async => m.remove(key);
}

void main() {
  test('模拟器晚开也找得到；配对一次以后重开 App 直接恢复；忽略设备后要重新配对', () async {
    final clip = FakeClip();
    final probe = await clip.serve();
    final port = probe.port;
    await probe.close();

    final vault = _Vault();
    final found = SimLinks('127.0.0.1:$port', vault).scan().first;
    final server = await clip.serve(port: port);
    addTearDown(server.close);
    final a = await found;
    expect(a.tail, '4E1A');
    expect(a.pairing, isTrue);

    final nums = <int>[];
    final first = await SimLinks('127.0.0.1:$port', vault).connect(a.remoteId);
    expect(await first.secure(onNumber: nums.add), isTrue);
    expect(nums, hasLength(1));
    await first.close();

    final app = SimLinks('127.0.0.1:$port', vault);
    expect(await app.isBonded(a.remoteId), isTrue);
    final again = await app.connect(a.remoteId);
    expect(await again.secure(onNumber: nums.add), isTrue);
    expect(nums, hasLength(1), reason: '有钥匙就不该再弹数字');

    await app.openBluetoothSettings();
    expect(await app.isBonded(a.remoteId), isFalse);
    final third = await app.connect(a.remoteId);
    expect(again.state.phase, LinkPhase.down, reason: '同一台再连，上一条要先关掉');
    expect(await third.secure(onNumber: nums.add), isTrue);
    expect(nums, hasLength(2));
    await third.close();
  });

  test('一直没开：到时间报超时；再连一次会顶掉还在等的', () async {
    final s = await FakeClip().serve();
    final port = s.port;
    await s.close();
    final app = SimLinks('127.0.0.1:$port', _Vault());
    final waiting = app.connect('x', timeout: const Duration(hours: 8));
    unawaited(expectLater(waiting, throwsA(isA<LinkClosed>().having((e) => e.reason, 'reason', 'closed'))));
    await expectLater(
      app.connect('x', timeout: Duration.zero),
      throwsA(isA<LinkClosed>().having((e) => e.reason, 'reason', 'timeout')),
    );
    await expectLater(waiting, throwsA(isA<LinkClosed>()));
  });
}

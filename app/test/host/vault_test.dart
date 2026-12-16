import 'dart:convert';
import 'dart:io';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/host/native.dart';

import '../support/fake_native.dart';

const _secret = 'sk-test-9f3a7c51d2e84b60';

/// 目录里所有文件的字节里都找不到它。
void _expectNowhere(Directory d) {
  for (final f in d.listSync(recursive: true).whereType<File>()) {
    final bytes = f.readAsBytesSync();
    expect(latin1.decode(bytes).contains(_secret), isFalse, reason: f.path);
    expect(latin1.decode(bytes).contains(base64Encode(utf8.encode(_secret))), isFalse, reason: f.path);
  }
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  late Directory dir;
  late FakeNative native;
  final keychain = <String, String>{};

  setUp(() {
    dir = Directory.systemTemp.createTempSync('pn_vault');
    addTearDown(() => dir.deleteSync(recursive: true));
    keychain.clear();
    native = FakeNative(dataDir: dir.path)
      ..replies['vault.write'] = ((a) => keychain[a['k']! as String] = a['v']! as String)
      ..replies['vault.read'] = ((a) => keychain[a['k']])
      ..replies['vault.delete'] = ((a) => keychain.remove(a['k']));
  });

  test('存、读、删都只走系统钥匙串，App 目录里不留任何痕迹', () async {
    final host = await native.host();
    await host.vault.write('bailian', _secret);
    expect(await host.vault.read('bailian'), _secret);
    _expectNowhere(dir);
    await host.vault.delete('bailian');
    expect(await host.vault.read('bailian'), isNull);
  });

  test('钥匙串说不行：报出来，不退回明文，错误里也不带密钥', () async {
    native.replies['vault.write'] = (_) =>
        throw PlatformException(code: 'failed', message: 'keychain -34018');
    final host = await native.host();
    Object? error;
    try {
      await host.vault.write('bailian', _secret);
    } catch (e) {
      error = e;
    }
    expect(error, isA<HostError>());
    expect('$error', isNot(contains(_secret)));
    _expectNowhere(dir);
    // 写失败后没有别的地方偷偷接住它。
    expect(native.names.where((m) => m != 'vault.write' && m.startsWith('vault')), isEmpty);
  });

  test('钥匙串暂时打不开：不能说成「没存过」', () async {
    native.replies['vault.read'] = (_) => throw PlatformException(code: 'locked', message: 'keychain');
    final host = await native.host();
    await expectLater(
      host.vault.read('bailian'),
      throwsA(isA<HostError>().having((e) => e.code, 'code', 'locked')),
    );
  });

  // 原生侧三条铁律，改代码时容易被顺手改掉。真正存进去再读出来由 integration_test 和真机验。
  test('源码检查：苹果仅本机、首次解锁后可用；安卓只用系统密钥库；别处不许存密钥', () {
    final apple = File('apple/PnVault.swift').readAsStringSync();
    expect(apple, contains('kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly'));
    expect(apple, isNot(contains('UserDefaults')));
    expect(apple, isNot(contains('kSecAttrSynchronizable as String: true')));
    final android = File('android/app/src/main/kotlin/com/pisen/next/PnVault.kt').readAsStringSync();
    expect(android, contains('AndroidKeyStore'));
    expect(android, contains('AES/GCM/NoPadding'));
    final manifest = File('android/app/src/main/AndroidManifest.xml').readAsStringSync();
    expect(manifest, contains('android:allowBackup="false"'));
    final dart = Directory('lib')
        .listSync(recursive: true)
        .whereType<File>()
        .where((f) => f.path.endsWith('.dart'));
    for (final f in dart) {
      expect(f.readAsStringSync().contains('shared_preferences'), isFalse, reason: f.path);
    }
  });
}

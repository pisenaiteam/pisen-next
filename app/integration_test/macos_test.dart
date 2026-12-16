/// 在 Mac 上真的把 App 跑起来，碰真的钥匙串、文件夹、播放器和（伪）串口：
///
///     tools/heavy.sh flutter test integration_test/macos_test.dart -d macos
///
/// 只用不弹系统授权框的能力；放的是静音；钥匙串里写的条目用完就删。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';
import 'package:pisen_next/app/app.dart';
import 'package:pisen_next/design/design.dart';
import 'package:pisen_next/host/app_host.dart';
import 'package:pisen_next/host/native.dart';
import 'package:pisen_next/host/perms.dart';
import 'package:pisen_next/host/scanner.dart';
import 'package:pn_brain/pn_brain.dart' show NoteKind;
import 'package:pn_callcore/pn_callcore.dart' show CallBook;
import 'package:pn_protocol/pn_protocol.dart';

void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();
  late AppHost host;
  setUpAll(() async => host = await AppHost.start());

  test('启动信息是真的；数据目录能写', () async {
    expect(host.platform, 'macos');
    expect(host.env.bundleId, 'com.pisen.next.dev');
    expect(host.env.appVersion, startsWith('0.1.0'));
    expect(host.dataDir, endsWith('/com.pisen.next.dev'));
    final f = File('${host.dataDir}/probe-$pid.txt')..writeAsStringSync('好');
    expect(f.readAsStringSync(), '好');
    f.deleteSync();
  });

  test('钥匙串：写、改、读、删都对；App 自己的文件里找不到内容', () async {
    final r = Random.secure();
    String word() => List.generate(32, (_) => r.nextInt(36).toRadixString(36)).join();
    final key = 'itest.${word()}', first = word(), second = '${word()} 汉字 ${'长' * 4000}';
    addTearDown(() => host.vault.delete(key));
    expect(await host.vault.read(key), isNull);
    await host.vault.write(key, first);
    expect(await host.vault.read(key), first);
    await host.vault.write(key, second);
    expect(await host.vault.read(key), second);

    final home = Platform.environment['HOME'], id = host.env.bundleId;
    for (final p in [
      host.dataDir,
      '$home/Library/Caches/$id',
      '$home/Library/Preferences/$id.plist',
      '$home/Library/Saved Application State/$id.savedState',
    ]) {
      final files = FileSystemEntity.isDirectorySync(p)
          ? Directory(p).listSync(recursive: true).whereType<File>()
          : [if (File(p).existsSync()) File(p)];
      for (final f in files) {
        final text = String.fromCharCodes(f.readAsBytesSync());
        expect(text.contains(first) || text.contains(second.substring(0, 32)), isFalse, reason: f.path);
      }
    }

    await host.vault.delete(key);
    expect(await host.vault.read(key), isNull);
    await host.vault.delete(key);
  });

  test('放音：Ogg Opus 真的能放，最后一次进度等于总长；停了就不再报；坏数据报错', () async {
    // 50 个 20 毫秒的静音包。
    final ogg = muxOggOpus(List.filled(50, Uint8List.fromList(const [0xF8, 0xFF, 0xFE])), frameMs: 20);
    final seen = <Duration>[];
    final sub = host.audio.position.listen(seen.add);
    await host.audio.play(ogg);
    await Future<void>.delayed(const Duration(seconds: 2));
    expect(seen.length, greaterThan(3));
    expect(seen.last.inMilliseconds, inInclusiveRange(950, 1000));

    await host.audio.play(ogg);
    await host.audio.stop();
    await Future<void>.delayed(const Duration(milliseconds: 100));
    seen.clear();
    await Future<void>.delayed(const Duration(seconds: 1));
    expect(seen, isEmpty);

    await expectLater(host.audio.play(Uint8List(100)), throwsFormatException);
    await expectLater(host.audio.play(Uint8List(100), mime: 'audio/mp4'), throwsA(isA<Exception>()));
    await sub.cancel();
  });

  test('其余不用授权就能问的：都有答案，不崩、不弹框', () async {
    expect(await host.net.online(), isA<bool>());
    await host.net.wifiName();
    for (final p in Perm.values) {
      expect(PermState.values, contains(await host.perms.status(p)));
    }
    expect(await host.perms.status(Perm.phone), PermState.none);
    expect(host.phone.caps.see, isFalse);
    expect(host.phone.caps.dial, isFalse);
    expect(await host.phone.answer(), isFalse);
    // 没授权通知：安静地什么也不做。
    await host.notifier.show('itest', NoteKind.system, '测试', '测试');
    await host.notifier.cancel('itest');
    expect(await host.notifier.launchRoute(), isNull);
    await host.background.start('测试');
  });

  test('原生侧的错误都有编号：没授权、缺参数、没有的能力', () async {
    Future<void> fails(String method, String code, [Map<String, Object?> args = const {}]) => expectLater(
      host.native.call<Object?>(method, args),
      throwsA(isA<HostError>().having((e) => e.code, 'code', code)),
    );
    if (await host.perms.status(Perm.calendar) != PermState.granted) {
      await fails('cal.list', 'denied', {'from': 0, 'to': 1});
    }
    await fails('vault.read', 'bad_args');
    await fails('phone.now', 'unsupported');
  });

  test('电话对话规则的 C 库随 App 一起打包了，叫得动', () {
    expect(CallBook.builtinPersonas, hasLength(6));
  });

  test('USB 串口：伪终端上收发不丢、不改；关了就是真关了，马上能再开；对方没了就断开', () async {
    // 另一头：收到什么原样送回来。标准输入给 a，放掉它自己手里的那一份；给 ?，说一声 App 这头还开着没有。
    const far = '''
import os, pty, select, tty
m, s = pty.openpty()
tty.setraw(s)
print(os.ttyname(s), flush=True)
while True:
    r = select.select([0, m], [], [])[0]
    if 0 in r:
        c = os.read(0, 1)
        if not c: break
        if c == b'a': os.close(s)
        if c == b'?': print('closed' if select.select([m], [], [], 0)[0] else 'open', flush=True)
    else:
        d = os.read(m, 4096)
        if d: os.write(m, d)
''';
    final py = await Process.start('/usr/bin/python3', ['-c', far]);
    addTearDown(py.kill);
    final says = StreamIterator(py.stdout.transform(utf8.decoder).transform(const LineSplitter()));
    Future<String> hear() async => await says.moveNext() ? says.current : '';
    final path = await hear();

    var link = await host.serial.open(path);
    py.stdin.write('a');
    await link.secure();
    // 每种字节都有：串口要是没设成原样收发，换行和控制字符会被改掉。
    final sent = [
      for (var i = 0; i < 200; i++) Uint8List.fromList(List.generate(1000, (j) => (i * 7 + j) & 0xFF)),
    ];
    final got = <LinkFrame>[];
    final all = link.frames.map(got.add).take(sent.length).drain<void>();
    final w = Stopwatch()..start();
    for (final b in sent) {
      await link.send(Chan.bulkRx, b);
    }
    await all.timeout(const Duration(seconds: 20));
    debugPrint('200 KB 来回 ${w.elapsedMilliseconds} 毫秒');
    expect([for (final f in got) f.chan], everyElement(Chan.bulkRx));
    expect([for (final f in got) f.bytes], sent);

    // 真串口是独占的：close 返回时系统还没放手的话，马上再开会报「忙」。
    for (var i = 0; i < 20; i++) {
      await link.close();
      py.stdin.write('?');
      expect(await hear(), 'closed');
      link = await host.serial.open(path);
    }
    await link.secure();
    final back = link.frames.first;
    await link.send(Chan.bulkRx, sent.first);
    expect((await back.timeout(const Duration(seconds: 5))).bytes, sent.first);

    final down = link.states.firstWhere((s) => s.phase == LinkPhase.down);
    py.kill();
    await down.timeout(const Duration(seconds: 5));
    await link.close();
    await expectLater(host.serial.open('/dev/cu.usbmodem-none'), throwsA(isA<HostError>()));
    expect(await host.serial.ports(), isA<List<String>>());
  });

  testWidgets('扫码：没授权时取景框照样建得出来，并说明原因，不弹框', (t) async {
    if (await host.perms.status(Perm.camera) == PermState.granted) return;
    final why = <String>[];
    await t.pumpWidget(
      Directionality(
        textDirection: TextDirection.ltr,
        child: CodeScanner(host: host, onCode: (_) {}, onFail: why.add),
      ),
    );
    for (var i = 0; i < 50 && why.isEmpty; i++) {
      await t.pump(const Duration(milliseconds: 20));
    }
    expect(why, ['denied']);
  });

  testWidgets('App 能起来：三个页签、进出二级页', (t) async {
    await t.pumpWidget(PisenApp(host: host));
    await t.pumpAndSettle();
    String top() => t.widgetList<PnPage>(find.byType(PnPage)).last.title;
    await t.tap(find.text('设备').last);
    await t.pumpAndSettle();
    await t.tap(find.text('连接与授权'));
    await t.pumpAndSettle();
    expect(top(), '连接与授权');
    await t.tap(find.bySemanticsLabel('返回设备'));
    await t.pumpAndSettle();
    expect(find.text('还没有背夹'), findsOneWidget);
  });
}

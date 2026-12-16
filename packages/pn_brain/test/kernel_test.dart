import 'dart:io';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

void main() {
  group('FileStore', () {
    late Directory d;
    late FileStore s;
    setUp(() {
      d = Directory.systemTemp.createTempSync('pn_store');
      s = FileStore(d.path);
    });
    tearDown(() => d.deleteSync(recursive: true));

    test('连着写只留最后一次，写的中途读到的是新值', () async {
      final a = s.putJson('a/x.json', {'v': 1});
      final b = s.putJson('a/x.json', {'v': 2});
      expect((await s.json('a/x.json'))!['v'], 2);
      await Future.wait([a, b]);
      expect((await FileStore(d.path).json('a/x.json'))!['v'], 2);
      expect((await s.list('a')).map((e) => e.name), ['a/x.json']);
    });
    test('坏文件改名留着，读到 null，不崩', () async {
      File('${d.path}/b.json').writeAsStringSync('{坏的');
      expect(await s.json('b.json'), isNull);
      expect(File('${d.path}/b.json.bad').existsSync(), isTrue);
    });
    test('删目录时等还没写完的写，不会删完又冒出来', () async {
      final w = s.putBytes('rec/r1/seg.opus', Uint8List(100000));
      await s.remove('rec/r1/');
      await w;
      expect(await s.list('rec'), isEmpty);
    });
    test('文件在但打不开：抛错，不说成「没有」', () async {
      await s.putJson('a.json', {'v': 1});
      Process.runSync('chmod', ['000', '${d.path}/a.json']);
      await expectLater(s.json('a.json'), throwsA(isA<FileSystemException>()));
      Process.runSync('chmod', ['600', '${d.path}/a.json']);
      expect((await s.json('a.json'))!['v'], 1);
    });
    test('一次读一大堆，一个不漏', () async {
      for (var i = 0; i < 600; i++) {
        File('${d.path}/f$i.json').writeAsStringSync('{"v":$i}');
      }
      final all = await Future.wait([for (var i = 0; i < 600; i++) s.json('f$i.json')]);
      expect([for (final m in all) m?['v']], [for (var i = 0; i < 600; i++) i]);
    });
    test('没写成：被合并掉的那几次也知道；排在后面的照样能写', () async {
      File('${d.path}/dir').writeAsStringSync('占着目录名的文件');
      final w = [
        for (var i = 0; i < 3; i++) s.putJson('dir/x.json', {'v': i}),
      ];
      for (final f in w) {
        await expectLater(f, throwsA(isA<FileSystemException>()));
      }
      File('${d.path}/dir').deleteSync();
      await s.putJson('dir/x.json', {'v': 9});
      expect((await s.json('dir/x.json'))!['v'], 9);
    });
    test('名字不许跳出目录', () {
      for (final n in ['../x', '/etc/x', 'a/../../x', '', '中文.json', 'a b']) {
        expect(() => s.putBytes(n, Uint8List(1)), throwsArgumentError, reason: n);
      }
    });
    test('导出的文件名挡住斜杠', () async {
      final p = await s.export('../../评审:纪要.md', Uint8List.fromList([1]));
      expect(p, startsWith('${d.path}/export/'));
      expect(File(p).existsSync(), isTrue);
    });
    test('清空', () async {
      await s.putJson('a.json', {});
      await s.wipe();
      expect(await s.json('a.json'), isNull);
      await s.putJson('a.json', {'v': 3});
      expect((await s.json('a.json'))!['v'], 3);
    });
  });

  test('外部服务的错误变成能给用户看的，并记下归因', () async {
    final w = FakeWorld();
    await expectLater(
      w.k.svc(
        'ptt.stt',
        () async => throw const ServiceException(ServiceId.bailian, ServiceErr.auth, '百炼的 Key 不对。'),
      ),
      throwsA(
        isA<BrainError>()
            .having((e) => e.text, 'text', '百炼的 Key 不对。')
            .having((e) => e.fix, 'fix', Fix.configure),
      ),
    );
    expect(w.trace.steps.single.layer, ELayer.config);
    expect(w.trace.steps.single.s, 'auth');
  });

  test('外部服务的耗时由内核填，别的数字由模块填', () {
    fakeAsync((t) {
      final w = FakeWorld();
      Future<int> slow() => Future.delayed(const Duration(milliseconds: 1200), () => 88);
      w.k.svc('rec.stt', slow, s: 'r1', ok: (n) => (a: null, b: 3, c: n));
      w.k.svc('ride.route', slow);
      w.k.svc('rec.sum', slow, ok: (_) => null);
      t.elapse(const Duration(seconds: 2));
      final [stt, route] = w.trace.steps;
      expect((stt.a, stt.b, stt.c, stt.s), (1200, 3, 88, 'r1'));
      expect((route.a, route.b), (1200, null));
    });
  });

  test('假世界的时间跟着快进走，能人为拨动', () {
    fakeAsync((t) {
      final w = FakeWorld();
      expect(w.k.now(), DateTime(2026, 11, 26, 14));
      t.elapse(const Duration(hours: 2));
      expect(w.k.now(), DateTime(2026, 11, 26, 16));
      w.skew = const Duration(hours: -1);
      expect(w.k.now(), DateTime(2026, 11, 26, 15));
    });
  });

  test('假背夹：没连着就抛错；处理推送时抛错就不回确认', () {
    fakeAsync((t) {
      final w = FakeWorld();
      Object? err;
      w.bus.call(const LocateReq(on: true)).then<void>((_) {}, onError: (Object e) => err = e);
      t.flushMicrotasks();
      expect(err, same(BrainError.noClip));
      w.bus.on<PushTimeReq>((_) async => throw StateError('x'));
      bool? acked;
      w.bus.push(const PushTimeReq(why: 'boot')).then((v) => acked = v);
      t.flushMicrotasks();
      expect(acked, isFalse);
    });
  });

  test('按字节截字：不切坏汉字和表情，去掉控制符', () {
    expect(cut('产品评审', 7), '产品');
    expect(cut('a\u{1F600}b', 4), 'a');
    expect(cut('一行\n\u0000两行', 100), '一行 两行');
    expect(shortId('ev', 'x'), shortId('ev', 'x'));
    expect(shortId('ev', 'x'), hasLength(19));
  });

  test('日期和时长的写法', () {
    final now = DateTime(2026, 11, 26, 14); // 周四
    expect(fmtWhen(DateTime(2026, 11, 26, 9, 5), now), '今天 09:05');
    expect(fmtDay(DateTime(2026, 11, 27), now), '明天');
    expect(fmtDay(DateTime(2026, 11, 25, 23), now), '昨天');
    expect(fmtDay(DateTime(2026, 11, 30), now), '周一');
    expect(fmtDay(DateTime(2026, 12, 8), now), '12月8日');
    expect(fmtDay(DateTime(2027, 1, 3), now), '2027年1月3日');
    expect(fmtTimer(const Duration(hours: 1, minutes: 2, seconds: 3)), '1:02:03');
    expect(fmtSpan(const Duration(minutes: 65)), '1 小时 5 分钟');
    expect(fmtKb(480 * 1024), '480 MB');
    expect(fmtKb(1200), '1.2 MB');
  });
}

/// 导出全部数据、清空手机。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/badge/badge.dart';
import 'package:pn_brain/src/prefs/pack.dart';
import 'package:pn_brain/src/prefs/prefs.dart';
import 'package:pn_brain/src/todo/todo.dart';
import 'package:pn_brain/testing.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 会出状况的存储：按说的大小报、不真的占那么多内存；[holes] 里的打不开，[gone] 里的列出来以后被删了。
class OddStore implements Store {
  final files = MemStore();
  final sizes = <String, int>{};
  final times = <String, DateTime>{};
  final holes = <String>{}, gone = <String>{};
  final read = <String>[];
  void put(String name, List<int> b) => files.files[name] = Uint8List.fromList(b);
  @override
  Future<List<StoreItem>> list(String dir) async => [
    for (final f in await files.list(dir)) StoreItem(f.name, sizes[f.name] ?? f.bytes, times[f.name] ?? f.at),
  ];
  @override
  Future<Uint8List?> bytes(String name) async {
    read.add(name);
    if (holes.contains(name)) throw const FileSystemException('打不开');
    return gone.contains(name) ? null : files.bytes(name);
  }

  @override
  Object? noSuchMethod(Invocation i) => throw UnimplementedError();
}

/// 清自己的时候出各种状况的模块。
class Odd extends BrainModule {
  Odd(super.k, this.onWipe);
  final Future<void> Function() onWipe;
  int wiped = 0;
  @override
  Future<void> start() async {}
  @override
  Future<void> stop() async {}
  @override
  Future<void> wipe() {
    wiped++;
    return onWipe();
  }
}

class FakeClip extends BrainModule implements ClipApi {
  FakeClip(super.k, ClipPhase p) : view = Cell(ClipView(phase: p));
  @override
  final Cell<ClipView> view;
  @override
  Future<void> start() async {}
  @override
  Future<void> stop() async {}
  @override
  Object? noSuchMethod(Invocation i) => throw UnimplementedError();
}

void main() {
  group('导出', () {
    ({List<ZipFile> files, String note}) open(Rig r) =>
        unzip(r.w.store.exported['PISEN Next 全部数据 2026-11-26.zip']!);

    test('每个文件原样在里面，有一份说明；key、凭证、日志、升级包不在', () {
      fakeAsync((t) {
        final r = Rig(
          t,
          files: {
            'todo.json': '{"rows":[{"t":{"title":"周五前交物料清单"}}]}',
            'badge.json': '{"name":"周宁"}',
            'rec/index.json': '{"l":["r261126-1400-aaaa"]}',
            'rec/r261126-1400-aaaa/meta.json': '{"title":"产品评审"}',
            'rec/r261126-1400-aaaa/seg_0001.opus': 'OggS\u0001\u0002',
            'talk.json': '{"l":[]}',
            'talk/t1.ogg': 'OggS',
            'later/new.json': '{"x":"以后别的模块多出来的"}',
            'account.json': '{"held":"不该出来的甲"}',
            'clip.json': '{"acks":["不该出来的乙"]}',
            'connect.json': '{}',
            'acts.json': '{}',
            'diag.json': '{}',
            'trace/c000001.json': '{"日志":1}',
            'files/rec-x/seg_0001.opus': '不该出来的丙',
            'ota/abc.bin': '不该出来的丁',
            'ota.json': '{}',
          },
        );
        r.w.host.vault.m['pn.svc.dashscope'] = 'sk-live-0123456789';
        r.save(const Prefs(homeCity: '深圳'));
        expect(r.run(r.m.exportAll), 'mem:/PISEN Next 全部数据 2026-11-26.zip');
        final z = open(r);
        expect(
          [for (final f in z.files) f.name],
          [
            'data/badge.json',
            'data/later/new.json',
            'data/prefs.json',
            'data/rec/index.json',
            'data/rec/r261126-1400-aaaa/meta.json',
            'data/talk.json',
            'data/talk/t1.ogg',
            'data/todo.json',
            'data/rec/r261126-1400-aaaa/seg_0001.opus',
            '说明.txt',
          ],
        );
        for (final f in z.files.where((f) => f.name.startsWith('data/'))) {
          expect(f.data, r.w.store.files[f.name.substring(5)], reason: f.name);
        }
        final everything = z.files.map((f) => utf8.decode(f.data, allowMalformed: true)).join('\n');
        expect(everything, isNot(anyOf(contains('sk-live'), contains('不该出来'))));
        final text = utf8.decode(z.files.last.data);
        expect(text.split('\r\n'), [
          'PISEN Next 全部数据',
          '2026年11月26日 14:00 导出',
          '',
          '内容都在 data 文件夹里。.json 是文字，用电脑上的记事本或浏览器就能打开：',
          '· todo：待办，包括最近删掉的',
          '· rec：录音的原声、转写的文字、三句话和待办。一条记录一个文件夹；原声是 .opus 文件，一分钟一段，用 VLC 这类播放器能放',
          '· talk：对背夹说过的话，和助理的回答',
          '· badge：我的名片，收到的名片',
          '· prefs：偏好、常用地点、常用词',
          '· later',
          '',
          '没放进来的：',
          '· 各项服务的 key、登录信息、背夹的绑定凭证。这些只留在手机里。',
          '· 自检和日志。要的话到「帮助与反馈」里单独导出。',
          '',
          '录音的三句话和待办、来电的摘要、助理的回答是大模型写的。',
          '以上由 AI 生成，可能有错，以录音为准。',
          '',
          '（AI 生成 · PISEN Next · 20261126-1400）',
          '',
        ]);
        expect(z.note, 'AI 生成 · PISEN Next · 20261126-1400');
        final s = r.w.trace.steps.last;
        expect((s.step, s.b, s.c != null), ('prefs.export', 10, true));
      });
    });

    test('手机上什么都没有：也能导，说清楚', () {
      fakeAsync((t) {
        final r = Rig(t)..run(() => Future.value());
        r.run(r.m.exportAll);
        final z = open(r);
        expect(z.files.single.name, '说明.txt');
        expect(utf8.decode(z.files.single.data), allOf(contains('手机上还没有内容。'), contains('\r\n由 AI 生成，可能有错。')));
      });
    });

    test('文字压一下，声音原样放', () {
      fakeAsync((t) {
        final r = Rig(
          t,
          files: {'rec/a/text_1.json': '{"t":"${'说' * 4000}"}', 'rec/a/seg_0001.opus': 'x' * 9000},
        )..run(() => Future.value());
        r.run(r.m.exportAll);
        final by = {for (final f in open(r).files) f.name: f.method};
        expect((by['data/rec/a/text_1.json'], by['data/rec/a/seg_0001.opus']), (8, 0));
        expect(r.w.store.exported.values.single.length, inInclusiveRange(9000, 11500));
      });
    });

    test('原声太多：从最近的放起，一条要么全放要么不放，说清楚少了几条', () async {
      final s = OddStore(), w = FakeWorld();
      const mb = 1024 * 1024;
      void rec(String id, int segs, int size, DateTime at) {
        for (var i = 1; i <= segs; i++) {
          final n = 'rec/$id/seg_000$i.opus';
          s.put(n, utf8.encode('$id-$i'));
          s.sizes[n] = size;
          s.times[n] = at;
        }
        s.put('rec/$id/meta.json', utf8.encode('{}'));
      }

      rec('new', 2, 60 * mb, DateTime(2026, 11, 26, 10, 20, 30));
      rec('mid', 2, 50 * mb, DateTime(2026, 11, 20));
      rec('old', 1, 10 * mb, DateTime(2026, 11, 1));
      final k = Kernel(host: w.host, hub: w.hub, store: s);
      final z = unzip((await packAll(k)).data);
      expect(
        [for (final f in z.files) f.name],
        [
          'data/rec/mid/meta.json',
          'data/rec/new/meta.json',
          'data/rec/old/meta.json',
          'data/rec/new/seg_0001.opus',
          'data/rec/new/seg_0002.opus',
          '说明.txt',
        ],
      );
      expect(z.files[3].at, DateTime(2026, 11, 26, 10, 20, 30));
      expect(s.read.where((n) => n.contains('mid/seg')), isEmpty, reason: '放不下的不白读');
      expect(
        utf8.decode(z.files.last.data),
        contains('· 比较早的 2 条录音的原声，一共 110 MB，一个包装不下。文字都在。要听哪一条，到「记录」里点开它，单独导出声音。'),
      );
    });

    test('有一个读不出来：别的照放，说明里写上；全都读不出来：不给一个空包', () async {
      final w = FakeWorld();
      final s = OddStore()
        ..put('rec/a/meta.json', [1, 2, 3])
        ..put('todo.json', utf8.encode('{}'))
        ..put('rec/a/stt_1_0001.json', utf8.encode('{}'))
        ..gone.add('rec/a/stt_1_0001.json')
        ..holes.add('rec/a/meta.json');
      final k = Kernel(host: w.host, hub: w.hub, store: s);
      final z = unzip((await packAll(k)).data);
      expect([for (final f in z.files) f.name], ['data/todo.json', '说明.txt']);
      expect(utf8.decode(z.files.last.data), contains('· 有 1 个文件没读出来。过一会儿再导出一次。'));
      s.holes.add('todo.json');
      await expectLater(packAll(k), throwsA(isA<BrainError>().having((e) => e.code, 'code', 'locked')));
    });

    test('手机存不下：说清楚', () {
      fakeAsync((t) {
        final r = Rig(t)..w.store.broken = true;
        final e = r.fail(r.m.exportAll);
        expect((e.code, e.fix, e.text), ('io', Fix.retry, '手机存不下这个文件，清出一些空间再导出。'));
      });
    });

    test('连点两下：只打一个包', () {
      fakeAsync((t) {
        final r = Rig(t);
        final both = Future.wait([r.m.exportAll(), r.m.exportAll()]);
        r.run(() => both);
        expect(r.w.trace.steps.where((s) => s.step == 'prefs.export'), hasLength(1));
        r.run(r.m.exportAll);
        expect(r.w.trace.steps.where((s) => s.step == 'prefs.export'), hasLength(2));
      });
    });
  });

  group('清空', () {
    test('背夹还绑着、蓝牙关着解绑不了：不许清，什么都不动，说清楚先去办什么', () {
      fakeAsync((t) {
        const bound = ('bound', '背夹还绑着。先在「设备」里解绑，再清空手机上的数据。', Fix.none, null);
        for (final (phase, want) in const [
          (ClipPhase.ready, bound),
          (ClipPhase.away, bound),
          (ClipPhase.unpaired, bound),
          (ClipPhase.btOff, ('bt_off', '手机蓝牙没开，背夹解绑不了。打开蓝牙，到「设备」里解绑完，再清空手机上的数据。', Fix.open, null)),
          (
            ClipPhase.btDenied,
            ('bt_denied', '没有蓝牙权限，背夹解绑不了。在手机设置里允许以后，到「设备」里解绑完，再清空手机上的数据。', Fix.permission, 'bluetooth'),
          ),
        ]) {
          final r = Rig(t, others: (k) => [FakeClip(k, phase)])..save(const Prefs(homeCity: '深圳'));
          for (var i = 0; i < 2; i++) {
            final e = r.fail(r.m.eraseAll);
            expect((e.code, e.text, e.fix, e.arg), want);
          }
          expect(r.prefs.homeCity, '深圳');
          expect(r.w.store.files.keys, ['prefs.json']);
        }
        final r = Rig(t)..save(const Prefs(homeCity: '深圳'));
        r.w.bus.state = fakeState();
        expect(r.fail(r.m.eraseAll).code, 'bound');
      });
    });

    test('待办、名片、偏好全没了，存盘和钥匙串里一样不剩；接着能用，重启是空的', () {
      fakeAsync((t) {
        late TodoModule todo;
        late BadgeModule badge;
        final r = Rig(
          t,
          files: {'rec/a/seg_0001.opus': 'x', 'export/old.zip': 'x'},
          others: (k) => [FakeClip(k, ClipPhase.none), todo = TodoModule(k), badge = BadgeModule(k)],
        );
        r
          ..save(const Prefs(homeCity: '深圳', keepAudioDays: 30))
          ..run(() => todo.api.add(const TodoDraft('周五前交物料清单')))
          ..run(() => badge.save(const MyBadge(name: '周宁')));
        r.w.k.banner.value = const AppBanner('a', 'b');
        expect(r.w.store.files.keys, containsAll(['todo.json', 'badge.json', 'prefs.json']));
        r.run(r.m.eraseAll);
        expect(r.w.store.files, isEmpty);
        expect(
          (r.prefs.homeCity, r.prefs.keepAudioDays, badge.mine.value.name, r.w.k.banner.value),
          ('', 0, '', null),
        );
        expect(todo.api.items.value, isEmpty);
        t.elapse(const Duration(hours: 2));
        expect(r.w.store.files, isEmpty, reason: '过一会儿也不许有谁又写回来');
        r.save(const Prefs(homeCity: '上海'));
        r.run(() => todo.api.add(const TodoDraft('新的')));
        final r2 = Rig(t, from: r, others: (k) => [todo = TodoModule(k)]);
        expect(r2.prefs.homeCity, '上海');
        expect([for (final i in todo.api.items.value) i.todo.title], ['新的']);
      });
    });

    test('清的时候刚好有人在存偏好、又切回 App：清完还是空的', () {
      fakeAsync((t) {
        late Rig r;
        r = Rig(
          t,
          others: (k) => [
            Odd(k, () async {
              r.m.save(const Prefs(homeCity: '上海')).ignore();
              r.w.host.frontC.add(true);
            }),
          ],
        )..save(const Prefs(homeCity: '深圳'));
        r.run(r.m.eraseAll);
        t.elapse(const Duration(minutes: 1));
        expect((r.prefs.homeCity, r.w.store.files.length), ('', 0));
        // 只清了这个模块、文件还没来得及删的那一小会儿，也不能把旧的又读回来。
        r.save(const Prefs(homeCity: '广州'));
        r.run(r.m.wipe);
        r.w.host.frontC.add(true);
        t.flushMicrotasks();
        expect(r.prefs.homeCity, '');
      });
    });

    test('有的模块清不掉、有的卡住：其余的照清，最后告诉用户', () {
      fakeAsync((t) {
        late Odd ok, hung, crash, vault;
        final r = Rig(
          t,
          files: {'a.json': '{}'},
          others: (k) => [
            ok = Odd(k, () async {}),
            vault = Odd(
              k,
              () async => throw const BrainError('有的 Key 没从钥匙串里删掉，再清空一次。', fix: Fix.retry, code: 'vault'),
            ),
            crash = Odd(k, () async => throw StateError('x')),
            hung = Odd(k, () => Completer<void>().future),
          ],
        )..save(const Prefs(homeCity: '深圳'));
        final e = r.fail(r.m.eraseAll, seconds: 30);
        expect((ok.wiped, vault.wiped, crash.wiped, hung.wiped), (1, 1, 1, 1));
        expect((e.code, e.fix, e.text), ('left', Fix.retry, '有的内容没清掉。关掉 App 重新打开，再清空一次。'));
        expect(r.w.store.files, isEmpty);
        expect(r.prefs.homeCity, '');
      });
      fakeAsync((t) {
        final r = Rig(
          t,
          others: (k) => [
            Odd(
              k,
              () async => throw const BrainError('有的 Key 没从钥匙串里删掉，再清空一次。', fix: Fix.retry, code: 'vault'),
            ),
          ],
        );
        expect(r.fail(r.m.eraseAll).text, '有的 Key 没从钥匙串里删掉，再清空一次。', reason: '模块自己说的话更有用');
      });
    });

    test('后启动的先清，偏好最后', () {
      fakeAsync((t) {
        final order = <String>[];
        late Rig r;
        r = Rig(
          t,
          others: (k) => [
            Odd(k, () async => order.add('甲 ${r.prefs.homeCity}')),
            Odd(k, () async => order.add('乙 ${r.prefs.homeCity}')),
          ],
        )..save(const Prefs(homeCity: '深圳'));
        r.run(r.m.eraseAll);
        expect(order, ['乙 深圳', '甲 深圳']);
      });
    });

    test('连点两下：只清一次', () {
      fakeAsync((t) {
        late Odd m;
        final r = Rig(t, others: (k) => [m = Odd(k, () => Future.delayed(const Duration(milliseconds: 50)))]);
        final both = Future.wait([r.m.eraseAll(), r.m.eraseAll()]);
        r.run(() => both);
        expect(m.wiped, 1);
      });
    });

    test('还在等背夹解绑：先说清楚；背夹找不到了，再点一次就清', () {
      fakeAsync((t) {
        final r = Rig(t, others: (k) => [FakeClip(k, ClipPhase.unbinding)])
          ..save(const Prefs(homeCity: '深圳'));
        final e = r.fail(r.m.eraseAll);
        expect((e.code, e.text), ('unbinding', '背夹还没收到解绑。把它拿到手机旁边连上一次，解绑完再清空。背夹找不到了的，再点一次清空就行。'));
        t.elapse(const Duration(minutes: 11));
        expect(r.fail(r.m.eraseAll).code, 'unbinding', reason: '隔久了再点，重新说一遍');
        expect(r.prefs.homeCity, '深圳');
        r.run(r.m.eraseAll);
        expect(r.prefs.homeCity, '');
      });
    });

    test('背夹恢复过出厂：账号里还登记着就提醒一次，没有云端的直接清', () {
      fakeAsync((t) {
        Rig make() =>
            Rig(t, others: (k) => [FakeClip(k, ClipPhase.wasReset)])..save(const Prefs(homeCity: '深圳'));
        var r = make()..w.cloud.on = true;
        final e = r.fail(r.m.eraseAll);
        expect(
          (e.code, e.text),
          ('was_reset', '背夹恢复了出厂，可还登记在你名下，别人添加不了它。先到「设备」里回答是不是你本人操作的，再清空。不管它了的话，再点一次清空就行。'),
        );
        expect(r.prefs.homeCity, '深圳');
        r.run(r.m.eraseAll);
        expect(r.prefs.homeCity, '');
        r = make()..run(() => Future.value());
        r.run(r.m.eraseAll);
        expect(r.prefs.homeCity, '');
      });
    });

    test('正在打包时点了清空：等包打好再清，清完不会又冒出一个包', () {
      fakeAsync((t) {
        bool? packed;
        late Rig r;
        r = Rig(t, others: (k) => [Odd(k, () async => packed = r.w.store.exported.isNotEmpty)])
          ..save(const Prefs(homeCity: '深圳'));
        final both = Future.wait([r.m.exportAll(), r.m.eraseAll()]);
        r.run(() => both);
        expect(packed, isTrue);
      });
    });

    test('名片网页开着：先去关掉；关不掉说清楚，再点一次只清手机', () {
      fakeAsync((t) {
        late BadgeModule badge;
        Rig make() {
          final r = Rig(t, others: (k) => [badge = BadgeModule(k)]);
          r.w.cloud
            ..on = true
            ..rsp['GET /v1/badge'] = <String, dynamic>{'badge': null}
            ..rsp['GET /v1/badge/peers'] = <String, dynamic>{'peers': <Object?>[], 'next': 0}
            ..rsp['POST /v1/badge'] = <String, dynamic>{
              'badge': {'name': '周宁', 'on': true, 'url': 'https://next.example.com/c/a'},
            };
          badge
            ..stop()
            ..start();
          r.run(() => badge.save(const MyBadge(name: '周宁', on: true)));
          t.elapse(const Duration(seconds: 5));
          expect('${badge.mine.value.url}', 'https://next.example.com/c/a');
          return r;
        }

        var r = make();
        r.w.cloud.rsp['POST /v1/badge'] = <String, dynamic>{
          'badge': {'name': '', 'on': false, 'url': 'https://next.example.com/c/a'},
        };
        r.run(r.m.eraseAll);
        expect(r.w.cloud.log.lastWhere((e) => e.$1 == 'POST /v1/badge').$2, {'on': false});
        expect(r.w.store.files, isEmpty);

        r = make();
        r.w.cloud.rsp['POST /v1/badge'] = const BrainError(
          '手机现在没网。连上网再试一次。',
          fix: Fix.retry,
          code: 'offline',
        );
        final e = r.fail(r.m.eraseAll);
        expect(
          (e.code, e.text),
          ('page_open', '名片网页没关掉，对方还打得开。手机现在没网。连上网再试一次。现在就要清的话，再点一次清空；以后登录同一个账号，还能把它关掉。'),
        );
        expect(badge.mine.value.name, '周宁');
        expect(r.w.store.files, isNotEmpty);
        r.run(r.m.eraseAll);
        expect(badge.mine.value.name, '');
      });
    });
  });

  test('真的文件：导出的包系统能解开，清空以后目录是空的', () async {
    final d = Directory.systemTemp.createTempSync('pn_prefs');
    addTearDown(() => d.existsSync() ? d.deleteSync(recursive: true) : null);
    final w = FakeWorld(), s = FileStore(d.path);
    final k = Kernel(host: w.host, hub: w.hub, store: s)
      ..clip = w.bus
      ..trace = w.trace
      ..cloud = w.cloud;
    final m = PrefsModule(k);
    k.modules.add(m);
    await m.start();
    await m.save(const Prefs(homeCity: '深圳'));
    await s.putBytes(
      'rec/r261126-1400-aaaa/seg_0001.opus',
      Uint8List.fromList(List.generate(5000, (i) => i % 251)),
    );
    await s.putJson('rec/r261126-1400-aaaa/meta.json', {'title': '产品评审'});
    final path = await m.exportAll();
    final out = Directory('${d.path}/out')..createSync();
    final r = await Process.run('unzip', ['-q', path, '-d', out.path]);
    expect((r.exitCode, '${r.stderr}'), (0, ''));
    expect(File('${out.path}/说明.txt').readAsStringSync(), contains('PISEN Next 全部数据'));
    expect(File('${out.path}/data/rec/r261126-1400-aaaa/seg_0001.opus').lengthSync(), 5000);
    expect(
      jsonDecode(File('${out.path}/data/prefs.json').readAsStringSync()),
      containsPair('home_city', '深圳'),
    );
    await m.eraseAll();
    expect(d.listSync(), isEmpty);
    expect(k.prefs.value.homeCity, '');
  }, testOn: 'mac-os || linux');
}

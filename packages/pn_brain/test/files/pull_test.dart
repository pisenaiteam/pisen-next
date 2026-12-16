import 'dart:convert';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/files/pull.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

const id = 'r261126-1000-7f3a';
const key = 'rec:$id';
final at = DateTime(2026, 11, 26, 10);

/// 导出的那个文件里每一包的内容。
List<List<int>> heard(Uint8List f) {
  final o = demuxOggOpus(f);
  expect(o.complete, isTrue, reason: '文件要有正常的结尾');
  return o.packets;
}

List<List<int>> all(List<int> lens) => [for (final (i, n) in lens.indexed) ...packets(i + 1, n)];

void main() {
  group('录音', () {
    sim('一段一段取，接成一个能放的文件', (r) {
      r.disk
        ..rec(id, '产品周会', [40, 30, 20], at: at)
        ..slow();
      r.ok(r.m.list(EFsKind.rec));
      final got = r.m.download(EFsKind.rec, id);
      r.run(const Duration(milliseconds: 600));
      final row = r.row(key)!;
      expect(row.title, '产品周会');
      expect(row.err, isNull);
      expect(row.total, r.disk.segs[id]!.fold(0, (a, s) => a + s.bytes));
      expect(row.done, greaterThan(r.disk.segs[id]!.first.bytes), reason: '第一段取完了，第二段在路上');
      expect(r.w.bus.busyBy, {'files'}, reason: '正在传，别让系统把连接省掉');

      expect(r.ok(got), 'mem:/产品周会 2026-11-26 1000.ogg');
      expect(heard(r.w.store.exported['产品周会 2026-11-26 1000.ogg']!), all([40, 30, 20]));
      expect(r.w.bus.fetched, ['rec/$id/seg_0001', 'rec/$id/seg_0002', 'rec/$id/seg_0003']);
      expect(r.m.transfers.value, isEmpty);
      expect(r.w.bus.busyBy, isEmpty);
    });

    sim('下完那会儿人走开了：回来再点一次，不用再传；下一个下完就清掉', (r) {
      const other = 'r261126-1100-0002';
      r.disk
        ..rec(id, '周会', [10, 10], at: at)
        ..rec(other, '评审', [10], at: at);
      r.ok(r.m.download(EFsKind.rec, id));
      r.w.bus.fetched.clear();
      r.w.store.exported.clear();
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.bus.fetched, isEmpty);
      expect(heard(r.w.store.exported.values.single), all([10, 10]));
      r.ok(r.m.download(EFsKind.rec, other));
      expect(r.names.where((n) => n.startsWith('files/rec-')), ['files/rec-$other/seg_0001.opus']);
    });

    sim('下载成文件不算传到手机：不回确认，背夹不能因此删声音', (r) {
      r.disk.rec(id, '产品周会', [10, 10], at: at);
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.bus.sent<RecAckReq>(), isEmpty);
    });

    sim('段很多的要翻页；标题不能当文件名的字换掉', (r) {
      r.disk.rec(id, '供应链/成本: 复盘?', List.filled(130, 2), at: at);
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.bus.sent<RecGetReq>().map((q) => q.segFrom), [null, 61, 121]);
      expect(heard(r.w.store.exported['供应链-成本- 复盘- 2026-11-26 1000.ogg']!), hasLength(260));
    });

    sim('中间缺一块时间的补静音，后面的不往前挪', (r) {
      r.disk.rec(id, '周会', [10, 10], at: at, t0: [0, 1200]);
      r.ok(r.m.download(EFsKind.rec, id));
      final p = heard(r.w.store.exported.values.single);
      expect(p, hasLength(30), reason: '600 毫秒声音 + 600 毫秒空 + 600 毫秒声音，一包 60 毫秒');
      expect(p.skip(10).take(10), everyElement(hasLength(1)));
      expect(p.skip(20), packets(2, 10));
    });

    sim('「记录」里已经传好的不再传一遍；对不上的照样从背夹取', (r) {
      r.disk.rec(id, '周会', [10, 12, 14], at: at);
      r.w.store.files['rec/$id/seg_0001.opus'] = r.w.bus.files['rec/$id/seg_0001']!;
      r.w.store.files['rec/$id/seg_0002.opus'] = muxOggOpus(packets(9, 12));
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.bus.fetched, ['rec/$id/seg_0002', 'rec/$id/seg_0003']);
      expect(heard(r.w.store.exported.values.single), all([10, 12, 14]));
      expect(r.w.store.files, contains('rec/$id/seg_0001.opus'), reason: '「记录」的东西不归这里删');
    });

    sim('背夹上清掉了、手机里齐全的，照样给', (r) {
      r.disk.rec(id, '周会', [10, 12], at: at, audio: EAudioWhere.phone);
      for (final n in [1, 2]) {
        r.w.store.files['rec/$id/seg_000$n.opus'] = r.w.bus.files['rec/$id/seg_000$n']!;
      }
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.bus.fetched, isEmpty);
      expect(heard(r.w.store.exported.values.single), all([10, 12]));
    });

    sim('背夹上清掉了、手机里又不全的，不给半份', (r) {
      r.disk.rec(id, '周会', [10, 12], at: at, audio: EAudioWhere.phone);
      r.w.store.files['rec/$id/seg_0001.opus'] = r.w.bus.files['rec/$id/seg_0001']!;
      expect(r.bad(r.m.download(EFsKind.rec, id)).code, 'on_phone');
      expect(r.w.store.exported, isEmpty);
      expect(r.w.k.banner.value, isNull);
    });

    sim('同一个点两次只下一份；两个一起点，一个一个来', (r) {
      const other = 'r261126-1100-0002';
      r.disk
        ..rec(id, '周会', [10, 10], at: at)
        ..rec(other, '周会', [10], at: at.add(const Duration(hours: 1)))
        ..slow();
      final a = r.m.download(EFsKind.rec, id),
          b = r.m.download(EFsKind.rec, id),
          c = r.m.download(EFsKind.rec, other);
      r.run(const Duration(milliseconds: 500));
      expect(r.m.transfers.value.map((x) => x.id), [key, 'rec:$other']);
      expect(r.row('rec:$other')!.done, 0);
      expect(r.w.bus.fetched, everyElement(startsWith('rec/$id/')));
      expect(r.ok(a), r.ok(b));
      r.ok(c);
      expect(r.w.bus.fetched, hasLength(3));
      expect(r.w.bus.sent<RecGetReq>().map((q) => q.id), [id, other], reason: '点了两次的也只问一遍');
      expect(r.w.store.exported.keys, {
        '周会 2026-11-26 1000.ogg',
        '周会 2026-11-26 1100.ogg',
      }, reason: '同名的不互相盖掉');
    });

    sim('没有标题、没有时间的也有个名字', (r) {
      r.disk.rec(id, '', [5]);
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.store.exported.keys.single, '录音.ogg');
    });

    sim('标题里自己带着时间的不写两遍', (r) {
      r.disk.rec(id, '录音 11-26 10:00', [5], at: at);
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.store.exported.keys.single, '录音 11-26 10-00.ogg');
    });
  });

  group('断开、被杀', () {
    sim('传到一半断开，连上自动接着，取过的不重取', (r) {
      r.disk
        ..rec(id, '周会', [20, 20, 20], at: at)
        ..slow();
      final got = r.m.download(EFsKind.rec, id);
      r.run(const Duration(milliseconds: 600));
      r.w.bus.down();
      r.run(const Duration(seconds: 30));
      expect(r.row(key)!.err, '背夹断开了，连上后自动接着传。');
      r.connect();
      r.run(const Duration(milliseconds: 100));
      expect(r.row(key)!.err, isNull);
      r.ok(got);
      expect(r.w.bus.fetched, [
        'rec/$id/seg_0001',
        'rec/$id/seg_0002',
        'rec/$id/seg_0002',
        'rec/$id/seg_0003',
      ], reason: '只有断在路上的那一段要再要一次');
      expect(heard(r.w.store.exported.values.single), all([20, 20, 20]));
    });

    sim('随机断 50 次，最后和原来一模一样（FS-02）', (r) {
      r.disk
        ..rec(id, '周会', List.filled(60, 30), at: at)
        ..slow();
      final got = r.m.download(EFsKind.rec, id);
      for (var i = 0; i < 50; i++) {
        r.run(Duration(milliseconds: 130 + i * 37 % 400));
        r.w.bus.down();
        r.run(Duration(milliseconds: 50 + i * 53 % 900));
        r.connect();
      }
      r.ok(got, upTo: const Duration(minutes: 3));
      expect(heard(r.w.store.exported.values.single), all(List.filled(60, 30)));
    });

    sim('断开太久就停下，再点一次从断的地方接着', (r) {
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      final got = r.m.download(EFsKind.rec, id);
      r.run(const Duration(milliseconds: 600));
      r.w.bus.down();
      final e = r.bad(got, upTo: kBackWait + const Duration(minutes: 1));
      expect(e.fix, Fix.connect);
      expect(e.text, '和背夹断开了。让它靠近手机，再点一次下载，会从断的地方接着。');
      expect(r.row(key)!.err, e.text, reason: '列表里也看得到');
      expect(r.row(key)!.done, r.disk.segs[id]!.first.bytes);
      expect(r.bad(r.m.download(EFsKind.rec, id)).code, 'no_clip');

      r.connect();
      r.w.bus.fetched.clear();
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.bus.fetched, ['rec/$id/seg_0002']);
      expect(heard(r.w.store.exported.values.single), all([20, 20]));
    });

    sim('刚接上就断、怎么都传不动的，不会没完没了', (r) {
      r.disk.rec(id, '周会', [20], at: at);
      r.w.bus.onFetch = (src, id, file, onProgress, cancel) async => throw linkLost;
      expect(r.bad(r.m.download(EFsKind.rec, id)).fix, Fix.connect);
      expect(r.w.bus.fetched, hasLength(kBackMax));
    });

    test('App 被系统关了：看得到上次没下载完，再点一次接着来', () {
      fakeAsync((t) {
        final a = Rig(t);
        a.disk
          ..rec(id, '周会', [20, 20, 20], at: at)
          ..slow();
        a.m.download(EFsKind.rec, id).ignore();
        a.run(const Duration(milliseconds: 900));
        a.w.bus.down();

        final b = Rig(t, after: a, at: a.w.now());
        final row = b.row(key)!;
        expect(row.title, '周会');
        expect(row.err, '上次没下载完。再点一次下载，会从断的地方接着。');
        expect(row.done, a.disk.segs[id]!.take(2).fold(0, (x, s) => x + s.bytes));
        b.disk.rec(id, '周会', [20, 20, 20], at: at);
        b.ok(b.m.download(EFsKind.rec, id));
        expect(b.w.bus.fetched, ['rec/$id/seg_0003']);
        expect(heard(b.w.store.exported.values.single), all([20, 20, 20]));
        expect(b.m.transfers.value, isEmpty);

        final c = Rig(t, after: b, at: b.w.now());
        expect(c.m.transfers.value, isEmpty, reason: '下完的不再提');
      });
    });

    test('下到一半的放了一天、或者没人认领的，启动时清掉', () {
      fakeAsync((t) {
        final a = Rig(t);
        a.disk
          ..rec(id, '周会', [20, 20], at: at)
          ..slow();
        a.m.download(EFsKind.rec, id).ignore();
        a.run(const Duration(milliseconds: 600));
        a.w.bus.down();
        a.w.store.files['files/rec-r1-x/seg_0001.opus'] = Uint8List(10);
        final b = Rig(t, after: a, at: a.w.now());
        expect(b.names, contains('files/rec-$id/seg_0001.opus'));
        expect(b.names, isNot(contains('files/rec-r1-x/seg_0001.opus')));

        final c = Rig(t, after: a, at: a.w.now().add(const Duration(days: 1, minutes: 1)));
        expect(c.m.transfers.value, isEmpty);
        expect(c.names.where((n) => n.endsWith('.opus')), isEmpty);

        // 手机时间往回拨了一年：同样当过期，不会永远占着地方。
        final d = Rig(t, after: a, at: DateTime(2025, 11, 26));
        expect(d.names.where((n) => n.endsWith('.opus')), isEmpty);
      });
    });
  });

  group('取消', () {
    sim('马上停，取到的删掉，后面排着的接着下', (r) {
      const other = 'r261126-1100-0002';
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..rec(other, '评审', [20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id), b = r.m.download(EFsKind.rec, other);
      r.run(const Duration(milliseconds: 600));
      r.m.cancel(key);
      final e = r.bad(a);
      expect(e.code, ClipErr.cancelled);
      expect(e.text, '已经取消，没有下载完。');
      expect(r.row(key), isNull);
      expect(r.names.where((n) => n.startsWith('files/rec-$id')), isEmpty);
      r.ok(b);
      expect(r.w.store.exported.keys.single, startsWith('评审'));
    });

    sim('还在排队的也能取消，不影响正在下的', (r) {
      const other = 'r261126-1100-0002', third = 'r261126-1200-0003';
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..rec(other, '评审', [20], at: at)
        ..rec(third, '复盘', [20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id),
          b = r.m.download(EFsKind.rec, other),
          c = r.m.download(EFsKind.rec, third);
      r.run(const Duration(milliseconds: 100));
      r.m.cancel('rec:$other');
      expect(r.bad(b, upTo: const Duration(milliseconds: 50)).code, ClipErr.cancelled);
      r.run(const Duration(milliseconds: 200));
      expect(r.w.bus.fetched, ['rec/$id/seg_0001'], reason: '第三个还得等第一个');
      r
        ..ok(a)
        ..ok(c);
      expect(r.w.bus.fetched, ['rec/$id/seg_0001', 'rec/$id/seg_0002', 'rec/$third/seg_0001']);
    });

    sim('断开等着的时候取消，不用等它回来', (r) {
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id);
      r.run(const Duration(milliseconds: 200));
      r.w.bus.down();
      r.run(const Duration(seconds: 5));
      r.m.cancel(key);
      expect(r.bad(a, upTo: const Duration(milliseconds: 200)).code, ClipErr.cancelled);
      expect(r.m.transfers.value, isEmpty);
    });

    sim('没下成留在列表里的，取消就是不要了；马上再点，从头来也不会缺', (r) {
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id);
      r.run(const Duration(milliseconds: 600));
      r.w.bus.down();
      r.bad(a, upTo: kBackWait + const Duration(minutes: 1));
      r.connect();
      r.m.cancel(key);
      final b = r.m.download(EFsKind.rec, id);
      r.ok(b);
      expect(heard(r.w.store.exported.values.single), all([20, 20]));
      expect(r.m.transfers.value, isEmpty);
    });
  });

  test('手机删文件慢：取消后马上再点，刚取到的不会被上一次的删除带走', () {
    fakeAsync((t) {
      final r = Rig(t);
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      final k = Kernel(host: r.w.host, hub: r.w.hub, store: _SlowStore(r.w.store))..clip = r.w.bus;
      final p = Puller(k, (e, _) async => e, (title, _) => fail(title));
      r.ok(p.start());
      final a = p.get(EFsKind.rec, id, null);
      r.run(const Duration(milliseconds: 600));
      r.w.bus.down();
      r.bad(a, upTo: kBackWait + const Duration(minutes: 1));
      r.connect();
      p.cancel(key);
      r.ok(p.get(EFsKind.rec, id, null));
      expect(heard(r.w.store.exported.values.single), all([20, 20]));
    });
  });

  group('背夹上读不出来', () {
    sim('传过来对不上的当场重取，三次都不对就停', (r) {
      const other = 'r261126-1100-0002';
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..rec(other, '评审', [20, 20], at: at);
      var bad = 2;
      r.w.bus.onFetch = (src, i, file, onProgress, cancel) async {
        final b = r.w.bus.files['rec/$i/$file']!;
        return file == 'seg_0001' && bad-- > 0 ? (Uint8List.fromList(b)..[60] ^= 1) : b;
      };
      r.ok(r.m.download(EFsKind.rec, id));
      expect(heard(r.w.store.exported.values.single), all([20, 20]));

      r.w.store.exported.clear();
      bad = 99;
      final e = r.bad(r.m.download(EFsKind.rec, other));
      expect(e.code, ClipErr.badHash);
      expect(e.text, '传过来的声音对不上。再点一次下载。');
      expect(r.w.store.exported, isEmpty, reason: '对不上的不能给用户');
    });

    sim('坏了一段：其余照给，坏的地方是静音，并且说出来', (r) {
      r.disk.rec(id, '周会', [10, 10, 10], at: at);
      r.w.bus.onFetch = (src, i, file, onProgress, cancel) async =>
          file == 'seg_0002' ? throw refused(ClipErr.io) : r.w.bus.files['rec/$i/$file']!;
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.bus.fetched.where((f) => f.endsWith('0002')), hasLength(kPullTries));
      final p = heard(r.w.store.exported.values.single);
      expect(p, hasLength(30));
      expect(p.skip(10).take(10), everyElement(hasLength(1)), reason: '静音，不是把后面的接上来');
      expect(p.skip(20), packets(3, 10));
      final b = r.w.k.banner.value!;
      expect(b.title, '有 1 段声音没拿到');
      expect(b.text, contains('先别删背夹上的'));
      r.said.add(b.text);
      r.run(const Duration(seconds: 9));
      expect(r.w.k.banner.value, isNull, reason: '横幅自己收');
    });

    sim('有一段背夹上没了：不重取，其余照给', (r) {
      r.disk.rec(id, '周会', [10, 10, 10], at: at);
      r.w.bus.files.remove('rec/$id/seg_0002');
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.bus.fetched, hasLength(3));
      expect(heard(r.w.store.exported.values.single), hasLength(30));
      expect(r.w.k.banner.value!.title, '有 1 段声音没拿到');
    });

    sim('段表里就缺着的也要说：背夹只列还在的几段，不提少了谁', (r) {
      r.disk.rec(id, '周会', [10, 10, 10], at: at);
      r.disk.segs[id]!.removeAt(1);
      r.ok(r.m.download(EFsKind.rec, id));
      expect(heard(r.w.store.exported.values.single), hasLength(30));
      expect(r.w.k.banner.value!.title, '有 1 段声音没拿到');
    });

    sim('一上来就连着坏，不让人干等几百段', (r) {
      r.disk.rec(id, '周会', List.filled(200, 3), at: at);
      r.w.bus.onFetch = (src, id, file, onProgress, cancel) async => throw refused(ClipErr.io);
      final e = r.bad(r.m.download(EFsKind.rec, id));
      expect(e.text, '背夹上的声音读不出来。先点「修复」，再下载一次。');
      expect(r.w.bus.fetched, hasLength(kBadRow * kPullTries));
    });

    sim('下到一半录音盘坏了、借给了电脑：说清楚是哪一种，取过的留着', (r) {
      r.disk.rec(id, '周会', [10, 10, 10], at: at);
      r.w.bus.onFetch = (src, i, file, onProgress, cancel) async =>
          file == 'seg_0001' ? r.w.bus.files['rec/$i/$file']! : throw refused(ClipErr.busy);
      r.disk.info = r.disk.info.copyWith(st: EFsState.usb);
      final e = r.bad(r.m.download(EFsKind.rec, id));
      expect(e.text, '录音盘正借给电脑用。先在电脑上弹出，再点「断开」，或者直接拔掉线。');
      expect(r.names, contains('files/rec-$id/seg_0001.opus'));

      r.disk.info = r.disk.info.copyWith(st: EFsState.fault, err: '录音盘没有应答');
      r.w.bus.onFetch = (src, i, file, onProgress, cancel) async => throw refused(ClipErr.noMedia);
      expect(r.bad(r.m.download(EFsKind.rec, id)).text, '录音盘没有应答。先点「修复」，不会删录音；修不好，再到「硬件自检」里测一下录音盘。');
    });

    sim('背夹那边停下了：说清楚，取过的留着', (r) {
      r.disk.rec(id, '周会', [10, 10], at: at);
      r.w.bus.onFetch = (src, i, file, onProgress, cancel) async => file == 'seg_0001'
          ? r.w.bus.files['rec/$i/$file']!
          : throw const BrainError('已取消。', code: ClipErr.cancelled);
      expect(r.bad(r.m.download(EFsKind.rec, id)).text, '背夹中途停下了。再点一次下载，会从断的地方接着。');
      expect(r.names, contains('files/rec-$id/seg_0001.opus'));
    });

    sim('声音在手机里、没留下声音、还在录、已经没有了', (r) {
      r.disk
        ..rec(id, '周会', [10], at: at, audio: EAudioWhere.phone)
        ..rec('r261126-1100-0002', '空的', [], at: at, audio: EAudioWhere.none)
        ..rec('r261126-1200-0003', '在录', [10], at: at, state: ERecState.recording);
      expect(r.bad(r.m.download(EFsKind.rec, id)).text, '声音已经在手机里，背夹上的清掉了。到「记录」里打开这一条，点导出。');
      expect(r.bad(r.m.download(EFsKind.rec, 'r261126-1100-0002')).text, '这一场没有留下声音。');
      expect(r.bad(r.m.download(EFsKind.rec, 'r261126-1200-0003')).text, '这一场还在录。停下录音，再点一次下载。');
      expect(r.bad(r.m.download(EFsKind.rec, 'r261126-1300-0004')).text, '背夹上已经没有这个了。下拉刷新看看。');
      expect(r.bad(r.m.download(EFsKind.rec, '../boot')).code, ClipErr.notFound);
      expect(r.w.bus.fetched, isEmpty);
      expect(r.w.bus.sent<RecGetReq>().map((q) => q.id), isNot(contains('../boot')), reason: '不像样的编号不发给背夹');
    });

    sim('段表里乱写的不照着取', (r) {
      r.disk.rec(id, '周会', [10, 10], at: at);
      final s = r.disk.segs[id]!;
      r.disk.segs[id] = [
        s[0],
        s[0],
        s[1].copyWith(n: 600),
        s[1].copyWith(bytes: 1 << 30),
        s[1].copyWith(t0Ms: -5),
        s[1].copyWith(t0Ms: 1 << 40),
        s[1],
      ];
      r.ok(r.m.download(EFsKind.rec, id));
      expect(heard(r.w.store.exported.values.single), all([10, 10]));
    });
  });

  group('手机存不下', () {
    sim('说清楚，清出空间以后接着来', (r) {
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id);
      r.run(const Duration(milliseconds: 600));
      r.w.store.broken = true;
      final e = r.bad(a);
      expect(e.text, '手机存不下了。清出一些空间，再点一次下载，会从断的地方接着。');
      r.w.store.broken = false;
      r.w.bus.fetched.clear();
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.w.bus.fetched, ['rec/$id/seg_0002']);
    });

    sim('最后一步存不下也一样', (r) {
      r.disk.text(EFsKind.memo, 'm261126-1000-0001', '买牛奶', utf8.encode('买牛奶'));
      r.w.store.broken = true;
      expect(r.bad(r.m.download(EFsKind.memo, 'm261126-1000-0001')).code, 'phone_store');
    });
  });

  group('回收站', () {
    sim('录音能直接下；文字的要先放回去', (r) {
      r.disk
        ..rec(id, '周会', [10, 10], at: at)
        ..text(EFsKind.memo, 'm261126-1000-0001', '买牛奶', utf8.encode('买牛奶'));
      r
        ..ok(r.m.remove(EFsKind.rec, [id]))
        ..ok(r.m.remove(EFsKind.memo, ['m261126-1000-0001']));
      for (final n in [1, 2]) {
        r.w.bus.files['trash/$id/seg_000$n'] = r.w.bus.files['rec/$id/seg_000$n']!;
      }
      expect(r.bad(r.m.download(EFsKind.trash, id)).text, '列表是旧的。下拉刷新，再点一次下载。', reason: '没翻到过它就不知道有几段');
      r.ok(r.m.list(EFsKind.trash));
      r.ok(r.m.download(EFsKind.trash, id));
      expect(r.w.bus.fetched, ['trash/$id/seg_0001', 'trash/$id/seg_0002']);
      expect(r.w.store.exported.keys.single, '周会 2026-11-26 1000.ogg');
      expect(heard(r.w.store.exported.values.single), all([10, 10]));
      expect(r.bad(r.m.download(EFsKind.trash, 'm261126-1000-0001')).text, '它还在「最近删除」里。先放回去，再下载。');
    });
  });

  group('文字、导出、日志', () {
    String text(Rig r) => utf8.decode(r.w.store.exported.values.last);

    sim('闪记是自己说的，对话和通话是大模型写的，要标出来', (r) {
      r.disk
        ..text(EFsKind.memo, 'm261126-1000-0001', '明天带样机去…', utf8.encode('明天带样机去深圳'), at: at)
        ..text(EFsKind.memo, 'c261126-1000-0002', '明天有什么会', utf8.encode('九点产品评审'), at: at)
        ..text(EFsKind.call, 'p261126-1000-0003', '张总', utf8.encode('问交期，想周五前定'), at: at);
      r
        ..ok(r.m.list(EFsKind.memo))
        ..ok(r.m.list(EFsKind.call));
      r.ok(r.m.download(EFsKind.memo, 'm261126-1000-0001'));
      expect(r.w.store.exported.keys.last, '明天带样机去… 2026-11-26 1000.txt');
      expect(text(r), '2026年11月26日 周四 10:00\n\n明天带样机去深圳\n\n（AI 生成 · PISEN Next · m261126-1000-0001）\n');
      r.ok(r.m.download(EFsKind.memo, 'c261126-1000-0002'));
      expect(
        text(r),
        '明天有什么会\n2026年11月26日 周四 10:00\n\n九点产品评审\n\n$kAiMark\n\n（AI 生成 · PISEN Next · c261126-1000-0002）\n',
      );
      r.ok(r.m.download(EFsKind.call, 'p261126-1000-0003'));
      expect(text(r), contains('张总\n2026年11月26日 周四 10:00\n\n问交期，想周五前定\n\n$kAiMark\n'));
    });

    sim('导出和日志原样给', (r) {
      r.disk
        ..text(EFsKind.export, 'shot-1126.bmp', 'shot-1126.bmp', [1, 2, 3])
        ..text(EFsKind.log, 'log_0007.txt', 'log_0007.txt', utf8.encode('I (12) fs: up\n'));
      expect(r.ok(r.m.download(EFsKind.export, 'shot-1126.bmp')), 'mem:/shot-1126.bmp');
      expect(r.w.store.exported['shot-1126.bmp'], [1, 2, 3]);
      r.ok(r.m.download(EFsKind.log, 'log_0007.txt'));
      expect(r.w.bus.fetched, ['export/shot-1126.bmp/', 'log/log_0007.txt/']);
    });

    sim('空的、编码坏了的', (r) {
      r.disk
        ..text(EFsKind.memo, 'm261126-1000-0001', '', [])
        ..text(EFsKind.memo, 'm261126-1000-0002', '半个字', [...utf8.encode('买牛奶'), 0xE4, 0xBD]);
      expect(r.bad(r.m.download(EFsKind.memo, 'm261126-1000-0001')).text, '这一条是空的，没有可以下载的。');
      r.ok(r.m.download(EFsKind.memo, 'm261126-1000-0002'));
      expect(text(r), startsWith('买牛奶\n\n（'));
    });
  });

  group('解绑、清空', () {
    sim('正在下的停掉，不留下任何文件，之后还能接着用', (r) {
      r.disk
        ..rec(id, '周会', [20, 20, 20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id)..ignore();
      r.run(const Duration(milliseconds: 600));
      r.ok(r.m.wipe());
      expect(r.bad(a).code, ClipErr.cancelled);
      expect(r.m.transfers.value, isEmpty);
      r.run(const Duration(seconds: 30));
      expect(r.names.where((n) => n.startsWith('files/')), isEmpty);
      expect(r.w.store.exported, isEmpty);
      expect(r.w.bus.busyBy, isEmpty);

      r.ok(r.m.download(EFsKind.rec, id));
      expect(heard(r.w.store.exported.values.single), all([20, 20, 20]));
    });

    sim('没下完的也清掉', (r) {
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id);
      r.run(const Duration(milliseconds: 600));
      r.w.bus.down();
      r.bad(a, upTo: kBackWait + const Duration(minutes: 1));
      r.ok(r.m.unbound());
      expect(r.m.transfers.value, isEmpty);
      expect(r.names, isEmpty);
    });

    sim('App 正常退出：停下来，取到的留着', (r) {
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id)..ignore();
      r.run(const Duration(milliseconds: 600));
      r.ok(r.m.stop());
      r.bad(a);
      expect(r.names, contains('files/rec-$id/seg_0001.opus'));
      expect(r.names, contains('files/left.json'));
    });
  });

  sim('埋点不重复打，也不带标题', (r) {
    r.disk.rec(id, '机密项目', [10], at: at);
    r.ok(r.m.download(EFsKind.rec, id));
    expect(r.w.trace.steps, isEmpty, reason: '传文件的埋点在 link 里打过了');
  });

  test('文件名', () {
    final s = toSec(DateTime(2026, 1, 2, 3, 4));
    expect(fileNameOf('周会', s, 'ogg', '录音'), '周会 2026-01-02 0304.ogg');
    expect(
      fileNameOf('a/b\\c:d*e?f"g<h>i|j\nk', s, 'txt', '闪记'),
      'a-b-c-d-e-f-g-h-i-j-k 2026-01-02 0304.txt',
    );
    expect(fileNameOf('  ', 0, 'txt', '闪记'), '闪记.txt');
    expect(fileNameOf('会' * 100, 0, 'txt', '闪记').length, 44);
  });
}

/// 删东西要花点时间的存储，真手机上就是这样。
class _SlowStore implements Store {
  _SlowStore(this._s);
  final Store _s;
  @override
  Future<void> remove(String name) =>
      Future<void>.delayed(const Duration(milliseconds: 100)).then((_) => _s.remove(name));
  @override
  Future<Map<String, dynamic>?> json(String name) => _s.json(name);
  @override
  Future<void> putJson(String name, Map<String, dynamic> v) => _s.putJson(name, v);
  @override
  Future<Uint8List?> bytes(String name) => _s.bytes(name);
  @override
  Future<void> putBytes(String name, Uint8List b) => _s.putBytes(name, b);
  @override
  Future<List<StoreItem>> list(String dir) => _s.list(dir);
  @override
  Future<String> export(String fileName, Uint8List b) => _s.export(fileName, b);
  @override
  Future<void> wipe() => _s.wipe();
}

import 'dart:async';
import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/files/files.dart';
import 'package:pn_brain/src/files/words.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

const id = 'r261126-1000-7f3a';
final at = DateTime(2026, 11, 26, 10);

String rid(int n) => 'r261126-1000-${n.toRadixString(16).padLeft(4, '0')}';

void main() {
  group('用量', () {
    sim('连上就有；背夹推新的就跟着变', (r) {
      expect(r.m.info.value!.freeMin, 1620);
      var told = 0;
      r.m.info.changes.listen((_) => told++);
      r.info(r.disk.info);
      expect(told, 0, reason: '没变就不叫醒界面');
      r.info(r.disk.info.copyWith(free: 200000));
      expect(told, 1);
      expect(r.m.info.value!.free, 200000);

      r.disk.info = r.disk.info.copyWith(free: 100000);
      r.ok(r.m.refresh());
      expect(r.m.info.value!.free, 100000);
    });

    test('没连上时是上次的，App 重开也一样', () {
      fakeAsync((t) {
        final a = Rig(t);
        a.info(a.disk.info.copyWith(free: 123456));
        a.w.bus.down();
        expect(a.m.info.value!.free, 123456);
        expect(a.bad(a.m.refresh()).code, 'no_clip');

        final b = Rig(t, after: a, up: false);
        expect(b.m.info.value!.toJson(), a.m.info.value!.toJson());
      });
    });

    test('存的那份坏了当没有，连上再补', () {
      fakeAsync((t) {
        for (final bad in ['{"st":5,"total":"many","free":null}', '[]', '{{{']) {
          final w = Rig(t, up: false).w;
          w.store.files[kInfoFile] = utf8.encode(bad);
          final m = FilesModule(w.k);
          var done = false;
          m.start().then((_) => done = true);
          t.flushMicrotasks();
          expect(done, isTrue, reason: bad);
        }
      });
    });

    test('手机上没存过的，用连接那边记着的，一样先检查', () {
      fakeAsync((t) {
        final w = FakeWorld();
        final st = fakeState();
        w.bus.state = st.copyWith(fs: st.fs.copyWith(total: 1000, free: 9000));
        final m = FilesModule(w.k)..start().ignore();
        t.flushMicrotasks();
        expect((m.info.value!.total, m.info.value!.free), (1000, 1000));
      });
    });

    sim('离谱的数字收回到说得通的范围', (r) {
      r.info(
        r.disk.info.copyWith(total: 1 << 40, free: 1 << 50, freeMin: -3, unsynced: 1 << 30, err: '坏了。' * 30),
      );
      final f = r.m.info.value!;
      expect(f.total, 1 << 30);
      expect(f.free, f.total);
      expect(f.freeMin, 0);
      expect(f.unsynced, Lim.recMax);
      expect(utf8.encode(f.err!).length, lessThanOrEqualTo(48));
      expect(f.err, isNot(endsWith('。')));
    });
  });

  group('「今天」页的提醒（FS-05、FS-09、FS-10）', () {
    TodayCard? card(Rig r) => r.w.today.cards[kDiskCard];

    sim('平时没有；剩得不多了提醒，宽裕了收掉，中间不来回跳', (r) {
      expect(card(r), isNull);
      r.info(r.disk.info.copyWith(free: kLowKb, freeMin: 230));
      final c = card(r)!;
      expect(c.kind, TodayKind.notice);
      expect(c.title, '背夹快放不下录音了');
      expect(c.lines.single, '还能录约 3 小时。有 2 场还没传到手机，传完就能清出地方。');
      expect(c.level, Level.warn);
      expect(c.route, kStorageRoute);
      r.info(r.disk.info.copyWith(free: kLowOffKb));
      expect(card(r), isNotNull, reason: '刚过线不收');
      r.info(r.disk.info.copyWith(free: kLowOffKb + 1));
      expect(card(r), isNull);
      r.info(r.disk.info.copyWith(free: kLowOffKb));
      expect(card(r), isNull, reason: '也不马上又冒出来');
    });

    sim('都传完了的说法不一样；录不了几分钟的直说', (r) {
      r.info(r.disk.info.copyWith(free: 9000, freeMin: 4, unsynced: 0));
      expect(card(r)!.lines.single, '录不了几分钟了。已经在手机里的声音可以从背夹上清掉，文字都留着。');
    });

    sim('分钟数一点点少下去，卡上的字不跟着变：不然划掉了又冒出来', (r) {
      r.info(r.disk.info.copyWith(free: 40000, freeMin: 178));
      final c = card(r)!;
      r.run(const Duration(minutes: 5));
      r.info(r.disk.info.copyWith(free: 39000, freeMin: 173));
      expect(card(r)!.lines, c.lines);
      expect(card(r)!.at, c.at);
    });

    sim('录音盘坏了、没装上的要说下一步；好了就收', (r) {
      r.info(r.disk.info.copyWith(st: EFsState.fault, err: '录音盘没有应答'));
      expect(card(r)!.level, Level.bad);
      expect(card(r)!.title, '背夹的录音盘用不了');
      expect(card(r)!.lines.single, '录音盘没有应答。先点「修复」，不会删录音；修不好，再到「硬件自检」里测一下录音盘。');
      r.info(
        const FsInfo(
          st: EFsState.none,
          total: 0,
          free: 0,
          rec: 0,
          text: 0,
          trash: 0,
          export: 0,
          log: 0,
          freeMin: 0,
          unsynced: 0,
          cleanable: 0,
        ),
      );
      expect(card(r)!.title, '背夹没找到录音盘');
      expect(card(r)!.lines.single, contains('联系客服'));
      r.info(r.disk.info.copyWith(st: EFsState.off, total: 480000, free: 400000));
      expect(card(r), isNull);
    });

    sim('借给电脑、正在检查是用户自己点的，不用提醒', (r) {
      r.info(r.disk.info.copyWith(st: EFsState.usb, free: 0));
      expect(card(r), isNull);
      r.info(r.disk.info.copyWith(st: EFsState.busy, free: 0));
      expect(card(r), isNull);
    });

    sim('第二天还没好，重新挂一张当天的', (r) {
      r.info(r.disk.info.copyWith(free: 1000, freeMin: 1));
      final first = card(r)!.at;
      r.run(const Duration(days: 1));
      r.info(r.disk.info);
      expect(card(r)!.at.difference(first), const Duration(days: 1));
    });

    test('上次开 App 时挂的，这次连上发现好了也要收', () {
      fakeAsync((t) {
        final a = Rig(t);
        a.w.today.put(TodayCard(id: kDiskCard, kind: TodayKind.notice, kicker: '存储', title: '旧的', at: at));
        a.info(a.disk.info);
        expect(a.w.today.cards, isNot(contains(kDiskCard)));
      });
    });
  });

  group('列表', () {
    sim('一页一页翻到底', (r) {
      for (var i = 0; i < 35; i++) {
        r.disk.rec(rid(i), '第 $i 场', [1], at: at);
      }
      List<String> walk() {
        final got = <String>[];
        String? next;
        do {
          final p = r.ok(r.m.list(EFsKind.rec, cursor: next));
          got.addAll(p.items.map((i) => i.title));
          next = p.next;
        } while (next != null);
        return got;
      }

      expect(walk(), [for (var i = 0; i < 35; i++) '第 $i 场']);
      expect(r.w.bus.sent<FsListReq>().map((q) => (q.kind, q.cursor, q.limit)), [
        (EFsKind.rec, null, 16),
        (EFsKind.rec, rid(15), 16),
        (EFsKind.rec, rid(31), 16),
      ]);
      expect(walk(), hasLength(35), reason: '下拉刷新，从头再翻一遍也一样');
    });

    sim('六类都能列，各是各的', (r) {
      r.disk
        ..rec(id, '周会', [1], at: at)
        ..text(EFsKind.memo, 'm261126-1000-0001', '买牛奶', [1], at: at)
        ..text(EFsKind.call, 'p261126-1000-0002', '张总', [1], at: at)
        ..text(EFsKind.export, 'shot.bmp', 'shot.bmp', [1])
        ..text(EFsKind.log, 'log_0001.txt', 'log_0001.txt', [1])
        ..text(EFsKind.trash, 'c261126-1000-0003', '', [1]);
      expect(
        [for (final k in EFsKind.values) r.ok(r.m.list(k)).items.single.title],
        ['周会', '买牛奶', '张总', 'shot.bmp', 'log_0001.txt', '对话'],
      );
    });

    sim('翻到一半，上一页最后那条刚被删掉：接着翻，不漏也不从头重来', (r) {
      for (var i = 0; i < 40; i++) {
        r.disk.rec(rid(i), '第 $i 场', [1], at: at);
      }
      final p = r.ok(r.m.list(EFsKind.rec));
      r.disk.items[EFsKind.rec]!.removeWhere((i) => i.id == rid(15) || i.id == rid(14));
      final q = r.ok(r.m.list(EFsKind.rec, cursor: p.next));
      expect(q.items.first.title, '第 16 场');
      expect(q.next, rid(31));
    });

    sim('前面的全删了：从剩下的第一条开始', (r) {
      for (var i = 0; i < 20; i++) {
        r.disk.rec(rid(i), '第 $i 场', [1], at: at);
      }
      final p = r.ok(r.m.list(EFsKind.rec));
      r.disk.items[EFsKind.rec]!.removeRange(0, 16);
      expect(r.ok(r.m.list(EFsKind.rec, cursor: p.next)).items.map((i) => i.title), [
        for (var i = 16; i < 20; i++) '第 $i 场',
      ]);
    });

    sim('背夹给的看不懂的不显示，离谱的改成说得通的', (r) {
      FsItem i(String id, {String title = '周会', EFsKind kind = EFsKind.rec, int at = 0, int bytes = 1}) =>
          FsItem(kind: kind, id: id, title: title, bytes: bytes, at: at);
      r.w.bus.on_<FsListReq>(
        (q) => FsListRsp(
          items: [
            i('../../etc/passwd'),
            i('x1', title: '编号不对'),
            i(id, kind: EFsKind.memo, title: '种类不对'),
            i(rid(1), title: '长' * 500),
            i(rid(2), title: '', at: toSec(DateTime(2090)), bytes: -5),
            for (var n = 3; n < 40; n++) i(rid(n)),
          ],
          next: '../x',
        ),
      );
      final p = r.ok(r.m.list(EFsKind.rec));
      expect(p.items, hasLength(13), reason: '多给的不要');
      expect(utf8.encode(p.items[0].title).length, lessThanOrEqualTo(Lim.titleMax));
      expect(p.items[1].title, '录音');
      expect(p.items[1].at, 0);
      expect(p.items[1].bytes, 0);
      expect(p.next, isNull);
    });

    sim('翻页翻回来了就停，不会没完没了', (r) {
      r.w.bus.on_<FsListReq>(
        (q) => FsListRsp(
          items: [FsItem(kind: EFsKind.rec, id: rid(1), title: '周会', bytes: 1, at: 0)],
          next: rid(1),
        ),
      );
      final p = r.ok(r.m.list(EFsKind.rec));
      expect(p.next, rid(1));
      expect(r.ok(r.m.list(EFsKind.rec, cursor: p.next)).next, isNull);
    });

    sim('盘不在、坏了、借给电脑、正在检查：四种说法，各有下一步', (r) {
      String why(FsInfo i, String code) {
        r.disk.info = i;
        r.w.bus.on_<FsListReq>((q) => throw refused(code));
        return r.bad(r.m.list(EFsKind.log)).text;
      }

      final f = r.disk.info;
      expect(
        why(f.copyWith(st: EFsState.none), ClipErr.noMedia),
        '背夹没找到录音盘，录不了音，别的功能照常用。到「硬件自检」里测一下录音盘，测不过就联系客服。',
      );
      expect(
        why(f.copyWith(st: EFsState.fault, err: '录音盘上的内容认不出来'), ClipErr.noMedia),
        startsWith('录音盘上的内容认不出来。先点「修复」，不会删录音'),
      );
      expect(why(f.copyWith(st: EFsState.usb), ClipErr.busy), '录音盘正借给电脑用。先在电脑上弹出，再点「断开」，或者直接拔掉线。');
      expect(why(f.copyWith(st: EFsState.busy), ClipErr.busy), '背夹正在检查或者清空录音盘，做完再来。');
      expect(why(f, ClipErr.busy), '背夹正在传文件，或者在忙别的。等一会儿再刷新一次。');
      expect(r.m.info.value!.st, EFsState.off, reason: '问来的新情况，界面也跟着更新');
    });
  });

  group('删除、放回去', () {
    sim('默认进「最近删除」，能放回去；在那里再删才真的没了', (r) {
      r.disk.rec(id, '周会', [10], at: at);
      expect(r.ok(r.m.remove(EFsKind.rec, [id])), 0);
      expect(r.w.bus.sent<FsRemoveReq>().single.toJson(), {
        'op': 'fs_remove',
        'kind': 'rec',
        'ids': [id],
      }, reason: '没说彻底删，就别带 hard');
      expect(r.ok(r.m.list(EFsKind.trash)).items.single.id, id);
      expect(r.ok(r.m.restore([id])), 1);
      expect(r.ok(r.m.list(EFsKind.rec)).items.single.id, id);
      r.ok(r.m.remove(EFsKind.rec, [id], hard: true));
      expect(r.w.bus.sent<FsRemoveReq>().last.hard, isTrue);
      expect(r.ok(r.m.list(EFsKind.trash)).items, isEmpty);
    });

    sim('一次最多 20 条，多了分几次；重复的、不像样的不发', (r) {
      for (var i = 0; i < 45; i++) {
        r.disk.rec(rid(i), '', [1]);
      }
      final ids = [for (var i = 0; i < 45; i++) rid(i)];
      r.ok(r.m.remove(EFsKind.rec, [...ids, ids.first, '../x', '']));
      expect(r.w.bus.sent<FsRemoveReq>().map((q) => q.ids.length), [20, 20, 5]);
      expect(r.w.bus.sent<FsRemoveReq>().expand((q) => q.ids), ids);
      r.ok(r.m.restore(ids));
      expect(r.w.bus.sent<FsRestoreReq>().map((q) => q.ids.length), [20, 20, 5]);
    });

    sim('删到一半出错：说清楚删了几条，不再往下发', (r) {
      var n = 0;
      r.w.bus.on_<FsRemoveReq>(
        (q) => ++n == 2 ? throw refused(ClipErr.recording) : FsRemoveRsp(n: 20, freedKb: 0),
      );
      final e = r.bad(r.m.remove(EFsKind.rec, [for (var i = 0; i < 60; i++) rid(i)]));
      expect(e.text, '删了 20 条，其余的没办成。背夹正在录音。停下录音，再删一次。');
      expect(n, 2);
    });

    sim('没回话的说不准，不自己再删一次', (r) {
      var n = 0;
      r.w.bus.on_<FsRemoveReq>((q) {
        n++;
        throw noReply;
      });
      final e = r.bad(r.m.remove(EFsKind.rec, [for (var i = 0; i < 60; i++) rid(i)], hard: true));
      expect(e.maybeDone, isTrue);
      expect(e.fix, Fix.none, reason: '不能给「再试一次」的按钮');
      expect(e.text, '背夹没回话，说不准删了没有。下拉刷新看看，还是老样子就再来一次。');
      expect(n, 1);
      r.run(const Duration(minutes: 5));
      expect(n, 1);
    });

    sim('早就不在了', (r) {
      expect(r.bad(r.m.remove(EFsKind.rec, [id])).text, '这些已经不在背夹上了。下拉刷新看看。');
      expect(r.bad(r.m.restore([id])).text, '「最近删除」里已经没有这些了。下拉刷新看看。');
      expect(r.bad(r.m.remove(EFsKind.rec, [])).code, ClipErr.notFound);
      expect(r.w.bus.sent<FsRemoveReq>(), hasLength(1), reason: '空的不发');
    });

    sim('正在下载的那条要删：先停下载', (r) {
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id)..ignore();
      r.run(const Duration(milliseconds: 300));
      r.ok(r.m.remove(EFsKind.rec, [id]));
      expect(r.bad(a).code, ClipErr.cancelled);
      expect(r.m.transfers.value, isEmpty);
    });

    sim('刚下载过的那条删了，手机里为它留的零碎也不留', (r) {
      r.disk.rec(id, '周会', [20, 20], at: at);
      r.ok(r.m.download(EFsKind.rec, id));
      expect(r.names.where((n) => n.contains(id)), isNotEmpty);
      r.ok(r.m.remove(EFsKind.rec, [id]));
      expect(r.names.where((n) => n.contains(id)), isEmpty);
    });

    sim('没连上：不删，正在等着接着传的也不受影响', (r) {
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      final a = r.m.download(EFsKind.rec, id);
      r.run(const Duration(milliseconds: 300));
      r.w.bus.down();
      r.run(const Duration(seconds: 1));
      expect(r.bad(r.m.remove(EFsKind.rec, [id])).code, 'no_clip');
      r.connect();
      r.ok(a);
    });
  });

  group('清理', () {
    sim('先算给你看，再清', (r) {
      expect(r.ok(r.m.cleanPreview()), (n: 10, kb: 20480));
      expect(r.w.bus.sent<FsCleanReq>().single.dry, isTrue);
      expect(r.ok(r.m.clean()), (n: 10, kb: 20480));
      expect(r.w.bus.sent<FsCleanReq>().last.dry, isFalse);
    });

    sim('正在录音、正在下载、没回话', (r) {
      r.w.bus.on_<FsCleanReq>((q) => throw refused(ClipErr.recording));
      expect(r.bad(r.m.clean()).text, '背夹正在录音。停下录音，再点一次清理。');
      r.disk
        ..rec(id, '周会', [20, 20], at: at)
        ..slow();
      r.w.bus.on_<FsCleanReq>((q) => throw refused(ClipErr.busy));
      final a = r.m.download(EFsKind.rec, id);
      r.run(const Duration(milliseconds: 100));
      expect(r.bad(r.m.clean()).text, '手机正在从背夹下载文件。等下完，或者先取消下载，再点一次清理。');
      r.ok(a);
      r.w.bus.on_<FsCleanReq>((q) => throw noReply);
      final e = r.bad(r.m.clean());
      expect(e.maybeDone, isTrue);
      expect(e.text, '背夹没回话，说不准清完了没有。下拉刷新看看剩多少，没变就再清一次。');
      expect(r.bad(r.m.cleanPreview()).text, '背夹没回应，靠近一点再试。', reason: '只是算一算，没什么说不准的');
    });
  });

  group('检查、修复', () {
    sim('查出来的话接着说怎么办', (r) {
      r.w.bus.opResults[7] = '没发现问题';
      expect(r.ok(r.m.check()), '没发现问题。');
      expect(r.w.bus.sent<FsCheckReq>().single.repair, isNull);
      r.w.bus.opResults[7] = '有 2 场录音要修复';
      expect(r.ok(r.m.check()), '有 2 场录音要修复。点「修复」就能修，不会删录音。');
      expect(r.w.k.banner.value, isNull, reason: '只看不改，不用在背夹上按');
      r.w.bus.opResults[7] = '修好了 2 场录音';
      expect(r.ok(r.m.check(repair: true)), '修好了 2 场录音。');
      expect(r.w.bus.sent<FsCheckReq>().last.repair, isTrue);
      r.w.bus.opResults[7] = '修好了 1 场，还有 1 场修不了';
      expect(r.ok(r.m.check(repair: true)), '修好了 1 场，还有 1 场修不了。修不了的，点「下载」还能拿到没坏的部分。');
      r.w.bus.opResults[7] = '';
      expect(r.ok(r.m.check()), '检查做完了。');
    });

    sim('修复要在背夹上按：横幅提醒，按了就收', (r) {
      final c = Completer<String>();
      r.w.bus.opResults[7] = c.future;
      final f = r.m.check(repair: true);
      r.run(const Duration(seconds: 1));
      final b = r.w.k.banner.value!;
      expect((b.title, b.text, b.level), ('去背夹上确认', '背夹屏上在问要不要修复录音盘。看清楚，再按「修复」。', Level.busy));
      c.complete('修好了 1 场录音');
      expect(r.ok(f), '修好了 1 场录音。');
      expect(r.w.k.banner.value, isNull);
    });

    sim('读写出错：下一步分得出是内容乱了，还是盘坏了', (r) {
      r.w.bus.opResults[7] = const BrainError('没检查完，录音盘读写出错。', fix: Fix.retry, code: ClipErr.io);
      expect(r.bad(r.m.check()).text, '没检查完，录音盘读写出错。点「修复」试一次，不会删录音。');
      final e = r.bad(r.m.check(repair: true));
      expect(e.text, startsWith('没检查完，录音盘读写出错。到「硬件自检」里测一下录音盘：测得过，点「格式化」'));
      expect(e.text, contains('里面的录音会没'));
      // 盘不应答，背夹报的是超时：不能说成「等了 10 分钟」。
      r.w.bus.opResults[7] = const BrainError('没检查完，录音盘读写出错。', fix: Fix.retry, code: ClipErr.timeout);
      expect(r.bad(r.m.check()).text, '没检查完，录音盘读写出错。点「修复」试一次，不会删录音。');
    });

    sim('录着音、打着电话、传着文件，都不能查', (r) {
      for (final (code, text) in [
        (ClipErr.recording, '背夹正在录音。停下录音，再检查一次。'),
        (ClipErr.inCall, '正在通话。打完电话，再检查一次。'),
        (ClipErr.busy, '背夹正在传文件，或者在忙别的。等一会儿再检查一次。'),
      ]) {
        r.w.bus.on_<FsCheckReq>((q) => throw refused(code));
        expect(r.bad(r.m.check()).text, text);
      }
    });
  });

  group('格式化：等用户在背夹屏上确认', () {
    sim('按了：一直等到清空好', (r) {
      r.disk.rec(id, '周会', [10], at: at);
      r.ok(r.m.list(EFsKind.rec));
      final c = Completer<String>();
      r.w.bus.opResults[8] = c.future;
      var done = false;
      final f = r.m.format().then((_) => done = true);
      r.run(const Duration(seconds: 20));
      expect(done, isFalse);
      expect(r.w.k.banner.value!.text, '背夹屏上在问要不要清空录音盘。看清楚，再按「清空」。');
      c.complete('录音盘清空好了');
      r.ok(f);
      expect(done, isTrue);
      expect(r.w.k.banner.value, isNull);
    });

    sim('清空以后，没下完的也接不上了：不再叫人「再点一次接着传」', (r) {
      r.disk.rec(id, '周会', [20, 20], at: at);
      r.w.bus.onFetch = (src, i, file, onProgress, cancel) async =>
          file == 'seg_0002' ? throw refused(ClipErr.cancelled) : r.w.bus.files['rec/$i/$file']!;
      r.bad(r.m.download(EFsKind.rec, id));
      expect(r.row('rec:$id')!.err, contains('从断的地方接着'));
      r.w.bus.opResults[8] = '录音盘清空好了';
      r.ok(r.m.format());
      expect(r.m.transfers.value, isEmpty);
      expect(r.names.where((n) => n.contains(id)), isEmpty);
    });

    sim('没同意', (r) {
      r.w.bus.opResults[8] = const BrainError('在背夹上取消了。', code: ClipErr.cancelled);
      final e = r.bad(r.m.format());
      expect(e.code, ClipErr.cancelled);
      expect(e.maybeDone, isFalse);
      expect(e.text, '背夹上没有按「清空」，什么都没动。要清空录音盘，再点一次「格式化」，然后在背夹上按「清空」。');
    });

    sim('一直没消息', (r) {
      r.w.bus.opResults[8] = Completer<String>().future;
      final e = r.bad(r.m.format(), upTo: kAgreeWait + const Duration(seconds: 1));
      expect(e.maybeDone, isTrue);
      expect(e.fix, Fix.none);
      expect(e.text, '等了 3 分钟没有结果。看看背夹的屏：还在问就按「清空」；没在问就下拉刷新，没变化的话，再点一次「格式化」。');
      expect(r.w.k.banner.value, isNull);
      expect(r.w.bus.sent<FsFormatReq>(), hasLength(1), reason: '绝不自己再来一次');
    });

    sim('同意了，还没做完', (r) {
      r.w.bus.opResults[8] = Completer<String>().future;
      final f = r.m.format()..ignore();
      r.run(const Duration(seconds: 5));
      r.info(r.disk.info.copyWith(st: EFsState.busy));
      expect(r.bad(f, upTo: kAgreeWait).text, '背夹还在清空录音盘，没做完。过一会儿回来看。');
    });

    sim('等的时候断开了：说不准，不能说没做', (r) {
      r.w.bus.opResults[8] = linkLost;
      final e = r.bad(r.m.format());
      expect(e.maybeDone, isTrue);
      expect(e.fix, Fix.connect);
      expect(e.text, '背夹断开了，清空录音盘这件事说不准办成没有。连上以后先下拉刷新看看，别急着再来。');
    });

    sim('话发出去没回音：可能已经在问了', (r) {
      r.w.bus.on_<FsFormatReq>((q) => throw noReply);
      final e = r.bad(r.m.format());
      expect(e.maybeDone, isTrue);
      expect(e.text, '背夹没回话。看看它的屏：在问就按「清空」，没在问就再点一次「格式化」。');
    });

    sim('没清成', (r) {
      r.w.bus.opResults[8] = const BrainError('没格式化成，录音盘可能坏了。', fix: Fix.retry, code: ClipErr.io);
      expect(r.bad(r.m.format()).text, '没格式化成，录音盘可能坏了。再点一次「格式化」；还不行，到「硬件自检」里测一下录音盘，测不过就联系客服。');
    });

    sim('别人的横幅不归这里收', (r) {
      final c = Completer<String>();
      r.w.bus.opResults[8] = c.future;
      final f = r.m.format();
      r.run(const Duration(seconds: 1));
      const other = AppBanner('别的事', '别的话。');
      r.w.k.banner.value = other;
      c.complete('');
      r.ok(f);
      expect(r.w.k.banner.value, same(other));
    });
  });

  group('连电脑', () {
    sim('在背夹上按了「连接」就好；断开不用按', (r) {
      r.w.bus.opResults[9] = '已经交给电脑';
      r.ok(r.m.usbDrive(true));
      r.w.bus.opResults[9] = '';
      r.ok(r.m.usbDrive(false));
      expect(r.w.bus.sent<UsbDriveReq>().map((q) => q.on), [true, false]);
    });

    sim('没插线：背夹怎么说就怎么说，不让横幅闪一下', (r) {
      var shown = 0;
      r.w.k.banner.changes.listen((_) => shown++);
      r.w.bus.opResults[9] = const BrainError('先用数据线把背夹接到电脑上。', fix: Fix.retry, code: ClipErr.busy);
      expect(r.bad(r.m.usbDrive(true)).text, '先用数据线把背夹接到电脑上。');
      r.run(const Duration(seconds: 2));
      expect(shown, 0, reason: '已经有结果了，过一会儿也不许再冒出来叫人去按');
    });

    sim('没同意、一直没按', (r) {
      r.w.bus.opResults[9] = const BrainError('在背夹上取消了。', code: ClipErr.cancelled);
      expect(r.bad(r.m.usbDrive(true)).text, '背夹上没有按「连接」，什么都没动。要让电脑读录音盘，再点一次「连电脑」，然后在背夹上按「连接」。');
      r.w.bus.opResults[9] = Completer<String>().future;
      expect(r.bad(r.m.usbDrive(true), upTo: const Duration(minutes: 4)).text, startsWith('等了 3 分钟没有结果。'));
      expect(
        r.bad(r.m.usbDrive(false), upTo: const Duration(minutes: 4)).text,
        '等了 3 分钟没有结果。让背夹靠近手机，再点一次「断开」，或者直接拔掉线。',
      );
    });

    sim('这台背夹做不了：告诉他别的办法，不发请求', (r) {
      r.w.bus.caps.remove('usb_drive');
      expect(r.bad(r.m.usbDrive(true)).text, '这台背夹还不能连电脑。用「下载」把录音拿到手机，再发到电脑上。');
      r.w.bus.down();
      expect(r.bad(r.m.usbDrive(true)).code, 'no_clip');
      expect(r.w.bus.sent<UsbDriveReq>(), isEmpty);
    });
  });

  group('解绑、清空', () {
    sim('什么都不留，连上以后照常用', (r) {
      r.disk.rec(id, '周会', [10], at: at);
      r
        ..ok(r.m.list(EFsKind.rec))
        ..info(r.disk.info.copyWith(free: 1000));
      expect(r.w.today.cards, contains(kDiskCard));
      r.ok(r.m.unbound());
      expect(r.m.info.value, isNull);
      expect(r.w.today.cards, isNot(contains(kDiskCard)));
      expect(r.names, isEmpty);
      r.connect();
      expect(r.m.info.value, isNotNull);
      expect(r.w.today.cards, contains(kDiskCard));
      r.ok(r.m.download(EFsKind.rec, id));
    });

    sim('清空全部数据：内存里也不留', (r) {
      r.ok(r.m.wipe());
      expect(r.m.info.value, isNull);
      expect(r.m.transfers.value, isEmpty);
    });
  });

  test('说法：每一句都成句，说得出下一步，不用内部的叫法', () {
    final f = fakeState().fs;
    final all = <String>[
      for (final st in EFsState.values)
        if (diskTrouble(f.copyWith(st: st, err: '录音盘读写出错')) case final s when s.isNotEmpty) s,
      for (final code in [
        ClipErr.noMedia,
        ClipErr.busy,
        ClipErr.recording,
        ClipErr.inCall,
        ClipErr.notFound,
        ClipErr.io,
      ])
        whyNot(refused(code), null, '再点一次清理').text,
      for (final i in [
        f.copyWith(free: 1, freeMin: 0),
        f.copyWith(free: 1, freeMin: 45, unsynced: 0),
        f.copyWith(free: 1, freeMin: 300),
        f.copyWith(st: EFsState.fault),
        f.copyWith(st: EFsState.none),
      ])
        if (diskNotice(i, shown: false) case final n?) ...[n.title, n.line],
    ];
    expect(all, hasLength(greaterThan(16)));
    for (final s in all) {
      expect(s, isNot(matches(RegExp('小光|工牌|约车|AI 代接|圆键|长条键|首屏|SD|fs_|busy|null'))), reason: s);
    }
    expect(all.where((s) => s.contains('。')), everyElement(endsWith('。')));
  });
}

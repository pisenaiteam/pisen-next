/// 接上真的 link 和协议包的假背夹再走一遍：分帧、断点、取消、op_done 都是真的，只有蓝牙和钟是假的。
library;

import 'dart:async';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/files/files.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import '../link/rig.dart';

const id = 'r261216-1400-00a1';

void main() {
  late FilesModule m;

  void Function(Object) add(Rig r) => (_) {
    final k = r.phone.k;
    k.today = FakeToday();
    k.modules.add(m = FilesModule(k));
    unawaited(m.start());
  };

  Future<Rig> ready(FakeAsync t) async {
    final r = Rig(t);
    // 局域网要真套接字，假时钟里开不了。
    r.clip.caps
      ..remove('lan')
      ..add('usb_drive');
    await r.bound(setup: add(r));
    r.clip.calls.clear();
    return r;
  }

  List<String> opens(Rig r) => [
    for (final c in r.clip.calls)
      if (c.op == 'file_open') '${c.req['file']}@${c.req['off'] ?? 0}',
  ];

  void same(Rig r, FakeRec rec) {
    final f = r.phone.store.exported.values.single;
    expect(demuxOggOpus(f).packets, [for (final s in rec.segs) ...demuxOggOpus(s).packets]);
  }

  test('断在一段中间：连上接着传，和背夹上的一模一样', () {
    inFake((t) async {
      final r = await ready(t);
      final rec = r.clip.addRec(id: id, title: '周会', seconds: 150);
      expect((await m.list(EFsKind.rec)).items.single.title, '周会');
      var sent = 0, cut = false;
      r.clip.onTx = (c, f) {
        if (c == Chan.bulkTx && !cut && (sent += f.length) > rec.segs[0].length + 40000) {
          cut = true;
          scheduleMicrotask(() => r.clip.cut('lost:8'));
        }
        return [f];
      };
      final name = await m.download(EFsKind.rec, id);
      expect(name, startsWith('mem:/周会 2026-12-16 '));
      expect(cut, isTrue);
      same(r, rec);
      final o = opens(r);
      expect(o, hasLength(4));
      expect(o.sublist(0, 2), ['seg_0001@0', 'seg_0002@0']);
      expect(o[2], startsWith('seg_0002@'));
      expect(int.parse(o[2].split('@').last), greaterThan(0), reason: '从断点接，不从这一段的头上来');
      expect(o[3], 'seg_0003@0');
      expect(m.transfers.value, isEmpty);
    });
  });

  test('断开十几分钟里的几分钟：界面马上说断了，回来自己接着传', () {
    inFake((t) async {
      final r = await ready(t);
      final rec = r.clip.addRec(id: id, seconds: 150);
      var left = false;
      r.clip.onTx = (c, f) {
        if (c == Chan.bulkTx && !left) {
          left = true;
          scheduleMicrotask(r.goAway);
        }
        return [f];
      };
      final got = m.download(EFsKind.rec, id);
      await pass(sec * 2);
      expect(m.transfers.value.single.err, '背夹断开了，连上后自动接着传。');
      await pass(const Duration(minutes: 6));
      r.come();
      await got;
      same(r, rec);
    });
  });

  test('App 被杀：再打开只取没取到的', () {
    inFake((t) async {
      final r = await ready(t);
      final rec = r.clip.addRec(id: id, title: '周会', seconds: 150);
      // 第三段一直不来，正好停在这里被杀。
      r.clip.onTx = (c, f) => c == Chan.bulkTx && opens(r).length == 3 ? const [] : [f];
      m.download(EFsKind.rec, id).ignore();
      while (opens(r).length < 3) {
        await pass(ms * 20);
      }
      await pass(sec);
      await r.kill(setup: add(r));
      await r.phone.until(ClipPhase.ready);
      expect(m.transfers.value.single.title, '周会');
      expect(m.transfers.value.single.err, startsWith('上次没下载完。'));
      r.clip.calls.clear();
      await m.download(EFsKind.rec, id);
      expect(opens(r), ['seg_0003@0']);
      same(r, rec);
    });
  });

  test('取消：背夹那边也停下，不再往外发', () {
    inFake((t) async {
      final r = await ready(t);
      r.clip.addRec(id: id, seconds: 150);
      var bulk = 0;
      // 第二段传了几包就卡住，这时取消。
      r.clip.onTx = (c, f) => c == Chan.bulkTx && opens(r).length == 2 && ++bulk > 5 ? const [] : [f];
      final got = expectLater(
        m.download(EFsKind.rec, id),
        throwsA(isA<BrainError>().having((e) => e.code, '', ClipErr.cancelled)),
      );
      await pass(sec);
      expect(r.clip.transfersOpen, 1);
      m.cancel('rec:$id');
      await got;
      await pass(sec);
      expect(r.clip.transfersOpen, 0);
      expect(r.clip.calls.map((c) => c.op), contains('xfer_abort'));
      await pass(sec * 30);
      expect(opens(r), hasLength(2), reason: '取消了就不再开下一段');
      expect(r.phone.store.files.keys.where((n) => n.startsWith('files/rec-')), isEmpty);
    });
  });

  group('等用户在背夹上确认', () {
    /// [err] 空 = 同意了；过 [after] 才有结果，给 null 就一直没有。
    void answer(Rig r, String op, {Duration? after, String? err, String? text}) {
      r.clip.on[op] = (_) {
        if (after != null) {
          Timer(
            after,
            () => r.clip.push(PushOpDone(opId: 77, op: op, ok: err == null, err: err, text: text)),
          );
        }
        return {'op_id': 77};
      };
    }

    Future<BrainError> bad(Future<Object?> f) async {
      try {
        await f;
      } on BrainError catch (e) {
        return e;
      }
      fail('该出错的没出错');
    }

    test('同意、不同意、等的时候断开', () {
      inFake((t) async {
        final r = await ready(t);
        // 都在半秒以内：横幅的事在 files_test.dart 里测过了。
        answer(r, 'fs_format', after: ms * 400, text: '录音盘清空好了');
        final t0 = t.elapsed;
        await m.format();
        expect(t.elapsed - t0, greaterThanOrEqualTo(ms * 400), reason: '一直等到有结果');

        answer(r, 'fs_format', after: ms * 300, err: ClipErr.cancelled, text: '在背夹上取消了');
        expect((await bad(m.format())).text, startsWith('背夹上没有按「清空」，什么都没动。'));

        answer(r, 'fs_check', after: sec, err: ClipErr.io, text: '没检查完，录音盘读写出错');
        expect((await bad(m.check())).text, '没检查完，录音盘读写出错。点「修复」试一次，不会删录音。');

        answer(r, 'usb_drive', after: ms * 50, err: ClipErr.busy, text: '先用数据线把背夹接到电脑上');
        expect((await bad(m.usbDrive(true))).text, '先用数据线把背夹接到电脑上。');

        answer(r, 'fs_format');
        final f = bad(m.format());
        await pass(ms * 300);
        r.goAway();
        final e = await f;
        expect(e.maybeDone, isTrue);
        expect(e.text, startsWith('背夹断开了，清空录音盘这件事说不准办成没有。'));
      });
    });
  });

  test('解绑：下到一半的、看过的都清掉', () {
    inFake((t) async {
      final r = await ready(t);
      r.clip.addRec(id: id, seconds: 150);
      m.download(EFsKind.rec, id).ignore();
      await pass(ms * 200);
      expect(m.info.value, isNotNull);
      await r.phone.link.unbind().drain<void>();
      await pass(sec);
      expect(m.info.value, isNull);
      expect(m.transfers.value, isEmpty);
      expect(r.phone.store.files.keys.where((n) => n.startsWith('files')), isEmpty);
    });
  });
}

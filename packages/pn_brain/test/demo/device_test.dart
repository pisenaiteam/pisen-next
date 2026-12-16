/// 背夹的存储、升级、自检和诊断。
library;

import 'dart:io';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/demo.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'kit.dart';

FsInfo _info(DemoBrain b) => b.files.info.value!;

/// 各类加起来正好是整个盘。
void _expectSum(DemoBrain b) {
  final i = _info(b);
  expect(i.rec + i.text + i.trash + i.export + i.log + i.free, i.total);
  expect(b.clip.view.value.state!.fs.free, i.free, reason: '背夹状态里的和存储页的是同一份');
}

List<FsItem> _list(DemoBrain b, FakeAsync t, EFsKind k) => t.get(b.files.list(k)).items;
RecordRow _row(DemoBrain b, String id) => b.records.rows.value.firstWhere((r) => r.id == id);

/// 背夹关机，连接断开。
void _off(DemoBrain b, FakeAsync t) {
  t.get(b.clip.power(reboot: false));
  t.elapse(ms(100));
  expect(b.clip.view.value.phase, isNot(ClipPhase.ready));
}

void main() {
  group('存储', () {
    demo('用量按类分，加起来正好；每一类都列得出来，新的在前', (b, t) {
      _expectSum(b);
      for (final k in EFsKind.values) {
        final items = _list(b, t, k);
        // 通话默认不留声音，这一类本来就是空的。
        expect(items, k == EFsKind.call ? isEmpty : isNotEmpty, reason: k.wire);
        expect(items.every((f) => f.kind == k && f.bytes > 0 && f.title.isNotEmpty), isTrue, reason: k.wire);
        if (k != EFsKind.trash) {
          final at = [for (final f in items) f.at];
          expect(at, [...at]..sort((x, y) => y.compareTo(x)), reason: k.wire);
        }
      }
      expect(
        _list(b, t, EFsKind.trash).every((f) => f.expire! > kNow.millisecondsSinceEpoch ~/ 1000),
        isTrue,
      );
    });

    demo('一页 10 条，接着翻不重不漏', (b, t) {
      for (var i = 0; i < 12; i++) {
        t.get(b.records.start(title: '短会 $i'));
        t.elapse(sec(5));
        t.get(b.records.stop());
        t.elapse(const Duration(minutes: 1));
      }
      final a = t.get(b.files.list(EFsKind.rec));
      expect(a.items, hasLength(10));
      final c = t.get(b.files.list(EFsKind.rec, cursor: a.next));
      expect(c.next, isNull);
      final ids = [
        for (final f in [...a.items, ...c.items]) f.id,
      ];
      expect(ids.toSet(), hasLength(ids.length));
      expect(ids.length, greaterThanOrEqualTo(12));
    });

    demo('下载：进度一格格走，传完收起；连点两下只传一份', (b, t) {
      final f = _list(b, t, EFsKind.export).first;
      final seen = watch(b.files.transfers);
      final one = b.files.download(EFsKind.export, f.id), two = b.files.download(EFsKind.export, f.id);
      final path = t.get(one);
      t.get(two);
      expect(File(path).readAsStringSync(), contains('这是演示'));
      expect(seen.every((l) => l.length <= 1), isTrue);
      final done = [
        for (final l in seen)
          if (l.isNotEmpty) l.single.done,
      ];
      expect((done.first, done.last), (0, f.bytes));
      expect(done, [...done]..sort());
      expect(b.files.transfers.value, isEmpty);
    });

    demo('下载到一半取消：说没下完，列表里不留；再点从头来', (b, t) {
      final f = _list(b, t, EFsKind.export).first;
      final got = b.files.download(EFsKind.export, f.id);
      t.elapse(ms(500));
      b.files.cancel(b.files.transfers.value.single.id);
      expect(b.files.transfers.value, isEmpty);
      // 马上又点，是新的一份，和刚取消的不相干。
      final again = b.files.download(EFsKind.export, f.id);
      expect(b.files.transfers.value.single.done, 0);
      expect(t.refused(got).code, 'cancelled');
      expect(t.get(again), isNotEmpty);
      expect(b.files.transfers.value, isEmpty);
    });

    demo('下载到一半断开：停在那儿等，连上自己接着传完', (b, t) {
      final f = _list(b, t, EFsKind.export).first;
      final got = b.files.download(EFsKind.export, f.id);
      t.elapse(ms(700));
      b.clip.power(reboot: true);
      t.elapse(ms(400));
      final stuck = b.files.transfers.value.single;
      expect(stuck.err, '背夹断开了，连上后自动接着传。');
      expect(stuck.done, inExclusiveRange(0, f.bytes));
      final seen = watch(b.files.transfers);
      expect(t.get(got), isNotEmpty);
      expect(b.clip.view.value.phase, ClipPhase.ready);
      expect([
        for (final l in seen)
          for (final x in l) x.done,
      ], everyElement(greaterThanOrEqualTo(stuck.done)));
      expect(b.files.transfers.value, isEmpty);
    });

    demo('断开太久就不等了：写明怎么办，再点从断的地方接着；不要了能收走', (b, t) {
      final f = _list(b, t, EFsKind.export).first;
      final got = b.files.download(EFsKind.export, f.id);
      t.elapse(ms(700));
      _off(b, t);
      String? why;
      got.then<void>((_) {}, onError: (Object e) => why = (e as BrainError).text);
      t.elapse(const Duration(minutes: 11));
      final stuck = b.files.transfers.value.single;
      expect(stuck.err, allOf(why, contains('再点一次下载')));
      expect(stuck.done, inExclusiveRange(0, f.bytes));

      t.get(b.clip.reconnect());
      final again = b.files.download(EFsKind.export, f.id);
      expect(b.files.transfers.value.single.done, stuck.done, reason: '不从头来');
      t.get(again);
      expect(b.files.transfers.value, isEmpty);

      b.files.download(EFsKind.export, f.id).ignore();
      t.elapse(ms(700));
      _off(b, t);
      t.elapse(const Duration(minutes: 11));
      b.files.cancel(b.files.transfers.value.single.id);
      expect(b.files.transfers.value, isEmpty);
    });

    demo('下载到一半解绑：停下来，列表里不留', (b, t) {
      final f = _list(b, t, EFsKind.export).first;
      b.clip.unbind().listen(null);
      // 背夹正在清，还连着，下载点得动。
      t.elapse(sec(3));
      String? code;
      b.files
          .download(EFsKind.export, f.id)
          .then<void>((_) {}, onError: (Object e) => code = (e as BrainError).code);
      expect(b.files.transfers.value, hasLength(1));
      t.elapse(sec(20));
      expect(b.clip.view.value.phase, ClipPhase.none);
      expect(code, 'cancelled');
      expect(b.files.transfers.value, isEmpty);
    });

    demo('删除先进回收站，不算腾出来；从回收站删才真的腾；找回来声音就回来了', (b, t) {
      final f = _list(b, t, EFsKind.rec).firstWhere((f) => f.audio == EAudioWhere.both);
      final free = _info(b).free;
      expect(t.get(b.files.remove(EFsKind.rec, [f.id])), 0);
      expect(_row(b, f.id).audio, EAudioWhere.phone);
      expect(_info(b).free, free);
      _expectSum(b);
      final kept = _list(b, t, EFsKind.trash).firstWhere((x) => x.id == f.id);
      expect(kept.expire! - f.at, greaterThan(const Duration(days: 6).inSeconds));

      expect(t.get(b.files.restore([f.id])), 1);
      expect(_row(b, f.id).audio, EAudioWhere.both);
      _expectSum(b);

      t.get(b.files.remove(EFsKind.rec, [f.id]));
      expect(t.get(b.files.remove(EFsKind.trash, [f.id])), f.bytes ~/ 1024);
      expect(_info(b).free, free + f.bytes ~/ 1024);
      _expectSum(b);
      expect(t.refused(b.files.restore([f.id])).text, contains('已经没有这些了'));
      expect(t.refused(b.files.remove(EFsKind.rec, [f.id])).text, contains('已经不在背夹上了'));
    });

    demo('清理：预览多少就清多少，只清手机上也有的', (b, t) {
      final only = [
        for (final f in _list(b, t, EFsKind.rec))
          if (f.audio == EAudioWhere.clip) f.id,
      ];
      final pre = t.get(b.files.cleanPreview());
      expect(pre.n, greaterThan(0));
      expect(pre.kb, _info(b).cleanable);
      expect(t.get(b.files.clean()), pre);
      expect(_info(b).cleanable, 0);
      _expectSum(b);
      expect([for (final f in _list(b, t, EFsKind.rec)) f.id], only, reason: '只在背夹上的一条都不能少');
    });

    demo('检查：没毛病就说没问题；有毛病先说几处，修好再查就没了', scene: DemoScene.storageFull, (b, t) {
      expect(t.get(b.files.check()), startsWith('有 2 场录音要修复'));
      expect(b.banner.value, isNull, reason: '只看不改，不用去背夹上按');
      final fixed = b.files.check(repair: true);
      t.flushMicrotasks();
      expect(b.banner.value!.text, contains('按「修复」'));
      expect(t.get(fixed), '修好了 2 场录音。');
      expect(t.get(b.files.check()), '没发现问题。');
    });

    demo('盘满了：清理以后又能录，提醒卡自己收走', scene: DemoScene.storageFull, (b, t) {
      expect(_info(b).freeMin, 0);
      expect(b.today.cards.value.any((c) => c.id == 'fs-disk'), isTrue);
      t.get(b.files.clean());
      expect(_info(b).freeMin, greaterThan(60));
      expect(b.today.cards.value.any((c) => c.id == 'fs-disk'), isFalse);
      t.get(b.records.start());
      expect(b.records.live.value, isNotNull);
    });

    demo('清空录音盘：要去背夹上按一下；正在录音时不许；文字留着，声音只剩手机那份', (b, t) {
      t.get(b.records.start());
      expect(t.refused(b.files.format()).text, '背夹正在录音。停下录音，再点一次「格式化」。');
      t.elapse(sec(5));
      t.get(b.records.stop());
      t.elapse(sec(20));
      final n = b.records.rows.value.length;
      final done = b.files.format();
      t.flushMicrotasks();
      expect(b.banner.value!.title, '去背夹上确认');
      expect(b.banner.value!.text, contains('按「清空」'));
      expect(_info(b).rec, greaterThan(0), reason: '没按之前什么都没清');
      t.get(done);
      expect((_info(b).rec, _info(b).trash, _info(b).export), (0, 0, 0));
      _expectSum(b);
      expect(b.records.rows.value, hasLength(n));
      expect(b.records.rows.value.map((r) => r.audio).toSet(), {EAudioWhere.phone, EAudioWhere.none});
    });

    demo('连电脑：借出去时别的都先不让做，断开后照旧', (b, t) {
      final lent = b.files.usbDrive(true);
      t.flushMicrotasks();
      expect(b.banner.value!.text, contains('按「连接」'));
      t.get(lent);
      expect(_info(b).st, EFsState.usb);
      for (final f in [b.files.refresh, () => b.files.list(EFsKind.rec), b.files.clean, b.files.format]) {
        expect(t.refused(f()).text, contains('借给电脑用'));
      }
      t.get(b.files.usbDrive(false));
      expect(_info(b).st, EFsState.ok);
      t.get(b.files.refresh());
    });

    demo('没连上：一样都做不了，上次的用量还看得到', scene: DemoScene.away, (b, t) {
      for (final f in <Future<Object?> Function()>[
        b.files.refresh,
        () => b.files.list(EFsKind.rec),
        () => b.files.remove(EFsKind.rec, ['x']),
        b.files.clean,
        b.files.check,
        b.files.format,
        () => b.files.usbDrive(true),
      ]) {
        expect(t.refused(f()).fix, Fix.connect);
      }
      expect(_info(b).total, greaterThan(0));
    });
  });

  group('升级', () {
    demo('查、下、传、核对、重启、试运行、好了：一步不少，进度只往前', (b, t) {
      expect(b.ota.view.value.phase, OtaPhase.available);
      t.get(b.ota.check());
      final seen = watch(b.ota.view);
      t.get(b.ota.start());
      t.elapse(sec(30));
      final phases = <OtaPhase>[];
      for (final v in seen) {
        if (phases.lastOrNull != v.phase) phases.add(v.phase);
      }
      expect(phases, [
        OtaPhase.downloading,
        OtaPhase.sending,
        OtaPhase.verifying,
        OtaPhase.ready,
        OtaPhase.applying,
        OtaPhase.trial,
        OtaPhase.done,
      ]);
      for (final p in [OtaPhase.downloading, OtaPhase.sending]) {
        final pct = [
          for (final v in seen)
            if (v.phase == p) v.pct,
        ];
        expect(pct.first, 0);
        expect(pct, [...pct]..sort());
        expect(pct.last, lessThanOrEqualTo(100));
      }
      final said = [
        for (final v in seen)
          if (v.phase == OtaPhase.sending) v.text,
      ];
      expect(said.first, '正在传给背夹，还要大约 5 分钟。手机和背夹放近一点，别关 App。');
      expect(said.last, '正在传给背夹，快好了。手机和背夹放近一点，别关 App。');
      expect(b.ota.view.value.text, '升级好了，现在是 1.1.0。');
      expect(b.clip.view.value.state!.fw.p4, '1.1.0');
      expect(b.clip.view.value.phase, ClipPhase.ready);
      t.get(b.ota.check());
      expect((b.ota.view.value.phase, b.ota.view.value.next), (OtaPhase.upToDate, ''));
    });

    demo('传的时候能停，停了背夹还是原来的版本；已经在装就停不了', (b, t) {
      t.get(b.ota.start());
      t.elapse(sec(5));
      expect(b.ota.view.value.phase, OtaPhase.sending);
      t.get(b.ota.cancel());
      expect(b.ota.view.value.phase, OtaPhase.available);
      t.elapse(sec(30));
      expect(b.clip.view.value.state!.fw.p4, isNot('1.1.0'));

      t.get(b.ota.start());
      t.elapse(sec(10));
      expect(b.ota.view.value.phase, OtaPhase.verifying);
      expect(t.refused(b.ota.cancel()).text, contains('停下来反而不好'));
      t.elapse(sec(20));
      expect(b.ota.view.value.phase, OtaPhase.done);
    });

    demo('传到一半断开：说清楚没升成、背夹不受影响；连上再点就能升', (b, t) {
      t.get(b.ota.start());
      t.elapse(sec(5));
      _off(b, t);
      t.elapse(sec(2));
      expect(b.ota.view.value.phase, OtaPhase.failed);
      expect(b.ota.view.value.text, contains('照常能用'));
      expect(t.refused(b.ota.start()).fix, Fix.connect);
      t.get(b.clip.reconnect());
      t.elapse(sec(5));
      t.get(b.ota.start());
      t.elapse(sec(30));
      expect(b.ota.view.value.phase, OtaPhase.done);
    });

    demo('装的时候点了解绑：背夹不会又显示成连着的，也不说升级好了', (b, t) {
      t.get(b.ota.start());
      t.elapse(sec(13));
      expect((b.ota.view.value.phase, b.clip.view.value.phase), (OtaPhase.applying, ClipPhase.away));
      t.get(b.clip.reconnect());
      expect(b.clip.view.value.phase, ClipPhase.away, reason: '正在重启，点重新连接也要等它开好机');
      final s = Steps(b.clip.unbind());
      t.elapse(sec(30));
      expect(s.got.last.stage, UnbindStage.pending);
      expect(b.clip.view.value.phase, ClipPhase.unbinding);
      expect(b.ota.view.value.phase, OtaPhase.available);
      expect(b.banner.value, isNull);
    });

    demo('录着音、打着电话、电量低、自己选的包：都不开始，说清楚先做什么', (b, t) {
      t.get(b.records.start());
      expect(t.refused(b.ota.start()).code, 'recording');
      t.get(b.records.stop());
      t.get(b.calls.simulate(script: 'sales'));
      expect(t.refused(b.ota.start()).code, 'in_call');
      expect(t.refused(b.ota.useFile(Uint8List(4))).code, 'demo');
      expect(b.ota.view.value.phase, OtaPhase.available);
    });

    demo('没绑背夹：不查', scene: DemoScene.empty, (b, t) {
      expect(t.refused(b.ota.check()).code, 'no_device');
      expect(t.refused(b.ota.start()).code, BrainError.noClip.code);
    });
  });

  group('自检', () {
    demo('快检：一项项出结果，测完给一句结论', (b, t) {
      final seen = watch(b.diag.view);
      t.get(b.diag.start(EDiagSuite.quick));
      expect(b.diag.view.value.running, isTrue);
      expect(t.refused(b.diag.start(EDiagSuite.full)).code, 'busy');
      t.elapse(const Duration(minutes: 2));
      final v = b.diag.view.value;
      expect((v.running, v.level, v.done), (false, Level.ok, v.total));
      expect(v.at, kNow);
      final done = [for (final x in seen) x.done];
      expect(done, [...done]..sort());
      expect(
        seen.where((x) => x.running).every((x) => x.level == Level.busy && x.verdict.isNotEmpty),
        isTrue,
      );
      expect(v.rows.map((r) => r.item.id).toSet(), {
        for (final d in kDiagItems)
          if (d.suites.contains(EDiagSuite.quick)) d.id,
      });
    });

    demo('声音那一套：第三颗麦没过，结论说得出是哪颗、多半是什么坏了', (b, t) {
      t.get(b.diag.start(EDiagSuite.audio));
      for (var i = 0; i < 200 && b.diag.view.value.running; i++) {
        t.elapse(sec(1));
        final ask = b.diag.view.value.ask;
        if (ask != null) t.get(b.diag.answer(ask.item.id, true));
      }
      final v = b.diag.view.value;
      expect((v.running, v.level), (false, Level.bad));
      final bad = v.rows.firstWhere((r) => r.item.st == EDiagSt.fail);
      expect(bad.item.id, 'mic.ch3.noise');
      expect(bad.why, isNotEmpty);
    });

    demo('要人看的：写清楚看什么；说不对就算没过；30 秒没人答就跳过', (b, t) {
      final look = [
        for (final d in kDiagItems)
          if (d.by == DiagBy.human && d.suites.contains(EDiagSuite.full)) d.id,
      ];
      expect(look.length, greaterThan(1));
      t.get(b.diag.startItems(look.take(2).toList()));
      final ask = b.diag.view.value.ask!;
      expect(b.diag.view.value.verdict, '等你看一眼：${ask.title}。');
      t.get(b.diag.answer('没有这一项', true));
      expect(b.diag.view.value.ask!.item.id, ask.item.id, reason: '答的不是这一项，不算');
      t.get(b.diag.answer(ask.item.id, false));
      t.elapse(sec(29));
      expect(b.diag.view.value.running, isTrue);
      t.elapse(sec(2));
      final v = b.diag.view.value;
      expect((v.running, v.ask), (false, null));
      DiagRow row(String id) => v.rows.firstWhere((r) => r.item.id == id);
      expect(row(ask.item.id).item.st, EDiagSt.fail);
      expect(v.rows.where((r) => r.item.st == EDiagSt.skip), hasLength(1));
      expect(v.level, isNot(Level.ok));
    });

    demo('测到一半停、测到一半断开：已经测到的留着，开头先说为什么停', (b, t) {
      t.get(b.diag.start(EDiagSuite.full));
      t.elapse(sec(2));
      t.get(b.diag.stop());
      final v = b.diag.view.value;
      expect(v.running, isFalse);
      expect(v.verdict, startsWith('没测完就停了。'));
      expect(v.done, inExclusiveRange(0, v.total));
      t.elapse(sec(60));
      expect(b.diag.view.value.done, v.done, reason: '停了就不再往下测');
      t.get(b.diag.loadLast());
      expect(b.diag.view.value.verdict, v.verdict);

      t.get(b.diag.start(EDiagSuite.full));
      t.elapse(sec(2));
      _off(b, t);
      t.elapse(sec(2));
      expect(b.diag.view.value.running, isFalse);
      expect(b.diag.view.value.verdict, startsWith('背夹断开了，下面是已经测到的。'));
      expect(t.refused(b.diag.start(EDiagSuite.quick)).fix, Fix.connect);
    });

    demo('正在录音不测；选的项都不认识不测', (b, t) {
      expect(t.refused(b.diag.startItems(['nope'])).code, 'bad_field');
      t.get(b.records.start());
      expect(t.refused(b.diag.start(EDiagSuite.quick)).code, 'recording');
    });

    demo('盘满的时候：自检也看得出是存储满了', scene: DemoScene.storageFull, (b, t) {
      t.get(b.diag.startItems(['sd.free']));
      t.elapse(sec(2));
      expect(b.diag.view.value.rows.single.item.st, EDiagSt.fail);
    });

    demo('刚绑的背夹没测过：照实说，点一下就能测', scene: DemoScene.empty, (b, t) {
      final scan = Steps(b.clip.scan());
      t.elapse(sec(2));
      Steps(b.clip.bind(scan.got.last.first));
      t.elapse(sec(12));
      expect(b.clip.view.value.phase, ClipPhase.ready);
      expect(t.refused(b.diag.loadLast()).code, 'not_found');
      scan.giveUp();
    });
  });

  group('诊断', () {
    demo('业务链：有事的排前面；录音那条断在转写，说得出下一步', (b, t) {
      final chains = b.diag.chains.value;
      const order = [Level.bad, Level.warn, Level.busy, Level.ok, Level.plain];
      final at = [for (final c in chains) order.indexOf(c.level)];
      expect(at, [...at]..sort());
      final rec = chains.firstWhere((c) => c.id == 'rec');
      expect(rec.steps.where((s) => s.st == StepSt.fail), hasLength(1));
      expect(rec.level, isNot(Level.ok));
      expect(rec.text, isNotEmpty);
      for (final c in chains.where((c) => c.see.isNotEmpty)) {
        // 链上推荐跑的那几项，拿去就能测。
        t.get(b.diag.startItems(c.see));
        t.get(b.diag.stop());
      }
    });

    demo('埋点：新的在前，给多少条听你的；没有死机', (b, t) {
      final all = t.get(b.diag.events());
      expect(all, isNotEmpty);
      final at = [for (final e in all) e.t];
      expect(at, [...at]..sort((x, y) => y.compareTo(x)));
      expect(t.get(b.diag.events(limit: 5)), hasLength(5));
      expect(t.get(b.diag.events(limit: -3)), isEmpty);
      expect(t.get(b.diag.crash()).found, isFalse);
    });

    demo('报告：写明是演示，不带人名、号码、记录标题；发给客服以后有编号', (b, t) {
      final text = File(t.get(b.diag.report())).readAsStringSync();
      expect(text, startsWith('PISEN Next 诊断报告（演示数据）'));
      for (final w in ['李娜', '王敏', 'Alex', '****', '产品评审', '星河']) {
        expect(text, isNot(contains(w)));
      }
      expect(b.diag.view.value.sent, '');
      t.get(b.diag.upload());
      expect(b.diag.view.value.sent, isNotEmpty);
      t.get(b.diag.loadLast());
      expect(b.diag.view.value.sent, isNotEmpty, reason: '再看上次结果，编号还在');
    });

    demo('发报告时正在自检：编号写上，进度不丢', (b, t) {
      t.get(b.diag.start(EDiagSuite.full));
      t.elapse(sec(1));
      t.get(b.diag.upload());
      expect((b.diag.view.value.running, b.diag.view.value.sent.isNotEmpty), (true, true));
      expect(b.diag.view.value.done, greaterThan(0));
    });
  });
}

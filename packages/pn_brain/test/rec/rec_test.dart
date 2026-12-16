/// 记录页：列表、搜索、详情、改名、别的模块存进来的、到期清理、提醒、重启、清空。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/rec/rec.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

RecItem item(String id, ERecKind kind, {String title = '', DateTime? at, String? line, int ms = 0}) =>
    RecItem(
      id: id,
      kind: kind,
      title: title,
      start: toSec(at ?? DateTime(2026, 11, 26, 14)),
      clock: true,
      durMs: ms,
      state: ERecState.ready,
      line: line,
    );

/// 和苹果手机一样，同时开的文件多了就读不出来，看着和「没有这个文件」一样。
class Narrow implements Store {
  Narrow(this.m);
  final MemStore m;
  int _now = 0, most = 0;

  @override
  Future<Map<String, dynamic>?> json(String name) async {
    if (++_now > most) most = _now;
    final ok = _now <= 250;
    await Future<void>.delayed(const Duration(milliseconds: 1));
    _now--;
    return ok ? m.json(name) : null;
  }

  @override
  Future<void> putJson(String name, Map<String, dynamic> v) => m.putJson(name, v);
  @override
  Future<Uint8List?> bytes(String name) => m.bytes(name);
  @override
  Future<void> putBytes(String name, Uint8List b) => m.putBytes(name, b);
  @override
  Future<void> remove(String name) => m.remove(name);
  @override
  Future<List<StoreItem>> list(String dir) => m.list(dir);
  @override
  Future<String> export(String fileName, Uint8List b) => m.export(fileName, b);
  @override
  Future<void> wipe() => m.wipe();
}

void main() {
  const old = 'r261120-0900-00a1';

  /// 一场整理好的，三句话和两条待办都有。
  Rig done(FakeAsync t, {void Function(Rig r)? before}) {
    final r = Rig(t);
    r.ear.says = {
      1: const SttResult(
        '',
        sentences: [
          SttSentence(0, 4000, '预算先按三十万走。'),
          SttSentence(5000, 9000, '王敏跟进样机的外壳。'),
          SttSentence(10000, 14000, 'Type-C 口的位置往左挪两毫米。'),
        ],
      ),
      2: '',
    };
    r.chat.answer = (_) => reply({
      'title': '预算和样机',
      'lines': [
        point('预算先按三十万走', [1]),
      ],
      'todos': [
        todo('跟进样机的外壳', [2], who: '王敏'),
        todo('口的位置往左挪', [3]),
      ],
    });
    r.clip.add(kId);
    before?.call(r);
    return r
      ..up()
      ..wait();
  }

  group('找', () {
    go('标题、三句话、待办、全文都找；几个词都要有；大小写不管；全文里找到的给那一句', (t) {
      final r = done(
        t,
        before: (r) => r.clip.add(old, segs: 0, start: DateTime(2026, 11, 20, 9), title: '周会'),
      );
      List<(String, String)> find(String s) => [
        for (final x in r.run(() => r.api.search(s))) (x.title, x.line),
      ];
      expect(find('样机'), [('预算和样机', '预算先按三十万走')]);
      expect(find('type-c'), [('预算和样机', 'Type-C 口的位置往左挪两毫米。')]);
      expect(find('  预算   毫米 '), [('预算和样机', 'Type-C 口的位置往左挪两毫米。')]);
      expect(find('预算 没说过的'), isEmpty);
      expect(find('周会').map((x) => x.$1), ['周会']);
      r.run(() => r.m.port.note(old, const Duration(seconds: 5), '回头确认报价'));
      expect(find('报价').map((x) => x.$1), ['周会'], reason: '自己加的备注也找得到');
      expect(find(' '), hasLength(2));
    });
  });

  group('详情', () {
    go('一直更新；同一条给同一个；没有的、删掉的是空', (t) {
      final r = Rig(t);
      r.clip.add(kId, segs: 3);
      final seen = <RecordDetail?>[];
      r.up();
      final d = r.api.detail(kId);
      final sub = d.changes.listen(seen.add);
      r.wait();
      expect([
        for (final x in seen) x?.row.stage,
      ], containsAllInOrder([RecStage.transcribing, RecStage.ready]));
      expect(seen.last!.text, hasLength(3));
      expect(seen.last!.canRedo, isTrue);
      expect(identical(r.api.detail(kId), d), isTrue);
      r.run(() => r.api.remove(kId));
      r.wait();
      expect((seen.last, d.value), (null, null));
      unawaited(sub.cancel());
      expect(r.api.detail('r000000-0000-0000').value, isNull);
    });

    go('名字不能空着，太长截短；不在了说清楚', (t) {
      final r = done(t);
      expect(r.bad(() => r.api.rename(kId, ' \n ')).code, 'empty_title');
      r.run(() => r.api.rename(kId, '长' * 500));
      expect(utf8.encode(r.row().title).length, lessThanOrEqualTo(Lim.titleMax));
      expect(r.bad(() => r.api.rename('r000000-0000-0000', '好')).code, 'gone');
      expect(r.bad(() => r.api.fetchAudio('r000000-0000-0000')).code, 'gone');
    });
  });

  group('别的模块存进来的', () {
    go('通话、闪记、对话都进列表；同一个编号再存就是更新；怪内容收拾过', (t) {
      final r = Rig(t);
      const id = 'c261126-1400-0001';
      r
        ..run(() => r.m.port.save(item(id, ERecKind.call, title: '陌生来电', ms: 65000), body: '正在接'))
        ..run(
          () => r.m.port.save(
            item(id, ERecKind.call, title: '顺丰', ms: 65000, line: '快递放前台'),
            body: '快递放前台。\n对方：好的。\u0000',
            facts: ['号码 尾号 1234', for (var i = 0; i < 50; i++) '事实$i' * 100],
          ),
        );
      final x = r.api.rows.value.single;
      expect((x.title, x.line, x.stage, x.status), ('顺丰', '快递放前台', RecStage.ready, ''));
      final d = r.detail(id);
      expect(d.body, '快递放前台。\n对方：好的。');
      expect(d.facts, hasLength(20));
      expect([for (final x in r.run(() => r.api.search('1234'))) x.id], [id], reason: '按号码也找得到');
      expect(d.canRedo, isFalse);
      r.run(() => r.m.port.save(item('m261126-1401-0001', ERecKind.memo), body: '买螺丝。' * 9000));
      expect(r.detail('m261126-1401-0001').body.length, 20000);
      expect(r.bad(() => r.m.port.save(item('../x', ERecKind.memo))).code, 'bad_id');
      final r2 = r.restart();
      expect(r2.api.rows.value, hasLength(2));
      expect(r2.detail(id).body, d.body);
    });

    go('用户改过的标题不盖掉；删掉的不再冒出来', (t) {
      final r = Rig(t);
      const id = 'p261126-1400-0001';
      r
        ..run(() => r.m.port.save(item(id, ERecKind.chat, title: '问天气'), body: '晴'))
        ..run(() => r.api.rename(id, '我的'))
        ..run(() => r.m.port.save(item(id, ERecKind.chat, title: '问天气和车'), body: '晴。车还有三分钟。'));
      expect((r.row(id).title, r.detail(id).body), ('我的', '晴。车还有三分钟。'));
      r
        ..run(() => r.m.port.remove(id))
        ..run(() => r.m.port.save(item(id, ERecKind.chat, title: '问天气'), body: '晚到的一句'));
      expect(r.has(id), isFalse);
    });

    go('闪记背夹也存了一份：不管谁先到都合成一条，删的时候两边都删', (t) {
      for (final clipFirst in [true, false]) {
        final r = Rig(t)..up();
        const mine = 'm261126-1400-aaaa', its = 'm261126-1400-bbbb';
        final c = r.clip.recs[its] = OnClip(
          its,
          kind: ERecKind.memo,
          start: toSec(DateTime(2026, 11, 26, 14)),
          state: ERecState.ready,
          line: '买两盒螺丝，下午去拿',
        );
        void phone() => r.run(
          () => r.m.port.save(
            item(mine, ERecKind.memo, at: DateTime(2026, 11, 26, 14, 0, 20)),
            body: '买两盒螺丝，下午去拿。顺便问问胶水。',
          ),
        );
        void clip() => r.push(PushRecEvt(rec: c.item));
        clipFirst ? clip() : phone();
        clipFirst ? phone() : clip();
        expect([for (final x in r.api.rows.value) x.id], [mine], reason: '$clipFirst');
        r
          ..run(() => r.api.rename(mine, '螺丝'))
          ..wait();
        expect(c.title, '螺丝');
        r.run(() => r.api.remove(mine));
        expect(r.clip.trash, [its]);
        r.push(PushRecEvt(rec: c.item));
        expect(r.api.rows.value, isEmpty);
      }
    });

    go('时间差得远、说的不一样：是两条', (t) {
      final r = Rig(t)..up();
      for (final (id, at, line) in [
        ('m261126-1300-0001', DateTime(2026, 11, 26, 13), '买螺丝'),
        ('m261126-1400-0002', DateTime(2026, 11, 26, 14), '买胶水'),
      ]) {
        r.clip.recs[id] = OnClip(
          id,
          kind: ERecKind.memo,
          start: toSec(at),
          state: ERecState.ready,
          line: line,
        );
        r.push(PushRecEvt(rec: r.clip[id].item));
      }
      r.run(() => r.m.port.save(item('m261126-1400-aaaa', ERecKind.memo), body: '买螺丝'));
      expect(r.api.rows.value, hasLength(3));
    });
  });

  group('原声留几天', () {
    go('到期只清整理好的，文字留着；不会又自动取回来；要听再取', (t) {
      final r = done(t, before: (r) => r.clip.add(old, start: DateTime(2026, 11, 20, 9)));
      r.ear.says = {1: no(ServiceErr.upstream)};
      r.clip.add('r261126-1350-0009', segs: 1, start: DateTime(2026, 11, 26, 13, 50));
      r
        ..sync()
        ..push(PushRecEvt(rec: r.clip['r261126-1350-0009'].item))
        ..wait(const Duration(hours: 3));
      expect(r.row('r261126-1350-0009').stage, RecStage.failed);
      r.w.k.prefs.value = const Prefs(keepAudioDays: 7);
      r.wait(const Duration(days: 6));
      expect(r.w.store.files.keys.where((f) => f.endsWith('.opus')), hasLength(5));
      r.wait(const Duration(days: 1, hours: 12));
      expect(r.w.store.files.keys.where((f) => f.endsWith('.opus')), [
        'rec/r261126-1350-0009/seg_0001.opus',
      ], reason: '没转成文字的声音是唯一的一份');
      expect(r.row().audio, EAudioWhere.clip);
      expect(r.text(), hasLength(3));
      final n = r.fetched.length;
      r.bus.down();
      r
        ..up()
        ..wait(const Duration(hours: 1));
      expect(r.fetched, hasLength(n));
      r
        ..run(() => r.api.fetchAudio(kId))
        ..wait();
      expect(r.fetched, hasLength(n + 2));
      expect(r.row().audio, EAudioWhere.both);
      expect(r.ear.got.where((x) => x == 2), hasLength(2), reason: '取回来听，不用再转一遍');
    });

    go('背夹上也没有了：说清楚原声到期清掉了', (t) {
      final r = done(t);
      r.w.k.prefs.value = const Prefs(keepAudioDays: 1);
      r.push(
        PushRecEvt(
          rec: r.clip[kId].item.copyWith(audio: EAudioWhere.phone, state: ERecState.ready),
        ),
      );
      r.wait(const Duration(days: 2));
      expect(r.row().audio, EAudioWhere.none);
      expect(r.bad(() => r.api.play(kId)).text, '原声到期清掉了，只有文字。');
      expect(r.bad(() => r.api.redo(kId)).text, contains('到期清掉了'));
      expect(r.bad(() => r.api.export(kId, ExportKind.audio)).text, contains('到期清掉了'));
      expect(r.bad(() => r.api.fetchAudio(kId)).code, 'no_audio');
      expect(r.detail().canRedo, isFalse);
    });
  });

  group('好了告诉他', () {
    go('「今天」页放一张，能一次转成待办；重启后按钮还能点；昨天的不放；删了就拿掉', (t) {
      var r = done(t);
      final c = r.w.today.cards['rec-$kId']!;
      expect(
        (c.kind, c.kicker, c.title, c.route),
        (TodayKind.minutes, '听记 · 整理好了', '预算和样机', '/records/minutes?id=$kId'),
      );
      expect(c.lines, ['预算先按三十万走']);
      expect(c.actions.single.label, '转成待办 · 2');
      r = r.restart();
      r.run(() => r.w.today.tap('rec-$kId', 'todos'));
      expect([for (final x in r.w.todos.all) x.title], ['跟进样机的外壳', '口的位置往左挪']);
      expect(r.w.today.cards['rec-$kId']!.actions, isEmpty);
      final next = r.restart(set: (w) => w.skew = const Duration(days: 1));
      expect(next.w.today.cards, isEmpty);
      r.run(() => r.api.remove(kId));
      expect(r.w.today.cards, isEmpty);
    });

    go('等得久了：背夹上出一张「纪要好了」，手机在后台就弹通知；只一次', (t) {
      var r = done(
        t,
        before: (r) {
          r.ear.took = const Duration(seconds: 9);
          r.w.host.front = false;
        },
      );
      r.wait(const Duration(seconds: 20));
      final c = r.w.cards.cards.values.single;
      expect((c.kind, c.id, c.ref, c.src, c.yes, c.no), (ECardKind.info, 'ci-$kId', kId, '听记', '看一眼', '知道了'));
      expect((c.pill, c.title, c.body), ('纪要好了 · 预算和样机', '预算和样机', '预算先按三十万走'));
      expect(c.expireAt, toSec(r.w.now()) + 12 * 3600 - (toSec(r.w.now()) - c.showAt));
      final n = r.w.acts.notes.single;
      expect(
        (n.kind, n.title, n.text, n.route),
        (NoteKind.result, '纪要好了', '今天 13:30 录的那场，记下 2 条待办。', '/records/minutes?id=$kId'),
        reason: '锁着屏也看得见，不写标题',
      );
      r.run(
        () => r.w.cards.owners[ECardKind.info]!.onKey(
          c,
          PushCardAck(id: c.id, rev: 0, key: ECardKey.yes, at: 0, via: EVia.key),
        ),
      );
      expect(r.run(() => r.w.cards.owners[ECardKind.info]!.onEdit(c, words: '改一下')).card, isNull);
      r.run(() => r.api.remove(kId));
      expect(r.w.cards.cards, isEmpty);
      expect(r.w.acts.unnoted, ['rec-$kId']);
      r = r.restart(set: (w) => w.host.front = false);
      r
        ..up()
        ..wait();
      expect(r.w.acts.notes, isEmpty);
      expect(r.w.cards.cards, isEmpty);
    });

    go('马上就好的、很久以前录的补传上来：不打扰', (t) {
      final quick = done(t, before: (r) => r.w.host.front = false);
      expect(quick.w.acts.notes, isEmpty);
      expect(quick.w.cards.cards, isEmpty);
      final late = Rig(t);
      late.w.host.front = false;
      late.ear.took = const Duration(seconds: 20);
      late.clip.add(old, start: DateTime(2026, 11, 20, 9));
      late
        ..up()
        ..wait(const Duration(minutes: 2));
      expect(late.row(old).stage, RecStage.ready);
      expect(late.w.acts.notes, isEmpty);
      expect(late.w.cards.cards, isEmpty);
    });
  });

  group('重启', () {
    go('清单坏了：翻目录找回来；某一条坏了不影响别的', (t) {
      var r = done(t, before: (r) => r.clip.add(old, start: DateTime(2026, 11, 20, 9)));
      r.w.store.files['rec/index.json'] = utf8.encode('{坏');
      r.w.store.files['rec/$old/meta.json'] = utf8.encode('[]');
      r = r.restart();
      expect([for (final x in r.api.rows.value) x.id], [kId]);
      expect(r.text(), hasLength(3));
      r = r.restart();
      expect(r.has(kId), isTrue, reason: '重建的清单存下来了');
    });

    go('有一条一时读不出来：不从清单里划掉，下次打开又有了', (t) {
      var r = done(t, before: (r) => r.clip.add(old, start: DateTime(2026, 11, 20, 9)));
      final meta = r.w.store.files.remove('rec/$old/meta.json')!;
      r = r.restart();
      expect([for (final x in r.api.rows.value) x.id], [kId]);
      r
        ..run(() => r.m.port.save(item('m261126-1400-0001', ERecKind.memo), body: '又写了一次清单'))
        ..w.store.files['rec/$old/meta.json'] = meta;
      r = r.restart();
      expect(r.has(old), isTrue);
      expect(r.text(old), hasLength(3));
    });

    go('一时读不出来的那条，背夹又提到它：先再读一次，不拿空的盖掉原来的', (t) {
      var r = done(t);
      r.run(() => r.api.rename(kId, '我起的名字'));
      final meta = r.w.store.files.remove('rec/$kId/meta.json')!;
      r = r.restart();
      expect(r.api.rows.value, isEmpty);
      r.w.store.files['rec/$kId/meta.json'] = meta;
      r
        ..up()
        ..wait();
      expect((r.row().title, r.row().stage), ('我起的名字', RecStage.ready));
      expect(r.text(), hasLength(3));
      expect(r.fetched, isEmpty, reason: '声音都在，不用重取');
      expect(r.ear.got, isEmpty, reason: '也不用重转');
      r.run(() => r.api.remove(kId));
      expect(jsonDecode(utf8.decode(r.w.store.files['rec/index.json']!)), {'ids': <String>[]});
    });

    go('真坏了的那条：背夹上还有就从头来，删了以后清单里也不留', (t) {
      var r = done(t);
      r.w.store.files['rec/$kId/meta.json'] = utf8.encode('[]');
      r = r.restart();
      expect(r.api.rows.value, isEmpty);
      r.clip[kId].state = ERecState.saved;
      r
        ..up()
        ..wait();
      expect(r.row().stage, RecStage.ready);
      r.run(() => r.api.remove(kId));
      expect(jsonDecode(utf8.decode(r.w.store.files['rec/index.json']!)), {'ids': <String>[]});
    });

    go('几百条记录：一次只读十几条，一条都不少', (t) {
      final r = done(t);
      final meta = r.w.store.files['rec/$kId/meta.json']!, s = Narrow(MemStore());
      final ids = [for (var i = 0; i < 600; i++) 'r261126-${'$i'.padLeft(4, '0')}-0001'];
      for (final id in ids) {
        s.m.files['rec/$id/meta.json'] = meta;
      }
      s.m.files['rec/index.json'] = utf8.encode(jsonEncode({'ids': ids}));
      final w = FakeWorld(real: {'records'});
      final m = RecModule(
        Kernel(host: w.host, hub: w.hub, store: s)
          ..clip = w.bus
          ..trace = w.trace
          ..agenda = w.agenda
          ..cards = w.cards
          ..today = w.today
          ..acts = w.acts
          ..todos = w.todos,
      );
      unawaited(m.start());
      t.elapse(const Duration(seconds: 1));
      expect(m.api.rows.value, hasLength(600));
      expect(s.most, lessThanOrEqualTo(16));
    });

    go('第一次打开手机就满着：照样起得来，腾出地方以后一切正常', (t) {
      var r = Rig(t, set: (w) => w.store.broken = true);
      expect(r.api.rows.value, isEmpty);
      r.w.store.broken = false;
      r.clip.add(kId);
      r
        ..up()
        ..wait();
      expect(r.row().stage, RecStage.ready);
      r = r.restart();
      expect(r.has(kId), isTrue);
    });

    go('删到一半断电：接着删完，不会又冒出来', (t) {
      var r = done(t);
      final files = {...r.w.store.files};
      r.run(() => r.api.remove(kId));
      // 记了一笔，文件还没删。
      files['rec/gone.json'] = r.w.store.files['rec/gone.json']!;
      r.w.store.files
        ..clear()
        ..addAll(files);
      r = r.restart();
      expect(r.has(kId), isFalse);
      expect(r.w.store.files.keys.where((f) => f.startsWith('rec/$kId/')), isEmpty);
    });

    go('全文文件没了：重新转，不停在半路', (t) {
      var r = Rig(t);
      r.ear.says = {1: '这句话说得足够长，值得请大模型来写三句话。', 2: '后面还有一句也不短，凑够三十个字。'};
      r.clip.add(kId);
      r.chat.took = const Duration(hours: 1);
      r
        ..up()
        ..wait(const Duration(seconds: 5));
      expect(r.row().stage, RecStage.summarizing);
      r.w.store.files.removeWhere((f, _) => f.contains('/text_') || f.contains('/stt_'));
      r = r.restart();
      r.wait(const Duration(minutes: 3));
      expect(r.row().stage, RecStage.ready);
      expect(r.text(), hasLength(2));
    });
  });

  go('清空：列表、今天页、播放都没了；路上的识别结果不再写回来；之后照常能用', (t) {
    final r = done(t);
    r.ear.took = const Duration(seconds: 5);
    r.clip.add('r261126-1350-0009', start: DateTime(2026, 11, 26, 13, 50));
    r
      ..sync()
      ..push(PushRecEvt(rec: r.clip['r261126-1350-0009'].item))
      ..wait(const Duration(seconds: 1));
    expect(r.row('r261126-1350-0009').stage, RecStage.transcribing);
    unawaited(r.api.play(kId));
    r.wait(const Duration(seconds: 1));
    r.bus.down();
    r.run(r.m.wipe);
    r.w.store.files.clear();
    expect(r.api.rows.value, isEmpty);
    expect(r.api.player.value, isNull);
    expect(r.w.today.cards, isEmpty);
    r.wait(const Duration(minutes: 10));
    expect(r.w.store.files.keys.where((f) => f.startsWith('rec/')), isEmpty);
    expect(r.api.rows.value, isEmpty);
    r
      ..up()
      ..wait(const Duration(minutes: 1));
    expect(r.api.rows.value, hasLength(2));
  });

  test('埋点只有编号和原因名，没有标题、人名、原话', () {
    fakeAsync((t) {
      final r = done(t);
      r
        ..run(() => r.api.renameSpeaker(kId, 1, '王敏').then((_) {}, onError: (_) {}))
        ..run(() => r.api.acceptTodos(kId, [0]))
        ..run(() => r.api.redo(kId))
        ..wait();
      expect(r.w.trace.steps, isNotEmpty);
      for (final s in r.w.trace.steps) {
        expect(s.s ?? '', matches(RegExp(r'^[A-Za-z0-9_.-]*$')), reason: s.step);
      }
      expect(
        {for (final s in r.w.trace.steps) s.step},
        containsAll([
          TraceName.recFetch, TraceName.recGot, TraceName.recStt, TraceName.recText, //
          TraceName.recSum, TraceName.recTodo, TraceName.recShow,
        ]),
      );
    });
  });

  test('文案不用换掉的旧词', () {
    final bad = RegExp('小光|工牌|约车|AI ?代接|云端大脑|手机端|设备端|同步失败|请稍后重试');
    for (final f in Directory('lib/src/rec').listSync().whereType<File>()) {
      for (final (i, l) in f.readAsLinesSync().indexed) {
        if (l.trimLeft().startsWith('//')) continue;
        expect(l, isNot(matches(bad)), reason: '${f.path}:${i + 1}');
      }
    }
  });
}

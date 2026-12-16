/// 对账和取声音：背夹有而手机没有的、缺哪几段，断线、断电、对不上、空间不够怎么办。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  go('连上以后：新的先取，核对过、存了盘才说收到；同时只取一个文件', (t) {
    final r = Rig(t);
    r.clip
      ..add('r261125-0900-00a1', start: DateTime(2026, 11, 25, 9))
      ..add(kId);
    var now = 0, most = 0;
    r.bus.onFetch = (src, id, file, on, cancel) async {
      most = ++now > most ? now : most;
      await Future<void>.delayed(const Duration(seconds: 3));
      now--;
      return r.clip.files['${src.wire}/$id/$file']!;
    };
    r.bus.on_<RecAckReq>((q) {
      final f = r.w.store.files['rec/${q.id}/seg_${'${q.seg}'.padLeft(4, '0')}.opus'];
      expect(f, isNotNull, reason: '还没存盘就说收到了');
      expect(crc32(f!), q.crc32);
      r.clip[q.id].acked.add(q.seg);
      return RecAckRsp(acked: r.clip[q.id].acked.length);
    });
    r
      ..up()
      ..wait(const Duration(seconds: 20));
    expect(r.fetched, [
      'rec/$kId/seg_0001',
      'rec/$kId/seg_0002',
      'rec/r261125-0900-00a1/seg_0001',
      'rec/r261125-0900-00a1/seg_0002',
    ]);
    expect(most, 1);
    expect(r.clip[kId].acked, {1, 2});
    expect(r.row().audio, EAudioWhere.both);
    expect([for (final x in r.api.rows.value) x.id], [kId, 'r261125-0900-00a1']);
    expect(r.w.bus.busyBy, isEmpty, reason: '取完了就别再占着连接');
  });

  go('第二次连上：都有了就什么也不取，也不再确认', (t) {
    final r = Rig(t);
    r.clip.add(kId);
    r
      ..up()
      ..wait();
    r.bus
      ..down()
      ..log.clear()
      ..fetched.clear();
    r
      ..up()
      ..wait();
    expect(r.fetched, isEmpty);
    expect([for (final q in r.bus.log) q.op], ['rec_list']);
  });

  go('传到一半断了：连上以后只取没拿到的那段', (t) {
    final r = Rig(t);
    r.clip.add(kId, segs: 3);
    r.bus.onFetch = (src, id, file, on, cancel) async {
      await Future<void>.delayed(const Duration(seconds: 2));
      if (!r.bus.ready.value) throw BrainError.noClip;
      return r.clip.files['${src.wire}/$id/$file']!;
    };
    r
      ..up()
      ..wait(const Duration(seconds: 3));
    expect(r.clip[kId].acked, {1});
    expect(r.row().stage, RecStage.fetching);
    expect(r.row().pct, 33);
    r.bus.down();
    r.wait(const Duration(minutes: 3));
    expect((r.row().stage, r.row().status), (RecStage.onClip, '还在背夹上，连上后自动传'));
    r
      ..up()
      ..wait();
    expect(r.fetched, [
      for (final n in [1, 2, 2, 3]) 'rec/$kId/seg_000$n',
    ]);
    expect(r.clip[kId].acked, {1, 2, 3});
  });

  go('App 在传的时候被杀：重开后取过的不再取，没来得及说收到的补上', (t) {
    var r = Rig(t);
    r.clip.add(kId, segs: 3);
    r.bus.on_<RecAckReq>((q) => throw clipNo(ClipErr.timeout));
    r
      ..up()
      ..wait(const Duration(milliseconds: 20));
    expect(r.clip[kId].acked, isEmpty);
    r = r.restart();
    final had = r.w.store.files.keys.where((f) => f.endsWith('.opus')).length;
    expect(had, 1);
    r
      ..up()
      ..wait();
    expect(r.fetched, ['rec/$kId/seg_0002', 'rec/$kId/seg_0003']);
    expect(r.clip[kId].acked, {1, 2, 3});
    expect(r.row().stage, RecStage.ready);
  });

  go('传过来对不上：不说收到，当场重取；一直对不上就放一放再来', (t) {
    final r = Rig(t);
    r.clip.add(kId, segs: 1);
    final good = r.clip.files['rec/$kId/seg_0001']!;
    final bad = Uint8List.fromList(good)..[good.length - 1] ^= 1;
    var times = 0;
    r.bus.onFetch = (_, _, _, _, _) async => ++times < 5 ? bad : good;
    r
      ..up()
      ..wait(const Duration(seconds: 5));
    expect(times, 3);
    expect(r.clip[kId].acked, isEmpty);
    expect(r.w.store.files.keys.where((f) => f.endsWith('.opus')), isEmpty);
    expect((r.row().stage, r.row().status), (RecStage.onClip, '传过来的声音对不上，等会儿再传。'));
    expect(r.detail().fix, Fix.retry);
    expect(
      [
        for (final s in r.w.trace.steps)
          if (s.step == TraceName.recFetch) (s.ok, s.a, s.c, s.s),
      ],
      [(false, 1, 1, 'bad_hash'), (false, 1, 2, 'bad_hash'), (false, 1, 3, 'bad_hash')],
    );
    r.wait(const Duration(seconds: 70));
    expect(times, 5);
    expect(r.clip[kId].acked, {1});
    expect(r.row().stage, RecStage.ready);
  });

  go('段表说有、文件却没了：再问一遍还这样就跳过，别的照常整理', (t) {
    final r = Rig(t);
    r.clip
      ..add(kId, segs: 3)
      ..files.remove('rec/$kId/seg_0002');
    r
      ..up()
      ..wait();
    expect(r.fetched.where((f) => f.endsWith('2')), hasLength(2));
    expect(r.bus.sent<RecGetReq>(), hasLength(2));
    expect(r.row().stage, RecStage.ready);
    expect(r.text(), ['第 1 段。', '第 3 段。']);
    expect(r.detail().engine, '百炼 · 按段识别 · 有 1 段没转成文字');
  });

  go('同一条推送来两次：记录一条、声音取一次、标记一个', (t) {
    final r = Rig(t)..up();
    final c = r.clip.add(kId, segs: 1);
    r.sync();
    const mark = RecMark(ms: 1000, kind: EMarkKind.mark);
    for (var i = 0; i < 2; i++) {
      expect(r.push(PushRecEvt(rec: c.item)), isTrue);
      expect(r.push(PushRecSeg(id: kId, seg: c.segs.first)), isTrue);
      expect(r.push(const PushRecMark(id: kId, mark: mark)), isTrue);
    }
    r.wait();
    expect(r.api.rows.value, hasLength(1));
    expect(r.fetched, hasLength(1));
    expect(r.row().marks, 1);
    expect(r.ear.got, [1]);
  });

  go('正在录：封好一段取一段、转一段，录完对一遍段表再总结', (t) {
    final r = Rig(t)..up();
    final c = r.clip.add(kId, segs: 0)..state = ERecState.recording;
    r.push(PushRecEvt(rec: c.item));
    expect((r.row().stage, r.row().status), (RecStage.recording, '正在录'));
    for (var n = 1; n <= 3; n++) {
      final s = r.clip.seal(c);
      r.sync();
      r
        ..push(PushRecSeg(id: kId, seg: s))
        ..wait(const Duration(seconds: 60));
      expect(r.ear.got.last, n, reason: '不等录完就转');
      expect(r.row().stage, RecStage.recording);
    }
    expect(r.w.hub.chat, isNotNull);
    expect(r.meta()['sum'], 0, reason: '没录完不总结');
    // 最后一段的推送路上丢了：停了以后对段表补上。
    r.clip.seal(c, packets: 200);
    c.state = ERecState.saved;
    r.sync();
    r
      ..push(PushRecEvt(rec: c.item))
      ..wait();
    expect(r.fetched, hasLength(4));
    expect(r.row().stage, RecStage.ready);
    expect(r.row().dur, const Duration(seconds: 192));
    expect(r.text(), ['第 1 段。', '第 2 段。', '第 3 段。', '第 4 段。']);
  });

  go('录到一半手机才起来：前面封好的几段补取，不等它录完', (t) {
    final r = Rig(t);
    final c = r.clip.add(kId, segs: 3)..state = ERecState.recording;
    r
      ..up()
      ..wait();
    expect(r.fetched, hasLength(3));
    expect(r.row().stage, RecStage.recording);
    // 中间漏了一条推送：看到缺号就再问。
    r.clip.seal(c);
    final s = r.clip.seal(c);
    r.sync();
    r
      ..push(PushRecSeg(id: kId, seg: s))
      ..wait();
    expect(r.fetched, hasLength(5));
  });

  go('背夹先说存好了却一段都没有，过后又说在录、真存好了：照样取全、整理出来', (t) {
    // 盘一时写不进去时背夹会先替录音收了尾（docs/交接/core-rec.md）。手机问的时候它可能还说在录，也可能已经存好了。
    for (final late in [false, true]) {
      final r = Rig(t)..up();
      final c = r.clip.recs[kId] = OnClip(kId, start: 1795671000)..state = ERecState.saved;
      r
        ..push(PushRecEvt(rec: c.item))
        ..wait();
      expect((r.row().stage, r.row().status), (RecStage.failed, '这场没录到声音'));
      expect(c.st, 'failed no_audio');

      final again = (c..state = ERecState.recording).item;
      r.clip
        ..seal(c)
        ..seal(c);
      if (late) c.state = ERecState.saved;
      r
        ..sync()
        ..push(PushRecEvt(rec: again))
        ..wait();
      if (!late) {
        expect(r.row().stage, RecStage.recording);
        c.state = ERecState.saved;
      }
      r
        ..push(PushRecEvt(rec: c.item))
        ..wait();
      expect(r.row().stage, RecStage.ready);
      expect(r.text(), ['第 1 段。', '第 2 段。']);
      expect(c.acked, {1, 2});
      expect(c.st, 'ready');
    }
  });

  go('四小时 240 段：翻四页，每段取一次、确认一次，写盘次数不跟着段数平方涨', (t) {
    final r = Rig(t);
    r.clip.add(kId, segs: 240, packets: 100);
    r
      ..up()
      ..wait(const Duration(minutes: 5));
    expect([for (final q in r.bus.sent<RecGetReq>()) q.segFrom], [null, 61, 121, 181]);
    expect(r.fetched.toSet(), hasLength(240));
    expect(r.fetched, hasLength(240));
    expect(r.bus.sent<RecAckReq>(), hasLength(240));
    expect(r.ear.got, hasLength(240));
    expect(r.ear.most, 2, reason: '最多两段一起识别');
    expect(r.row().stage, RecStage.ready);
    expect(r.w.store.writes, lessThan(240 * 8));
    expect(r.clip[kId].pages.length, 20);
  });

  go('只在 Wi-Fi 下传：没连 Wi-Fi 先放着，连上自己开始；点了取就不管', (t) {
    final r = Rig(t, set: (w) => w.host.wifi = null);
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.wifi);
    r.clip
      ..add(kId)
      ..add('r261125-0900-00a1', start: DateTime(2026, 11, 25, 9));
    r
      ..up()
      ..wait();
    expect(r.fetched, isEmpty);
    expect((r.row().stage, r.row().status), (RecStage.onClip, '等手机连上 Wi-Fi 再传'));
    r
      ..run(() => r.api.fetchAudio('r261125-0900-00a1'))
      ..wait(const Duration(seconds: 2));
    expect(r.fetched, hasLength(2));
    r.w.host.wifi = 'Home';
    r.wait(const Duration(seconds: 35));
    expect(r.fetched, hasLength(4));
  });

  go('手动传：不点不取；背夹上关了自动同步也一样', (t) {
    final r = Rig(t);
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    r.clip.add(kId);
    r
      ..up()
      ..wait();
    expect(r.fetched, isEmpty);
    expect(r.row().status, '还在背夹上，点一下再传');
    r.w.k.prefs.value = const Prefs();
    r.wait();
    expect(r.fetched, hasLength(2));

    final s = Rig(t);
    s.bus.settings.value = const ClipSettings(cloudOk: true, recSync: false);
    s.clip.add(kId);
    s
      ..up()
      ..wait();
    expect(s.fetched, isEmpty);
    expect(s.row().status, '还在背夹上，点一下再传');
  });

  go('盘借给了电脑：说清楚在等什么，弹出后接着传', (t) {
    final r = Rig(t);
    r.clip.add(kId);
    final st = fakeState();
    r
      ..up(st.copyWith(fs: st.fs.copyWith(st: EFsState.usb)))
      ..wait();
    expect(r.fetched, isEmpty);
    expect((r.row().status, r.row().level), ('录音盘正借给电脑用，弹出后接着传', Level.warn));
    expect(r.bus.sent<RecGetReq>(), isEmpty, reason: '段表在盘上，这时问了也答不上来');
    r.push(PushFsEvt(info: st.fs.copyWith(st: EFsState.busy)));
    expect(r.row().status, '背夹正在检查录音盘，好了接着传');
    r
      ..push(PushFsEvt(info: st.fs))
      ..wait();
    expect(r.fetched, hasLength(2));
    expect(r.row().stage, RecStage.ready);
  });

  go('传到一半盘借走了：这一段不算它的错，弹出后马上接着传，不等到点', (t) {
    final r = Rig(t);
    r.clip.add(kId);
    final fs = fakeState().fs;
    // 第一段传到手机了，确认还没发出去盘就走了；推送比报错晚到一步。
    r.bus.onFetch = (src, id, file, _, _) async {
      r.clip.away = true;
      return r.clip.files['${src.wire}/$id/$file']!;
    };
    r
      ..up()
      ..wait(const Duration(seconds: 1));
    expect(r.row().stage, RecStage.onClip);
    expect(r.clip[kId].acked, isEmpty);
    r
      ..push(PushFsEvt(info: fs.copyWith(st: EFsState.usb)))
      ..wait(const Duration(hours: 3));
    expect(r.row().status, '录音盘正借给电脑用，弹出后接着传');
    final asked = r.bus.sent<RecAckReq>().length;
    r.wait(const Duration(hours: 3));
    expect(r.bus.sent<RecAckReq>(), hasLength(asked), reason: '盘不在，不去反复问');
    r.clip.away = false;
    r.bus.onFetch = null;
    r
      ..push(PushFsEvt(info: fs))
      ..wait();
    expect(r.clip[kId].acked, {1, 2});
    expect(r.row().stage, RecStage.ready);
  });

  go('录音盘一读就坏、坏了又自己好：照样隔一会儿才再试，不一直去读坏掉的地方', (t) {
    final r = Rig(t);
    r.clip.add(kId, segs: 1);
    final fs = fakeState().fs;
    r.bus.onFetch = (_, _, _, _, _) async {
      // 背夹先回读不出来，再说盘坏了，重挂一次又说好了。
      Timer(const Duration(milliseconds: 100), () async {
        for (final st in [EFsState.fault, EFsState.ok]) {
          await r.bus.push(PushFsEvt(info: fs.copyWith(st: st)));
        }
      });
      throw clipNo(ClipErr.io);
    };
    r
      ..up()
      ..wait(const Duration(seconds: 50));
    expect(r.fetched, hasLength(1));
    expect(r.row().level, Level.warn);
    r.wait(const Duration(seconds: 20));
    expect(r.fetched, hasLength(2));
    r.push(PushFsEvt(info: fs.copyWith(st: EFsState.fault)));
    expect(r.row().status, '背夹的录音盘读不出来，去「存储」看看');
  });

  go('手机存不下：不说收到、不丢，过一会儿自己再来', (t) {
    final r = Rig(t);
    r.clip.add(kId, segs: 1);
    // 段表存住了，声音存不下。
    r.bus.onFetch = (src, id, file, _, _) async {
      r.w.store.broken = true;
      return r.clip.files['${src.wire}/$id/$file']!;
    };
    r
      ..up()
      ..wait();
    expect(r.clip[kId].acked, isEmpty);
    expect(r.row().status, '录音存不进手机，等会儿再试');
    r.bus.onFetch = null;
    r.w.store.broken = false;
    r.wait(const Duration(seconds: 70));
    expect(r.clip[kId].acked, {1});
    expect(r.row().stage, RecStage.ready);
  });

  go('手机一开始就满着：清单后来补上，重启以后记录还在', (t) {
    var r = Rig(t)..up();
    final c = r.clip.add(kId, segs: 1);
    r.sync();
    r.w.store.broken = true;
    expect(r.push(PushRecEvt(rec: c.item)), isFalse, reason: '没存住就不回收到，背夹会重发');
    r.wait();
    expect(r.row().status, '手机存不下了，清出一些空间再试。');
    expect(r.clip[kId].acked, isEmpty);
    r.w.store.broken = false;
    r.wait(const Duration(seconds: 70));
    expect(r.clip[kId].acked, {1});
    r = r.restart();
    expect(r.has(kId), isTrue);
    expect(r.row().stage, RecStage.ready);
  });

  go('对账对到一半没对成：不用重连，过一会儿自己再对', (t) {
    final r = Rig(t);
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    for (var i = 1; i <= 15; i++) {
      r.clip.add('r2611${'$i'.padLeft(2, '0')}-0900-0001', start: DateTime(2026, 11, i, 9));
    }
    var n = 0;
    r.clip.onListed = (_) => ++n == 2 ? throw clipNo(ClipErr.busy) : null;
    r.up();
    expect(r.api.rows.value, hasLength(10));
    r.wait(const Duration(seconds: 70));
    expect(r.api.rows.value, hasLength(15));
    final asked = r.bus.sent<RecListReq>().length;
    r.wait(const Duration(hours: 1));
    expect(r.bus.sent<RecListReq>(), hasLength(asked));
  });

  go('手机满了也删得掉记录', (t) {
    var r = Rig(t);
    r.clip.add(kId, segs: 1);
    r
      ..up()
      ..wait();
    r.bus.down();
    r.w.store.broken = true;
    expect(r.bad(() => r.api.remove(kId)).code, 'phone_store');
    expect(r.has(kId), isFalse);
    expect(r.w.store.files.keys.where((f) => f.startsWith('rec/$kId/')), isEmpty);
    r.w.store.broken = false;
    r = r.restart();
    expect(r.has(kId), isFalse);
  });

  go('在背夹上删了：手机上的纪要留着，写明背夹上已删', (t) {
    final r = Rig(t);
    final c = r.clip.add(kId);
    r
      ..up()
      ..wait();
    r.clip.recs.remove(kId);
    c.state = ERecState.trashed;
    r
      ..push(PushRecEvt(rec: c.item))
      ..wait();
    expect(r.row().audio, EAudioWhere.phone);
    expect(r.detail().engine, contains('背夹上已删'));
    expect(r.text(), hasLength(2));
    // 又在背夹的「最近删除」里找了回来。
    r.clip.recs[kId] = c..state = ERecState.ready;
    r.push(PushRecEvt(rec: c.item));
    expect(r.row().audio, EAudioWhere.both);
    expect(r.detail().engine, isNot(contains('背夹上已删')));
  });

  go('还没取过来就在背夹上删了：什么都没留下的不列着；刚开录就扔掉的也一样', (t) {
    final r = Rig(t);
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    final c = r.clip.add(kId);
    r.up();
    expect(r.has(kId), isTrue);
    r.push(PushRecEvt(rec: c.item.copyWith(state: ERecState.deleted)));
    expect(r.has(kId), isFalse);
    expect(r.w.store.files.keys.where((f) => f.startsWith('rec/$kId/')), isEmpty);
    // 加过备注的留着：那是他自己说的话，别处没有了。
    const noted = 'r261126-1300-0003';
    final n = r.clip.add(noted);
    r
      ..push(PushRecEvt(rec: n.item))
      ..run(() => r.m.port.note(noted, const Duration(seconds: 5), '回头确认报价'))
      ..push(PushRecEvt(rec: n.item.copyWith(state: ERecState.deleted)));
    expect(r.detail(noted).marks.single.text, '回头确认报价');
    expect(r.row(noted).audio, EAudioWhere.none);

    r.w.k.prefs.value = const Prefs();
    final d = r.clip.add('r261126-1401-0002', segs: 1)..state = ERecState.recording;
    r.sync();
    r
      ..push(PushRecEvt(rec: d.item))
      ..push(PushRecSeg(id: d.id, seg: d.segs.first))
      ..wait();
    expect(r.fetched, hasLength(1));
    r.push(PushRecEvt(rec: d.item.copyWith(state: ERecState.deleted)));
    expect(r.has(d.id), isFalse);
    expect(r.w.store.files.keys.where((f) => f.startsWith('rec/${d.id}/')), isEmpty);
  });

  go('断开时在背夹上删的：重新对一遍就知道；盘不在时列表是空的，不能当成全删了', (t) {
    final r = Rig(t);
    r.clip
      ..add(kId)
      ..add('r261125-0900-00a1', start: DateTime(2026, 11, 25, 9));
    r
      ..up()
      ..wait();
    r.bus.down();
    final had = {...r.clip.recs};
    r.clip.recs.clear();
    r.wait(const Duration(hours: 25));
    r
      ..up(fakeState(sd: false))
      ..wait();
    expect(r.row().audio, EAudioWhere.both);
    r.bus.down();
    r.clip.recs[kId] = had[kId]!;
    r.wait(const Duration(hours: 25));
    r
      ..up(fakeState())
      ..wait();
    expect(r.row().audio, EAudioWhere.both);
    expect(r.row('r261125-0900-00a1').audio, EAudioWhere.phone);
  });

  go('在手机上删：连着马上说，没连着先记下，重启了也不忘；路上的旧消息不会把它带回来', (t) {
    var r = Rig(t);
    final c = r.clip.add(kId);
    r
      ..up()
      ..wait()
      ..run(() => r.api.remove(kId));
    expect(r.clip.trash, [kId]);
    expect(r.has(kId), isFalse);
    expect(r.w.store.files.keys.where((f) => f.startsWith('rec/$kId/')), isEmpty);
    r.push(PushRecEvt(rec: c.item));
    expect(r.has(kId), isFalse);

    final d = r.clip.add('r261126-1200-0003', start: DateTime(2026, 11, 26, 12));
    r.sync();
    r
      ..push(PushRecEvt(rec: d.item))
      ..wait();
    r.bus.down();
    r.run(() => r.api.remove(d.id));
    expect(r.clip.trash, [kId]);
    r = r.restart();
    expect(r.has(d.id), isFalse);
    r
      ..up()
      ..wait();
    expect(r.clip.trash, [kId, d.id]);
    expect(r.has(d.id), isFalse);
    // 过了一阵，用户在背夹上把它找了回来：重新收。
    r.wait(const Duration(minutes: 5));
    r.clip.recs[d.id] = d;
    r
      ..push(PushRecEvt(rec: d.item))
      ..wait();
    expect((r.row(d.id).stage, r.row(d.id).status), (RecStage.onClip, '以前整理过，内容在背夹上'));
  });

  go('录的时候背夹没对过时：是这次开机录的就倒推时间，推不出来就不写', (t) {
    final r = Rig(t);
    r.clip.add('r0-1-00aa')
      ..clock = false
      ..start = 20;
    r.clip.add('r0-9-00bb')
      ..clock = false
      ..start = 20;
    unawaited(r.bus.push(fakeState()));
    r
      ..up()
      ..wait();
    // 背夹开机 60 秒，这条是开机后第 20 秒录的。
    expect(r.row('r0-1-00aa').start, DateTime(2026, 11, 26, 13, 59, 20));
    expect(r.row('r0-9-00bb').start, isNull);
    expect(r.row('r0-9-00bb').title, '录音', reason: '背夹那时的钟不准，它写的日子不能信');
    // 对上时以后背夹改好了开始时间，以它的为准。
    r.clip['r0-9-00bb']
      ..clock = true
      ..start = toSec(DateTime(2026, 11, 25, 8));
    r.push(PushRecEvt(rec: r.clip['r0-9-00bb'].item));
    expect(r.row('r0-9-00bb').start, DateTime(2026, 11, 25, 8));
  });

  go('别的手机整理过的：不自动花流量和识别的钱，点了才取', (t) {
    final r = Rig(t);
    r.clip.add(kId).state = ERecState.ready;
    r
      ..up()
      ..wait();
    expect(r.fetched, isEmpty);
    expect(r.ear.got, isEmpty);
    expect((r.row().stage, r.row().status), (RecStage.onClip, '以前整理过，内容在背夹上'));
    expect(r.bus.sent<RecStatePutReq>(), isEmpty, reason: '背夹上那份是好的，别去动');
    r
      ..run(() => r.api.retry(kId))
      ..wait();
    expect(r.row().stage, RecStage.ready);
    expect(r.ear.got, [1, 2]);
    expect(r.clip[kId].text, '第 1 段。|第 2 段。');
  });

  go('翻页时上一页最后那条刚好被删：从头再翻，不漏', (t) {
    final r = Rig(t);
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    for (var i = 1; i <= 15; i++) {
      r.clip.add('r2611${'$i'.padLeft(2, '0')}-0900-0001', start: DateTime(2026, 11, i, 9));
    }
    r.clip.onListed = (rsp) => r.clip.recs.remove(rsp.next == 'r261106-0900-0001' ? rsp.next : null);
    r
      ..up()
      ..wait();
    expect(
      [for (final q in r.bus.sent<RecListReq>()) q.cursor],
      [null, 'r261106-0900-0001', null, 'r261105-0900-0001'],
    );
    expect(
      [for (final x in r.api.rows.value) x.start!.day],
      [15, 14, 13, 12, 11, 10, 9, 8, 7, 5, 4, 3, 2, 1],
    );
  });

  go('乱写的内容：编号不合法的不收，时长、段表离谱的不照做', (t) {
    final r = Rig(t)..up();
    final ok = r.clip.add(kId, segs: 1);
    for (final id in ['../../etc/passwd', 'r/..', '', 'x261126-1330-7f3a', 'r' * 60]) {
      expect(r.push(PushRecEvt(rec: ok.item.copyWith(id: id))), isTrue);
    }
    expect(r.api.rows.value, isEmpty);
    r
      ..push(
        PushRecEvt(
          rec: ok.item.copyWith(
            durMs: 1 << 40,
            title: '很长' * 500,
            start: 99999999999,
            state: ERecState.recording,
            segs: 0,
          ),
        ),
      )
      ..push(
        const PushRecMark(
          id: kId,
          mark: RecMark(ms: -5, kind: EMarkKind.mark),
        ),
      )
      ..push(
        PushRecMark(
          id: kId,
          mark: RecMark(ms: 5, kind: EMarkKind.note, text: '备注' * 900),
        ),
      );
    for (final s in const [
      RecSegment(n: 0, t0Ms: 0, durMs: 60000, bytes: 100, crc32: 1),
      RecSegment(n: 9999, t0Ms: 0, durMs: 60000, bytes: 100, crc32: 1),
      RecSegment(n: 1, t0Ms: -1, durMs: 60000, bytes: 100, crc32: 1),
      RecSegment(n: 1, t0Ms: 0, durMs: 60000, bytes: 1 << 40, crc32: 1),
    ]) {
      r.push(PushRecSeg(id: kId, seg: s));
    }
    final row = r.row();
    expect(row.dur, const Duration(hours: 8));
    expect(row.start, isNull);
    expect(row.title.length, lessThanOrEqualTo(Lim.titleMax));
    expect(row.marks, 0);
    expect(r.meta()['segs'], isNull);
    expect((r.meta()['marks'] as List).single['text'].toString().length, lessThanOrEqualTo(Lim.lineMax ~/ 3));
  });

  go('解绑：背夹上的声音当没有了，手机上的纪要还在；没拿到声音的不留空壳', (t) {
    final r = Rig(t);
    r.clip.add(kId);
    r
      ..up()
      ..wait();
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    final d = r.clip.add('r261126-1200-0003', start: DateTime(2026, 11, 26, 12));
    r.push(PushRecEvt(rec: d.item));
    expect(r.has(d.id), isTrue);
    r.run(r.m.unbound);
    expect(r.row().audio, EAudioWhere.phone);
    expect(r.text(), hasLength(2));
    expect(r.has(d.id), isFalse);
  });

  go('手机时间往回跳：放着的不会等上几年', (t) {
    final r = Rig(t);
    r.clip.add(kId, segs: 1);
    var down = true;
    r.bus.onFetch = (src, id, file, _, _) async {
      if (down) throw clipNo(ClipErr.io);
      return r.clip.files['${src.wire}/$id/$file']!;
    };
    r
      ..up()
      ..wait();
    expect(r.row().status, '背夹回了 io。');
    down = false;
    r.w.skew = const Duration(days: -400);
    r.wait(const Duration(seconds: 70));
    expect(r.clip[kId].acked, {1});
  });
}

/// 假背夹自己：别人要拿它开发，至少每个操作都答得出来，存进去的读得回来。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'ops.dart';
import 'rig.dart';

void main() {
  final samples = jsonDecode(File('../../protocol/fixtures/messages.json').readAsStringSync()) as Map<String, dynamic>;

  for (final o in (samples['ops'] as List<dynamic>).cast<Map<String, dynamic>>()) {
    if (o['op'] case 'hello' || 'auth') continue;
    test('答得出 ${o['op']}', () => inFake((t) async {
      final r = Rig(t), c = await r.up();
      r.clip.addRec(id: 'x');
      for (final k in ['req_min', 'req_full']) {
        final q = kOps[o['op']]!(o[k] as Map<String, dynamic>);
        try {
          await c.request(q);
        } on ClipError catch (e) {
          expect(e.kind, ClipErrKind.refused);
          expect(
            e.code,
            anyOf(ClipErr.notFound, ClipErr.denied, ClipErr.recording, ClipErr.badField, ClipErr.notSupported),
            reason: '$e',
          );
        }
      }
      expect(r.clip.calls.where((x) => x.op == o['op']), hasLength(2));
    }));
  }

  ClipEvent event(String id) => ClipEvent(id: id, title: '评审$id', start: 1765900800, end: 1765904400);

  test('分批同步：最后一批到了才换上，中途断了旧的还在', () => inFake((t) async {
    final r = Rig(t);
    var c = await r.up();
    Future<CalSyncRsp> put(int rev, {required List<String> ids, bool first = true, bool more = false}) =>
        c.request(CalSyncReq(rev: rev, full: true, first: first, more: more, events: ids.map(event).toList()));
    expect((await put(1, ids: ['a', 'b'])).n, 2);
    await put(2, ids: ['c'], more: true);
    r.clip.cut();
    expect((r.clip.events.keys.join(), r.clip.revs.cal), ('ab', 1));
    c = await r.up();
    await put(2, ids: ['c'], more: true);
    expect((await put(2, ids: ['d'], first: false)).n, 2);
    expect((r.clip.events.keys.join(), r.clip.revs.cal), ('cd', 2));
    await c.request(const CalSyncReq(rev: 3, full: false, first: true, more: false, events: [], del: ['c']));
    expect(r.clip.events.keys, ['d']);
  }));

  test('列表翻页不重不漏', () => inFake((t) async {
    final r = Rig(t), c = await r.up();
    for (var i = 0; i < 23; i++) {
      r.clip.addRec(id: 'r$i', seconds: 1, start: DateTime.utc(2026, 12, 1).add(Duration(hours: i)));
    }
    final got = <String>[];
    String? cursor;
    do {
      final p = await c.request(RecListReq(cursor: cursor, limit: 10));
      got.addAll(p.items.map((x) => x.id));
      cursor = p.next;
    } while (cursor != null);
    expect(got, [for (var i = 22; i >= 0; i--) 'r$i']);
  }));

  test('录一场：开始、打标记、看电平、停止、删除、找回', () => inFake((t) async {
    final r = Rig(t), c = await r.up();
    final got = <ClipPush>[];
    c.pushes.listen(got.add);
    await c.request(const TimeSetReq(epochMs: 1765900800000, tzMin: 480));
    final id = (await c.request(const RecCtlReq(do_: ERecDo.start, title: '周会'))).id!;
    expect(id, matches(r'^r\d{6}-\d{4}-[0-9a-f]{4}$'));
    await c.request(const RecWatchReq(on: true));
    await Future<void>.delayed(const Duration(milliseconds: 3500));
    await c.request(const RecCtlReq(do_: ERecDo.mark));
    await c.request(MarkPutReq(id: id, ms: 1000, kind: EMarkKind.mark, text: '这里要改'));
    await c.request(const RecCtlReq(do_: ERecDo.stop));
    await Future<void>.delayed(const Duration(seconds: 3));
    expect(got.whereType<PushRecLevel>(), hasLength(3));
    expect(got.whereType<PushRecSeg>().map((s) => s.seg.n), [1, 2]);
    expect(got.whereType<PushRecEvt>().map((e) => e.rec.state), [ERecState.recording, ERecState.saved]);
    final rec = await c.request(RecGetReq(id: id));
    expect((rec.rec.title, rec.marks.single.text), ('周会', '这里要改'));

    await c.request(RecRemoveReq(id: id));
    expect((await c.request(const FsListReq(kind: EFsKind.trash, limit: 10))).items.single.id, id);
    await c.request(FsRestoreReq(ids: [id]));
    expect((await c.request(const RecListReq(limit: 10))).items.single.id, id);
  }));

  test('自检：一项一项推，数目对得上', () => inFake((t) async {
    final r = Rig(t), c = await r.up();
    final got = <ClipPush>[];
    c.pushes.listen(got.add);
    final s = await c.request(const DiagStartReq(suite: EDiagSuite.quick));
    await Future<void>.delayed(const Duration(seconds: 1));
    final items = got.whereType<PushDiagItem>().toList(), done = got.whereType<PushDiagDone>().single;
    expect((items.length, items.every((i) => i.run == s.run)), (s.n, true));
    expect(done.pass + done.human, s.n);
  }));
}

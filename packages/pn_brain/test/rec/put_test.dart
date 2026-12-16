/// 告诉背夹：走到哪一步、三句话、全文的每一页、名字；背夹上转的待办、点的「再试」。
library;

import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/ids.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  /// 一段 [n] 句，够分好几页。
  SttResult many(int n, {String tail = ''}) => SttResult(
    '',
    sentences: [for (var i = 0; i < n; i++) SttSentence(i * 400, i * 400 + 300, '这是第$i句要紧的话$tail。')],
  );

  /// 整理好了的一条。
  Rig done(FakeAsync t, {int lines = 100, void Function(Rig r)? before}) {
    final r = Rig(t);
    r.ear.says = {1: many(lines)};
    r.clip.add(kId, segs: 1);
    before?.call(r);
    return r
      ..up()
      ..wait();
  }

  go('先说走到哪，再送三句话、每一页全文，最后才说好了；进度每 10% 说一次', (t) {
    final r = Rig(t);
    r.clip.add(kId, segs: 30, packets: 50);
    r.bus.onFetch = (src, id, file, on, cancel) async {
      await Future<void>.delayed(const Duration(milliseconds: 200));
      return r.clip.files['${src.wire}/$id/$file']!;
    };
    r
      ..up()
      ..wait(const Duration(minutes: 1));
    final said = r.bus.sent<RecStatePutReq>();
    final order = <ERecState>[];
    for (final q in said) {
      expect((q.pct ?? 0) % 10, 0);
      if (order.isEmpty || order.last != q.state) order.add(q.state);
    }
    expect(order.where((s) => s != ERecState.saved), [
      ERecState.uploading,
      ERecState.transcribing,
      ERecState.summarizing,
      ERecState.ready,
    ]);
    for (final s in [ERecState.uploading, ERecState.transcribing]) {
      final pct = [
        for (final q in said)
          if (q.state == s) q.pct!,
      ];
      expect(pct.length, inInclusiveRange(5, 10));
      expect(pct, [...pct]..sort());
    }
    final ops = [
      for (final q in r.bus.log)
        if (q is! RecAckReq) q.op,
    ];
    expect(ops.sublist(ops.indexOf('minutes_put')), [
      'minutes_put',
      'text_put',
      'text_put',
      'text_put',
      'rec_state_put',
    ]);
    expect(r.clip[kId].st, 'ready');
  });

  go('全文分页：一页最多 12 句，编号接着数，一条消息不超过 8 KB；太长的一句在逗号处切开', (t) {
    final r = done(
      t,
      lines: 100,
      before: (r) {
        r.ear.says = {
          1: SttResult(
            '',
            sentences: [
              ...many(60, tail: '，后面还跟着很长很长的一段说明${'解释' * 100}').sentences,
              SttSentence(30000, 59000, '没有停顿' * 250),
            ],
          ),
        };
      },
    );
    final pages = r.bus.sent<TextPutReq>();
    expect({for (final q in pages) q.pages}, {pages.length});
    expect([for (final q in pages) q.page], [for (var i = 0; i < pages.length; i++) i]);
    var n = 0, at = 0;
    for (final q in pages) {
      expect(q.items.length, lessThanOrEqualTo(12));
      expect(utf8.encode(jsonEncode(q.toJson())).length, lessThan(8192));
      for (final u in q.items) {
        expect(u.i, n++);
        expect(utf8.encode(u.text).length, lessThanOrEqualTo(Lim.bodyMax));
        expect(u.t0Ms, greaterThanOrEqualTo(at));
        at = u.t0Ms;
      }
    }
    expect(r.clip[kId].minutes!.nUtt, n);
    expect(r.clip[kId].minutes!.pages, pages.length);
    expect(r.detail().text, hasLength(n));
  });

  go('送到一半断了：连上从断的那一页接着送；App 被杀了也不从头', (t) {
    var r = Rig(t);
    r.ear.says = {1: many(150), 2: many(150)};
    r.clip.add(kId);
    var n = 0;
    r.clip.onPage = (_) {
      if (++n == 13) r.bus.down();
    };
    r
      ..up()
      ..wait();
    expect(r.clip[kId].pages, hasLength(13));
    expect(r.clip[kId].st, isNot('ready'));
    r = r.restart();
    r
      ..up()
      ..wait();
    final again = [for (final q in r.bus.sent<TextPutReq>()) q.page];
    expect(again, [for (var i = 10; i < 25; i++) i], reason: '十页存一次，最多重送十页');
    expect(r.clip[kId].pages, hasLength(25));
    expect(r.clip[kId].st, 'ready');
    expect(r.ear.got, isEmpty);
  });

  go('背夹要哪一页就马上补哪一页；没有的不理', (t) {
    final r = done(t);
    r.bus.log.clear();
    r.push(const PushTextNeed(id: kId, page: 3));
    expect([for (final q in r.bus.log) (q as TextPutReq).page], [3]);
    expect((r.bus.log.single as TextPutReq).rev, r.clip[kId].rev);
    r
      ..push(const PushTextNeed(id: kId, page: 99))
      ..push(const PushTextNeed(id: 'r000000-0000-0000', page: 0));
    expect(r.bus.log, hasLength(1));
  });

  go('只改待办、标题：三句话重送，全文不重送，版本号不变', (t) {
    final r = done(
      t,
      before: (r) => r.chat.answer = (_) => reply({
        'lines': [
          point('第1句要紧的话', [2]),
        ],
        'todos': [
          todo('第2句要紧的话', [3]),
          todo('第3句要紧的话', [4]),
        ],
      }),
    );
    final c = r.clip[kId], rev = c.rev;
    r.bus.log.clear();
    r
      ..run(() => r.api.editTodo(kId, 0, title: '改过的', due: DateTime(2026, 11, 27, 9)))
      ..run(() => r.api.dropTodo(kId, 1))
      ..run(() => r.api.rename(kId, '新名字'))
      ..wait();
    expect(r.bus.sent<TextPutReq>(), isEmpty);
    expect(c.rev, rev);
    expect([for (final x in c.minutes!.todos) (x.title, x.due)], [('改过的', toSec(DateTime(2026, 11, 27, 9)))]);
    expect((c.minutes!.title, c.title), ('新名字', '新名字'));
  });

  go('重新整理：版本号变大，背夹上的全文整个换掉', (t) {
    final r = done(t);
    final rev = r.clip[kId].rev;
    expect(r.clip[kId].pages, hasLength(9));
    r.ear.says = {1: many(5)};
    r
      ..run(() => r.api.redo(kId))
      ..wait();
    expect(r.clip[kId].rev, greaterThan(rev));
    expect(r.clip[kId].pages, hasLength(1));
    expect(r.clip[kId].st, 'ready');
    expect(r.w.store.files.keys.where((f) => f.startsWith('rec/$kId/')).toSet(), {
      'rec/$kId/meta.json',
      'rec/$kId/seg_0001.opus',
      'rec/$kId/text_2.json',
    }, reason: '上一遍的文件不留');
  });

  go('没连着时改的名字：连上再说；说的时候又改了，说最后那个', (t) {
    final r = done(t);
    r.bus.down();
    r
      ..run(() => r.api.rename(kId, '第一个'))
      ..wait();
    expect(r.clip[kId].title, '录音 11-26 13:30');
    r.bus.on_<RecRenameReq>((q) {
      r.clip[kId].title = q.title;
      if (q.title == '第一个') r.api.rename(kId, '第二个');
      return const Ack();
    });
    r
      ..up()
      ..wait();
    expect([for (final q in r.bus.sent<RecRenameReq>()) q.title], ['第一个', '第二个']);
    expect(r.clip[kId].title, '第二个');
    expect(r.clip[kId].minutes!.title, '第二个');
  });

  go('背夹断电丢了最后几步：对账时看出来，重说一遍', (t) {
    final r = done(t);
    r.bus.down();
    r.clip[kId]
      ..state = ERecState.saved
      ..rev = 0
      ..minutes = null
      ..textRev = 0
      ..acked.clear()
      ..pages.clear();
    r
      ..up()
      ..wait();
    expect(r.clip[kId].st, 'ready');
    expect(r.clip[kId].pages, hasLength(9));
    expect(r.clip[kId].minutes!.lines, isNotEmpty);
    expect(r.clip[kId].acked, {1});
    expect(r.ear.got, [1]);
    expect(r.fetched, hasLength(1));
  });

  go('背夹一时不收：别的照送，过一分钟再来', (t) {
    final r = Rig(t);
    r.clip
      ..add(kId, segs: 1)
      ..add('r261125-0900-00a1', segs: 1, start: DateTime(2026, 11, 25, 9));
    var no = true;
    r.clip.onMinutes = (q) {
      if (no && q.id == kId) throw clipNo(ClipErr.busy);
    };
    r
      ..up()
      ..wait();
    expect(r.clip[kId].minutes, isNull);
    expect(r.clip['r261125-0900-00a1'].st, 'ready');
    expect(
      [
        for (final s in r.w.trace.steps)
          if (s.step == TraceName.recShow && !s.ok) s.s,
      ],
      [ClipErr.busy],
    );
    no = false;
    r.wait(const Duration(seconds: 70));
    expect(r.clip[kId].st, 'ready');
  });

  group('会后待办', () {
    Rig with_(FakeAsync t) => done(
      t,
      before: (r) => r.chat.answer = (_) => reply({
        'title': '要紧的话',
        'lines': [
          point('第1句要紧的话', [2]),
        ],
        'todos': [
          todo('第2句要紧的话', [3], when: '明天'),
          todo('第3句要紧的话', [4]),
          todo('第4句要紧的话', [5]),
        ],
      }),
    );

    go('在手机上转：编号和背夹的一样，写明从哪场来、哪一刻说的；再点一次不重复', (t) {
      final r = with_(t);
      expect(r.row().todosLeft, 3);
      r
        ..run(() => r.api.acceptTodos(kId, [1]))
        ..run(() => r.api.acceptTodos(kId, [1]))
        ..wait();
      final x = r.w.todos.all.single;
      expect((x.id, x.title), ('mt-261126-1330-7f3a-1', '第3句要紧的话'));
      expect((x.src!.type, x.src!.ref, x.src!.atMs), (ESrcType.minutes, 'meeting:$kId', 1200));
      expect((x.action!.type, x.action!.arg), (EActionType.openRec, kId));
      expect(r.w.todos.froms[x.id], '要紧的话');
      expect(r.row().todosLeft, 2);
      expect(
        [for (final m in r.clip[kId].minutes!.todos) (m.idx, m.added)],
        [(0, null), (2, null), (1, true)],
      );
      expect(r.bad(() => r.api.editTodo(kId, 1, title: '改')).code, 'added');
      expect(r.bad(() => r.api.dropTodo(kId, 1)).code, 'added');
      expect(r.bad(() => r.api.editTodo(kId, 9, title: '改')).code, 'gone');
      expect(r.bad(() => r.api.editTodo(kId, 0, title: ' ')).code, 'empty_title');
    });

    go('在背夹上转的：推送来两次也只加一条', (t) {
      final r = with_(t);
      for (var i = 0; i < 2; i++) {
        expect(r.push(const PushMtodoAdd(id: kId, idx: [0, 2, 77])), isTrue);
      }
      expect([for (final x in r.w.todos.all) x.id], ['mt-261126-1330-7f3a-0', 'mt-261126-1330-7f3a-2']);
      expect([for (final x in r.detail().todos) x.added], [true, false, true]);
    });

    go('已经有一条同名的没做完：不再加，算转过了', (t) {
      final r = with_(t);
      r.run(() => r.w.todos.add(const TodoDraft('第3句要紧的话')));
      r.run(() => r.api.acceptTodos(kId, [0, 1]));
      expect([for (final x in r.w.todos.all) x.title], ['第3句要紧的话', '第2句要紧的话']);
      expect(r.row().todosLeft, 1);
    });

    go('重新整理：转走的、改过的、去掉的留着，编号不重用', (t) {
      final r = with_(t);
      r
        ..run(() => r.api.acceptTodos(kId, [0]))
        ..run(() => r.api.editTodo(kId, 1, title: '我改的'))
        ..run(() => r.api.dropTodo(kId, 2))
        ..run(() => r.api.redo(kId))
        ..wait();
      expect(
        [for (final x in r.detail().todos) (x.idx, x.title, x.added, x.dropped)],
        [
          (0, '第2句要紧的话', true, false),
          (1, '我改的', false, false),
          (2, '第4句要紧的话', false, true),
          (3, '第3句要紧的话', false, false),
        ],
      );
    });
  });

  group('背夹上点「再试」「重新整理」', () {
    go('整理好了的重新来一遍', (t) {
      final r = done(t);
      final a = r.run(() => r.w.acts.fire(ERun.recRetry, ref: kId));
      expect((a.last, a.puts.single.title), (EActSt.success, '在重新整理'));
      r.wait();
      expect(r.meta()['run'], 2);
      expect(r.row().stage, RecStage.ready);
    });

    go('没有这条、没同意：说清楚', (t) {
      final r = done(t);
      expect(
        r.run(() => r.w.acts.fire(ERun.recRetry, ref: 'r000000-0000-0000')).puts.single.err,
        'not_found',
      );
      r.bus.settings.value = const ClipSettings(cloudOk: false);
      final a = r.run(() => r.w.acts.fire(ERun.recRetry, ref: kId));
      expect((a.last, a.puts.single.err), (EActSt.failed, 'cloud_ok'));
      expect(a.puts.single.text, contains('隐私'));
    });
  });

  go('没什么要转的（闪记、对话、别的手机整理过的、正在录的）：不去动背夹上的状态', (t) {
    final r = Rig(t);
    r.clip.recs['m261126-1200-0001'] = OnClip(
      'm261126-1200-0001',
      kind: ERecKind.memo,
      title: '',
      start: toSec(DateTime(2026, 11, 26, 12)),
      state: ERecState.ready,
      line: '买两盒螺丝',
    );
    r.clip.add('r261120-0900-00a1', start: DateTime(2026, 11, 20, 9)).state = ERecState.ready;
    r.clip.add(kId).state = ERecState.recording;
    r
      ..up()
      ..wait();
    expect(r.ear.got, [1, 2], reason: '边录边转');
    expect(r.bus.sent<RecStatePutReq>(), isEmpty);
    expect(r.bus.sent<MinutesPutReq>(), isEmpty);
    expect((r.row('m261126-1200-0001').line, r.row('m261126-1200-0001').stage), ('买两盒螺丝', RecStage.ready));
  });
}

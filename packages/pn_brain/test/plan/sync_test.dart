import 'dart:convert';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/ids.dart';
import 'package:pn_brain/src/plan/book.dart';
import 'package:pn_brain/src/plan/sync.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

final now = DateTime(2026, 11, 26, 14);
final win = planWindow(now);

DayEvent day(
  String id,
  DateTime start, {
  int min = 60,
  String title = '评审',
  String place = '',
  String who = '',
  int people = 0,
  String? url,
  Reply reply = Reply.none,
  bool cancelled = false,
  bool allDay = false,
  String hint = '',
}) => DayEvent(
  id,
  CalEvent(
    id: 'raw-$id',
    source: kDing,
    title: title,
    start: start,
    end: start.add(Duration(minutes: min)),
    place: place,
    organizer: who,
    people: people,
    joinUrl: url == null ? null : Uri.parse(url),
    myReply: reply,
    cancelled: cancelled,
    allDay: allDay,
  ),
  hint: hint,
);

int bytes(Object? j) => utf8.encode(jsonEncode(j)).length;

void main() {
  DateTime at(int d, int h, [int m = 0]) => DateTime(2026, 11, d, h, m);

  group('背夹上放哪些', () {
    test('96 条以内全放，范围就是整个窗口', () {
      final p = pickForClip([for (var i = 0; i < 96; i++) day('e$i', at(27, 9))], win, now);
      expect((p.keep.length, p.dropped, p.from, p.to), (96, false, win.$1, win.$2));
    });

    test('放不下：今天的全留，再留往后最近的，昨天的最先丢；顺序不乱；写明放全到哪', () {
      final all = [
        for (var i = 0; i < 10; i++) day('y$i', at(25, 9, i)),
        for (var i = 0; i < 20; i++) day('t$i', at(26, 8, i)),
        for (var i = 0; i < 90; i++) day('f$i', DateTime(2026, 11, 27 + i ~/ 10, 9, i % 10)),
      ];
      final p = pickForClip(all, win, now);
      expect(p.keep, hasLength(96));
      expect(p.dropped, isTrue);
      expect(p.keep.where((d) => d.id.startsWith('y')), isEmpty);
      expect(p.keep.where((d) => d.id.startsWith('t')), hasLength(20));
      expect(p.keep.where((d) => d.id.startsWith('f')).map((d) => d.id), [
        for (var i = 0; i < 76; i++) 'f$i',
      ]);
      expect(p.keep.map((d) => d.raw.start), orderedEquals([...p.keep.map((d) => d.raw.start)]..sort()));
      expect(p.to, all.firstWhere((d) => d.id == 'f76').raw.start);
      expect(p.from, all.firstWhere((d) => d.id == 'y9').raw.end);
    });

    test('今天一天就超过 96 条：留离现在最近的', () {
      final all = [
        for (var i = 0; i < 120; i++) day('t$i', at(26, 0).add(Duration(minutes: i * 12)), min: 10),
      ];
      final p = pickForClip(all, win, now);
      expect(p.keep, hasLength(96));
      expect(p.keep.map((d) => d.id), contains('t70'));
      expect(p.keep.map((d) => d.id), isNot(contains('t0')));
    });
  });

  group('写成背夹认的样子', () {
    test('有链接的能入会，有地点的能叫车，会议室不能', () {
      final a = clipEvent(
        day(
          'a',
          at(26, 15),
          url: 'https://meeting.dingtalk.com/j/1',
          who: '李娜',
          people: 6,
          hint: '14:55 提醒你入会',
        ),
      );
      expect(a.toJson(), {
        'id': 'a',
        'title': '评审',
        'start': toSec(at(26, 15)),
        'end': toSec(at(26, 16)),
        'kind': 'online',
        'people': 6,
        'who': '李娜',
        'resp': 'none',
        'join': true,
        'hint': '14:55 提醒你入会',
        'act': {'type': 'join', 'label': '入会'},
      });
      final b = clipEvent(day('b', at(26, 19), title: '和 Alex 吃饭', place: '鹿港小镇', reply: Reply.accepted));
      expect((b.join, b.ride, b.kind, b.place, b.act!.label), (null, true, EEventKind.place, '鹿港小镇', '叫车'));
      final c = clipEvent(day('c', at(26, 19), place: '3 号会议室'));
      expect((c.join, c.ride, c.place, c.act), (null, null, '3 号会议室', null));
    });

    test('取消了、说了不去的：不能入会也不能叫车', () {
      for (final d in [
        day('a', at(26, 15), url: 'https://meeting.dingtalk.com/j/1', place: '星河大厦', cancelled: true),
        day('a', at(26, 15), url: 'https://meeting.dingtalk.com/j/1', place: '星河大厦', reply: Reply.declined),
      ]) {
        final e = clipEvent(d);
        expect((e.join, e.ride, e.act), (null, null, null));
      }
      final e = clipEvent(
        day('a', at(26, 15), cancelled: true),
        act: const ClipAction(type: EActionType.record, label: '开录'),
      );
      expect((e.cancelled, e.act), (true, null));
    });

    test('别的模块给的动作优先；太长的字都截到协议长度', () {
      final long = '很长的标题' * 60;
      final e = clipEvent(
        day('a', at(26, 15), title: long, place: long, who: long, hint: long),
        act: ClipAction(type: EActionType.record, label: long),
        met: [for (var i = 0; i < 9; i++) '王小敏$i'],
      );
      expect(utf8.encode(e.title).length, lessThanOrEqualTo(120));
      expect(e.title, endsWith('…'));
      expect(utf8.encode(e.place!).length, lessThanOrEqualTo(120));
      expect(utf8.encode(e.who!).length, lessThanOrEqualTo(48));
      expect(utf8.encode(e.hint!).length, lessThanOrEqualTo(160));
      expect(e.act!.type, EActionType.record);
      expect(utf8.encode(e.act!.label!).length, lessThanOrEqualTo(24));
      expect(utf8.encode(e.met!).length, lessThanOrEqualTo(48));
      expect(e.met, '王小敏0、王小敏1、王小敏2 等 9 人');
    });

    test('收过名片的人放得下就全写', () {
      expect(clipEvent(day('a', at(26, 15)), met: ['王敏', '李娜']).met, '王敏、李娜');
      expect(clipEvent(day('a', at(26, 15)), met: ['名' * 40, '李娜']).met, matches(RegExp(r'^名+… 等 2 人$')));
    });

    test('内容一样摘要就一样，改一个字就不一样', () {
      final a = clipHash(clipEvent(day('a', at(26, 15))));
      expect(clipHash(clipEvent(day('a', at(26, 15)))), a);
      expect(clipHash(clipEvent(day('a', at(26, 15), hint: '已在手机上打开'))), isNot(a));
    });
  });

  group('分批', () {
    List<CalSyncReq> parts({bool full = true, List<ClipEvent> up = const [], List<String> del = const []}) =>
        calBatches(rev: 9, full: full, up: up, del: del, from: win.$1, to: win.$2);

    void wellFormed(List<CalSyncReq> l) {
      for (final (i, p) in l.indexed) {
        expect(p.first, i == 0);
        expect(p.more, i < l.length - 1);
        expect(p.rev, 9);
        expect(p.events.length, lessThanOrEqualTo(12));
        expect(p.del?.length ?? 0, lessThanOrEqualTo(40));
        // 外面那层只多一个消息号。
        expect(bytes({'id': 4294967295, ...p.toJson()}), lessThanOrEqualTo(Lim.ctlMax));
      }
    }

    test('一条都没有也有一批：第一批就是最后一批', () {
      final l = parts();
      wellFormed(l);
      expect(l, hasLength(1));
      expect(l.single.events, isEmpty);
      expect(l.single.del, isNull);
      expect((l.single.from, l.single.to), (toSec(win.$1), toSec(win.$2)));
    });

    test('96 条普通的分 8 批，先后不变', () {
      final up = [for (var i = 0; i < 96; i++) clipEvent(day('ev-$i', at(27, 9)))];
      final l = parts(up: up);
      wellFormed(l);
      expect(l, hasLength(8));
      expect([for (final p in l) ...p.events.map((e) => e.id)], up.map((e) => e.id));
    });

    test('字段全部顶满、还要转义的 96 条：每批都不超过一条消息的上限', () {
      final nasty = '"\\' * 200;
      final up = [
        for (var i = 0; i < 96; i++)
          clipEvent(
            day(
              'ev-${'$i'.padLeft(29, '0')}',
              at(27, 9),
              title: nasty,
              place: '$nasty 大厦',
              who: nasty,
              people: 9999,
              url: 'https://zoom.us/j/1',
              hint: nasty,
            ),
            act: ClipAction(type: EActionType.openPhone, label: nasty, arg: 'x' * 64),
            met: [nasty],
          ),
      ];
      final l = parts(up: up);
      wellFormed(l);
      expect(l.length, greaterThan(8));
      expect([for (final p in l) ...p.events], hasLength(96));
    });

    test('删 96 条、加 1 条：删的先走，能合在一批就合', () {
      final l = parts(
        full: false,
        up: [clipEvent(day('n', at(27, 9)))],
        del: [for (var i = 0; i < 96; i++) 'ev-$i'],
      );
      wellFormed(l);
      expect(l.map((p) => p.del?.length), [40, 40, 16]);
      expect(l.map((p) => p.events.length), [0, 0, 1]);
    });
  });

  group('助理在跟进', () {
    TrackItem t(String id, [String hint = '']) => TrackItem(id: id, title: id, hint: hint);
    List<String> ids(Map<String, List<TrackItem>> m) => mergeTracks(m).map((x) => x.id).toList();

    test('最多 6 件，每个模块先各给一件，同一模块的挨在一起', () {
      expect(
        ids({
          'rec': [for (var i = 0; i < 9; i++) t('r$i')],
          'ride': [t('a')],
          'price': [t('p0'), t('p1')],
        }),
        ['r0', 'r1', 'r2', 'a', 'p0', 'p1'],
      );
      expect(
        ids({
          for (var i = 0; i < 8; i++) 'm$i': [t('x$i')],
        }),
        ['x0', 'x1', 'x2', 'x3', 'x4', 'x5'],
      );
      expect(ids({}), isEmpty);
    });

    test('两个模块报了同一件只留一件；太长的截断', () {
      expect(
        ids({
          'a': [t('same')],
          'b': [t('same'), t('other')],
        }),
        ['same', 'other'],
      );
      final x = mergeTracks({
        'a': [t('i' * 5, '长' * 200)],
      }).single;
      expect(utf8.encode(x.hint).length, lessThanOrEqualTo(160));
    });
  });
}

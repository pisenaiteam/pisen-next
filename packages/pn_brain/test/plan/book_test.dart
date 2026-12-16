import 'package:pn_brain/src/ids.dart';
import 'package:pn_brain/src/plan/book.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

final now = DateTime(2026, 11, 26, 14);
final win = planWindow(now);

CalEvent ev(
  String id,
  String title,
  DateTime start, {
  int min = 60,
  DateTime? end,
  String source = kDing,
  bool allDay = false,
  String place = '',
  String who = '',
  int people = 0,
  String? url,
  Reply reply = Reply.none,
  bool cancelled = false,
}) => CalEvent(
  id: id,
  source: source,
  title: title,
  start: start,
  end: end ?? start.add(Duration(minutes: min)),
  allDay: allDay,
  place: place,
  organizer: who,
  people: people,
  joinUrl: url == null ? null : Uri.parse(url),
  myReply: reply,
  cancelled: cancelled,
);

/// 手机日历的编号带着「@开始时间」，和两端原生代码给的一样。
CalEvent ph(
  String id,
  String title,
  DateTime start, {
  int min = 60,
  String? url,
  String place = '',
  bool allDay = false,
  DateTime? end,
}) => ev(
  '$id@${start.millisecondsSinceEpoch}',
  title,
  start,
  min: min,
  end: end,
  source: kPhone,
  url: url,
  place: place,
  allDay: allDay,
);

List<Row> rows(List<CalEvent> l, [String source = kDing, (DateTime, DateTime)? w]) =>
    cleanRows(l, source, w ?? win);

void main() {
  DateTime at(int d, int h, [int m = 0]) => DateTime(2026, 11, d, h, m);

  group('洗', () {
    test('窗口按日子算：昨天零点到第 14 天结束', () {
      expect(win, (DateTime(2026, 11, 25), DateTime(2026, 12, 11)));
      final got = rows([
        ev('a', '前天', at(24, 10)),
        ev('b', '昨天跨到今天', at(24, 23), min: 120),
        ev('c', '第 14 天最后一小时', DateTime(2026, 12, 10, 23)),
        ev('d', '第 15 天', DateTime(2026, 12, 11)),
      ]);
      expect(got.map((r) => r.e.id), ['b', 'c']);
    });

    test('没编号、编号太长、年份离谱的不要', () {
      expect(
        rows([
          ev('', '空', at(26, 15)),
          ev('x' * 600, '长', at(26, 15)),
          ev('y', '远古', DateTime(1970)),
          ev('z', '三千年', DateTime(3000)),
        ]),
        isEmpty,
      );
    });

    test('标题、地点、发起人洗干净；离谱的人数拉回来；坏链接当没有', () {
      final e = rows([
        CalEvent(
          id: ' a ',
          source: 'whatever',
          title: ' 产品\n评审\u202E ${'长' * 400}',
          start: at(26, 15),
          end: at(26, 16),
          place: '3 号\t会议室',
          organizer: 'lina@pisen.example',
          people: 70000,
          joinUrl: Uri.parse('javascript:alert(1)'),
          conferenceId: 'c' * 900,
          roomCode: '',
        ),
      ]).single.e;
      expect(e.id, 'a');
      expect(e.source, kDing);
      expect(e.title, startsWith('产品 评审 长'));
      expect(e.title.runes.length, 200);
      expect(e.title, endsWith('…'));
      expect(e.place, '3 号 会议室');
      expect(e.organizer, '', reason: '安卓给的是邮箱，不当名字用');
      expect(e.people, 9999);
      expect(e.joinUrl, isNull);
      expect(e.conferenceId, isNull);
      expect(e.roomCode, isNull);
    });

    test('结束不晚于开始的按一小时算', () {
      final got = rows([
        ev('a', 'A', at(26, 15), min: 0),
        ev('b', 'B', at(26, 15), min: -30),
        ev('c', 'C', at(26, 15), min: 5),
      ]);
      expect(got.map((r) => r.e.end), [at(26, 16), at(26, 16), at(26, 15, 5)]);
    });

    test('全天：三种写法的结束都归到「第二天零点」', () {
      final got = rows([
        ev('a', '零点', at(27, 0), end: at(28, 0), allDay: true),
        ev('b', '苹果 23:59:59', at(27, 0), end: DateTime(2026, 11, 27, 23, 59, 59), allDay: true),
        ev('c', '没写结束', at(27, 0), end: at(27, 0), allDay: true),
        ev('d', '两天', at(27, 0), end: DateTime(2026, 11, 28, 23, 59, 59), allDay: true),
      ]);
      expect(got.map((r) => r.e.end), [at(28, 0), at(28, 0), at(28, 0), at(29, 0)]);
      expect(got.map((r) => r.when).toSet(), {'2026-11-27'});
    });

    test('同一次给了两遍只留一条，留没取消的；一个来源最多 500 条', () {
      final got = rows([
        ev('a', 'A', at(26, 15), cancelled: true),
        ev('a', 'A', at(26, 15)),
        ev('a', 'A', at(27, 15)),
      ]);
      expect(got.map((r) => (r.e.start, r.e.cancelled)), [(at(26, 15), false), (at(27, 15), false)]);
      expect(rows([for (var i = 0; i < 900; i++) ev('e$i', 'E', at(26, 15))]), hasLength(500));
    });

    test('协调世界时给的时间换成本地的', () {
      final e = rows([ev('a', 'A', DateTime.utc(2026, 11, 26, 7))]).single.e;
      expect(e.start.isUtc, isFalse);
      expect(e.start.isAtSameMomentAs(DateTime.utc(2026, 11, 26, 7)), isTrue);
    });
  });

  group('两边的同一场会', () {
    const link = 'https://meeting.dingtalk.com/j/abc';
    List<Merged> merge(List<CalEvent> d, List<CalEvent> p) => mergeRows(rows(d), rows(p, kPhone));

    test('时间一样、标题一样 → 并成一条，以钉钉为准，缺的从手机日历补', () {
      final m = merge(
        [ev('d1', '产品评审', at(26, 15), who: '李娜', people: 6, url: link, reply: Reply.accepted)],
        [ph('p1', '产品评审', at(26, 15), place: '星河大厦')],
      );
      expect(m, hasLength(1));
      final e = m.single.e;
      expect((e.id, e.source, e.place, e.organizer, e.people), ('d1', kDing, '星河大厦', '李娜', 6));
      expect(e.myReply, Reply.accepted);
      expect('${e.joinUrl}', link);
    });

    test('链接一样、标题不一样也是同一场', () {
      final m = merge(
        [ev('d1', '产品评审', at(26, 15), url: link)],
        [ph('p1', '[钉钉会议] 产品评审', at(26, 15), url: '$link?from=ics')],
      );
      expect(m.single.e.title, '产品评审');
    });

    test('标题一样、链接不一样是两场', () {
      expect(
        merge(
          [ev('d1', '站会', at(26, 15), url: link)],
          [ph('p1', '站会', at(26, 15), url: 'https://zoom.us/j/9')],
        ),
        hasLength(2),
      );
    });

    test('标题一样、时间不一样是两场', () {
      expect(merge([ev('d1', '站会', at(26, 15))], [ph('p1', '站会', at(26, 16))]), hasLength(2));
    });

    test('钉钉里改了时间，手机日历还是旧的：不留旧的那条', () {
      final m = merge([ev('d1', '产品评审', at(26, 16), url: link)], [ph('p1', '产品评审', at(26, 15), url: link)]);
      expect(m.single.e.start, at(26, 16));
      expect(m.single.from, hasLength(2));
    });

    test('一天开两次的会，手机日历里有一次钉钉没有：那一次照样留着', () {
      final m = merge(
        [ev('d1', '站会', at(26, 9), url: link), ev('d1', '站会', at(26, 18), url: link)],
        [
          ph('p1', '站会', at(26, 9), url: link),
          ph('p1', '站会', at(26, 12), url: link),
          ph('p1', '站会', at(26, 18), url: link),
        ],
      );
      expect(m.map((x) => x.e.start.hour), [9, 12, 18]);
    });

    test('手机日历里两个账号各有一份的也并掉', () {
      expect(merge([], [ph('p1', '家长会', at(27, 19)), ph('p2', '家长会', at(27, 19))]), hasLength(1));
    });

    test('钉钉里两条同名的不并：编号不同，回复要各回各的', () {
      expect(merge([ev('d1', '评审', at(26, 15)), ev('d2', '评审', at(26, 15))], []), hasLength(2));
    });

    test('钉钉里取消了，手机日历里还在：按取消算', () {
      final m = merge([ev('d1', '产品评审', at(26, 15), cancelled: true)], [ph('p1', '产品评审', at(26, 15))]);
      expect(m.single.e.cancelled, isTrue);
    });

    test('都没标题的写成「没有标题的日程」', () {
      expect(merge([ev('d1', ' ', at(26, 15))], []).single.e.title, '没有标题的日程');
      expect(
        merge([ev('d1', '', at(26, 15), url: link)], [ph('p1', '评审', at(26, 15), url: link)]).single.e.title,
        '评审',
      );
    });

    test('按开始时间排，同一时刻全天的在前', () {
      final m = merge(
        [ev('d1', '零点上线', at(27, 0)), ev('d2', '早会', at(27, 9))],
        [ph('p1', '妈妈生日', at(27, 0), allDay: true, end: at(28, 0))],
      );
      expect(m.map((x) => x.e.title), ['妈妈生日', '零点上线', '早会']);
    });
  });

  group('编号', () {
    /// 模拟一次次拉取：同一份 ids 一直用下去。
    (Map<String, String>, List<String> Function(List<CalEvent> d, [List<CalEvent> p])) book() {
      final ids = <String, String>{};
      var was = <String, List<Row>>{kDing: [], kPhone: []};
      return (
        ids,
        (d, [p = const []]) {
          final next = {kDing: rows(d), kPhone: rows(p, kPhone)};
          for (final s in next.keys) {
            carryIds(ids, was: was[s]!, wasWindow: win, now: next[s]!, window: win);
          }
          was = next;
          final m = mergeRows(next[kDing]!, next[kPhone]!);
          final got = assignIds(ids, m);
          return [for (final x in m) got[x]!];
        },
      );
    }

    test('重复日程每一次各有各的编号，再拉一次不变', () {
      final (_, pull) = book();
      final l = [for (var d = 26; d <= 30; d++) ev('daily', '站会', at(d, 9, 30), min: 15)];
      final a = pull(l);
      expect(a.toSet(), hasLength(5));
      expect(a.every((id) => RegExp(r'^ev-[0-9a-f]{16}$').hasMatch(id)), isTrue);
      expect(pull(l), a);
    });

    test('改期：编号跟着走（钉钉编号不变；手机日历编号里带着时间也认得）', () {
      final (_, pull) = book();
      final a = pull([ev('d1', '评审', at(26, 15))], [ph('p1', '洗牙', at(27, 10))]);
      final b = pull([ev('d1', '评审', at(27, 16))], [ph('p1', '洗牙', at(26, 18))]);
      expect(b.toSet(), a.toSet());
      expect(b, [a[1], a[0]], reason: '两条换了先后，编号跟着各自的日程');
    });

    test('重复日程里只挪了其中一次：只有那一次跟着走，别的不动', () {
      final (_, pull) = book();
      final a = pull([for (var d = 26; d <= 28; d++) ev('daily', '站会', at(d, 9, 30))]);
      final b = pull([
        ev('daily', '站会', at(26, 9, 30)),
        ev('daily', '站会', at(27, 11)),
        ev('daily', '站会', at(28, 9, 30)),
      ]);
      expect(b, a);
    });

    test('整个系列都挪半小时：一一对上', () {
      final (_, pull) = book();
      final a = pull([for (var d = 26; d <= 30; d++) ev('daily', '站会', at(d, 9, 30))]);
      expect(pull([for (var d = 26; d <= 30; d++) ev('daily', '站会', at(d, 10))]), a);
    });

    test('删了一次、别的没动：剩下的编号不变', () {
      final (_, pull) = book();
      final a = pull([for (var d = 26; d <= 28; d++) ev('daily', '站会', at(d, 9, 30))]);
      expect(pull([ev('daily', '站会', at(26, 9, 30)), ev('daily', '站会', at(28, 9, 30))]), [a[0], a[2]]);
    });

    test('先只有手机日历有，后来钉钉也有了：编号不变', () {
      final (_, pull) = book();
      final a = pull([], [ph('p1', '评审', at(26, 15))]);
      expect(pull([ev('d1', '评审', at(26, 15))], [ph('p1', '评审', at(26, 15))]), a);
      expect(pull([ev('d1', '评审', at(26, 15))]), a, reason: '手机日历那份没了也不变');
    });

    test('并着的两条拆开以后：钉钉那条留着老编号，另一条给新的', () {
      final (_, pull) = book();
      final d = ev('d1', '评审', at(26, 15)), p = ph('p1', '评审', at(26, 15));
      final a = pull([d], [p]);
      final b = pull([d], [ph('p1', '换了个名字', at(26, 15))]);
      expect(b, hasLength(2));
      expect(b.first, a.single);
      expect(b.last, isNot(a.single));
    });

    test('挪走以后，原来的时刻又来一条新的：两条编号不撞', () {
      final (_, pull) = book();
      final a = pull([ev('daily', '站会', at(26, 15))]);
      final b = pull([ev('daily', '站会', at(26, 17))]);
      expect(b, a);
      final c = pull([ev('daily', '站会', at(26, 15)), ev('daily', '站会', at(26, 17))]);
      expect(c.toSet(), hasLength(2));
      expect(c.last, a.single);
    });

    test('重装 App 以后从头算，编号还是一样', () {
      final l = [ev('d1', '评审', at(26, 15)), ev('d2', '周会', at(27, 15))];
      final (_, one) = book();
      final (_, two) = book();
      expect(one(l), two(l));
    });
  });

  group('存盘', () {
    test('写出去读回来一样', () {
      final l = rows([
        ev(
          'a',
          '评审',
          at(26, 15),
          place: '星河大厦',
          who: '李娜',
          people: 6,
          url: 'https://meeting.dingtalk.com/j/1',
          reply: Reply.tentative,
        ),
        ev('b', '生日', at(27, 0), end: at(29, 0), allDay: true, cancelled: true),
      ]);
      final back = rowsOf([for (final r in l) eventJson(r.e)], kDing, win);
      expect(back.map((r) => '${eventJson(r.e)} ${r.key}'), l.map((r) => '${eventJson(r.e)} ${r.key}'));
      expect(eventJson(l[1].e)['start'], '2026-11-27');
      expect(eventJson(l[1].e)['end'], '2026-11-29');
    });

    test('坏的条目跳过，好的照读', () {
      final good = eventJson(ev('a', '评审', at(26, 15)));
      final back = rowsOf(
        [
          null,
          1,
          'x',
          <String, dynamic>{},
          {'id': 3, 'start': 1, 'end': 2},
          {...good, 'start': 'abc'},
          {...good, 'people': 'six'},
        ],
        kDing,
        win,
      );
      expect(back.single.e.title, '评审');
      expect(back.single.e.people, 0);
      expect(rowsOf('oops', kDing, win), isEmpty);
    });
  });

  // 用 TZ=America/New_York、TZ=Europe/London 再跑一遍，下面这些才真的跨过夏令时。
  test('夏令时换的那天：窗口还是 16 个日子，全天日程还是一天', () {
    for (final day in [
      DateTime(2026, 3, 8),
      DateTime(2026, 3, 29),
      DateTime(2026, 10, 25),
      DateTime(2026, 11, 1),
    ]) {
      for (var off = -13; off <= 1; off++) {
        final t = DateTime(day.year, day.month, day.day + off, 12);
        final w = planWindow(t);
        expect(w.$1, DateTime(t.year, t.month, t.day - 1));
        expect(w.$2, DateTime(t.year, t.month, t.day + 15));
        final r = cleanRows(
          [ph('p', '全天', day, allDay: true, end: DateTime(day.year, day.month, day.day, 23, 59, 59))],
          kPhone,
          w,
        );
        expect(r.single.e.end, DateTime(day.year, day.month, day.day + 1));
      }
    }
  });

  test('夏令时换的那天，同一个编号的两次不混', () {
    final l = rows(
      [for (var d = 0; d < 4; d++) ev('daily', '站会', DateTime(2026, 10, 30 + d, 9, 30))],
      kDing,
      planWindow(DateTime(2026, 10, 30, 12)),
    );
    expect(l.map((r) => r.when).toSet(), hasLength(4));
    expect(l.map((r) => fromSec(int.parse(r.when)).hour).toSet(), {9});
  });
}

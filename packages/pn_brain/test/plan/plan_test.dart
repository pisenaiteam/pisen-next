import 'dart:async';
import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/plan/book.dart';
import 'package:pn_brain/src/plan/plan.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

const link = 'https://meeting.dingtalk.com/j/abc';
DateTime at(int d, int h, [int m = 0]) => DateTime(2026, 11, d, h, m);

CalEvent ev(
  String id,
  String title,
  DateTime start, {
  int min = 60,
  String source = kDing,
  String place = '',
  String who = '李娜',
  int people = 6,
  String? url,
  Reply reply = Reply.none,
  bool cancelled = false,
  bool allDay = false,
}) => CalEvent(
  id: id,
  source: source,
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
);

ServiceException oops(ServiceErr kind, {bool maybeDone = false}) =>
    ServiceException(ServiceId.dingtalk, kind, '钉钉没回应，过一会儿再试', maybeDone: maybeDone);

/// 一部装着真日程模块的手机。[again] = 同一部手机把 App 杀掉重开。
class Rig {
  Rig(this.t, {Rig? again, DateTime? now, List<CalEvent>? ding, List<CalEvent>? phone = const []}) {
    w = FakeWorld(at: now ?? again?.w.now(), real: {'agenda'});
    if (again != null) {
      w.store.files.addAll(again.w.store.files);
      w.hub.calendar = again.w.hub.calendar;
      w.host.phoneEvents = again.w.host.phoneEvents;
      w.host.front = again.w.host.front;
    } else {
      if (ding != null) w.hub.calendar = cal = FakeCalendar(ding);
      w.host.phoneEvents = phone;
    }
    if (w.hub.calendar case final FakeCalendar c) cal = c;
    w.k.agenda = m = PlanModule(w.k);
  }

  final FakeAsync t;
  late final FakeWorld w;
  late final PlanModule m;
  late FakeCalendar cal;

  void start() {
    m.start();
    pass(1500);
  }

  void pass(int ms) => t.elapse(Duration(milliseconds: ms));
  void up([int rev = 0]) {
    w.bus.up(fakeState(revs: ClipRevs(cal: rev, todo: 0, set: 0, badge: 0, call: 0)));
    pass(1500);
  }

  /// 埋点写成一行字，没给的数字写「-」。
  List<String> get trace => [
    for (final x in w.trace.steps)
      '${x.step} ${x.ok ? 'ok' : 'x'} ${x.a ?? '-'} ${x.b ?? '-'} ${x.c ?? '-'} ${x.s ?? '-'}',
  ];

  List<TrackItem> get tracks => w.k.tracks.value;
  List<CalSyncReq> get sent => w.bus.sent<CalSyncReq>().toList();
  List<String> get titles => m.events.value.map((d) => d.raw.title).toList();
  DayEvent one(String title) => m.events.value.singleWhere((d) => d.raw.title == title);
  SourceView src(String id) => m.sources.value.singleWhere((s) => s.source == id);
  Map<String, dynamic> get disk =>
      jsonDecode(utf8.decode(w.store.files['plan.json']!)) as Map<String, dynamic>;

  /// 叫一条命令，拿到抛出来的错；没抛返回 null。
  BrainError? tryIt(Future<void> Function() f, {int ms = 2000}) {
    BrainError? out;
    f().then<void>(
      (_) {},
      onError: (Object e) {
        out = e as BrainError;
      },
    );
    pass(ms);
    return out;
  }
}

void run(String name, void Function(FakeAsync t) body) => test(name, () => fakeAsync(body));

void main() {
  group('拉', () {
    run('两边都拉，并成一份，按时间排；窗口是昨天到 14 天后', (t) {
      final r = Rig(
        t,
        ding: [
          ev('d1', '产品评审', at(26, 15), url: link),
          ev('d2', '周会', at(27, 10)),
          ev('old', '前天的', at(24, 10)),
        ],
        phone: [
          ev('p1@1', '产品评审', at(26, 15), source: kPhone),
          ev('p2@1', '和 Alex 吃饭', at(26, 19), source: kPhone, place: '鹿港小镇'),
        ],
      )..start();
      expect(r.titles, ['产品评审', '和 Alex 吃饭', '周会']);
      expect(r.one('产品评审').canJoin, isTrue);
      expect(r.one('产品评审').canRide, isFalse);
      expect(r.one('和 Alex 吃饭').canRide, isTrue);
      expect(r.one('周会').canJoin, isFalse);
      expect(r.src(kDing).text, '上次同步 14:00');
      expect(r.src(kDing).level, Level.ok);
      expect(r.src(kPhone).name, '手机日历');
    });

    run('钉钉不通：手机日历照常，钉钉接着用上次的，并写明是几点的', (t) {
      final r = Rig(
        t,
        ding: [ev('d1', '产品评审', at(26, 18))],
        phone: [ev('p1@1', '洗牙', at(27, 9), source: kPhone)],
      )..start();
      r.cal.fail = oops(ServiceErr.offline);
      r.w.host.phoneEvents = [
        ev('p1@1', '洗牙', at(27, 9), source: kPhone),
        ev('p2@1', '拿快递', at(27, 12), source: kPhone),
      ];
      r.pass(5 * 60000);
      expect(r.titles, ['产品评审', '洗牙', '拿快递']);
      expect(r.src(kDing).text, '手机没网 · 上次同步 14:00');
      expect((r.src(kDing).level, r.src(kDing).fix), (Level.warn, Fix.retry));
      expect(r.src(kPhone).text, '上次同步 14:05');
    });

    run('后来把日历权限收回去了：手机日历的日程不再留着，钉钉照常', (t) {
      final r = Rig(
        t,
        ding: [ev('d1', '产品评审', at(26, 18))],
        phone: [ev('p1@1', '洗牙', at(27, 9), source: kPhone)],
      )..start();
      r.w.host.phoneEvents = null;
      r.pass(5 * 60000);
      expect(r.titles, ['产品评审']);
      expect((r.src(kPhone).text, r.src(kPhone).at), ('还没给日历权限', null));
      expect(jsonEncode(r.disk), isNot(contains('洗牙')));
    });

    run('手机日历抛错：钉钉照常', (t) {
      final w = Rig(t, ding: [ev('d1', '产品评审', at(26, 18))]);
      w.w.host.phoneEvents = _Boom();
      w.start();
      expect(w.titles, ['产品评审']);
      expect(w.src(kPhone).text, '手机日历没读出来，日程还没拉到');
      expect(w.src(kDing).text, '上次同步 14:00');
    });

    run('没连钉钉、没给日历权限：说清楚要去哪弄', (t) {
      final r = Rig(t, phone: null)..start();
      expect(r.titles, isEmpty);
      final d = r.src(kDing), p = r.src(kPhone);
      expect((d.text, d.fix, d.arg), ('还没连钉钉，没有会前提醒', Fix.configure, 'dingtalk'));
      expect((p.text, p.fix, p.arg), ('还没给日历权限', Fix.permission, 'calendar'));
      final e = r.tryIt(r.m.refresh)!;
      expect((e.fix, e.arg), (Fix.permission, 'calendar'));
      // 给了权限，再点一次马上就有，不用等那 15 秒。
      r.w.host.phoneEvents = [ev('p1@1', '洗牙', at(27, 9), source: kPhone)];
      expect(r.tryIt(r.m.refresh), isNull);
      expect(r.titles, ['洗牙']);
    });

    run('授权过期：写清楚，给「去重新连接」；重新授权好了马上再拉', (t) {
      final r = Rig(t, ding: [ev('d1', '产品评审', at(26, 18))], phone: null)..start();
      r.cal.fail = oops(ServiceErr.auth);
      r.w.hub.states[ServiceId.dingtalk] = const ServiceState(ServicePhase.needAuth);
      r.pass(5 * 60000);
      final s = r.src(kDing);
      expect((s.text, s.fix, s.arg), ('钉钉授权过期了 · 上次同步 14:00', Fix.configure, 'dingtalk'));
      r.w.hub.changed(ServiceId.dingtalk);
      r.pass(0);
      final n = r.cal.lists;
      // 没授权好之前不反复去敲。
      r.pass(20 * 60000);
      expect(r.cal.lists, n);
      r.cal
        ..fail = null
        ..events = [ev('d2', '新的会', at(26, 18))];
      r.w.hub.states[ServiceId.dingtalk] = const ServiceState(ServicePhase.ok);
      r.w.hub.changed(ServiceId.dingtalk);
      r.pass(10);
      expect(r.titles, ['新的会']);
      // 服务每用一次都报「状态变了」，不能自己引出自己。
      final m = r.cal.lists;
      for (var i = 0; i < 5; i++) {
        r.w.hub.changed(ServiceId.dingtalk);
      }
      r.pass(1000);
      expect(r.cal.lists, m);
    });

    run('断开钉钉：它的日程从手机和背夹上都拿掉', (t) {
      final r = Rig(
        t,
        ding: [ev('d1', '产品评审', at(26, 18))],
        phone: [ev('p1@1', '洗牙', at(27, 9), source: kPhone)],
      )..start();
      r.up();
      final id = r.one('产品评审').id;
      r.w.hub.calendar = null;
      r.w.hub.changed(ServiceId.dingtalk);
      r.pass(1500);
      expect(r.titles, ['洗牙']);
      expect(r.sent.last.full, isFalse);
      expect(r.sent.last.del, [id]);
      expect(jsonEncode(r.disk), isNot(contains('产品评审')));
    });

    run('钉钉连着、日历那一块断开了：日程也拿掉，写清楚是日历没连；重开 App 也不会冒出来', (t) {
      final a = Rig(t, ding: [ev('d1', '产品评审', at(26, 18))], phone: null)..start();
      a.w.hub.states[ServiceId.dingtalk] = const ServiceState(ServicePhase.ok);
      final b = Rig(t, again: a);
      b.w.hub.states[ServiceId.dingtalk] = const ServiceState(ServicePhase.ok);
      for (final r in [a, b]) {
        r.w.hub.calendar = null;
        r.w.hub.changed(ServiceId.dingtalk);
      }
      a.pass(1500);
      b.start();
      for (final r in [a, b]) {
        expect(r.titles, isEmpty);
        expect((r.src(kDing).text, r.src(kDing).fix), ('钉钉的日历还没连上，没有会前提醒', Fix.configure));
      }
    });

    run('在偏好里关掉：不再拉，日程拿掉；再打开马上拉', (t) {
      final r = Rig(
        t,
        ding: [ev('d1', '产品评审', at(26, 18))],
        phone: [ev('p1@1', '洗牙', at(27, 9), source: kPhone)],
      )..start();
      r.w.k.prefs.value = const Prefs(useDingtalk: false, usePhoneCal: false);
      r.pass(10);
      expect(r.titles, isEmpty);
      expect(r.src(kDing).text, '你关掉了，不看钉钉日历');
      final n = r.cal.lists;
      r.pass(20 * 60000);
      expect(r.cal.lists, n);
      expect(r.tryIt(r.m.refresh)!.fix, Fix.configure);
      r.w.k.prefs.value = const Prefs();
      r.pass(10);
      expect(r.titles, ['产品评审', '洗牙']);
    });

    run('App 在前台每 5 分钟拉一次，在后台不拉；切回来马上拉', (t) {
      final r = Rig(t, ding: [])..start();
      expect(r.cal.lists, 1);
      r.pass(15 * 60000);
      expect(r.cal.lists, 4);
      r.w.host.front = false;
      r.w.host.frontC.add(false);
      r.pass(30 * 60000);
      expect(r.cal.lists, 4);
      r.w.host.front = true;
      r.w.host.frontC.add(true);
      r.pass(10);
      expect(r.cal.lists, 5);
      // 在几个 App 之间来回切，一分钟内只拉一次。
      for (var i = 0; i < 5; i++) {
        r.w.host.frontC.add(true);
        r.pass(5000);
      }
      expect(r.cal.lists, 5);
    });

    run('背夹叫我们拉：连着来几次只拉一次，15 秒后再来又拉', (t) {
      final r = Rig(t, ding: [])..start();
      r.up();
      r.pass(16000);
      final n = r.cal.lists;
      for (var i = 0; i < 3; i++) {
        r.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
      }
      r.pass(1000);
      expect(r.cal.lists, n + 1);
      r.w.bus.push(const PushPoke(why: EPokeWhy.ridePoll));
      r.pass(16000);
      expect(r.cal.lists, n + 1, reason: '别的叫法不归这里管');
      r.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
      r.pass(1000);
      expect(r.cal.lists, n + 2);
    });

    run('一直不通：1、2、5、10、30 分钟地退；用户自己点的不用等', (t) {
      final r = Rig(t, ding: [], phone: null)..start();
      r.cal.fail = oops(ServiceErr.timeout);
      final tries = <int>[];
      var n = r.cal.lists;
      for (var i = 1; i <= 120; i++) {
        r.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
        r.pass(60000);
        if (r.cal.lists != n) tries.add(i);
        n = r.cal.lists;
      }
      // 第 1 分钟离上次拉成还不到 15 秒，不拉；从第 2 分钟起开始失败。
      expect(tries.take(5), [2, 3, 5, 10, 20], reason: '前台那 5 分钟一次的也受退避管');
      expect(tries.skip(5), [50, 80, 110]);
      final e = r.tryIt(r.m.refresh)!;
      expect(r.cal.lists, n + 1);
      expect(e.text, contains('钉钉没回应，日程没更新。现在看到的是'));
    });

    run('会前 10 分钟再拉一次，改期在提醒弹出来之前就知道', (t) {
      final r = Rig(t, ding: [ev('d1', '产品评审', at(26, 16), url: link)])..start();
      r.w.host.front = false;
      final n = r.cal.lists;
      r.pass(110 * 60000 - 2000);
      expect(r.cal.lists, n);
      r.cal.events = [ev('d1', '产品评审', at(26, 17), url: link)];
      r.pass(3000);
      expect(r.cal.lists, n + 1);
      expect(r.one('产品评审').raw.start, at(26, 17));
    });

    run('正在拉的时候再叫，等同一次，不重复发请求', (t) {
      final r = Rig(t, ding: []);
      final slow = _Slow();
      r.w.hub.calendar = slow;
      r.m.start();
      r.pass(10);
      var done = 0;
      for (var i = 0; i < 3; i++) {
        r.m.refresh(force: true).then((_) => done++);
      }
      r.pass(100);
      expect((slow.lists, done), (1, 0));
      slow.gate.complete([ev('d1', '产品评审', at(26, 18))]);
      r.pass(10);
      expect(done, 3);
      expect(r.titles, ['产品评审']);
    });

    run('服务一直不回：45 秒放手，不会永远卡住', (t) {
      final r = Rig(t, ding: []);
      final slow = _Slow();
      r.w.hub.calendar = slow;
      r.m.start();
      r.pass(46000);
      expect(r.src(kDing).text, '钉钉没回应，日程还没拉到');
      r.pass(5 * 60000);
      expect(slow.lists, 2);
    });

    run('手机的钟往回拨了一天：照样拉，不会等上一整天', (t) {
      final r = Rig(t, ding: [])..start();
      r.w.skew = const Duration(days: -1);
      final n = r.cal.lists;
      r.pass(5 * 60000);
      expect(r.cal.lists, n + 1);
      r.cal.fail = oops(ServiceErr.auth);
      r.pass(5 * 60000);
      r.w.skew = const Duration(days: -3);
      r.cal.fail = null;
      r.pass(5 * 60000);
      expect(r.src(kDing).level, Level.ok, reason: '退避到「三天后」的不算数');
    });

    run('过了零点：昨天的还在，前天的拿掉，背夹上也拿掉', (t) {
      final r = Rig(t, ding: [ev('a', '昨天的', at(25, 10)), ev('b', '今天的', at(26, 10))], phone: null)..start();
      r.up();
      final gone = r.one('昨天的').id;
      r.w.host.front = false;
      r.pass(10 * 3600000 + 2000);
      expect(r.titles, ['今天的']);
      expect(r.sent.last.del, [gone]);
    });

    run('会开完了：「入会」「叫车」自己收掉，不用等下次拉', (t) {
      final r = Rig(
        t,
        ding: [ev('d1', '产品评审', at(26, 14, 30), min: 30, url: link, place: '星河大厦')],
      )..start();
      expect((r.one('产品评审').canJoin, r.one('产品评审').canRide), (true, true));
      r.w.host.front = false;
      r.pass(60 * 60000);
      expect((r.one('产品评审').canJoin, r.one('产品评审').canRide), (false, false));
    });
  });

  group('发给背夹', () {
    run('第一次连上发全量；内容没变再连上什么都不发', (t) {
      final r = Rig(t, ding: [for (var i = 0; i < 30; i++) ev('d$i', '会 $i', at(27, 9, i))], phone: null)
        ..start();
      expect(r.sent, isEmpty, reason: '没连着');
      r.up();
      expect(r.sent.map((p) => (p.full, p.first, p.more, p.events.length)), [
        (true, true, true, 12),
        (true, false, true, 12),
        (true, false, false, 6),
      ]);
      final rev = r.sent.last.rev;
      expect(r.sent.map((p) => p.rev).toSet(), {rev});
      expect(rev, greaterThanOrEqualTo(toSec(at(26, 14))));
      r.w.bus.down();
      r.pass(120000);
      r.up(rev);
      expect(r.sent, hasLength(3));
    });

    run('加一条、改一条、删一条：只发变了的', (t) {
      final r = Rig(
        t,
        ding: [ev('a', '甲', at(27, 9)), ev('b', '乙', at(27, 10)), ev('c', '丙', at(27, 11))],
        phone: null,
      )..start();
      r.up();
      final gone = r.one('丙').id, n = r.sent.length;
      r.cal.events = [ev('a', '甲', at(27, 9)), ev('b', '乙改了名', at(27, 10)), ev('d', '丁', at(27, 12))];
      r.tryIt(() => r.m.refresh(force: true));
      final p = r.sent.skip(n).single;
      expect((p.full, p.first, p.more), (false, true, false));
      expect(p.events.map((e) => e.title), ['乙改了名', '丁']);
      expect(p.del, [gone]);
      expect(p.rev, greaterThan(r.sent.first.rev));
    });

    run('没连着时变的，连上以后一次补成增量', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      r.up();
      final rev = r.sent.last.rev;
      r.w.bus.down();
      r.cal.events = [ev('a', '甲', at(27, 9)), ev('b', '乙', at(27, 10))];
      r.pass(5 * 60000);
      r.cal.events = [ev('a', '甲', at(27, 9)), ev('b', '乙', at(27, 11))];
      r.pass(5 * 60000);
      r.up(rev);
      expect(r.sent, hasLength(2));
      expect((r.sent.last.full, r.sent.last.events.single.start), (false, toSec(at(27, 11))));
    });

    run('背夹的版本对不上（换过、恢复过、倒退了）：发全量，版本号比它的大', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      r.up();
      for (final rev in [0, 5, r.sent.last.rev + 1000000]) {
        r.w.bus.down();
        r.pass(1000);
        final n = r.sent.length;
        r.up(rev);
        final p = r.sent.skip(n).single;
        expect((p.full, p.first, p.more, p.events.length), (true, true, false, 1), reason: '背夹报 $rev');
        expect(p.rev, greaterThan(rev));
      }
    });

    run('发到一半断了：下次连上发全量，不接着发半截', (t) {
      final r = Rig(t, ding: [for (var i = 0; i < 30; i++) ev('d$i', '会 $i', at(27, 9, i))], phone: null)
        ..start();
      var n = 0;
      r.w.bus.on_<CalSyncReq>((q) {
        if (++n == 2) {
          r.w.bus.down();
          throw BrainError.noClip;
        }
        return CalSyncRsp(rev: q.rev, n: 0);
      });
      r.up();
      expect(n, 2);
      final half = r.sent.last.rev;
      r.pass(60000);
      expect(n, 2, reason: '没连着就不试');
      r.up(half);
      final again = r.sent.skip(2).toList();
      expect(again.map((p) => (p.full, p.first, p.more)), [
        (true, true, true),
        (true, false, true),
        (true, false, false),
      ]);
      expect(again.first.rev, greaterThan(half));
    });

    run('连着却没发成：过 10 秒再来一遍全量', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))])..start();
      var fail = true;
      r.w.bus.on_<CalSyncReq>(
        (q) => fail ? throw const BrainError('背夹没回应', code: 'timeout') : CalSyncRsp(rev: q.rev, n: 1),
      );
      r.up();
      expect(r.sent, hasLength(1));
      fail = false;
      r.pass(10000);
      expect(r.sent, hasLength(2));
      expect(r.sent.last.full, isTrue);
      r.pass(60000);
      expect(r.sent, hasLength(2));
      expect(r.trace.where((s) => s.startsWith('cal.send')).skip(1), [
        'cal.send x - - - timeout',
        'cal.send ok 1 - - -',
      ]);
    });

    run('增量没发成、也没断开：背夹收到哪儿了说不准，下一次发全量', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9)), ev('b', '乙', at(27, 10))], phone: null)..start();
      r.up();
      var fail = true;
      r.w.bus.on_<CalSyncReq>(
        (q) => fail ? throw const BrainError('背夹没回应', code: 'timeout') : CalSyncRsp(rev: q.rev, n: 1),
      );
      r.m.hint(r.one('甲').id, '已在手机上打开');
      r.pass(1500);
      expect((r.sent.last.full, r.sent.last.events.length), (false, 1));
      fail = false;
      r.pass(10000);
      expect((r.sent.last.full, r.sent.last.events.length), (true, 2));
    });

    run('一直发不成：试三次就停，日程变了或重新连上再发', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))])..start();
      r.w.host.front = false;
      r.w.bus.on_<CalSyncReq>((q) => throw const BrainError('太大了', code: 'too_big'));
      r.up();
      r.pass(50 * 60000);
      expect(r.sent, hasLength(4));
      r.m.hint(r.one('甲').id, '已在手机上打开');
      r.pass(1500);
      expect(r.sent, hasLength(5));
      r.w.bus.down();
      r.w.bus.on_<CalSyncReq>((q) => CalSyncRsp(rev: q.rev, n: 1));
      r.up();
      expect(r.sent, hasLength(6));
      expect(r.sent.last.full, isTrue);
    });

    run('断了马上又连上：照新连接报的版本来', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      r.up();
      final rev = r.sent.last.rev;
      r.w.bus.down();
      r.up(rev);
      r.m.hint(r.one('甲').id, '已在手机上打开');
      r.pass(1500);
      expect(r.sent, hasLength(2));
      expect(r.sent.last.full, isFalse);
    });

    run('刚重装、还没拉到过：不动背夹上的；一个日历都没有：把背夹上旧的清掉', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null);
      r.cal.fail = oops(ServiceErr.offline);
      r.start();
      r.up(1234);
      expect(r.sent, isEmpty);
      r.w.hub.calendar = null;
      r.w.hub.changed(ServiceId.dingtalk);
      r.pass(1500);
      expect(r.sent.single.full, isTrue);
      expect(r.sent.single.events, isEmpty);
    });

    run('超过 96 条：只发最近的，来源那一行写明', (t) {
      final r = Rig(
        t,
        ding: [for (var i = 0; i < 150; i++) ev('d$i', '会 $i', DateTime(2026, 11, 27 + i ~/ 12, 8 + i % 12))],
        phone: null,
      )..start();
      r.up();
      expect(r.m.events.value, hasLength(150));
      final got = [for (final p in r.sent) ...p.events];
      expect(got.map((e) => e.title), [for (var i = 0; i < 96; i++) '会 $i']);
      expect(r.sent.first.to, toSec(DateTime(2026, 12, 5, 8)), reason: '第 97 条就从这时开始，往后的没送全');
      expect(r.src(kDing).text, '上次同步 14:00 · 日程太多，背夹上只放最近 96 条，其余在手机上看');
    });

    run('版本号跟着时间走；钟往回拨也不会变小', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      r.up();
      final rev = r.sent.last.rev;
      r.w.skew = const Duration(days: -30);
      r.m.hint(r.one('甲').id, '改一下');
      r.pass(1500);
      expect(r.sent.last.rev, rev + 1);
    });
  });

  group('提示、名片、跟进', () {
    run('一秒内改几次只发一次；清掉也发；一样的不发', (t) {
      final r = Rig(
        t,
        ding: [
          ev('a', '甲', at(27, 9), url: link),
          ev('b', '乙', at(27, 10)),
        ],
        phone: null,
      )..start();
      r.up();
      final a = r.one('甲').id, b = r.one('乙').id, n = r.sent.length;
      r.m
        ..hint(a, '08:55 提醒你入会')
        ..hint(b, '先写错')
        ..hint(
          b,
          '纪要整理好了',
          act: const ClipAction(type: EActionType.openRec, label: '看纪要', arg: 'r1'),
        );
      r.pass(500);
      r.m.met(b, '王敏');
      r.pass(600);
      final p = r.sent.skip(n).single;
      expect(p.events.map((e) => (e.hint, e.act?.label, e.met)), [
        ('08:55 提醒你入会', '入会', null),
        ('纪要整理好了', '看纪要', '王敏'),
      ]);
      expect(r.one('乙').hint, '纪要整理好了');
      final writes = r.w.store.writes;
      r.m
        ..hint(a, '08:55 提醒你入会')
        ..met(b, '王敏');
      r.pass(1500);
      expect((r.sent.length, r.w.store.writes), (n + 1, writes), reason: '一样的既不发也不写盘');
      r.m.hint(b, null);
      r.pass(1500);
      final q = r.sent.last.events.single;
      expect((q.hint, q.act, q.met), (null, null, '王敏'));
    });

    run('来源关掉又打开：写过的提示、收过的名片还接得上', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      r.m
        ..hint(r.one('甲').id, '纪要整理好了')
        ..met(r.one('甲').id, '王敏');
      r.pass(10);
      r.w.k.prefs.value = const Prefs(useDingtalk: false);
      r.pass(1500);
      expect(r.titles, isEmpty);
      r.w.k.prefs.value = const Prefs();
      r.pass(1500);
      r.up();
      final e = r.sent.last.events.single;
      expect((e.hint, e.met), ('纪要整理好了', '王敏'));
    });

    run('取消了、说了不去的，写明不再提醒，盖过别的模块写的', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9)), ev('b', '乙', at(27, 10))], phone: null)..start();
      for (final d in r.m.events.value) {
        r.m.hint(d.id, '08:55 提醒你入会');
      }
      r.cal.events = [
        ev('a', '甲', at(27, 9), cancelled: true),
        ev('b', '乙', at(27, 10), reply: Reply.declined),
      ];
      r.tryIt(() => r.m.refresh(force: true));
      expect(r.m.events.value.map((d) => d.hint), ['已取消，不再提醒', '你回复了不参加，不再提醒']);
    });

    run('改期以后，提示和收过的名片跟着走', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      final id = r.one('甲').id;
      r.m
        ..hint(id, '看过了')
        ..met(id, '王敏');
      r.cal.events = [ev('a', '甲', at(28, 11))];
      r.tryIt(() => r.m.refresh(force: true));
      expect((r.one('甲').id, r.one('甲').hint), (id, '看过了'));
      r.up();
      expect(r.sent.last.events.single.met, '王敏');
    });

    run('在跟进：各模块的合在一起发，每次连上发一遍，没变不重发', (t) {
      final r = Rig(t, ding: [], phone: null)..start();
      r.m.track('rec', [for (var i = 0; i < 7; i++) TrackItem(id: 'r$i', title: '会 $i 的纪要', hint: '还在整理')]);
      r.m.track('ride', [const TrackItem(id: 'ride', title: '今晚去鹿港小镇', hint: '18:20 叫你出发')]);
      r.up();
      List<TrackPutReq> puts() => r.w.bus.sent<TrackPutReq>().toList();
      expect(puts().single.items.map((x) => x.id), ['r0', 'r1', 'r2', 'r3', 'r4', 'ride']);
      expect(r.tracks.map((x) => x.id), ['r0', 'r1', 'r2', 'r3', 'r4', 'ride']);
      r.m.track('ride', [const TrackItem(id: 'ride', title: '今晚去鹿港小镇', hint: '18:20 叫你出发')]);
      r.pass(1500);
      expect(puts(), hasLength(1));
      r.m.track('rec', []);
      r.pass(1500);
      expect(puts().last.items.map((x) => x.id), ['ride']);
      r.w.bus.down();
      r.pass(1000);
      r.up(r.sent.last.rev);
      expect(puts(), hasLength(3));
    });

    run('正在开的是哪一场', (t) {
      final r = Rig(
        t,
        ding: [
          ev('long', '值班', at(26, 9), min: 600),
          ev('a', '评审', at(26, 14), url: link),
          ev('x', '取消的', at(26, 14, 5), cancelled: true),
          ev('n', '不去的', at(26, 14, 5), reply: Reply.declined),
          ev('b', '周会', at(26, 16)),
        ],
        phone: [ev('day@1', '生日', at(26, 0), min: 1440, source: kPhone, allDay: true)],
      )..start();
      String? on(DateTime x, {Duration slack = const Duration(minutes: 10)}) =>
          r.m.around(x, slack: slack)?.raw.title;
      expect(on(at(26, 14, 5)), '评审');
      expect(on(at(26, 15, 55)), '周会', reason: '还有 5 分钟开始，比值班近');
      expect(on(at(26, 15, 30)), '值班');
      expect(on(at(26, 20)), isNull);
      expect(on(at(26, 15, 30), slack: const Duration(hours: 1)), '周会');
      expect(r.m.byId('nope'), isNull);
    });
  });

  group('回复、入会、叫车', () {
    run('回复参加：发给钉钉，本地马上变，背夹那条跟着变', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      r.up();
      final id = r.one('甲').id;
      expect(r.tryIt(() => r.m.reply(id, Reply.accepted)), isNull);
      expect(r.cal.replies, [('a', Reply.accepted)]);
      expect(r.one('甲').raw.myReply, Reply.accepted);
      expect(r.sent.last.events.single.resp, EResp.accepted);
      expect(r.tryIt(() => r.m.reply(id, Reply.accepted)), isNull);
      expect(r.cal.replies, hasLength(1), reason: '已经是了就不再发');
      expect(r.trace.where((s) => s.startsWith('join.reply')), hasLength(1));
      // 被杀以后、还没网，也还是「参加」。
      r.cal.fail = oops(ServiceErr.offline);
      final b = Rig(t, again: r)..start();
      expect(b.one('甲').raw.myReply, Reply.accepted);
    });

    run('手机日历里的、取消了的、不在了的：回不了，说清楚', (t) {
      final r = Rig(
        t,
        ding: [ev('a', '甲', at(27, 9), cancelled: true)],
        phone: [ev('p@1', '洗牙', at(27, 10), source: kPhone)],
      )..start();
      expect(r.tryIt(() => r.m.reply(r.one('洗牙').id, Reply.accepted))!.code, 'not_ding');
      expect(r.tryIt(() => r.m.reply(r.one('甲').id, Reply.accepted))!.code, 'event_cancelled');
      expect(r.tryIt(() => r.m.reply('ev-none', Reply.accepted))!.code, 'gone');
      expect(r.cal.replies, isEmpty);
    });

    run('回复时没网：照实报错，本地不改', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      r.cal.fail = oops(ServiceErr.offline);
      final e = r.tryIt(() => r.m.reply(r.one('甲').id, Reply.accepted))!;
      expect((e.code, e.fix, e.maybeDone), ('offline', Fix.retry, false));
      expect(r.one('甲').raw.myReply, Reply.none);
    });

    run('不知道回复发出去没有：先去查，查到了就算成，查不到就说不知道，绝不重发', (t) {
      final slow = _MaybeReply([ev('a', '甲', at(27, 9))]);
      final r = Rig(t, ding: []);
      r.w.hub.calendar = slow;
      r.start();
      slow.took = true;
      expect(r.tryIt(() => r.m.reply(r.one('甲').id, Reply.accepted)), isNull);
      expect(r.one('甲').raw.myReply, Reply.accepted);
      slow.took = false;
      final e = r.tryIt(() => r.m.reply(r.one('甲').id, Reply.declined))!;
      expect(e.maybeDone, isTrue);
      expect(e.text, '不知道回复发出去没有。去钉钉里看一眼，别重复点。');
      expect(slow.replies, [('a', Reply.accepted), ('a', Reply.declined)]);
      expect(r.one('甲').raw.myReply, Reply.accepted);
    });

    run('入会交给办事那边；没链接、取消了的先说清楚；叫车只给去得了的地方', (t) {
      final r = Rig(
        t,
        ding: [
          ev('a', '甲', at(27, 9), url: link, place: '3 号会议室'),
          ev('b', '乙', at(27, 10), place: '星河大厦'),
          ev('c', '丙', at(27, 11), url: link, cancelled: true),
          ev('d', '丁', at(27, 12)),
        ],
        phone: null,
      )..start();
      expect(r.tryIt(() => r.m.join(r.one('甲').id)), isNull);
      expect(r.w.acts.runs.single.run, ERun.dingJoin);
      expect((r.w.acts.runs.single.ref, r.w.acts.runs.single.confirmed), (r.one('甲').id, false));
      expect(r.tryIt(() => r.m.join(r.one('乙').id))!.code, 'no_link');
      expect(r.tryIt(() => r.m.join(r.one('丙').id))!.code, 'event_cancelled');
      r.w.acts.on(ERun.dingJoin, (a) => a.put(EActSt.failed, text: '没打开钉钉。'));
      expect(r.tryIt(() => r.m.join(r.one('甲').id))!.text, '没打开钉钉。');

      expect(r.tryIt(() => r.m.ride(r.one('乙').id)), isNull);
      expect(r.w.trip.asked, ['ride ${r.one('乙').id}']);
      expect(r.tryIt(() => r.m.ride(r.one('甲').id))!.text, contains('「3 号会议室」不是能打车去的地方'));
      expect(r.tryIt(() => r.m.ride(r.one('丁').id))!.text, contains('没写地点'));
      expect(r.w.trip.asked, hasLength(1));
    });
  });

  group('被杀、清空、写坏', () {
    run('被杀后重开：没网也先显示上次的，提示、名片都在；背夹没变就不重发', (t) {
      final a = Rig(
        t,
        ding: [ev('a', '甲', at(27, 9), url: link)],
        phone: [ev('p@1', '洗牙', at(27, 10), source: kPhone)],
      )..start();
      a.up();
      final id = a.one('甲').id;
      a.m
        ..hint(id, '08:55 提醒你入会')
        ..met(id, '王敏')
        ..track('rec', [const TrackItem(id: 'r1', title: '评审的纪要', hint: '还在整理')]);
      a.pass(1500);
      expect(jsonEncode(a.disk), isNot(contains('评审的纪要')), reason: '跟进由各模块自己存、自己重报，这里存了会留下办完的');
      final b = Rig(t, again: a);
      b.cal.fail = oops(ServiceErr.offline);
      b.start();
      expect(b.titles, ['甲', '洗牙']);
      expect((b.one('甲').id, b.one('甲').hint), (id, '08:55 提醒你入会'));
      expect(b.tracks, isEmpty);
      expect(b.src(kDing).text, startsWith('手机没网 · 上次同步 14:0'));
      b.up(a.sent.last.rev);
      expect(b.sent.where((p) => p.full), isEmpty);
      expect([for (final p in b.sent) ...p.events], isEmpty);
    });

    run('网络回来之前就被杀：没写完的提示也在盘上', (t) {
      final a = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      a.m.hint(a.one('甲').id, '已在手机上打开');
      t.flushMicrotasks();
      final b = Rig(t, again: a)..start();
      expect(b.one('甲').hint, '已在手机上打开');
    });

    run('清空：内存、盘上都不剩，之前没回来的请求也不许再写；不用重启就能接着用', (t) {
      final r = Rig(
        t,
        ding: [ev('a', '甲', at(27, 9))],
        phone: [ev('p@1', '洗牙', at(27, 10), source: kPhone)],
      )..start();
      r.up();
      r.m
        ..hint(r.one('甲').id, '提示')
        ..met(r.one('甲').id, '王敏')
        ..track('rec', [const TrackItem(id: 'r1', title: '纪要', hint: '')]);
      final slow = _Slow();
      r.w.hub.calendar = slow;
      r.m.refresh(force: true).ignore();
      r.pass(10);
      expect(slow.lists, 1);
      final n = r.sent.length;

      r.m.wipe().then((_) => r.w.store.wipe());
      r.w.hub.calendar = null;
      r.w.hub.changed(ServiceId.dingtalk);
      r.w.host.phoneEvents = null;
      slow.gate.complete([ev('z', '晚到的', at(27, 9))]);
      r.pass(1500);
      expect(r.m.events.value, isEmpty);
      expect(r.tracks, isEmpty);
      expect(r.sent, hasLength(n), reason: '背夹归解绑去清，这里不往上发');
      r.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
      r.pass(20 * 60000);
      final left = [for (final b in r.w.store.files.values) utf8.decode(b)].join();
      for (final w in ['甲', '洗牙', '提示', '王敏', '纪要', '晚到的', 'ev-']) {
        expect(left, isNot(contains(w)));
      }
      expect(r.src(kDing).text, '还没连钉钉，没有会前提醒');

      r.w.hub.calendar = FakeCalendar([ev('n', '新的', at(27, 9))]);
      r.w.hub.changed(ServiceId.dingtalk);
      r.pass(1500);
      expect(r.titles, ['新的']);
      expect(r.one('新的').hint, '');
      r.up(r.sent.last.rev);
      expect(r.sent.last.full, isTrue);
    });

    run('读盘的工夫里就被清空、或者停了又开：不会把旧的读回来，也不会没人干活', (t) {
      final a = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      final b = Rig(t, again: a);
      b.cal.fail = oops(ServiceErr.offline);
      b.m
        ..start()
        ..wipe();
      b.pass(1500);
      expect(b.titles, isEmpty);
      b.cal.fail = null;
      b.pass(5 * 60000);
      expect(b.titles, ['甲']);

      final c = Rig(t, again: a);
      c.m
        ..start()
        ..stop()
        ..start();
      c.pass(1500);
      expect(c.titles, ['甲']);
      a.m.stop();
      b.m.stop();
      final n = c.cal.lists;
      c.pass(5 * 60000);
      expect(c.cal.lists, n + 1, reason: '只有一份定时器');
    });

    run('手机重启后还没解锁过：存盘读不出来，不当成没有；解锁以后接着用，一样都没丢', (t) {
      final a = Rig(t, ding: [ev('a', '甲', at(27, 9)), ev('b', '乙', at(27, 10))], phone: null)..start();
      a.up();
      final id = a.one('甲').id;
      a.m
        ..hint(id, '08:55 提醒你入会')
        ..met(id, '王敏');
      a.pass(1500);

      final b = Rig(t, again: a), was = jsonEncode(b.disk), slow = _Slow();
      b.w.hub.calendar = slow;
      b.w.store.locked = true;
      b.m.start();
      // 背夹先连上了，别的模块也来写。
      b.up(a.sent.last.rev);
      b.m
        ..hint(id, '已在手机上打开')
        ..met(id, '李娜')
        ..track('rec', [const TrackItem(id: 'r1', title: '评审的纪要', hint: '还在整理')]);
      b.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
      b.pass(60000);
      expect((b.w.bus.log.length, slow.lists), (0, 0), reason: '手里是空的，发过去会把背夹上的清掉');
      final err = b.tryIt(b.m.refresh)!;
      expect((err.text, err.fix), ('手机重启后还没解锁过，日程先读不出来。解锁一次，过几秒再刷新。', Fix.retry));

      // 解了锁、还没来得及读的那几秒里已经能写了，也不许写：会把没读到的盖掉。
      b.w.store.locked = false;
      b.m.track('ride', [const TrackItem(id: 'r2', title: '去机场的车', hint: '')]);
      b.pass(100);
      expect(jsonEncode(b.disk), was);
      b.pass(4400);
      // 钉钉那边还没回，下面这些都是从盘上读回来的。
      expect((slow.lists, b.titles.join()), (1, '甲乙'));
      expect((b.one('甲').id, b.one('甲').hint), (id, '已在手机上打开'));
      final p = b.sent.single, e = p.events.single;
      expect((p.full, e.id, e.hint, e.met), (false, id, '已在手机上打开', '王敏、李娜'));
      expect(b.w.bus.sent<TrackPutReq>().single.items.map((x) => x.title), ['评审的纪要', '去机场的车']);
      slow.gate.complete([ev('a', '甲', at(27, 9))]);
      b.pass(1500);
      expect((b.tryIt(b.m.refresh), b.titles.join()), (null, '甲'));
    });

    run('还没读出来就清空了：不去读马上要删的那份，也不用重启就能接着用', (t) {
      final a = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      a.m.hint(a.one('甲').id, '旧的提示');
      a.pass(1500);
      final b = Rig(t, again: a);
      b.w.store.locked = true;
      b.start();
      b.m
        ..hint(a.one('甲').id, '早到的提示')
        ..wipe();
      b.w.store.locked = false;
      b.pass(10000);
      expect(b.titles, isEmpty);
      b.w.store.wipe();
      b.pass(5 * 60000);
      expect((b.titles.join(), b.one('甲').hint), ('甲', ''));
      b.m
        ..stop()
        ..start();
      b.pass(1500);
      expect(b.one('甲').hint, '', reason: '清空以前排着队的，过后也不许冒出来');
    });

    run('背夹先连上、存盘后读出来：不等钉钉回话，先把手上有的补给它', (t) {
      final a = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      final b = Rig(t, again: a);
      b.w.hub.calendar = _Slow();
      b.w.k.prefs.value = const Prefs(usePhoneCal: false);
      b.w.store.locked = true;
      b.m.start();
      b.up();
      b.w.store.locked = false;
      b.pass(4500);
      expect((b.sent.single.full, b.sent.single.events.single.title), (true, '甲'));

      // 读出来之前连上又断了：那一次报的版本号不能留到下一次连上时用。
      final c = Rig(t, again: a);
      c.w.store.locked = true;
      c.m.start();
      c.up(7);
      c.w.bus.down();
      c.w.store.locked = false;
      c.pass(4500);
      c.w.bus.ready.value = true;
      c.m.hint(c.one('甲').id, '提示');
      c.pass(1500);
      expect(c.sent, isEmpty, reason: '背夹还没报版本号，先不发');
    });

    run('没读出来就停了：后来读得出来也不再开工', (t) {
      final a = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      final b = Rig(t, again: a), lists = b.cal.lists;
      b.w.store.locked = true;
      b.start();
      b.m
        ..stop()
        ..unbound();
      b.w.store.locked = false;
      a.m.stop();
      b.pass(20 * 60000);
      expect((b.cal.lists, b.titles.length), (lists, 0));
      expect(jsonEncode(b.disk), jsonEncode(a.disk));
    });

    run('停掉以后不拉不发；停之前改的已经在盘上', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      r.up();
      r.m.hint(r.one('甲').id, '已在手机上打开');
      t.flushMicrotasks();
      r.m.stop();
      final n = r.cal.lists, m = r.sent.length;
      r.w.host.frontC.add(true);
      r.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
      r.pass(30 * 60000);
      expect((r.cal.lists, r.sent.length), (n, m));
      expect(jsonEncode(r.disk), contains('已在手机上打开'));
    });

    run('解绑：日程留着，绑上新背夹以后发全量', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null)..start();
      r.up();
      final rev = r.sent.last.rev;
      r.w.bus.down();
      r.m.unbound();
      r.pass(1000);
      expect(r.titles, ['甲']);
      expect(r.disk.containsKey('sent'), isFalse);
      r.up(rev);
      expect(r.sent.last.full, isTrue);
    });

    run('写盘一直失败：功能照常', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null);
      r.w.store.broken = true;
      r.start();
      r.up();
      r.m.hint(r.one('甲').id, '提示');
      r.pass(1500);
      expect(r.sent.last.events.single.hint, '提示');
    });

    for (final (name, body) in [
      ('不是 JSON', 'oops'),
      ('别的版本', '{"v":99,"src":{}}'),
      (
        '字段全是错的',
        '{"v":1,"src":{"dingtalk":{"at":"x","list":[1,{"id":2}]},"phone":7},"ids":[1],"notes":{"a":1},"tracks":{"x":[1]},"sent":{"rev":"1"}}',
      ),
    ]) {
      run('存的文件坏了（$name）：当没有，照常拉', (t) {
        final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: null);
        r.w.store.files['plan.json'] = utf8.encode(body);
        r.start();
        expect(r.titles, ['甲']);
        r.up(77);
        expect(r.sent.single.full, isTrue);
      });
    }
  });

  group('埋点', () {
    run('一次同步从头打到尾；没有变化的不打', (t) {
      final r =
          Rig(
              t,
              ding: [],
              phone: [ev('p@1', '洗牙', at(27, 10), source: kPhone)],
            )
            ..start()
            ..up();
      final n = r.sent.length;
      r.w.trace.steps.clear();
      r.cal.events = [ev('a', '绝密项目评审', at(27, 9), who: '李娜')];
      r.pass(5 * 60000 + 1500);
      expect(r.trace, [
        'cal.pull ok 2 - - -',
        'cal.one ok 0 1 1 -',
        'cal.one ok 0 2 1 -',
        'cal.got ok 2 0 - -',
        'cal.send ok 1 - - -',
      ]);
      expect(r.sent, hasLength(n + 1));
      r.w.trace.steps.clear();
      r.pass(30 * 60000);
      expect(r.trace, isEmpty);
      expect(r.sent, hasLength(n + 1));
    });

    run('一个来源坏了、日程没变：记下来，并发一批空的把这条链走完；好了再走一遍', (t) {
      final r = Rig(t, ding: [ev('a', '甲', at(27, 9))], phone: [])..start();
      r.up();
      r.w.trace.steps.clear();
      final n = r.sent.length;
      r.cal.fail = oops(ServiceErr.timeout);
      r.pass(5 * 60000 + 1500);
      expect(r.trace, [
        'cal.pull ok 2 - - -',
        'cal.one x 0 1 0 timeout',
        'cal.one ok 0 2 0 -',
        'cal.got ok 1 1 - -',
        'cal.send ok 1 - - -',
      ]);
      expect(r.sent.last.events, isEmpty);
      expect((r.sent.last.del, r.sent.last.full), (null, false));
      r.w.trace.steps.clear();
      r.pass(10 * 60000);
      expect(r.trace, isEmpty, reason: '一样的故障只记一次');
      r.cal.fail = null;
      r.pass(30 * 60000);
      expect(r.trace.take(2), ['cal.pull ok 2 - - -', 'cal.one ok 0 1 1 -']);
      expect(r.trace.last, 'cal.send ok 1 - - -');
      expect(r.sent, hasLength(n + 2));
    });

    run('全都没拉到：断在「拉到了」；背夹没连着：断在「发给背夹」，连上就补上', (t) {
      final r = Rig(t, ding: [ev('a', '绝密项目评审', at(27, 9))], phone: null);
      r.cal.fail = oops(ServiceErr.offline);
      r.start();
      expect(r.trace, [
        'cal.pull ok 1 - - -',
        'cal.one x 0 1 0 offline',
        'cal.got x 0 1 - offline',
      ], reason: '没给权限的手机日历不算一个来源');
      r.w.trace.steps.clear();
      r.cal.fail = null;
      r.pass(5 * 60000);
      expect(r.trace.last, 'cal.send x - - - no_clip');
      r.up();
      expect(r.trace.last, 'cal.send ok 1 - - -');
      expect(r.trace.join(), isNot(contains('绝密')));
    });
  });
}

/// 一用就抛错的手机日历。
class _Boom implements List<CalEvent> {
  @override
  dynamic noSuchMethod(Invocation i) => throw StateError('日历坏了');
}

/// 什么时候回由测试决定的钉钉日历。
class _Slow implements CalendarService {
  final gate = Completer<List<CalEvent>>();
  int lists = 0;
  @override
  String get source => kDing;
  @override
  Future<List<CalEvent>> list(DateTime from, DateTime to) {
    lists++;
    return gate.future;
  }

  @override
  Future<void> reply(String eventId, Reply r) async {}
}

/// 回复时总说「不知道成没成」的钉钉日历。[took] = 其实办成了。
class _MaybeReply extends FakeCalendar {
  _MaybeReply(super.events);
  bool took = false;
  @override
  Future<void> reply(String eventId, Reply r) async {
    replies.add((eventId, r));
    if (took) events = [for (final e in events) withReply(e, r)];
    throw oops(ServiceErr.timeout, maybeDone: true);
  }
}

/// 演示的日程：昨天到 14 天后。钉钉的和手机日历的分开算，断开哪个就少哪些。
library;

import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../live.dart';
import '../plan/rules.dart' show isRealPlace;
import '../plan/source.dart';
import '../plan/sync.dart';
import 'plan.dart';
import 'prefs.dart';
import 'records_data.dart';
import 'scene.dart';
import 'today.dart';
import 'world.dart';

const String kReviewId = 'ev-review';
const String kDinnerId = 'ev-dinner';
const String kTripId = 'ev-trip';
const String kSupplyId = 'ev-supply';

/// 会前几分钟提醒入会。和背夹设置里的默认值一样。
const int _kJoinBeforeMin = 5;

/// 去晚饭的路上要多久（原型：9.6 公里，约 25 分钟）。
const int kRideMin = 25;

/// 一打开时，钉钉上次通是多久以前。
Duration dingAge(DemoScene s) => switch (s) {
  DemoScene.offline => const Duration(minutes: 25),
  DemoScene.authExpired => const Duration(hours: 3, minutes: 10),
  _ => const Duration(minutes: 4),
};

final class DemoAgenda implements AgendaApi {
  DemoAgenda(this.w) {
    final now = w.now();
    _dingAt = now.subtract(dingAge(w.scene));
    _phoneAt = now.subtract(const Duration(minutes: 4));
    _raw = _seed(w.plan);
    flights = flightsOf(w).length;
    publish();
  }

  final DemoWorld w;
  late List<CalEvent> _raw;

  /// 两个日历各自上次更新是几点，清空以后没有。手机日历就在本机，没网也读得到。
  DateTime? _dingAt, _phoneAt;
  final _opened = <String>{};

  /// 比价挑好以后、叫车以后，日程那一行跟着变。
  final hints = <String, String>{};

  /// 上次比价查到几个航班。
  int flights = 0;

  @override
  final Cell<List<DayEvent>> events = Cell(const []);
  @override
  final Cell<List<SourceView>> sources = Cell(const []);

  static List<CalEvent> _seed(DemoPlan p) {
    const ding = 'dingtalk', phone = 'phone';
    final meet = Uri.parse('https://meeting.pisen.example/j/demo');
    CalEvent ev(
      String id,
      String source,
      String title,
      DateTime start,
      int minutes, {
      String place = '',
      String who = '',
      int people = 0,
      bool online = false,
      Reply reply = Reply.accepted,
      bool cancelled = false,
    }) => CalEvent(
      id: id,
      source: source,
      title: title,
      start: start,
      end: start.add(Duration(minutes: minutes)),
      place: place,
      organizer: who,
      people: people,
      joinUrl: online ? meet : null,
      myReply: reply,
      cancelled: cancelled,
    );
    CalEvent day(String id, String title, int d) =>
        CalEvent(id: id, source: phone, title: title, start: p.at(d, 0), end: p.at(d + 1, 0), allDay: true);

    final tripDay = DateTime(p.trip.year, p.trip.month, p.trip.day);
    return [
      for (var d = -1; d <= 14; d++)
        if (p.at(d, 9).weekday <= DateTime.friday && p.at(d, 0) != tripDay && p.at(d, 9, 30) != p.review)
          ev('ev-standup$d', ding, '站会', p.at(d, 9, 30), 15, who: '李娜', people: 8, online: true),
      // 只给昨天以后的（api.dart），周一打开时上周五那场就不在里面了。
      if (!p.supply.isBefore(p.at(-1, 0)))
        ev(kSupplyId, ding, '供应链周会', p.supply, 60, place: '3 号会议室', who: '李娜', people: 8),
      ev(kReviewId, ding, '产品评审', p.review, 60, who: '李娜', people: 6, online: true, reply: Reply.none),
      ev(kDinnerId, phone, '和 Alex 吃饭', p.dinner, 90, place: kDinnerPlace.name, people: 3),
      ev(kTripId, phone, '上海 · 拜访星河智能王敏', p.trip, 90, place: '上海 · 星河智能', people: 2),
      ev('ev-one', ding, '和李娜一对一', _work(p, 4, 11), 30, who: '李娜', people: 2, online: true),
      ev('ev-sample', ding, '样机装配评审', _work(p, 5, 15), 90, place: '样机间', who: '张工', people: 5),
      ev('ev-visit', ding, '云帆包装来访', _work(p, 6, 10, 30), 60, place: '2 号会议室', who: '林先生', people: 4),
      ev('ev-supply2', ding, '供应链周会', p.nextSupply, 60, place: '3 号会议室', who: '李娜', people: 8),
      ev(
        'ev-cancel',
        ding,
        '包装方案沟通',
        _work(p, 7, 14),
        45,
        who: 'Mia',
        people: 4,
        online: true,
        reply: Reply.none,
        cancelled: true,
      ),
      day('ev-birthday', '妈妈生日', 8),
      ev(
        'ev-train',
        ding,
        '新人培训：怎么写需求',
        _work(p, 9, 14),
        120,
        place: '培训室',
        who: 'Mia',
        people: 20,
        reply: Reply.tentative,
      ),
      ev(
        'ev-call',
        ding,
        '海外渠道沟通会',
        _work(p, 11, 17),
        60,
        who: 'Alex',
        people: 7,
        online: true,
        reply: Reply.none,
      ),
      ev('ev-dentist', phone, '洗牙', p.at(12, 10), 45, place: '示例口腔（科技园店）'),
      // 最多给到第 14 天，所以从第 12 天开始往后挪。
      ev('ev-month', ding, '月度复盘', _work(p, 12, 15), 120, place: '大会议室', who: '李娜', people: 24),
    ]..sort((a, b) => a.start.compareTo(b.start));
  }

  /// 第 [d] 天；碰上周末往后挪到工作日。
  static DateTime _work(DemoPlan p, int d, int h, [int m = 0]) {
    var t = p.at(d, h, m);
    while (t.weekday > DateTime.friday) {
      d++;
      t = p.at(d, h, m);
    }
    return t;
  }

  bool _shows(CalEvent e) {
    final set = w.prefs.value.value;
    // 授权过期了也先留着上次拉到的，只是不再更新。
    if (e.source == 'dingtalk') return set.useDingtalk && w.connect.filled(ServiceId.dingtalk);
    return set.usePhoneCal && w.seeded;
  }

  void publish() {
    final now = w.now();
    events.value = [
      for (final e in _raw)
        if (_shows(e))
          DayEvent(
            e.id,
            e,
            hint: _hint(e, now),
            canJoin: now.isBefore(e.end) && joinable(e),
            canRide: now.isBefore(e.end) && rideable(e),
          ),
    ];
    final set = w.prefs.value.value;
    sources.value = [
      for (final (s, wanted) in [(_ding, set.useDingtalk), (_phone, set.usePhoneCal)])
        s.view(now, wanted: wanted, busy: false, dingOn: false),
    ];
  }

  String _hint(CalEvent e, DateTime now) {
    if (e.cancelled) return '已取消，不再提醒';
    final own = hints[e.id];
    if (own != null) return own;
    if (e.id == kSupplyId) return w.records.has(recId('r', e.start, kSupplyTail)) ? '纪要整理好了' : '';
    if (_opened.contains(e.id)) return '已在钉钉打开';
    if (!now.isBefore(e.start)) return '';
    if (e.myReply == Reply.declined) return '你回复了不参加，不再提醒';
    if (e.id == kDinnerId) return '${fmtClock(leaveAt(e))} 该出发 · 路上约 $kRideMin 分钟';
    if (e.id == kTripId) return flights == 0 ? '还没订票' : '还没订票 · 比了 $flights 个航班';
    if (e.joinUrl != null) {
      return '${fmtClock(e.start.subtract(const Duration(minutes: _kJoinBeforeMin)))} 提醒你入会';
    }
    return '';
  }

  /// 几点该出门：开始 − 路程 − 多留的几分钟。
  DateTime leaveAt(CalEvent e) =>
      e.start.subtract(Duration(minutes: kRideMin + w.prefs.value.value.spareMin));

  /// 日历来源那一行怎么说，直接用真模块的（plan/source.dart）。
  CalSource get _ding => CalSource('dingtalk', '钉钉日历', 0)
    ..on = w.prefs.value.value.useDingtalk && w.connect.filled(ServiceId.dingtalk)
    ..at = _dingAt
    ..err = !w.online
        ? 'offline'
        : w.connect.ok(ServiceId.dingtalk)
        ? null
        : 'auth';

  CalSource get _phone => CalSource('phone', '手机日历', 1)
    ..on = w.prefs.value.value.usePhoneCal
    ..at = _phoneAt
    ..err = w.seeded ? null : kDenied;

  CalEvent byId(String id) => _raw.firstWhere(
    (e) => e.id == id && _shows(e),
    orElse: () => throw const BrainError('这条日程已经不在了。下拉刷新看看最新的。', fix: Fix.retry, code: 'gone'),
  );

  bool has(String id) => _raw.any((e) => e.id == id && _shows(e));

  /// 现在之后最近的一件事，说话问日程时用。
  CalEvent? get next => events.value
      .map((e) => e.raw)
      .where((e) => !e.allDay && !e.cancelled && e.start.isAfter(w.now()))
      .firstOrNull;

  /// 清掉拉来的日程。手机日历还在原处，下次刷新会再读到，和真的一样。
  void wipe() {
    hints.clear();
    _opened.clear();
    _raw = const [];
    _dingAt = _phoneAt = null;
    publish();
  }

  @override
  Future<void> refresh() async {
    final on = [_ding, _phone].where((s) => s.on && !s.locked).toList();
    if (on.isEmpty) {
      throw const BrainError(
        '还没有日历。去「连接与授权」连上钉钉，或者允许读手机日历，日程才会出现。',
        fix: Fix.configure,
        arg: 'dingtalk',
        code: 'no_source',
      );
    }
    await w.pause(kOverNet);
    if (_raw.isEmpty) _raw = _seed(w.plan);
    if (_ding.err == null) _dingAt = w.now();
    _phoneAt = w.now();
    publish();
    // 有一个拉到就算更新了，没拉到的那个在来源那一行写着。
    if (on.every((s) => s.err != null)) throw on.first.problem(w.now());
  }

  void _put(CalEvent e) => _raw = [for (final x in _raw) x.id == e.id ? e : x];

  static CalEvent _replied(CalEvent e, Reply r) => CalEvent(
    id: e.id,
    source: e.source,
    title: e.title,
    start: e.start,
    end: e.end,
    allDay: e.allDay,
    place: e.place,
    organizer: e.organizer,
    people: e.people,
    joinUrl: e.joinUrl,
    myReply: r,
    cancelled: e.cancelled,
  );

  @override
  Future<void> reply(String id, Reply r) async {
    final e = byId(id);
    if (e.source != 'dingtalk') throw const BrainError('手机日历里的日程不能在这里回复，去手机日历里改。', code: 'not_ding');
    if (e.cancelled) throw const BrainError('这场会已经取消了，不用回复。', code: 'event_cancelled');
    w.needNet();
    if (!w.connect.ok(ServiceId.dingtalk)) {
      throw const BrainError('钉钉授权过期了，回复没发出去。重新连接后再点一次。', fix: Fix.configure, arg: 'dingtalk', code: 'auth');
    }
    await w.pause(kOverNet);
    _put(_replied(e, r));
    publish();
  }

  @override
  Future<void> join(String id) async {
    final e = byId(id);
    if (e.cancelled) throw const BrainError('这场会已经取消了。', code: 'event_cancelled');
    if (e.joinUrl == null) throw const BrainError('这条日程里没有入会链接。去日历里看看在哪儿开。', code: 'no_link');
    w.needNet();
    await w.pause(kOverNet);
    // 只打开会议，不替他回复「参加」：回复是对外答应的事，要他自己按（docs/06 的 JOIN-01）。
    _opened.add(id);
    publish();
    w.today.putMeeting(e);
    w.say('这是演示', '真的用起来，这里会在手机上打开钉钉会议。');
  }

  @override
  Future<void> ride(String id) async {
    final e = byId(id);
    if (e.cancelled) throw const BrainError('这条日程已经取消了。', code: 'event_cancelled');
    if (!isRealPlace(e.place)) {
      throw BrainError(
        e.place.isEmpty ? '这条日程没写地点，算不了车费。在日历里补上地点再试。' : '日程里写的「${e.place}」不是能打车去的地方。在日历里写上具体地点再试。',
        code: 'no_place',
      );
    }
    // 演示只认得这一处，别的当作滴滴里搜不到。
    if (id != kDinnerId) throw BrainError('滴滴里没找到「${e.place}」。说全一点再试，比如加上区名、分店名。', code: 'no_place');
    await w.today.estimate();
  }
}

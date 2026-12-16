/// 今天、日程：叫车、比价、入会、来电和名片的卡。
library;

import 'package:pn_brain/demo.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

const String _ride = 'cr-dinner';
const String _price = 'cp-trip';

TodayCard? _card(DemoBrain b, String id) => b.today.cards.value.where((c) => c.id == id).firstOrNull;
DayEvent _event(DemoBrain b, String id) => b.agenda.events.value.firstWhere((e) => e.id == id);
String _hint(DemoBrain b, String id) => _event(b, id).hint;

/// 卡片每变一次记一次标题。
List<String> _titles(DemoBrain b, String id) {
  final out = <String>[];
  b.today.cards.changes.listen((_) {
    final s = _card(b, id)?.title ?? '（收起）';
    if (out.lastOrNull != s) out.add(s);
  });
  return out;
}

void main() {
  demo('要你定的排前面，其余从新到旧', (b, t) {
    final cards = b.today.cards.value;
    final first = cards.indexWhere((c) => c.actions.every((a) => !a.primary));
    expect(cards.take(3).map((c) => c.kind), [TodayKind.price, TodayKind.todo, TodayKind.minutes]);
    expect(first, greaterThanOrEqualTo(3));
    final rest = [for (final c in cards.skip(3)) c.at];
    expect(rest, [...rest]..sort((x, y) => y.compareTo(x)));
  });

  group('叫车', () {
    demo('估价、确认、接单、到了、上车、付款：每一步说清楚，日程那一行跟着变', (b, t) {
      final titles = _titles(b, _ride);
      t.get(b.agenda.ride('ev-dinner'));
      final quote = _card(b, _ride)!;
      expect(quote.title, '快车 · 约 ¥38');
      expect(quote.lines.last, '你确认后马上开始叫车，估价几分钟内有效。');
      expect(quote.actions.map((a) => a.label), ['确认叫车', '换成专车', '先不叫']);
      expect(b.today.cards.value.first.id, _ride, reason: '等你确认的在最前面');
      expect(_hint(b, 'ev-dinner'), '18:20 该出发 · 路上约 25 分钟', reason: '没确认就还没叫车');

      t.get(b.today.run(_ride, 'order'));
      expect(_hint(b, 'ev-dinner'), '正在叫车');
      t.elapse(sec(4));
      expect(_hint(b, 'ev-dinner'), '已叫车 · 司机 3 分钟到');
      final track = b.today.tracks.value.firstWhere((k) => k.id == 'tk-cr-dinner');
      expect((track.title, track.hint, track.act!.label), ('去鹿港小镇 · 打车', '已叫车 · 司机 3 分钟到', '看一下'));
      expect(t.refused(b.agenda.ride('ev-dinner')).code, 'ride_busy', reason: '不会叫第二辆');
      t.elapse(sec(30));
      expect(titles, [
        '快车 · 约 ¥38',
        '正在下单',
        '正在叫车',
        '司机已接单 · 3 分钟到',
        '司机到了 · 公司南门',
        '行程中 · 14:30 到',
        '到了，去滴滴付款',
      ]);
      expect(_card(b, _ride)!.lines.last, '付款在滴滴 App 里，背夹不碰钱。');
      t.get(b.today.run(_ride, 'open'));
      expect(_card(b, _ride)!.title, '到了 · 鹿港小镇');
      expect(_card(b, _ride)!.lines.join(), isNot(contains('¥')), reason: '实付多少我们不知道');
    });

    demo('等司机时取消：说可能要付取消费，不会自己再叫', (b, t) {
      t.get(b.agenda.ride('ev-dinner'));
      t.get(b.today.run(_ride, 'order'));
      t.elapse(sec(4));
      expect(_card(b, _ride)!.lines.last, contains('可能要付取消费'));
      t.get(b.today.run(_ride, 'cancel'));
      expect(_card(b, _ride)!.title, '这趟车取消了');
      expect(_card(b, _ride)!.lines.last, '有没有取消费，以滴滴里写的为准。');
      t.elapse(const Duration(minutes: 10));
      expect(_card(b, _ride)!.title, '这趟车取消了');
      expect(_hint(b, 'ev-dinner'), contains('该出发'));
      t.get(b.agenda.ride('ev-dinner'));
      expect(_card(b, _ride)!.title, '快车 · 约 ¥38');
    });

    demo('估价放了 5 分钟：按新价格再问一次，不拿旧价格下单', (b, t) {
      t.get(b.agenda.ride('ev-dinner'));
      t.elapse(const Duration(minutes: 5, seconds: 1));
      expect(_card(b, _ride)!.title, '刚才的估价过期了');
      expect(_card(b, _ride)!.lines.first, '重新估了一次：快车约 ¥41，比刚才贵 ¥3。');
      t.get(b.today.run(_ride, 'order'));
      t.elapse(ms(1200));
      expect(_card(b, _ride)!.lines.first, contains('¥41'));
    });

    demo('没开「直接叫车」：只去滴滴里填好，不下单', (b, t) {
      t.get(b.connect.save(ServiceId.didi, {'allow_order': 'false'}));
      t.get(b.agenda.ride('ev-dinner'));
      t.elapse(const Duration(minutes: 5, seconds: 1));
      expect(_card(b, _ride)!.title, '刚才的估价过期了');
      expect(_card(b, _ride)!.actions.first.label, '去手机滴滴确认', reason: '过期以后也不能冒出一颗直接下单的');
      t.get(b.today.run(_ride, 'no'));
      t.get(b.agenda.ride('ev-dinner'));
      expect(_card(b, _ride)!.actions.first.label, '去手机滴滴确认');
      expect(_card(b, _ride)!.lines.last, contains('确认前不会下单'));
      expect(t.refused(b.today.run(_ride, 'order')).code, 'stale_card', reason: '没开就没有「确认叫车」');
      t.get(b.today.run(_ride, 'open'));
      t.elapse(const Duration(minutes: 1));
      expect(_card(b, _ride)!.title, '等你在滴滴里点「呼叫」');
    });

    demo('还没有司机接单就取消：说不用付钱', (b, t) {
      t.get(b.agenda.ride('ev-dinner'));
      t.get(b.today.run(_ride, 'order'));
      t.elapse(sec(2));
      expect(_card(b, _ride)!.title, '正在叫车');
      t.get(b.today.run(_ride, 'cancel'));
      expect(_card(b, _ride)!.lines.last, '没有司机接单，不用付钱。');
    });

    demo('叫专车一直没回音：不再叫第二辆；点「再查一次」找到那一单，接着走', (b, t) {
      t.get(b.agenda.ride('ev-dinner'));
      t.get(b.today.run(_ride, 'lux'));
      t.get(b.today.run(_ride, 'order'));
      t.elapse(const Duration(minutes: 3));
      final c = _card(b, _ride)!;
      expect((c.title, c.level), ('叫车结果没确认', Level.bad));
      expect(c.lines.first, contains('没有再叫一次'));
      expect(c.actions.map((a) => a.label), ['打开滴滴', '再查一次']);
      expect(_hint(b, 'ev-dinner'), '叫车结果没确认');
      expect(t.refused(b.agenda.ride('ev-dinner')).text, contains('先别再叫'));
      t.get(b.today.run(_ride, 'open'));
      expect(_card(b, _ride)!.title, '叫车结果没确认', reason: '打开滴滴看了一眼，还是要查了才知道');
      t.get(b.today.run(_ride, 'check'));
      expect(_card(b, _ride)!.title, '正在叫车');
      t.elapse(sec(2));
      expect(_card(b, _ride)!.title, '司机已接单 · 3 分钟到');
    });

    demo('换成专车：价格跟着变，叫上以后写的也是专车', (b, t) {
      t.get(b.agenda.ride('ev-dinner'));
      t.get(b.today.run(_ride, 'lux'));
      expect(_card(b, _ride)!.title, '专车 · 约 ¥62');
      t.get(b.today.run(_ride, 'lux'));
      expect(_card(b, _ride)!.title, '快车 · 约 ¥38');
      t.get(b.today.run(_ride, 'lux'));
      t.get(b.today.run(_ride, 'order'));
      t.elapse(sec(5));
      t.get(b.today.run(_ride, 'check'));
      expect(_card(b, _ride)!.lines.first, '去鹿港小镇 · 专车 约 ¥62');
    });

    demo('「确认叫车」连点两下，只叫一辆', (b, t) {
      final titles = _titles(b, _ride);
      t.get(b.agenda.ride('ev-dinner'));
      final one = b.today.run(_ride, 'order'), two = b.today.run(_ride, 'order');
      t.get(one);
      t.get(two);
      t.elapse(const Duration(minutes: 1));
      expect(titles.where((s) => s == '正在下单'), hasLength(1));
    });

    demo('先不叫：卡收起，什么都没发生', (b, t) {
      t.get(b.agenda.ride('ev-dinner'));
      t.get(b.today.run(_ride, 'no'));
      expect(_card(b, _ride), isNull);
      t.elapse(const Duration(minutes: 6));
      expect(_card(b, _ride), isNull);
    });

    demo('滴滴的 key 坏了、找不到地方、没写地点，各说各的', scene: DemoScene.authExpired, (b, t) {
      final e = t.refused(b.agenda.ride('ev-dinner'));
      expect((e.fix, e.arg), (Fix.configure, 'didi'));
      expect(t.refused(b.agenda.ride('ev-trip')).text, startsWith('滴滴里没找到「上海 · 星河智能」。'));
      expect(t.refused(b.agenda.ride('ev-review')).text, startsWith('这条日程没写地点'));
      expect(t.refused(b.agenda.ride('ev-sample')).text, startsWith('日程里写的「样机间」不是能打车去的地方'));
      expect(t.refused(b.agenda.ride('ev-cancel')).code, 'event_cancelled');
      expect(t.refused(b.agenda.ride('ev-none')).code, 'gone');
      final can = [
        for (final e in b.agenda.events.value)
          if (e.canRide) e.id,
      ];
      expect(can, ['ev-dinner', 'ev-trip', 'ev-dentist'], reason: '会议室不给「叫车」');
    });
  });

  group('比价', () {
    demo('推荐的那班赶得上：落地到见面至少留一个小时', (b, t) {
      final best = _card(b, _price)!.lines.first;
      expect(best, contains('推荐'));
      final land = RegExp(r'→ (\d\d):(\d\d)').firstMatch(best)!;
      final trip = _event(b, 'ev-trip').raw.start;
      final at = DateTime(trip.year, trip.month, trip.day, int.parse(land[1]!), int.parse(land[2]!));
      expect(trip.difference(at), greaterThanOrEqualTo(const Duration(hours: 1)));
    });

    demo('挑一个：写明还没出票，日程和跟进那一行都变；能回到平台', (b, t) {
      t.get(b.today.run(_price, 'pick:A'));
      expect(_card(b, _price)!.title, '东航 MU5331 · ¥620');
      expect(_card(b, _price)!.lines.last, contains('还没下单'));
      expect(_hint(b, 'ev-trip'), contains('还没出票'));
      expect(b.today.tracks.value.firstWhere((k) => k.id == 'tk-trip').hint, contains('东航'));
      t.get(b.today.run(_price, 'back'));
      expect(b.banner.value!.text, contains('飞猪'));
    });

    demo('途牛没有单个航班的链接，不说打开了详情页', (b, t) {
      t.get(b.today.run(_price, 'pick:B'));
      expect(b.banner.value!.text, contains('航班号已经复制好'));
    });

    demo('自己订：卡收起', (b, t) {
      t.get(b.today.run(_price, 'no'));
      expect(_card(b, _price), isNull);
      expect(_hint(b, 'ev-trip'), '你自己订票');
    });

    demo('少一家就少一行，说清楚少了谁；只看直飞又没有直飞时不给空卡', (b, t) {
      t.get(b.connect.remove(ServiceId.relay));
      t.get(b.talk.ask('看看去上海的机票'));
      t.elapse(sec(3));
      final card = _card(b, _price)!;
      expect(card.title, '周五去上海 · 1 个方案');
      expect(card.lines.join(), contains('飞猪、同程这次没查到'));
      expect(_hint(b, 'ev-trip'), '还没订票 · 比了 1 个航班');
      t.get(b.prefs.save(b.prefs.value.value.copyWith(directOnly: true)));
      t.get(b.talk.ask('看看去上海的机票'));
      t.elapse(sec(3));
      expect(b.talk.entries.value.first.body, contains('只看直飞'));
    });
  });

  group('日程', () {
    demo('入会：只打开会议，不替你回复「参加」；写明进没进会以钉钉为准，不说「已入会」', (b, t) {
      t.get(b.agenda.join('ev-review'));
      expect(_event(b, 'ev-review').raw.myReply, Reply.none, reason: '回复是对外答应的事，要自己按');
      expect(_hint(b, 'ev-review'), '已在钉钉打开');
      final card = _card(b, 'cj-review')!;
      expect(card.title, '已在钉钉打开 · 产品评审');
      expect(card.lines, ['14:30 · 李娜发起 · 6 人', '进没进会，以钉钉里为准。']);
      expect(allText(b).values.join(), isNot(contains('已入会')));
      t.get(b.today.run('cj-review', 'join'));
      t.get(b.agenda.reply('ev-review', Reply.accepted));
      expect(_event(b, 'ev-review').raw.myReply, Reply.accepted);
    });

    demo('授权过期：会照样打得开，回复发不出去，说去哪重新连', scene: DemoScene.authExpired, (b, t) {
      t.get(b.agenda.join('ev-review'));
      expect(_card(b, 'cj-review')!.title, '已在钉钉打开 · 产品评审');
      expect(t.refused(b.agenda.reply('ev-review', Reply.accepted)).arg, 'dingtalk');
      expect(_event(b, 'ev-review').raw.myReply, Reply.none);
    });

    demo('不参加：提醒撤掉，也不再给入会', (b, t) {
      t.get(b.agenda.reply('ev-review', Reply.declined));
      expect(_hint(b, 'ev-review'), '你回复了不参加，不再提醒');
      expect(_event(b, 'ev-review').canJoin, isFalse);
      expect(t.refused(b.agenda.reply('ev-dinner', Reply.declined)).code, 'not_ding');
      expect(t.refused(b.agenda.join('ev-cancel')).code, 'event_cancelled');
    });

    demo('刷新：两个日历都写上新的时间', (b, t) {
      t.elapse(const Duration(minutes: 10));
      t.get(b.agenda.refresh());
      expect(b.agenda.sources.value.map((s) => s.text), ['上次同步 14:15', '上次同步 14:15']);
    });

    demo('多留几分钟：出发时间往前挪，跟进里的也一起变', (b, t) {
      final track = b.today.tracks.value.first;
      expect((track.title, track.hint), ('今天去鹿港小镇', '18:20 出发正好 · 18:10 提醒你叫车'));
      t.get(b.prefs.save(b.prefs.value.value.copyWith(spareMin: 30)));
      expect(_hint(b, 'ev-dinner'), startsWith('18:05 该出发'));
      expect(b.today.tracks.value.first.hint, startsWith('18:05 出发'));
    });

    demo('开完之前都能入会；开始以后不再说「几点提醒你」', (b, t) {
      // 评审排在 14:30。
      expect((_hint(b, 'ev-review'), _event(b, 'ev-review').canJoin), ('14:25 提醒你入会', true));
      t.elapse(const Duration(minutes: 30));
      t.get(b.agenda.refresh());
      expect((_hint(b, 'ev-review'), _event(b, 'ev-review').canJoin), ('', true), reason: '迟到了也还能进');
      t.elapse(const Duration(hours: 1));
      t.get(b.agenda.refresh());
      expect(_event(b, 'ev-review').canJoin, isFalse, reason: '开完了就不给了');
    });
  });

  demo('收起一张卡；点已经不在的卡，说看最新的', (b, t) {
    final call = b.today.cards.value.firstWhere((c) => c.kind == TodayKind.call);
    expect(call.lines, contains('137****1207'));
    t.get(b.today.run(call.id, 'todo'));
    expect(b.todos.items.value.map((x) => x.todo.title), contains('给陈经理回电话'));
    expect(_card(b, call.id), isNull);
    final badge = b.today.cards.value.firstWhere((c) => c.kind == TodayKind.badge);
    t.get(b.today.dismiss(badge.id));
    expect(_card(b, badge.id), isNull);
    expect(t.refused(b.today.run(badge.id, 'x')).code, 'stale_card');
  });

  demo('录音盘满了的提醒：划掉就不再冒出来，清出地方以后自己收起', scene: DemoScene.storageFull, (b, t) {
    expect(_card(b, 'fs-disk')!.route, '/device/storage');
    t.get(b.today.dismiss('fs-disk'));
    t.get(b.files.refresh());
    expect(_card(b, 'fs-disk'), isNull);
    t.get(b.files.clean());
    expect(_card(b, 'fs-disk'), isNull);
    expect(b.files.info.value!.freeMin, greaterThan(60));
    expect(b.clip.view.value.hint, isNull);
  });
}

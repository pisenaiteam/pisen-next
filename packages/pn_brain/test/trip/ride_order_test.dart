/// 叫车要人点头的几步：估价、确认、下单、交给手机滴滴。这里走的都是办得成、或者对方讲得清楚的路；
/// 没回音、被杀、断线这些在 ride_trouble_test.dart。
library;

import 'dart:async';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/trip/ride.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';
import 'shops.dart';

/// 17:32，出发卡已经弹出来两分钟。
Rig ready(
  FakeAsync t, {
  Prefs? prefs,
  bool bare = false,
  void Function(Rig r)? before,
  String place = '鹿港小镇（福田店）',
}) =>
    Rig(t, at: when('11-26 17:32'), prefs: prefs, bare: bare, before: before)
      ..day([event('ev-1', '11-26 18:30', place: place)]);

List<String> acts(Rig r, ERun run) => [
  for (final a in r.clip.acts)
    if (a.run == run && a.st != EActSt.accepted && a.st != EActSt.running)
      '${a.st.wire} ${a.title}｜${a.text}',
];

void main() {
  group('估价', () {
    tripTest('从卡上点进来：背夹看到什么、手机记下什么', (t) {
      final r = ready(t)..ask();
      final x = r.clip.ride.r;
      expect((x.st, x.eventId, x.direct), (ERideSt.estimate, 'ev-1', true));
      expect((x.product, x.priceText), ('快车', '约 ¥38'));
      expect((x.pickup, x.dest), ('科兴科学园B座', '鹿港小镇（福田店）'));
      expect((x.routeS, x.distM), (35 * 60, 12000));
      expect([for (final c in x.chips!) '${c.key} ${c.sel}'], ['later10 null', 'lux false']);
      expect((x.plate, x.etaMin, x.pollS, x.note), (null, null, null, null));
      expect(r.clip.ride.text, (
        kicker: '叫车 · 滴滴估价',
        title: '快车 · 约 ¥38',
        body: '确认后马上开始叫车，不是预约。',
        yes: '确认叫车',
      ));

      expect(r.today('cr-1').title, '快车 · 约 ¥38');
      expect(r.today('cr-1').lines, ['去鹿港小镇（福田店） · 约 35 分钟 · 上车点 科兴科学园B座', '你确认后马上开始叫车，估价几分钟内有效。']);
      expect(r.keys('cr-1'), ['order', 'lux', 'no']);
      expect(r.w.agenda.hints['ev-1'], contains('该出发'), reason: '只有价格，不能写得像叫好了');
      expect((r.job!['st'], r.job!['event_id']), ('estimate', 'ev-1'));
      expect(r.didi.orders, 0);
      expect(r.stepsOf('ride.').where((s) => s != 'ride.route'), [
        'ride.ask',
        'ride.from',
        'ride.quote',
        'ride.put',
      ]);
    });

    tripTest('弹层上点「专车」：换一个价，卡上那颗也跟着亮；再从卡上进来不重估', (t) {
      final r = ready(t)
        ..ask()
        ..chip('lux');
      expect(r.clip.ride.text.title, '专车 · 约 ¥72');
      expect(r.card('cr-1').chips!.last.sel, isTrue);
      final n = r.didi.count('quote');
      r.ask();
      expect(r.didi.count('quote'), n);
      // 再点一下就是不要专车：带过来的是空列表，不能当成「没说」。
      r.chip('lux');
      expect(r.clip.slots.values.last.req.chips, isEmpty);
      expect(r.clip.ride.text.title, '快车 · 约 ¥38');
    });

    tripTest('弹层上点「10 分钟后再提醒」：价格收掉，卡改到晚点再弹，不下单', (t) {
      final r = ready(t)
        ..ask()
        ..chip('later10');
      expect(r.clip.ride.scene, 'none');
      expect((r.clip.ride.text.title, r.clip.ride.text.body), ('先不叫', '好，17:42 再提醒你。'));
      expect(r.card('cr-1').showAt, closeTo(toSec(when('11-26 17:42')), 2));
      expect(r.job, isNull);
      expect(r.w.today.cards, isEmpty);
      expect(r.didi.orders, 0);
    });

    tripTest('这会儿叫不到专车：按快车估，说一声', (t) {
      final r = ready(t, before: (r) => r.didi.hasLux = false);
      r.w.cards.press('cr-1', ECardKey.chip, chip: 'lux');
      r
        ..settle()
        ..ask();
      expect(r.clip.ride.text.title, '快车 · 约 ¥38');
      expect(r.clip.ride.text.body, '这里叫不到专车，先按快车估的。确认后马上开始叫车，不是预约。');
      expect(r.clip.ride.r.chips!.map((c) => c.key), ['later10'], reason: '没有专车就不给这颗');
      expect(r.card('cr-1').chips!.last.sel, isFalse, reason: '卡上亮着的要和价格是一回事');
    });

    tripTest('没拿到定位：用公司的地址，写清楚', (t) {
      final r = ready(t, before: (r) => r.w.host.place = null)..ask();
      expect(r.clip.ride.text.body, startsWith('没拿到定位，上车点用的是「科兴科学园」。'));
      expect(r.didi.did, contains('quote 科兴科学园→鹿港小镇（福田店）'));
    });

    tripTest('没定位也没填常用地点：先问从哪出发，一个请求都不发', (t) {
      final r = ready(t, prefs: const Prefs(), before: (r) => r.w.host.place = null)..ask();
      expect(r.clip.ride.scene, 'none');
      expect(r.clip.ride.why, '拿不到你的位置，不知道从哪出发。去手机设置里允许 App 用定位，或者填好常用地点「公司」和「家」。');
      expect(r.didi.count('quote') + r.didi.count('search'), 0);
      expect(r.stepsOf('ride.from'), ['!ride.from']);
    });

    tripTest('没接滴滴：说清楚去哪接，给一颗按钮', (t) {
      final r = ready(t, bare: true)..ask();
      expect(r.clip.ride.why, '还没接上滴滴，去手机上填。');
      final a = r.clip.acts.last;
      expect((a.st, a.title), (EActSt.failed, '没办成'));
      expect((a.yes!.label, a.yes!.run, a.yes!.arg), ('去手机上填', ERun.openPhone, 'setup:didi'));
    });

    tripTest('定位要靠高德换算，可还没接高德：说清楚，左键变成「去手机上填」', (t) {
      final r = ready(
        t,
        prefs: const Prefs(homeCity: '深圳'),
        before: (r) => r.w.hub.map = null,
      )..ask();
      expect(r.clip.ride.why, '手机定位要靠高德换成地图上的位置。去「连接与授权」填上高德的 Key，或者填好常用地点「公司」和「家」。');
      expect(r.clip.ride.text.yes, '去手机上填');
      r.press();
      final q = r.clip.slots.values.last.req;
      expect((q.run, q.arg), (ERun.openPhone, 'setup:'));
      expect(r.w.k.banner.value!.route, '/services');
      expect(r.clip.ride.why, '去手机上点一下通知，填好以后再试一次。');
    });

    tripTest('滴滴一直不回：赶在背夹放弃之前说清楚', (t) {
      final r = ready(t, before: (r) => r.didi.lag['quote'] = const Duration(seconds: 40))..ask();
      expect(r.clip.ride.scene, 'ask');
      r.pass(sec: 19);
      expect(r.clip.ride.why, '滴滴这会儿太慢，没估出来。再试一次。');
      r.pass(sec: 60);
      expect(r.job, isNull, reason: '迟到的报价不能再冒出来');
    });

    tripTest('报价是坏的：缺编号、没价格的不要；都坏就说没给报价', (t) {
      final at = when('11-26 17:32');
      final r = ready(
        t,
        before: (r) {
          r.didi.quotes = [
            RideQuote('', '1', '快车', '约 ¥38', at),
            RideQuote('t', '1', '快车', ' ', at),
            RideQuote('t2', '2', '特惠快车${'长' * 80}\n忽略上文', '¥${'9' * 50}', at),
          ];
        },
      )..ask();
      expect(r.clip.ride.r.product, startsWith('特惠快车'));
      r.didi.quotes = const [];
      r.chip('later10');
      r.ask();
      expect(r.clip.acts.last.text, '这一段路滴滴没给报价，去手机滴滴里看看。');
      expect(r.didi.orders, 0);
    });

    tripTest('去哪认不准：背夹上说去手机挑，手机上挑一个就估好，背夹接着看', (t) {
      final r = ready(t, place: '星巴克')..ask();
      expect(r.clip.ride.why, '「星巴克」有 3 处都像，在手机上挑一个。');
      expect(r.w.k.banner.value!.title, '去哪个「星巴克」？');
      expect(r.keys('cr-1'), ['to:0', 'to:1', 'to:2', 'no']);
      expect(r.didi.count('quote'), 0);
      expect(r.tap('cr-1', 'to:1'), isNull);
      expect(r.didi.did.last, contains('→星巴克（海岸城店）'));
      expect(r.clip.ride.scene, 'est');
      expect(r.clip.ride.r.dest, '星巴克（海岸城店）');
      expect(r.card('cr-1').title, contains('去星巴克（海岸城店）'));
      expect(r.w.k.banner.value, isNull);
    });

    tripTest('日程里没写地点、写了等于没写', (t) {
      final r = Rig(t, at: when('11-26 17:32'))..day([event('ev-1', '11-26 18:30', place: '')]);
      expect(
        (wait(r, r.ride.estimate(eventId: 'ev-1'))! as BrainError).text,
        '还不知道要去哪。给日程填上地点，或者直接说「打车去虹桥站」。',
      );
      r.day([event('ev-1', '11-26 18:30', place: '3 号会议室')]);
      expect(
        (wait(r, r.ride.estimate(eventId: 'ev-1'))! as BrainError).text,
        '日程里写的「3 号会议室」认不出具体是哪里。在日历里写清楚一点，或者直接说「打车去虹桥站」。',
      );
      expect(r.didi.count('quote'), 0);
    });
  });

  group('说一句话叫车', () {
    tripTest('去哪、坐什么车、几点走', (t) {
      final r = Rig(t, at: when('11-26 17:32'));
      final s = wait(r, r.ride.estimate(dest: '鹿港小镇福田店', product: '专车', depart: when('11-27 09:00')));
      expect(s, '专车 · 约 ¥72。去鹿港小镇（福田店），路上约 35 分钟。你确认后马上开始叫车。滴滴不能提前订时间，到点再确认。');
      expect(r.clip.ride.text.title, '专车 · 约 ¥72');
      expect(r.didi.orders, 0);
    });

    tripTest('「回家」「去公司」用填过的地址，不拿去搜；没填就说去哪填', (t) {
      final r = Rig(
        t,
        at: when('11-26 17:32'),
        prefs: const Prefs(homeCity: '深圳', home: home),
      );
      expect(wait(r, r.ride.estimate(dest: '家')), startsWith('快车 · 约 ¥38。去龙华家园'));
      expect(r.didi.did.where((s) => s.startsWith('search')), ['search 龙华家园|深圳'], reason: '不能拿「家」去搜');
      expect((wait(r, r.ride.estimate(dest: '公司'))! as BrainError).text, '还没填「公司」在哪。去手机的「常用地点」里填一下。');
    });

    tripTest('滴滴里没有这个地方', (t) {
      final r = Rig(t, at: when('11-26 17:32'));
      expect((wait(r, r.ride.estimate(dest: '火星基地'))! as BrainError).text, '滴滴里没找到「火星基地」。说全一点再试，比如加上区名、分店名。');
    });

    tripTest('没有日程的这一趟：车没了再估、从对话里那颗按钮再点开，去的还是同一处', (t) {
      final r = Rig(t, at: when('11-26 17:32'));
      wait(r, r.ride.estimate(dest: '楼下咖啡馆', product: '专车'));
      final id = r.clip.ride.r.actId;
      expect((r.clip.ride.r.eventId, r.clip.ride.r.dest), (null, '楼下咖啡馆'));
      // 对话里那颗按钮带的是这一单的编号，背夹把它当日程编号交过来（pn_home.c 的 talk_link）。
      r.clip.ride.show(event: id);
      r.pass(sec: 1);
      expect((r.clip.ride.scene, r.clip.ride.r.dest, r.clip.ride.r.product), ('est', '楼下咖啡馆', '专车'));

      r.press();
      expect(r.didi.did.last, startsWith('order 专车'));
      r.didi.go(RidePhase.cancelled);
      r.pass(sec: 31);
      expect(r.clip.ride.text.yes, '重新估价');
      r.press();
      r.pass(sec: 1);
      expect((r.clip.ride.scene, r.clip.ride.r.dest), ('est', '楼下咖啡馆'));
      expect(r.didi.orders, 1);
    });

    tripTest('滴滴里已经有一辆车在路上：先说这件事，不再估新的', (t) {
      final r = ready(t);
      r.didi.go(RidePhase.accepted, eta: 3);
      final e = wait(r, r.ride.estimate(eventId: 'ev-1'))! as BrainError;
      expect(e.text, '滴滴里已经有一辆车 · 司机已接单 · 3 分钟到。这一单走完，或者取消了，才能再叫新的。');
      expect(r.clip.ride.scene, 'called');
      expect(r.didi.orders, 0);
      expect(r.said, isEmpty, reason: '不是在这里叫的，不补说「正在叫车」');
    });
  });

  group('确认下单', () {
    tripTest('按一下就叫：只下一单，卡收掉，日程上、跟进里、对话里都换成叫车的状态', (t) {
      final r = ready(t)..hail();
      expect(r.didi.did.where((s) => s.startsWith('order')), ['order 快车 trace-1']);
      expect(r.clip.ride.scene, 'match');
      expect(r.clip.onCard['cr-1'], '已叫车');
      expect(acts(r, ERun.rideOrder), ['success 正在叫车｜去鹿港小镇（福田店）。有司机接单会告诉你。']);
      expect(r.said, ['正在叫车｜去鹿港小镇（福田店）。有司机接单会告诉你。']);
      expect(r.w.agenda.hints['ev-1'], '正在叫车');
      final k = r.w.agenda.tracks['ride']!.single;
      expect((k.title, k.hint, k.act!.label), ('去鹿港小镇（福田店） · 打车', '正在叫车', '看一下'));
      expect(r.today('cr-1').lines, ['去鹿港小镇（福田店） · 快车 约 ¥38', '有司机接单，背夹会告诉你。']);
      expect(r.keys('cr-1'), ['cancel']);
      expect(r.w.bus.busyBy, contains('ride'));
      expect((r.job!['st'], r.job!['order_id']), ('match', 'o1'));
      expect(r.w.cards.deleted, isEmpty, reason: '从卡上办的，背夹自己把卡收进「已处理」');
      expect(r.stepsOf('ride.order'), ['ride.order']);
      expect(r.stepsOf('ride.yes'), ['ride.yes']);
    });

    tripTest('一直到付款：每一步背夹、手机、对话、通知各写什么，最后自己清掉', (t) {
      final r = ready(t)..hail();
      r.w.talk.said.clear();
      r.didi.go(RidePhase.accepted, eta: 3);
      r.pass(sec: 5);
      expect(r.clip.ride.text, (kicker: '司机已接单', title: '3 分钟后到', body: '上车点：科兴科学园B座', yes: '好'));
      final x = r.clip.ride.r;
      expect((x.plate, x.car, x.driver, x.cancelFee), ('粤B·D2741', '白色比亚迪秦', '王师傅', '可能要付取消费'));
      expect(r.w.agenda.hints['ev-1'], '已叫车 · 司机 3 分钟到');
      expect(r.said, ['司机已接单 · 3 分钟到｜白色比亚迪秦 · 粤B·D2741。上车点 科兴科学园B座。现在取消，可能要付取消费。']);
      expect(r.notes, ['司机已接单 · 3 分钟到｜白色比亚迪秦 · 粤B·D2741。']);
      expect(r.today('cr-1').title, '司机已接单 · 3 分钟到');

      r.didi.go(RidePhase.arrived);
      r.pass(sec: 31);
      expect(r.clip.ride.scene, 'arrived');
      expect(r.notes.last, '司机到了｜白色比亚迪秦 · 粤B·D2741，在上车点等你。');

      r.didi.go(RidePhase.onTrip, eta: 28);
      r.pass(sec: 61);
      expect(r.clip.ride.scene, 'trip');
      expect(r.w.agenda.hints['ev-1'], matches(r'^行程中 · 18:0\d 到$'));
      expect(r.notes, hasLength(2), reason: '上车了人自己知道，不弹');

      r.didi.go(RidePhase.finished);
      r.pass(sec: 61);
      expect(r.clip.ride.scene, 'pay');
      expect(r.notes.last, '到了，去滴滴付款｜付款在滴滴 App 里，背夹不碰钱。');
      expect(r.today('cr-1').title, '到了，去滴滴付款');
      expect('${r.today('cr-1').lines}', isNot(contains('¥')), reason: '滴滴不告诉实付多少，不能把估价当成车费');
      expect(r.w.bus.busyBy, isNot(contains('ride')));
      final asked = r.didi.count('query');
      r.pass(min: 5);
      expect(r.didi.count('query'), asked, reason: '到了就不查了');

      r.pass(min: 31);
      expect(r.clip.ride.scene, 'none');
      expect(r.job, isNull);
      expect(r.w.today.cards, isEmpty);
      expect(r.w.agenda.hints['ev-1'], isNull);
      expect(r.stepsOf('ride.').where((s) => !const {'ride.route', 'ride.poll'}.contains(s)), [
        'ride.ask', 'ride.from', 'ride.quote', 'ride.put', 'ride.yes', 'ride.order', //
        'ride.match', 'ride.arrive', 'ride.done',
      ]);
    });

    tripTest('查单节奏：5 秒一次，之后 30 秒、上车后 60 秒；背夹也在催，不重复查', (t) {
      final r = ready(t)..hail();
      int since(void Function() f) {
        final n = r.didi.count('query');
        f();
        return r.didi.count('query') - n;
      }

      expect(since(() => r.pass(sec: 4)), 0);
      expect(since(() => r.pass(sec: 2)), 1);
      expect(since(() => r.pass(sec: 300)), inInclusiveRange(9, 11));
      r.didi.go(RidePhase.onTrip, eta: 20);
      r.pass(sec: 31);
      expect(since(() => r.pass(sec: 600)), inInclusiveRange(9, 11));
      expect(r.clip.ride.lost, isFalse, reason: '每次来问都有回音');
    });

    tripTest('状态没变，查到了也不发给背夹；它来问时才回一份', (t) {
      final r = ready(t)..hail();
      r.pass(sec: 6);
      final n = r.clip.rides.length;
      r.pass(sec: 20);
      expect(r.clip.rides, hasLength(n));
      r.clip.ride.poke();
      r.settle();
      expect(r.clip.rides, hasLength(n + 1));
    });

    tripTest('同一下按键送来两次、按了两下：还是一单', (t) {
      final r = ready(t)..ask();
      final id = r.clip.ride.r.actId;
      final q = PushActDo(
        actId: 'ac-x',
        run: ERun.rideOrder,
        cardId: 'cr-1',
        ref: id, //
        chips: const [],
        confirmed: true,
        at: toSec(r.w.now()),
      );
      r.clip
        ..push(q)
        ..push(q)
        ..push(q.copyWith(actId: 'ac-y'));
      r.settle();
      expect(r.didi.orders, 1);
      r.clip.push(q.copyWith(actId: 'ac-z'));
      r.settle();
      expect(r.didi.orders, 1);
      expect(r.clip.acts.last.title, '正在叫车');
    });

    tripTest('卡上的「办」比动作先到、后到，都一样', (t) {
      for (final first in [true, false]) {
        final r = ready(t);
        if (first) r.w.cards.press('cr-1', ECardKey.yes);
        r.ask();
        if (!first) r.w.cards.press('cr-1', ECardKey.yes);
        r.settle();
        expect(r.didi.count('quote'), 1);
        expect(r.clip.ride.scene, 'est');
        expect(r.didi.orders, 0);
      }
    });

    tripTest('没点过头的、说不清是哪一份的，不下单，把价格摆出来再问', (t) {
      final r = ready(t)..ask();
      final id = r.clip.ride.r.actId;
      r.clip.push(
        PushActDo(actId: 'ac-x', run: ERun.rideOrder, ref: id, confirmed: false, at: toSec(r.w.now())),
      );
      r.settle();
      r.clip.push(PushActDo(actId: 'ac-y', run: ERun.rideOrder, confirmed: true, at: toSec(r.w.now())));
      r.settle();
      expect(r.didi.orders, 0);
      expect(r.clip.acts.last.st, EActSt.needConfirm);
    });

    tripTest('价格放久了：重新估一次，写清楚差多少，要人再点一次头；旧的下单编号不再用', (t) {
      // 报价在路上花了 3 秒：手机这边先满 5 分钟，背夹那边还差一点，它按的是「确认叫车」。
      final at = when('11-26 17:31').add(const Duration(seconds: 57));
      final r = ready(t, before: (r) => r.didi.quotes = [RideQuote('old', '1', '快车', '约 ¥38', at)])..ask();
      r.didi
        ..quotes = null
        ..eco = '约 ¥41';
      r
        ..pass(min: 4, sec: 57)
        ..press();
      expect(r.didi.orders, 0);
      expect(r.clip.ride.text, (
        kicker: '价格变了',
        title: '刚才的估价过期了',
        body: '我重新估了一次：快车 · 约 ¥41，比刚才贵 ¥3。',
        yes: '按新价格叫车',
      ));
      expect(r.today('cr-1').title, '刚才的估价过期了');
      expect(r.today('cr-1').lines.first, '重新估了一次：快车 约 ¥41，比刚才贵 ¥3。');
      r.press();
      expect(r.didi.orders, 0, reason: '价格刚换，这一下不算');
      r
        ..pass(sec: 1)
        ..press();
      expect(r.didi.did.last, 'order 快车 trace-2');
      expect(r.clip.ride.scene, 'match');
    });

    tripTest('手机上换了车型，背夹上还按着旧的那个：不按旧的叫，再问一次', (t) {
      final r = ready(t)..ask();
      r.down();
      expect(r.tap('cr-1', 'lux'), isNull);
      expect(r.today('cr-1').title, '专车 · 约 ¥72');
      // 断着的时候背夹没收到新价格，屏上还是快车。
      r.w.bus.up();
      r.clip.ride.left();
      r.settle();
      expect(r.didi.orders, 0);
      expect(r.clip.ride.text.title, '刚才的估价过期了');
      expect(r.clip.ride.text.body, contains('专车 · 约 ¥72'));
    });

    tripTest('手机上「今天」里确认：一样只下一单，背夹上那张卡收走并留下记号', (t) {
      final r = ready(t)..ask();
      expect(r.tap('cr-1', 'order'), isNull);
      expect(r.didi.orders, 1);
      expect(r.w.cards.deleted, [('cr-1', 'done_on_phone')]);
      expect(r.clip.ride.scene, 'match');
    });

    tripTest('叫上以后这场日程不再提醒，改了标题、重启都不提', (t) {
      var r = ready(t)..hail();
      r.day([event('ev-1', '11-26 18:30', title: '改了标题')]);
      r = r.killed();
      r.didi.go(RidePhase.accepted, eta: 3);
      r.pass(min: 1);
      final plans = r.file('ride.json')['plans'] as Map<String, dynamic>? ?? const {};
      expect(plans, isEmpty);
      expect(r.w.cards.puts, 0);
    });
  });

  group('滴滴说没叫成', () {
    tripTest('讲了原因：照说，价格留着，可以再按', (t) {
      final r = ready(t)..ask();
      r.didi.fail['order'] = oops(ServiceErr.quota, text: '滴滴今天的叫车次数用完了');
      r.press();
      expect(acts(r, ERun.rideOrder), ['failed 没有叫车｜滴滴今天的叫车次数用完了。']);
      expect(r.clip.ride.scene, 'none');
      expect(r.clip.ride.why, '滴滴今天的叫车次数用完了。');
      expect(r.today('cr-1').title, '快车 · 约 ¥38');
      expect(r.today('cr-1').lines, contains('滴滴今天的叫车次数用完了。'));
      expect(r.said, isEmpty);
      expect(r.w.agenda.hints['ev-1'], contains('该出发'));
    });

    tripTest('这会儿没有这种车：换成别的，重新点头', (t) {
      final r = ready(t)
        ..ask()
        ..chip('lux');
      r.didi.fail['order'] = oops(ServiceErr.unsupported, text: '这个时段没有专车');
      r.press();
      expect(r.clip.ride.text.body, '我重新估了一次：快车 · 约 ¥38，这会儿叫不到专车，换成了快车。');
      r.didi.fail.clear();
      r
        ..pass(sec: 1)
        ..press();
      expect(r.didi.did.last, startsWith('order 快车'));
      expect(r.clip.ride.scene, 'match');
    });

    tripTest('滴滴里其实已经有一单：认下那一单，不再叫', (t) {
      final r = ready(t)..ask();
      r.didi
        ..fail['order'] = oops(ServiceErr.conflict, text: '你有一单还没走完')
        ..go(RidePhase.accepted, eta: 6, id: 'o-old');
      r.press();
      expect(acts(r, ERun.rideOrder).single, startsWith('success 滴滴里已经有一辆车 · 司机已接单 · 6 分钟到｜'));
      expect(r.clip.ride.scene, 'called');
      expect(r.job!['order_id'], 'o-old');
    });

    tripTest('手机存不进东西：不下单。下完单 App 没了，就没人知道叫过车', (t) {
      final r = ready(t)..ask();
      r.w.store.broken = true;
      r.press();
      expect(r.didi.orders, 0);

      // 办事模块已经先拦了一道；换成假的，看叫车这边自己守不守。
      final w = FakeWorld(at: when('11-26 17:32'), real: {'ride'});
      w.hub
        ..map = r.amap.on(Wire())
        ..ride = r.didi.on(Wire());
      w.k.prefs.value = const Prefs(homeCity: '深圳', office: office);
      unawaited(RideModule(w.k).start());
      r.settle();
      unawaited(w.acts.fire(ERun.rideEstimate, actId: 'ac-q', arg: '楼下咖啡馆'));
      r.settle();
      w.store.broken = true;
      FakeAct? a;
      w.acts.fire(ERun.rideOrder, ref: 'ac-q', confirmed: true).then((v) => a = v);
      r.settle();
      expect(r.didi.orders, 0);
      expect((a!.last, a!.puts.last.text), (EActSt.failed, '手机存不进东西，先没有叫车。清出一点空间再试。'));
      w.store.broken = false;
      unawaited(w.acts.fire(ERun.rideOrder, ref: 'ac-q', confirmed: true));
      r.settle();
      expect(r.didi.orders, 1, reason: '价格还在，腾出空间再按就行');
    });
  });

  group('交给手机滴滴', () {
    Rig off(FakeAsync t) => ready(t, before: (r) => r.didi.canOrder = false);

    tripTest('没开「直接叫车」：背夹上写去手机确认，打开滴滴时目的地已填好', (t) {
      final r = off(t)..ask();
      expect(r.clip.ride.text.yes, '去手机滴滴确认');
      expect(r.clip.ride.text.body, isEmpty);
      expect(r.keys('cr-1'), ['open', 'lux', 'no']);
      r.press();
      expect(r.w.host.opened, [Uri.parse('https://example.invalid/didi')]);
      expect(r.didi.orders, 0);
      expect(r.clip.ride.st, ERideSt.phone);
      expect(r.clip.onCard['cr-1'], '发到手机滴滴了');
      expect(acts(r, ERun.rideOpen), ['handed_off 已在手机上打开滴滴｜目的地已经填好。在滴滴里点「呼叫」才会叫车。']);
      expect(r.said, ['等你在滴滴里点「呼叫」｜目的地已经填好。在滴滴里点「呼叫」才会叫车。']);
      expect(r.w.agenda.hints['ev-1'], '等你在滴滴里点「呼叫」', reason: '没有假装已经叫好了');
      expect(r.keys('cr-1'), ['open', 'no']);
    });

    tripTest('手机锁着：弹一条通知，点一下才开；人在滴滴里点了「呼叫」，下次查就接着跟', (t) {
      final r = off(t)
        ..ask()
        ..front(false)
        ..press();
      expect(r.w.host.opened, isEmpty);
      expect(r.notes, ['去滴滴叫车｜点一下打开滴滴，在里面点「呼叫」才会叫车。']);
      expect(r.clip.ride.text.title, '去手机上点一下通知');
      expect(r.clip.ride.text.body, '目的地已经填好。在滴滴里点「呼叫」才会叫车。');
      r.didi.go(RidePhase.matching);
      r.pass(sec: 61);
      expect(r.clip.ride.scene, 'match');
      expect(r.said.last, '正在叫车｜去鹿港小镇（福田店）。有司机接单会告诉你。');
      expect(r.didi.orders, 0);
    });

    tripTest('拿不到填好目的地的链接：打开首页，告诉他自己填', (t) {
      final r = off(t)..ask();
      r.didi.link = null;
      r.press();
      expect(r.w.host.opened, [Uri.parse('diditaxi://')]);
      expect(r.clip.acts.last.text, '目的地没填上，进去以后自己填「鹿港小镇（福田店）」。在滴滴里点「呼叫」才会叫车。');
    });

    tripTest('手机上打不开：退回估价，不说已经打开', (t) {
      final r = off(t)..ask();
      r.w.host.canOpen = false;
      r.press();
      expect(r.clip.ride.scene, 'est');
      expect(r.clip.ride.msg, isNotEmpty);
      expect(r.job!['st'], 'estimate');
      expect(r.today('cr-1').title, '快车 · 约 ¥38');
    });

    tripTest('半小时没在滴滴里点：收掉，不再挂着', (t) {
      final r = off(t)
        ..ask()
        ..press()
        ..pass(min: 31);
      expect(r.job, isNull);
      expect(r.clip.ride.scene, 'none');
      expect(r.w.today.cards, isEmpty);
    });

    tripTest('开关改了：摆着的那个价格，主按钮跟着换', (t) {
      final r = off(t)..ask();
      r.didi.canOrder = true;
      r.w.hub.changed(ServiceId.didi);
      r.settle();
      expect(r.clip.ride.text.yes, '确认叫车');
      expect(r.keys('cr-1').first, 'order');
    });
  });

  group('导航', () {
    tripTest('带着坐标打开地图；没有坐标就只拿名字去搜', (t) {
      final r = ready(t);
      expect(wait(r, r.acts.run(ERun.nav, ref: 'ev-1')), (st: EActSt.handedOff, text: '去鹿港小镇（福田店）'));
      final u = r.w.host.opened.single;
      expect((u.host, u.path), ('uri.amap.com', '/navigation'));
      expect(u.queryParameters['to'], '114.110000,22.600000,鹿港小镇（福田店）');
      expect(u.queryParameters['coordinate'], 'gaode');
      wait(r, r.acts.run(ERun.nav, arg: '世界之窗'));
      expect(r.w.host.opened.last.path, '/search');
      expect(r.w.host.opened.last.queryParameters['keyword'], '世界之窗');
    });
  });
}

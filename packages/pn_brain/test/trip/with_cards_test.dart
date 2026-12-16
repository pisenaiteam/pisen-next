/// 叫车、比价和真的推送卡、真的「今天」接在一起，对着同一台假背夹：
/// 卡什么时候换、什么时候收，办过、说过不办以后还出不出来，过了零点还在不在。
library;

import 'dart:async';

import 'package:fake_async/fake_async.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 晚上 18:30 有个饭局，17:30 该弹卡。
Rig dinner(FakeAsync t, {String at = '11-26 14:00', bool up = true}) =>
    Rig(t, at: when(at), cards: true, up: up)..day([event('ev-1', '11-26 18:30')]);

/// 周五在上海有个会，三家都查到了。
Rig trip(FakeAsync t) => Rig(t, at: tue, cards: true, shops: three())..day([meet('11-27 14:00')]);

/// 这次打开 App 以后，一共往背夹发过几次卡。
int puts(Rig r) => r.w.bus.sent<CardPutReq>().length;

/// 「今天」上挂着哪几张。
List<String> today(Rig r) => [for (final c in r.cardsModule!.today.cards.value) c.id];

void press(Rig r, String id, ECardKey key, {String? chip}) {
  unawaited(r.held.press(id, key, chip: chip));
  r.settle();
}

void main() {
  group('该出发了', () {
    tripTest('重看多少遍，内容没变就不重发；改了标题换一版，还是那个时间弹', (t) {
      final r = dinner(t);
      expect(puts(r), 1);
      r.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
      r
        ..front(false)
        ..front(true)
        ..day([event('ev-1', '11-26 18:30')])
        ..pass(min: 5);
      expect(puts(r), 1);
      final was = r.held.slots['cr-1']!;
      r.day([event('ev-1', '11-26 18:30', title: '和李总吃饭')]);
      final c = r.held.slots['cr-1']!;
      expect(puts(r), 2);
      expect(c.body, startsWith('「和李总吃饭」18:30 开始。'));
      expect(c.showAt, was.showAt);
    });

    tripTest('断着的时候算好的卡，连上就送过去', (t) {
      final r = dinner(t, up: false);
      expect(r.held.slots, isEmpty);
      r
        ..up()
        ..pass(sec: 5);
      expect(r.held.slots['cr-1']!.title, '17:40 该出发 · 去鹿港小镇（福田店）');
    });

    tripTest('「10 分钟后再提醒」，在卡上点、在估价那一屏点：都先收起来，到点真的再弹', (t) {
      for (final onCard in [true, false]) {
        final r = dinner(t, at: '11-26 17:32');
        expect(r.held.live, ['cr-1']);
        if (onCard) {
          press(r, 'cr-1', ECardKey.chip, chip: 'later10');
        } else {
          r
            ..ask()
            ..chip('later10');
          expect(r.clip.ride.scene, 'none');
        }
        expect(r.held.live, isEmpty);
        r.pass(min: 10);
        expect(r.held.live, ['cr-1']);
        expect(r.held.slots['cr-1']!.title, '该出发了 · 去鹿港小镇（福田店）');
        expect(r.didi.orders, 0);
      }
    });

    tripTest('从卡上叫上车：卡收进「已处理」；改日程、重启都不再出', (t) {
      var r = dinner(t, at: '11-26 17:32')..hail();
      expect(r.clip.ride.scene, 'match');
      expect(r.held.slots, isEmpty);
      expect(r.held.done['cr-1']!.key, ECardKey.yes);
      expect(r.today('cr-1').title, '正在叫车');
      r.day([event('ev-1', '11-26 18:30', title: '改了标题')]);
      r = r.killed();
      r.pass(min: 2);
      expect(puts(r), 0);
      expect(r.held.slots, isEmpty);
      expect(r.keys('cr-1'), ['cancel'], reason: '重启以后按钮还点得动');
    });

    tripTest('在手机上叫的车：背夹上那张收走，记成办过了', (t) {
      final r = dinner(t, at: '11-26 17:32');
      expect(r.tap('cr-1', 'go'), isNull);
      expect(r.today('cr-1').title, '快车 · 约 ¥38');
      expect(r.held.live, ['cr-1'], reason: '只是看了价格，还没定');
      expect(r.tap('cr-1', 'order'), isNull);
      expect(r.held.slots, isEmpty);
      expect(r.held.done['cr-1']!.key, ECardKey.yes);
      expect(r.today('cr-1').title, '正在叫车');
      r.day([event('ev-1', '11-26 18:30', title: '改了标题')]);
      expect(r.held.slots, isEmpty);
    });

    tripTest('按了「这次不叫」今天不再出；又从「已处理」里点开叫上了，记成办过了', (t) {
      var r = dinner(t, at: '11-26 17:32');
      press(r, 'cr-1', ECardKey.no);
      expect(today(r), isEmpty);
      r.day([event('ev-1', '11-26 18:30', title: '改了标题')]);
      r = r.killed();
      r.pass(sec: 5);
      expect(puts(r), 0);
      expect(today(r), isEmpty);
      r.hail();
      expect(r.didi.orders, 1);
      expect(r.clip.onCard['cr-1'], '已叫车');
      expect(r.held.done['cr-1']!.key, ECardKey.yes);
      expect(r.today('cr-1').title, '正在叫车');
    });

    tripTest('过了零点：该出发的那张、还没付款的那张都还在，到点才收', (t) {
      // 00:40 的事，23:50 就该出发。
      final r = Rig(t, at: when('11-26 23:45'), cards: true)..day([event('ev-1', '11-27 00:40')]);
      expect(r.today('cr-1').title, '23:50 该出发 · 去鹿港小镇（福田店）');
      r.till('11-27 00:01');
      expect(r.today('cr-1').title, '23:50 该出发 · 去鹿港小镇（福田店）');
      expect(r.keys('cr-1'), ['go', 'no']);

      final p = Rig(t, at: when('11-26 23:45'), cards: true)..day([event('ev-1', '11-27 00:40')]);
      p.hail();
      p.didi.go(RidePhase.finished);
      p.pass(sec: 31);
      expect(p.today('cr-1').title, '到了，去滴滴付款');
      p.till('11-27 00:10');
      expect(p.keys('cr-1'), ['open']);
      p.pass(min: 10);
      expect(today(p), isEmpty);
    });
  });

  group('还没订票', () {
    tripTest('从卡上选了一班：卡收进「已处理」，重看、重启都不再出', (t) {
      var r = trip(t);
      expect(r.held.live, ['cp-1']);
      r
        ..compare()
        ..choose();
      expect(r.held.slots, isEmpty);
      expect(r.held.done['cp-1']!.key, ECardKey.yes);
      r.day([meet('11-27 14:00', title: '改了标题')]);
      r = r.killed();
      r.pass(min: 2);
      expect(puts(r), 0);
      expect(r.held.slots, isEmpty);
      expect(r.today('cp-1').title, '东航 MU5331 · ¥600');
      expect(r.keys('cp-1'), ['back']);
    });

    tripTest('「我自己订」以后又从「已处理」里点开，选了一班：以后一次为准', (t) {
      final r = trip(t);
      press(r, 'cp-1', ECardKey.no);
      expect(today(r), isEmpty);
      r.compare();
      expect(r.clip.price.scene, 'list');
      r.choose();
      expect(r.w.host.opened, hasLength(1));
      expect(r.held.done['cp-1']!.key, ECardKey.yes);
      expect(r.keys('cp-1'), ['back']);
    });

    tripTest('卡上点「只看直飞」：换成筛过的那一版，不重新弹、不重新查', (t) {
      final r = trip(t), was = r.held.slots['cp-1']!;
      press(r, 'cp-1', ECardKey.chip, chip: 'direct');
      final c = r.held.slots['cp-1']!;
      expect((c.chips!.single.sel, c.showAt), (true, was.showAt));
      expect(c.rev, greaterThan(was.rev));
      expect(r.asked, 3);
      r.compare();
      expect(r.clip.price.rows.join(), isNot(contains('中转')));
    });

    tripTest('过了一夜还没定：「今天」里那张还在，先重新查，再给选', (t) {
      final r = trip(t)..till('11-25 08:00');
      expect(r.held.live, ['cp-1']);
      final d = r.today('cp-1');
      expect([for (final a in d.actions) '${a.key} ${a.label}'], ['again 重新查一次', 'no 我自己订']);
      expect(d.lines.last, '昨天 10:00 查的，价格多半变了。');
      r.shops[1].offers = [...three()[1].offers.skip(1)];
      expect(r.tap('cp-1', 'again'), isNull);
      expect(r.asked, 6);
      expect(r.today('cp-1').lines.first, '东航 MU5331 · 07:50 → 09:55 · ¥620 · 途牛（推荐）');
      expect(r.keys('cp-1').first, startsWith('pick:'));
    });
  });
}

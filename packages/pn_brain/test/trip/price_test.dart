/// 比价：哪一趟该比、推的卡写什么、背夹上怎么看怎么选、说一句话怎么查。
/// 查不到、没网、被杀、清空这些在 price_trouble_test.dart。
library;

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';
import 'shops.dart';

Rig rig(FakeAsync t, {DateTime? at, List<Shop>? shops, Prefs? prefs, void Function(Rig r)? before}) =>
    Rig(t, at: at ?? tue, shops: shops ?? three(), prefs: prefs, before: before);

void main() {
  group('自己发现要买票的行程', () {
    tripTest('推一张卡：几点要到、为什么是这一班、几点查的、不会替人下单', (t) {
      final r = rig(t)..day([meet('11-27 14:00')]);
      final c = r.card('cp-1');
      expect(c.title, '周五去上海：东航 07:50 ¥600 最合适');
      expect(c.pill, '周五去上海还没订票，我比了 3 个航班');
      expect(c.body, '「和陈总见面」周五 14:00 开始，日程里没看到机票。周二 10:00 查的，赶得上 · 直飞里最便宜。选一个在手机上打开，不会替你下单。');
      expect(c.facts, '周五 14:00 要到上海，还没订票，我比了 3 个航班');
      expect(c.say, '东航 07:50 ¥600 最合适，09:55 到虹桥。');
      expect([for (final x in c.tl!) x.label], ['深圳起飞', '虹桥落地', '开始']);
      expect((c.yes, c.no, c.yesRun, c.ref), ('看 3 个方案', '我自己订', ERun.priceQuery, 'ev-1'));
      expect(c.src, '飞猪 / 途牛 / 同程');
      expect([for (final x in c.chips!) '${x.key}:${x.label}:${x.sel}'], ['direct:只看直飞:false']);
      expect(c.showAt, toSec(tue));
      expect(c.expireAt, toSec(when('11-27 03:50')), reason: '起飞前 4 小时就不提了');
      expect(c.loud, isNot(isTrue));

      expect(r.w.agenda.hints['ev-1'], '还没订票 · 比了 3 个航班');
      final k = r.w.agenda.tracks['price']!.single;
      expect((k.title, k.hint, k.act!.label, k.act!.arg), ('周五去上海 · 机票', '还没订票 · 比了 3 个航班', '看方案', 'ev-1'));
      final d = r.today('cp-1');
      expect((d.kicker, d.title), ('比价 · 要你定', '周五去上海 · 3 个方案'));
      expect(d.lines, [
        '东航 MU5331 · 07:50 → 09:55 · ¥600 · 飞猪（推荐）',
        '南航 CZ3525 · 08:30 → 10:45 · ¥700 · 途牛',
        '吉祥 HO1888 · 07:00 → 11:50 · 中转 · ¥430 · 飞猪',
        '推荐的理由：赶得上 · 直飞里最便宜。',
        '10:00 查的，价格以平台详情页为准。',
      ]);
      expect([for (final a in d.actions) a.label], ['东航 ¥600', '南航 ¥700', '吉祥 ¥430', '我自己订']);
      expect(r.clip.prices, isEmpty, reason: '没人在等，不发结果过去顶掉他正看着的');
      expect([for (final s in r.shops) s.asked], [1, 1, 1]);
    });

    tripTest('查成一次就不再自动查，过几天、重启也不查', (t) {
      var r = rig(t)..day([meet('11-27 14:00')]);
      r.pass(hours: 30);
      r.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
      r.settle();
      r = r.killed();
      r.pass(hours: 5);
      expect([for (final s in r.shops) s.asked], [1, 1, 1]);
      expect(r.card('cp-1').title, contains('¥600'));
    });

    tripTest('不用买票的，一次都不查', (t) {
      for (final (why, events) in [
        ('不到 800 公里，坐高铁', [meet('11-27 14:00', place: '长沙南站')]),
        ('就在本地', [meet('11-27 14:00', place: '鹿港小镇（福田店）')]),
        ('两周以后', [meet('12-09 14:00')]),
        ('四小时以内，来不及了', [meet('11-24 13:30')]),
        (
          '线上会',
          [event('ev-1', '11-27 14:00', place: '上海', join: Uri.parse('https://meeting.tencent.com/dm/a'))],
        ),
        ('会议室', [meet('11-27 14:00', place: '上海会议室')]),
        ('取消了', [event('ev-1', '11-27 14:00', place: '上海虹桥站', cancelled: true)]),
        ('说了不去', [event('ev-1', '11-27 14:00', place: '上海虹桥站', reply: Reply.declined)]),
        ('日程里有机票', [meet('11-27 14:00'), meet('11-27 07:50', id: 'ev-2', title: 'MU5331 深圳-上海', place: '')]),
        ('日程里有高铁', [meet('11-27 14:00'), meet('11-26 20:00', id: 'ev-2', title: '高铁去上海', place: '深圳北站')]),
      ]) {
        final r = rig(t)..day(events);
        expect(r.asked, 0, reason: why);
        expect(r.shown.where((c) => c.kind == ECardKind.price), isEmpty, reason: why);
      }
    });

    tripTest('写着「记得订机票」的不算已经订了', (t) {
      final r = rig(t)
        ..day([meet('11-27 14:00'), meet('11-26 09:00', id: 'ev-2', title: '记得订去上海的机票', place: '')]);
      r.pass(min: 2);
      expect(r.card('cp-1').title, startsWith('周五去上海'));
      expect(r.shown.map((c) => c.id), isNot(contains('cp-2')), reason: '那一刻不是要到上海，是要去买票');
    });

    tripTest('人已经在上海了：不提', (t) {
      final r = rig(t, before: (r) => r.w.host.place = const Place('当前位置', 31.23, 121.47, crs: 'wgs84'))
        ..day([meet('11-27 14:00')]);
      expect(r.asked, 0);
    });

    tripTest('同一趟里的两场只推一张，看最早的', (t) {
      final r = rig(t)
        ..day([
          meet('11-27 14:00'),
          meet('11-28 10:00', id: 'ev-2', place: '上海展览中心'),
          meet('12-04 10:00', id: 'ev-3'),
        ]);
      r.pass(min: 2);
      expect(r.shown.map((c) => c.id), contains('cp-1'));
      expect(r.shown.map((c) => c.id), isNot(contains('cp-2')));
    });

    tripTest('地点只写了大楼名：去地图上认城市，认过一次就记住', (t) {
      final r = rig(
        t,
        before: (r) {
          r.amap.places.add(const Place('上海中心大厦', 31.2335, 121.5055, city: '上海市'));
        },
      )..day([meet('11-27 14:00', place: '上海中心大厦'), meet('11-29 14:00', id: 'ev-2', place: '外滩老码头创意园')]);
      r.amap.places.add(const Place('外滩老码头创意园', 31.22, 121.50, city: '上海市'));
      expect(r.card('cp-1').title, startsWith('周五去上海'));
      final asked = r.amap.count('search');
      r.day([meet('11-27 14:00', place: '上海中心大厦', title: '改了标题')]);
      expect(r.amap.count('search'), asked);
    });

    tripTest('晚上查到要出远门：不吵人，第二天早上 9 点再查', (t) {
      final r = rig(t, at: when('11-24 22:00'))..day([meet('11-27 14:00')]);
      expect(r.asked, 0);
      r.till('11-25 08:59');
      expect(r.asked, 0);
      r.till('11-25 09:01');
      expect(r.asked, 3);
      expect(r.card('cp-1').showAt, closeTo(toSec(when('11-25 09:00')), 2));
    });

    tripTest('手机睡着时过了 9 点：背夹来叫醒就补上', (t) {
      final r = rig(t, at: when('11-24 22:00'))..day([meet('11-27 14:00')]);
      wait(
        r,
        () async {
          await r.price.stop();
        }().timeout(const Duration(seconds: 1), onTimeout: () {}),
      );
      r.till('11-25 10:00');
      expect(r.asked, 0);
      wait(r, r.price.start());
      r.w.bus.push(const PushPoke(why: EPokeWhy.calRefresh));
      r.settle();
      expect(r.asked, 3);
    });

    tripTest('背夹上关了「比价提醒」：不查、不推；打开马上查', (t) {
      final r = rig(t, before: (r) => r.w.bus.settings.value = const ClipSettings(pushPrice: false))
        ..day([meet('11-27 14:00')]);
      expect(r.asked, 0);
      r.w.bus.settings.value = const ClipSettings(pushPrice: true);
      r.settle();
      expect(r.asked, 3);
      expect(r.card('cp-1').title, isNotEmpty);
    });

    tripTest('一家都没接：不推；刚接上就查', (t) {
      final r = rig(t, shops: [])..day([meet('11-27 14:00')]);
      expect(r.shown, isEmpty);
      r
        ..shops = three()
        ..hook()
        ..w.hub.changed(ServiceId.tuniu)
        ..settle();
      expect(r.card('cp-1').title, startsWith('周五去上海'));
    });

    tripTest('10 点就开会，当天的都赶不上：再看前一晚的，推荐前一晚', (t) {
      final r = rig(t)..day([meet('11-27 10:00')]);
      expect(r.card('cp-1').title, '周五去上海：周四 东航 19:30 ¥540 最合适');
      expect(r.card('cp-1').body, contains('前一晚走 · 赶得上 · 直飞'));
      expect(r.today('cp-1').lines, contains('东航 MU5331 · 07:50 → 09:55 · ¥600 · 飞猪（赶不上）'));
      expect([for (final s in r.shops) s.asked], [2, 2, 2], reason: '每家最多两次');
    });

    tripTest('怎么都赶不上：不推坏消息，日程上写一句', (t) {
      final late = [flight('途牛', 'MU5331', '11-27 07:50', '11-27 09:55', 620)];
      final r = rig(t, shops: [Shop('途牛', late)])..day([meet('11-27 10:00')]);
      expect(r.shown, isEmpty);
      expect(r.w.agenda.hints['ev-1'], '还没订票 · 查到的航班都赶不上');
      expect(r.today('cp-1').lines, contains('10:00 就开始了，这几班都赶不上。'));
    });

    tripTest('几趟要比：一分钟查一趟，不一口气把次数用掉', (t) {
      final r = rig(t)
        ..day([
          meet('11-27 14:00'),
          meet('12-02 14:00', id: 'ev-2', place: '北京国贸大厦'),
          meet('12-06 14:00', id: 'ev-3', place: '成都天府软件园'),
        ]);
      expect(r.asked, 3);
      r.pass(sec: 61);
      expect([for (final x in r.shops.first.did) x.split(' ').first], ['深圳-上海', '深圳-北京', '深圳-北京']);
      r.pass(sec: 61);
      expect(r.shops.first.did.last, startsWith('深圳-成都'));
    });
  });

  group('用户自己定了', () {
    tripTest('「我自己订」：这一趟永远不再提，重启、过几天都不提', (t) {
      var r = rig(t)..day([meet('11-27 14:00')]);
      r.w.cards.press('cp-1', ECardKey.no);
      r.settle();
      expect(r.w.agenda.hints['ev-1'], '你自己订票');
      expect(r.w.agenda.tracks['price'], isEmpty);
      expect(r.w.today.cards, isEmpty);
      final asked = r.asked;
      r = r.killed(gap: const Duration(hours: 26));
      r.day([meet('11-27 14:00', title: '改了标题')]);
      expect(r.asked, asked);
      expect(r.shown.where((c) => c.kind == ECardKind.price), isEmpty);
    });

    tripTest('说过「我自己订」，列表还在背夹手上，又选了一班：以后一次为准', (t) {
      final r = rig(t)
        ..day([meet('11-27 14:00')])
        ..compare();
      expect(r.tap('cp-1', 'no'), isNull);
      expect(r.w.today.cards, isEmpty);
      r.choose();
      expect(r.w.host.opened, [Uri.parse('https://www.fliggy.com/f/MU5331')]);
      expect(r.keys('cp-1'), ['back']);
      expect(r.w.agenda.hints['ev-1'], '选了东航 MU5331 · ¥600，在飞猪里下单');
    });

    tripTest('手机上按「我自己订」：背夹上那张也收走', (t) {
      final r = rig(t)..day([meet('11-27 14:00')]);
      expect(r.tap('cp-1', 'no'), isNull);
      expect(r.w.cards.deleted, [('cp-1', 'done_on_phone')]);
      expect(r.w.agenda.hints['ev-1'], '你自己订票');
    });
  });

  group('背夹上看方案、选一班', () {
    tripTest('从卡上点进来：10 分钟内不重查；列表、理由照着写', (t) {
      final r = rig(t)
        ..day([meet('11-27 14:00')])
        ..pass(min: 5)
        ..compare();
      expect(r.asked, 3);
      expect(r.clip.price.scene, 'list');
      expect(r.clip.price.rows, [
        '东航 MU5331 07:50 → 09:55 · 飞猪 ¥600 *',
        '南航 CZ3525 08:30 → 10:45 · 途牛 ¥700',
        '吉祥 HO1888 07:00 → 11:50 · 中转 · 飞猪 ¥430',
      ]);
      expect(r.clip.price.body, '赶得上 · 直飞里最便宜');
      final p = r.clip.price.p!;
      expect((p.st, p.title, p.at, p.eventId), (EPriceSt.ready, '周五去上海', toSec(tue), 'ev-1'));
      expect(r.clip.acts.last.title, '周五去上海 · 3 个方案');
      expect(r.w.cards.cards, contains('cp-1'), reason: '从这张卡点进来的，留着给背夹写结果');
      // 比价这一条步骤链从头到尾都有。
      expect(r.stepsOf('price.').skip(3), ['price.put']);
    });

    tripTest('放了 10 分钟以上：重新查，价格是新的', (t) {
      final r = rig(t)
        ..day([meet('11-27 14:00')])
        ..pass(min: 11);
      r.shops[1].offers = [flight('飞猪', 'MU5331', '11-27 07:50', '11-27 09:55', 580)];
      r.compare();
      expect(r.asked, 6);
      expect(r.clip.price.rows.first, contains('¥580'));
      expect(r.stepsOf('price.').skip(3), [
        'price.ask', 'price.one', 'price.one', 'price.one', 'price.query', 'price.put', //
      ]);
    });

    tripTest('选推荐的：手机上打开那一班，写明还没下单；不发任何下单', (t) {
      final r = rig(t)
        ..day([meet('11-27 14:00')])
        ..compare()
        ..choose();
      expect(r.w.host.opened, [Uri.parse('https://www.fliggy.com/f/MU5331')]);
      expect(r.clip.price.scene, 'handed');
      expect(r.clip.onCard['cp-1'], '已在手机上打开飞猪');
      expect(r.clip.price.buzz, 1, reason: '只振一下');
      final a = r.clip.acts.last;
      expect((a.st, a.title, a.text), (EActSt.handedOff, '东航 MU5331 · ¥600', '已在手机上打开飞猪，还没下单。'));
      expect(r.said, ['东航 MU5331 · ¥600｜已在手机上打开飞猪，还没下单。']);
      expect(r.w.agenda.hints['ev-1'], '选了东航 MU5331 · ¥600，在飞猪里下单');
      final d = r.today('cp-1');
      expect((d.kicker, d.title), ('比价 · 已在平台打开', '东航 MU5331 · ¥600'));
      expect(d.lines, ['周五 07:50 → 09:55 · 飞猪', '还没下单，在飞猪里订好才算数。']);
      expect([for (final x in d.actions) '${x.key} ${x.label}'], ['back 回到飞猪']);
      expect(r.asked, 3);
      // 再从卡上点进来是回看，不重查。
      r.compare();
      expect(r.asked, 3);
      expect(r.clip.price.scene, 'handed');
    });

    tripTest('那一家没有这一班的链接：先复制航班号，再打开首页，告诉他粘贴', (t) {
      final r = rig(t)
        ..day([meet('11-27 14:00')])
        ..compare()
        ..choose('CZ3525');
      expect(r.w.host.copied, 'CZ3525');
      expect(r.w.host.opened.single.host, 'm.tuniu.com');
      expect(r.clip.acts.last.text, '已在手机上打开途牛，还没下单。航班号已经复制好，在途牛里粘贴就能搜到。');
      expect(r.clip.price.p!.note, '航班号已经复制好，在途牛里粘贴就能搜到');
      expect(r.clip.onCard['cp-1'], '已在手机上打开途牛');
      expect(r.today('cp-1').lines.last, '还没下单，在途牛里订好才算数。搜航班号 CZ3525。');
    });

    tripTest('手机锁着：弹通知，不说已经打开，也不说已经复制', (t) {
      final r = rig(t)
        ..day([meet('11-27 14:00')])
        ..compare()
        ..front(false)
        ..choose('CZ3525');
      expect(r.w.host.opened, isEmpty);
      expect(r.w.host.copied, isNull);
      expect(r.notes, ['去途牛看这一班｜点一下打开，价格以途牛里的为准。']);
      expect(r.clip.acts.last.text, '去手机上点一下通知，就会打开途牛，还没下单。打开以后搜 CZ3525。');
      expect(r.clip.price.tap, isTrue, reason: '「去手机上点一下通知」不能被后来的状态冲掉');
      expect(r.clip.onCard['cp-1'], '发到手机上了');
    });

    tripTest('手机打不开：退回列表，不当成选过了', (t) {
      final r = rig(t)
        ..day([meet('11-27 14:00')])
        ..compare();
      r.w.host.canOpen = false;
      r.choose();
      expect(r.clip.price.scene, 'list');
      expect(r.clip.price.msg, isNotEmpty);
      expect(r.trips.single['pick'], isNull);
      expect(r.w.agenda.hints['ev-1'], '还没订票 · 比了 3 个航班');
      expect(r.stepsOf('price.open'), ['!price.open']);
    });

    tripTest('手机上「今天」里选：背夹上那张收走，正看着的列表也跟着换', (t) {
      final r = rig(t)
        ..day([meet('11-27 14:00')])
        ..compare();
      final key = r.keys('cp-1').first;
      expect(r.tap('cp-1', key), isNull);
      expect(r.w.host.opened, hasLength(1));
      expect(r.w.cards.deleted, [('cp-1', 'done_on_phone')]);
      expect(r.clip.price.scene, 'handed');
      expect(r.tap('cp-1', 'back'), isNull);
      expect(r.w.host.opened, hasLength(2));
      expect(r.said, hasLength(2));
    });

    tripTest('卡上点「只看直飞」：在查到的里头筛，不重查；同一下送来两次结果一样', (t) {
      final r = rig(t)..day([meet('11-27 14:00')]);
      final was = r.card('cp-1'), o = r.w.cards.owners[ECardKind.price]!;
      r.w.cards.press('cp-1', ECardKey.chip, chip: 'direct');
      r.settle();
      final c = r.card('cp-1');
      expect(c.chips!.single.sel, isTrue);
      expect(r.today('cp-1').lines.join(), isNot(contains('中转')));
      final again = wait(r, o.onEdit(was, chip: 'direct'))! as CardEdit;
      expect(again.card!.chips!.single.sel, isTrue);
      r.compare();
      expect(r.clip.price.rows, hasLength(3));
      expect(r.clip.price.p!.directOnly, isTrue);
      expect(r.asked, 3);
    });

    tripTest('对着卡说的几种话', (t) {
      final r = rig(t)..day([meet('11-27 14:00')]);
      String said(String s) => (wait(r, r.w.cards.edit('cp-1', s))! as CardEdit).text;
      expect(said('只看直飞的'), '只看直飞了。');
      expect(said('中转也可以'), '要中转的也一起看。');
      expect(said('帮我唱首歌'), '没听懂要改什么。可以说「只看直飞」「提前一天走」。');
      expect(r.asked, 3);
      expect(said('提前一天走'), '换成周四去上海的了。');
      expect(r.card('cp-1').title, '周四去上海：东航 19:30 ¥540 最合适');
      expect(said('还是当天走吧'), '换成周五去上海的了。');
      expect(r.stepsOf('price.put'), isEmpty);
      expect(r.stepsOf('price.ask'), isEmpty, reason: '没人在背夹上等着看列表，不记那条要「送到背夹」的步骤链');
    });
  });

  group('说一句话查机票', () {
    tripTest('正好有那场日程：按它算赶不赶得上', (t) {
      final r = rig(t, before: (r) => r.w.bus.settings.value = const ClipSettings(pushPrice: false))
        ..day([meet('11-27 14:00')]);
      final s = wait(r, r.price.query(to: '上海', day: when('11-27 00:00')));
      expect(s, '东航 07:50 · ¥600。3 个方案里最合适：赶得上 · 直飞里最便宜，09:55 到虹桥。选好了在平台上下单，这里不会替你订。');
      expect(r.clip.price.scene, 'list');
      expect(r.clip.price.p!.eventId, 'ev-1');
      expect(r.shown, isEmpty, reason: '他自己问的，不用再推一张卡');
      expect(r.stepsOf('price.'), [
        'price.ask', 'price.one', 'price.one', 'price.one', 'price.query', 'price.put', //
      ]);
    });

    tripTest('没有日程：只说去哪、哪天，也能查；不说赶不赶得上', (t) {
      final r = rig(t);
      final s = wait(r, r.price.query(to: '上海', day: when('11-27 00:00')));
      expect(s, startsWith('东航 07:50 · ¥600。3 个方案里最合适：直飞里最便宜，'));
      final id = r.w.today.cards.keys.single;
      expect([for (final a in r.today(id).actions) a.label].last, '先不订');
      expect(r.tap(id, 'no'), isNull);
      expect(r.w.today.cards, isEmpty);
      expect(r.trips, isEmpty, reason: '没有日程的，不订就不留');
    });

    tripTest('只要直飞', (t) {
      final r = rig(t);
      wait(r, r.price.query(to: '上海', day: when('11-27 00:00'), directOnly: true));
      expect(r.clip.price.p!.directOnly, isTrue);
      expect(r.clip.price.rows, hasLength(3));
      expect(r.clip.price.rows.join(), isNot(contains('中转')));
    });

    tripTest('什么都没说清：照着日程里要出远门的那一场查', (t) {
      final r = rig(t, before: (r) => r.w.bus.settings.value = const ClipSettings(pushPrice: false))
        ..day([meet('11-27 14:00')]);
      expect(wait(r, r.price.query()), startsWith('东航 07:50 · ¥600。'));
    });

    tripTest('说不清、查不了的，告诉他下一步怎么说；一次都不查', (t) {
      String why(Rig r, {String? to, String? day, String? id}) =>
          (wait(r, r.price.query(eventId: id, to: to, day: day == null ? null : when('$day 00:00')))!
                  as BrainError)
              .text;
      final r = rig(t);
      expect(why(r), '没看到要出远门的日程。可以说「看看周五去上海的机票」。');
      expect(why(r, to: '上海'), '哪天去上海？带上日子再说一遍，比如「看看明天去上海的机票」。');
      expect(why(r, to: '上海', day: '11-20'), '这一天已经过了，换一天再说一遍。');
      expect(why(r, to: '深圳', day: '11-27'), '你就在深圳，不用买机票。');
      expect(why(r, id: 'ev-404'), '这场日程已经开始，或者改过、取消了。可以说「看看周五去上海的机票」。');
      final lost = rig(t, prefs: const Prefs(), before: (r) => r.w.host.place = null);
      expect(why(lost, to: '上海', day: '11-27'), '不知道你从哪个城市出发。去手机的「常用地点」里填上所在城市，再查一次。');
      final none = rig(t, shops: []);
      final e = wait(none, none.price.query(to: '上海', day: when('11-27 00:00')))! as BrainError;
      expect(e.text, '比价要先接上途牛，或者飞猪和同程。去「连接与授权」填一家。');
      expect((e.fix, e.arg), (Fix.configure, 'tuniu'));
      expect(r.asked + lost.asked, 0);
    });

    tripTest('24 小时内就要到的，从人现在在的城市走', (t) {
      final r = rig(t, before: (r) => r.w.host.place = const Place('当前位置', 39.9, 116.4, crs: 'wgs84'));
      wait(r, r.price.query(to: '上海', day: when('11-25 00:00')));
      expect(r.shops.first.did.first, startsWith('北京-上海'));
    });
  });
}

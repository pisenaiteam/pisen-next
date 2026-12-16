import 'dart:convert';
import 'dart:io';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/cards/card_rec.dart' show sameCard, tidyCard;
import 'package:pn_brain/src/ids.dart';
import 'package:pn_brain/src/join/join_book.dart';
import 'package:pn_brain/src/join/join_text.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

const ding = 'https://meeting.dingtalk.com/j/abc';
final DateTime t1430 = DateTime(2026, 11, 26, 14, 30);

CalEvent ev({
  String title = '产品评审',
  String source = 'dingtalk',
  String place = '',
  String who = '李娜',
  int people = 6,
  String? url = ding,
  Reply reply = Reply.none,
  bool cancelled = false,
  bool allDay = false,
  int min = 60,
}) => CalEvent(
  id: 'x',
  source: source,
  title: title,
  start: t1430,
  end: t1430.add(Duration(minutes: min)),
  place: place,
  organizer: who,
  people: people,
  joinUrl: url == null ? null : Uri.parse(url),
  myReply: reply,
  cancelled: cancelled,
  allDay: allDay,
);

PushCard cardOf(CalEvent e, {Way way = Way.open, int before = 5}) =>
    joinCard(DayEvent('ev-1', e), askOf(e)!, way, e.start.subtract(Duration(minutes: before)));

int size(String? s) => s == null ? 0 : utf8.encode(s).length;

void main() {
  group('到点要不要叫他', () {
    test('有入会链接的叫；全天、取消了、回复过不参加的不叫', () {
      expect(askOf(ev()), Ask.join);
      expect(askOf(ev(source: 'phone', reply: Reply.tentative)), Ask.join);
      expect(askOf(ev(allDay: true)), isNull);
      expect(askOf(ev(cancelled: true)), isNull);
      expect(askOf(ev(reply: Reply.declined)), isNull);
    });

    test('没有链接的，看得出是开会才提醒一声', () {
      Ask? ask(String title, {int people = 0, String place = ''}) =>
          askOf(ev(title: title, people: people, place: place, url: null, source: 'phone'));
      for (final t in [
        '产品评审',
        '供应链周会',
        '开会',
        '需求对齐会',
        '项目启动会',
        '早会',
        '面试 · 张三',
        'Q4 复盘',
        '向老板汇报',
        'Weekly sync',
        'Design Review',
        '1 对 1',
        '1:1 with Alex',
        '客户访谈',
        '月会',
      ]) {
        expect(ask(t), Ask.tell, reason: t);
      }
      for (final t in ['取快递', '健身', '洗牙', '妈妈生日', '生日会', '接孩子', 'Async 学习', '还信用卡', '没有标题的日程']) {
        expect(ask(t), isNull, reason: t);
      }
      expect(ask('聊聊新包装', people: 3), Ask.tell, reason: '约了好几个人的就是会');
    });

    test('去得了的地点归叫车那边，会议室归这里', () {
      Ask? at(String place) => askOf(ev(place: place, url: null));
      expect(at('3 号会议室'), Ask.tell);
      expect(at('线上'), Ask.tell);
      expect(at('上海市南京西路 1266 号'), isNull);
      expect(askOf(ev(place: '上海市南京西路 1266 号')), Ask.join, reason: '有链接的照样能在线上进');
    });
  });

  group('卡', () {
    test('钉钉的会，还没回复过', () {
      final c = cardOf(ev());
      int s(int h, int m) => toSec(DateTime(2026, 11, 26, h, m));
      expect(c.toJson(), {
        'id': 'cj-1',
        'kind': 'join',
        'pri': 0,
        'show_at': s(14, 25),
        'due_at': s(14, 30),
        'expire_at': s(14, 40),
        'pill': '产品评审 · 14:30',
        'title': '产品评审',
        'body': '14:30 钉钉会议，李娜发起，6 人。按「入会」，在手机上打开钉钉。不会替你回复「参加」。',
        'facts': '14:30 产品评审，钉钉会议，李娜发起，6 个人',
        'say': '现在入会，在手机上打开钉钉',
        'tl': [
          {'at': s(14, 25), 'label': '现在'},
          {'at': s(14, 30), 'label': '开会'},
          {'at': s(15, 30), 'label': '结束'},
        ],
        'src': '钉钉日历',
        'yes': '入会',
        'no': '不加入',
        'chips': [
          {'key': 'accept_only', 'label': '只回复「参加」', 'sel': false},
        ],
        'yes_run': 'ding_join',
        'done_text': '已在钉钉打开',
        'ref': 'ev-1',
        'rev': 0,
      });
    });

    test('四种按法：钮上写什么就办什么，正文和结果跟着变', () {
      final accept = cardOf(ev(), way: Way.accept);
      expect((accept.yes, accept.yesRun, accept.doneText), ('回复参加', ERun.dingAccept, '已回复「参加」'));
      expect(accept.chips!.single.sel, isTrue);
      expect(accept.body, '14:30 钉钉会议，李娜发起，6 人。按「回复参加」，只回复，不打开钉钉。李娜那边能看到。');

      final both = cardOf(ev(), way: Way.both);
      expect((both.yes, both.yesRun, both.doneText), ('参加并入会', ERun.dingAccept, '已在钉钉打开'));
      expect(both.chips!.single.sel, isFalse);
      expect(both.body, contains('先回复「参加」，再在手机上打开钉钉'));

      final no = cardOf(ev(who: ''), way: Way.decline);
      expect((no.yes, no.yesRun, no.doneText), ('回复不参加', ERun.dingDecline, '已回复「不参加」'));
      expect(no.say, '回复「不参加」，发起人那边能看到');
    });

    test('已经回复过、不是钉钉的日程：没有「只回复」，也不提回复的事', () {
      for (final e in [
        ev(reply: Reply.accepted),
        ev(source: 'phone', url: 'https://meeting.tencent.com/dm/x'),
      ]) {
        final c = cardOf(e);
        expect(c.chips, isNull);
        expect(c.body, isNot(contains('回复')));
        expect(c.yesRun, ERun.dingJoin);
      }
      final zoom = cardOf(ev(source: 'phone', url: 'https://zoom.us/j/1', who: '', people: 1));
      expect(zoom.body, '14:30 Zoom 会议。按「入会」，在手机上打开Zoom。');
      expect(zoom.facts, '14:30 产品评审，Zoom 会议');
      expect((zoom.src, zoom.doneText), ('手机日历', '已在Zoom打开'));
      final other = cardOf(ev(url: 'https://meet.example.com/a'));
      expect(other.body, startsWith('14:30 线上会议，'));
      expect((other.say, other.doneText), ('现在入会，在手机上打开会议软件', '已在手机上打开'));
    });

    test('没有链接的：只提醒，没有「入会」和「只回复」（JOIN-07）', () {
      final c = cardOf(ev(url: null, source: 'phone', who: '', people: 0));
      expect((c.yes, c.no, c.yesRun, c.noRun, c.chips), ('知道了', null, null, null, null));
      expect(c.body, '14:30 开会。日程里没有入会链接，别误了时间。');
      expect(c.say, '会快开始了，别误了时间');
      final room = cardOf(ev(url: null, place: '3 号会议室', who: '李娜', people: 8));
      expect(room.body, '14:30 开会，李娜发起，8 人，在3 号会议室。别误了时间。');
      expect(room.say, '会快开始了，在3 号会议室');
    });

    test('短会散会就收；开会前几分钟按设置', () {
      expect(cardOf(ev(min: 5)).expireAt, toSec(t1430) + 300);
      expect(cardOf(ev(min: 0)).expireAt, toSec(t1430) + 600);
      expect(cardOf(ev(min: 0)).tl, hasLength(2));
      expect(cardOf(ev(), before: 10).showAt, toSec(t1430) - 600);
      expect(cardOf(ev(), before: 0).showAt, toSec(t1430));
    });

    test('标题、人名、地点再长再怪，也在协议长度里，时间露得出来', () {
      final long = '关于下一代磁吸背夹结构件开模与供应商交期协调以及包装方案的跨部门评审会议' * 5;
      for (final title in [long, '👨‍👩‍👧‍👦' * 60, '"\\' * 200, 'a' * 900, '会']) {
        for (final way in Way.values) {
          for (final url in [ding, 'https://meet.google.com/abc', null]) {
            final e = ev(
              title: title,
              who: long,
              place: url == null ? '3 号会议室$long' : '',
              people: 99999,
              url: url,
            );
            final ask = askOf(e);
            if (ask == null) continue;
            final c = joinCard(
              DayEvent('ev-${'f' * 16}', e),
              ask,
              way,
              t1430.subtract(const Duration(minutes: 5)),
            );
            expect(size(c.id), lessThanOrEqualTo(32));
            expect(size(c.pill), lessThanOrEqualTo(96));
            expect(c.pill, endsWith(' · 14:30'));
            expect(size(c.title), lessThanOrEqualTo(96));
            expect(size(c.body), lessThanOrEqualTo(360));
            expect(c.body, endsWith('。'), reason: '正文没被拦腰截断：${c.body}');
            expect(size(c.facts), lessThanOrEqualTo(96));
            expect(c.facts, startsWith('14:30 '));
            expect(size(c.say), lessThanOrEqualTo(160));
            expect(size(c.src), lessThanOrEqualTo(48));
            for (final s in [c.yes, c.no, ...c.tl!.map((t) => t.label)]) {
              expect(size(s), lessThanOrEqualTo(24));
            }
            expect(size(c.doneText), lessThanOrEqualTo(48));
            // 推送卡那边再收拾一遍，一个字都不用动。
            expect(sameCard(tidyCard(c, toSec(t1430) - 600), c), isTrue);
          }
        }
      }
    });
  });

  group('背夹上的进度', () {
    test('每一句都在协议长度里', () {
      final e = ev(title: '长' * 300, who: '名' * 100);
      for (final app in ['钉钉', '腾讯会议', 'Google Meet', '会议软件']) {
        for (final s in joinSteps(app, reply: true)) {
          expect(size(s), lessThanOrEqualTo(24), reason: s);
        }
        for (final w in [
          openingSay(app),
          openedSay(app, replyNote('钉钉授权过期了，回复没发出去。重新连接后再点一次。')),
          tapSay(replyNote(null)),
          insideSay(e, app),
        ]) {
          expect(size(w.title), lessThanOrEqualTo(96), reason: w.title);
          expect(size(w.text), lessThanOrEqualTo(240), reason: w.text);
        }
      }
      for (final w in [
        replyingSay(e, yes: true),
        repliedSay(e, yes: true),
        repliedSay(e, yes: false),
        askReply(e, Way.accept),
        askReply(e, Way.decline),
      ]) {
        expect(size(w.title), lessThanOrEqualTo(96), reason: w.title);
        expect(size(w.text), lessThanOrEqualTo(240), reason: w.text);
      }
    });

    test('打开了只说打开了，不说进会了', () {
      expect(openedSay('钉钉', ''), (title: '会议已在钉钉打开', text: '在手机钉钉里点「加入」就进会了。'));
      expect(openedSay('会议软件', ''), (title: '会议已在手机上打开', text: '在手机上点「加入」就进会了。'));
      expect(insideSay(ev(), '钉钉'), (title: '已入会 · 产品评审', text: '你已经在会里了。麦克风、摄像头按你在钉钉里的设置。'));
    });

    test('锁屏上看得见的那条通知，不写是什么会、谁发起的', () {
      final w = noteSay(ev(title: '裁员名单讨论', who: '李娜'), '钉钉');
      expect(w, (title: '点一下进会', text: '14:30 的会，点开就打开钉钉。'));
    });
  });

  group('日程上那句话', () {
    final show = DateTime(2026, 11, 26, 14, 25);
    String? hint(
      Stand at, {
      DateTime? now,
      bool due = false,
      Ask ask = Ask.join,
      CalEvent? e,
      Way way = Way.open,
    }) => joinHint(
      e ?? ev(),
      Seat('ev-1', toSec(t1430))..settle(at, show, by: way),
      due: due,
      ask: ask,
      show: show,
      now: now ?? DateTime(2026, 11, 26, 14, 28),
    );

    test('每一步写什么', () {
      expect(hint(Stand.wait, due: true), '14:25 提醒你入会');
      expect(hint(Stand.wait, due: true, ask: Ask.tell), '14:25 提醒你开会');
      expect(hint(Stand.wait, due: true, now: t1430), isNull, reason: '开会了，提醒过的事不再提');
      expect(hint(Stand.opened), '已在钉钉打开');
      expect(hint(Stand.opened, e: ev(url: null)), '已在手机上打开');
      expect(hint(Stand.tap), '手机上点一下通知就能入会');
      expect(hint(Stand.tap, now: DateTime(2026, 11, 26, 15, 30)), isNull, reason: '散会了');
      expect(hint(Stand.inside), '已入会');
      expect(hint(Stand.no), '不加入 · 会还在日历里');
      expect(hint(Stand.replied), '已回复「参加」 · 没入会');
      expect(hint(Stand.replied, e: ev(url: null)), '已回复「参加」');
      expect(hint(Stand.unsure), '不确定回复了没有');
      expect(hint(Stand.failed), '会议没打开，再按一次「入会」');
      expect(hint(Stand.failed, way: Way.accept), '没回复出去');
      for (final s in [Stand.seen, Stand.missed, Stand.refused, Stand.wait]) {
        expect(hint(s), isNull, reason: s.name);
      }
    });

    test('认得出哪句是自己写的，别人写的不碰', () {
      for (final s in Stand.values) {
        for (final e in [
          ev(),
          ev(url: null),
          ev(url: 'https://zoom.us/j/1'),
          ev(url: 'https://meet.example.com/a'),
        ]) {
          for (final due in [true, false]) {
            for (final ask in Ask.values) {
              for (final way in Way.values) {
                final t = hint(s, e: e, due: due, ask: ask, way: way);
                if (t != null) expect(isJoinHint(t), isTrue, reason: t);
              }
            }
          }
        }
      }
      for (final t in [
        '',
        '18:20 该出发 · 路上约 25 分钟',
        '还没订票 · 比了 3 个航班',
        '纪要整理好了',
        '已取消，不再提醒',
        '你回复了不参加，不再提醒',
      ]) {
        expect(isJoinHint(t), isFalse, reason: t);
      }
    });
  });

  group('对着卡说的话', () {
    void says(Way? way, List<String> words) {
      for (final w in words) {
        test('「$w」 → ${way?.label ?? '没听懂'}', () => expect(parseWay(w), way));
      }
    }

    says(Way.accept, ['只回复参加', '帮我回复参加就行', '回复我会参加', '先不进会，回复参加', '只帮我答应', '接受邀请', '不入会，只回复']);
    says(Way.both, ['参加并入会', '回复参加再进会', '回复参加，然后打开钉钉', '答应他，然后加入']);
    says(Way.open, ['直接入会', '现在进会', '参加会议', '帮我参加这个会', '不用回复', '别回复，直接打开', '加入']);
    says(Way.decline, ['回复不参加', '我去不了', '帮我拒绝', '不去了', '不参加会议', '跟他说我来不了', '请假']);
    says(Way.decline, ['不准备参加了', '没空去', '没有时间参加会议', '跟他说我没办法出席']);
    says(null, ['', '改成三点', '晚点再说', '回复我会迟到十分钟', '今天天气怎么样', '不加入', '。。。']);
    says(null, ['回复暂定', '我不一定能参加', '可能去不了', '先回个待定']);

    test('改好以后说清楚按下去会怎样', () {
      expect(waySay(Way.accept, '钉钉'), '改好了，按左键只回复「参加」，不打开钉钉。');
      for (final w in Way.values) {
        expect(waySay(w, '钉钉'), startsWith('改好了，按左键'));
      }
    });
  });

  group('「今天」的卡', () {
    Seat seat(Stand at, {Way way = Way.open, String note = '', String act = 'ac-1'}) =>
        Seat('ev-1', toSec(t1430))
          ..settle(at, DateTime(2026, 11, 26, 14, 26), by: way, why: note)
          ..act = act;
    String show(TodayCard? c) => c == null
        ? '没有'
        : '${c.kicker}｜${c.title}｜${c.lines.join('／')}｜${c.level.name}｜'
              '${c.actions.map((a) => '${a.label}${a.primary ? '*' : ''}').join('、')}';
    String done(Seat s, {DateTime? now, CalEvent? e}) =>
        show(doneToday(DayEvent('ev-1', e ?? ev()), s, now ?? DateTime(2026, 11, 26, 14, 27)));
    final over = DateTime(2026, 11, 26, 16);

    test('到点了', () {
      final at = DateTime(2026, 11, 26, 14, 25);
      final c = askToday(DayEvent('ev-1', ev()), Ask.join, at);
      expect(show(c), '钉钉会议｜该入会了 · 产品评审｜14:30 · 李娜发起 · 6 人｜plain｜入会*、只回复「参加」、不加入');
      expect((c.id, c.kind, c.route, c.at), ('cj-1', TodayKind.meeting, '/today/event?id=ev-1', at));
      expect(show(askToday(DayEvent('ev-1', ev(reply: Reply.accepted)), Ask.join, at)), endsWith('｜入会*、不加入'));
      expect(
        show(askToday(DayEvent('ev-1', ev(url: null, place: '3 号会议室')), Ask.tell, at)),
        '会议｜该开会了 · 产品评审｜14:30 · 李娜发起 · 6 人／在3 号会议室。｜plain｜知道了',
      );
    });

    test('办过以后', () {
      const head = '钉钉会议｜', brief = '产品评审｜14:30 · 李娜发起 · 6 人';
      expect(done(seat(Stand.opened)), '$head已在钉钉打开 · $brief／进没进会，以钉钉里为准。｜ok｜再打开一次');
      expect(done(seat(Stand.opened), now: over), endsWith('｜ok｜'), reason: '散会了不用再打开');
      expect(done(seat(Stand.inside)), '$head已入会 · $brief｜ok｜');
      expect(done(seat(Stand.inside, act: '')), '没有', reason: '自己从电脑上进去的');
      expect(done(seat(Stand.tap)), '$head点一下进会 · $brief／刚才手机锁着，或者开着别的 App，没能直接打开钉钉。｜warn｜打开钉钉*');
      expect(
        done(seat(Stand.tap), now: DateTime(2026, 11, 26, 14, 41)),
        '$head已发到手机 · $brief／进没进会，以钉钉里为准。｜plain｜再打开一次',
      );
      expect(done(seat(Stand.replied, way: Way.accept)), '$head已回复「参加」 · $brief／李娜那边能看到你会参加。｜ok｜入会');
      expect(
        done(
          seat(Stand.refused, way: Way.decline),
          e: ev(reply: Reply.declined),
        ),
        '$head已回复「不参加」 · $brief／李娜那边能看到。这场会不再提醒你。｜plain｜',
      );
      expect(done(seat(Stand.failed, note: '没打开。')), '$head会议没打开 · $brief／没打开。｜bad｜再试一次*');
      expect(done(seat(Stand.failed, way: Way.accept, note: '没网。')), '$head没回复出去 · $brief／没网。｜bad｜入会');
      expect(
        done(seat(Stand.failed, note: '没打开。'), now: over),
        endsWith('｜plain｜'),
        reason: '散会了不再标红',
      );
      expect(done(seat(Stand.unsure, way: Way.accept, note: '不知道。')), '$head不确定回复了没有 · $brief／不知道。｜warn｜入会');
      expect(done(seat(Stand.missed)), '$head没来得及处理 · $brief｜plain｜');
      for (final s in [Stand.no, Stand.seen, Stand.wait]) {
        expect(done(seat(s)), '没有', reason: s.name);
      }
    });

    test('别的日子的会，写上是哪天', () {
      final e = CalEvent(
        id: 'x',
        source: 'dingtalk',
        title: '供应链周会',
        start: DateTime(2026, 11, 27, 10),
        end: DateTime(2026, 11, 27, 11),
      );
      final c = doneToday(
        DayEvent('ev-1', e),
        seat(Stand.replied, way: Way.accept),
        DateTime(2026, 11, 26, 15),
      )!;
      expect(c.lines.first, '明天 10:00');
    });
  });

  group('主页对话里留的那句', () {
    final now = DateTime(2026, 11, 26, 14, 26);
    String line(Stand at, {Way way = Way.open, String note = '', CalEvent? e}) {
      final s = resultLine(e ?? ev(), at, way, note, now);
      return '${s.title}｜${s.text}';
    }

    test('办成什么样、哪一场、还要补的话', () {
      expect(line(Stand.opened), '已在钉钉打开｜14:30 产品评审');
      expect(line(Stand.opened, note: '已回复「参加」。'), '已在钉钉打开｜14:30 产品评审。已回复「参加」。');
      expect(line(Stand.tap), '去手机上点一下｜14:30 产品评审。手机上有一条通知，点开就进会。');
      expect(line(Stand.replied, way: Way.accept), '已回复「参加」｜14:30 产品评审');
      expect(line(Stand.refused, way: Way.decline), '已回复「不参加」｜14:30 产品评审');
      expect(line(Stand.failed, note: '手机上没有装钉钉，装好再试。'), '会议没打开｜14:30 产品评审。手机上没有装钉钉，装好再试。');
      expect(line(Stand.failed, way: Way.accept, note: '没网。'), '没回复出去｜14:30 产品评审。没网。');
      expect(line(Stand.unsure, way: Way.accept, note: '去钉钉里看一眼。'), '不确定回复了没有｜14:30 产品评审。去钉钉里看一眼。');
    });

    test('别的日子的写上哪天；标题太长截短，补的话露得出来', () {
      final e = CalEvent(
        id: 'x',
        source: 'dingtalk',
        title: '供应链周会',
        start: DateTime(2026, 11, 27, 10),
        end: DateTime(2026, 11, 27, 11),
      );
      expect(line(Stand.replied, way: Way.accept, e: e), '已回复「参加」｜明天 10:00 供应链周会');
      final long = resultLine(ev(title: '长' * 300), Stand.failed, Way.open, '没网。', now);
      expect(size(long.text), lessThanOrEqualTo(120));
      expect(long.text, endsWith('…。没网。'));
    });
  });

  group('一本账', () {
    test('存了再读还是一样', () {
      final s = Seat('ev-1', toSec(t1430))
        ..settle(Stand.opened, t1430, by: Way.both, why: '已回复「参加」。')
        ..till = t1430.add(const Duration(minutes: 10))
        ..act = 'ac-1'
        ..onClip = true
        ..card = 'cj-1'
        ..nth = 2;
      final back = Seat.tryParse('ev-1', jsonDecode(jsonEncode(s.toJson())))!;
      expect(back.toJson(), s.toJson());
      expect(back.when, t1430);
    });

    test('文件坏了一条，丢掉那一条，别的还在', () {
      final b = JoinBook()
        ..load({
          'v': 1,
          'seats': {
            'ev-1': {'start': toSec(t1430), 'way': 'open', 'at': 'no', 'when': toSec(t1430)},
            'ev-2': {'start': '坏的', 'way': 'open', 'at': 'no'},
            'ev-3': {'start': 1, 'way': '以后才有的', 'at': 'no'},
            'ev-4': {'start': 1, 'way': 'open', 'at': '以后才有的'},
            'ev-5': 7,
          },
        });
      expect(b.seats.keys, ['ev-1']);
      expect((JoinBook()..load({'v': 9, 'seats': const <String, dynamic>{}})).seats, isEmpty);
      expect((JoinBook()..load({'v': 1, 'seats': '坏的'})).seats, isEmpty);
      expect((JoinBook()..load(null)).seats, isEmpty);
    });
  });

  test('日程和入会这两块里没有换词表不许用的词', () {
    for (final dir in ['lib/src/plan', 'lib/src/join']) {
      for (final f in Directory(dir).listSync().whereType<File>()) {
        final s = f.readAsStringSync();
        for (final w in ['小光', '工牌', '约车', 'AI 代接', '您', 'TODO']) {
          expect(s.contains(w), isFalse, reason: '${f.path} 里有「$w」');
        }
      }
    }
  });
}

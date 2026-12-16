/// 收来的名片、背夹上的名片：什么时候去看、去重、挂到会上、满了怎么办、删除、存进通讯录。
library;

import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/badge/badge.dart';
import 'package:pn_brain/src/badge/vcard.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 网页开着、背夹连着，平平常常的开头。
Rig open(FakeAsync t, {DateTime? at}) {
  final r = Rig(t, at: at, login: true)..up();
  r.save(card(on: true));
  r.wait(5);
  return r;
}

const _peers = 'GET /v1/badge/peers';

void main() {
  group('什么时候去看', () {
    test('有手机贴上来：马上看；亮着每 3 秒看一次，最多这么看 3 分钟；收起以后慢下来', () {
      fakeAsync((t) {
        final r = open(t);
        int n() => r.web.calls(_peers).length;
        var had = n();
        r.show(tapped: true);
        t.elapse(const Duration(milliseconds: 200));
        expect(n(), had + 1);
        had = n();
        r.wait(60);
        expect(n() - had, closeTo(60 / 3, 2));
        r.wait(120);
        had = n();
        r.wait(300);
        expect(n() - had, closeTo(300 / 20, 2), reason: '亮着不收，过了 3 分钟也慢下来');
        r.show(on: false);
        r.wait(900);
        had = n();
        r.wait(3600);
        expect(n() - had, closeTo(4, 1));
      });
    });

    test('App 在后台，背夹一亮名片照样马上看', () {
      fakeAsync((t) {
        final r = open(t)..front(on: false);
        r.web.reply('李想');
        r.show();
        r.wait(1);
        expect(r.names, ['李想']);
      });
    });

    test('名片网页没开过，怎么亮都不去问云端', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..up();
        r.save(card());
        r.show(tapped: true);
        r.wait(120);
        expect(r.web.calls(_peers), isEmpty);
      });
    });

    test('关掉网页之前一刻回递的，也拿得到；之后不再去问', () {
      fakeAsync((t) {
        final r = open(t)..wait(60);
        r.web.reply('李想');
        r.save(card());
        r.wait(5);
        expect(r.names, ['李想']);
        final n = r.web.calls(_peers).length;
        r.wait(7200);
        expect(r.web.calls(_peers), hasLength(n));
      });
    });

    test('到期以后才打开 App，到期前回递的也拿得到', () {
      fakeAsync((t) {
        final r = open(t, at: DateTime(2026, 11, 26, 23, 40));
        r.save(card(until: DateTime(2026, 11, 26), on: true));
        r.wait(5);
        r.front(on: false);
        r.web.reply('李想', at: DateTime(2026, 11, 26, 23, 59));
        r.wait(8 * 3600);
        r.front(on: true);
        r.wait(5);
        expect(r.names, ['李想']);
      });
    });

    test('一直看不成：越隔越久，不会每 3 秒撞一次；有新动静马上再看', () {
      fakeAsync((t) {
        final r = open(t);
        r.web.down = Web.offline;
        r.show();
        final n = r.web.calls(_peers).length;
        r.wait(180);
        expect(r.web.calls(_peers).length - n, inInclusiveRange(4, 8));
        expect(r.mine.webText, '网页开着，对方扫码或碰一碰就能看到。', reason: '看不成不用打扰用户');
        r.web
          ..down = null
          ..reply('李想');
        r.show(tapped: true);
        r.wait(1);
        expect(r.names, ['李想']);
      });
    });
  });

  group('收到一张', () {
    test('手机上全的；背夹上没有电话和邮箱；「今天」页有一张', () {
      fakeAsync((t) {
        final r = open(t);
        r.web.reply(
          '李想',
          more: {
            'org': '远山设计',
            'title': '设计师',
            'phone': '137 0000 0000',
            'email': 'li@example.com',
            'note': '做包装的',
          },
        );
        r.show();
        r.wait(2);
        final p = r.peers.single;
        expect(
          (p.name, p.org, p.title, p.phone, p.email, p.note, p.at),
          ('李想', '远山设计', '设计师', '137 0000 0000', 'li@example.com', '做包装的', DateTime(2026, 11, 26, 14, 0, 6)),
        );
        expect(r.clip.peers.single.toJson(), {
          'id': p.id,
          'name': '李想',
          'org': '远山设计',
          'title': '设计师',
          'at': toSec(p.at),
        });
        final c = r.w.today.cards['bg-${p.id}']!;
        expect((c.kind, c.kicker, c.title, c.route), (TodayKind.badge, '名片', '李想 · 远山设计', '/card/received'));
        expect(c.lines, ['设计师', '把名片回给你了。']);
        expect(r.disk['peers'], hasLength(1));
      });
    });

    test('正开着会时收的，挂到那场会上；散会后站着聊时换的也算', () {
      fakeAsync((t) {
        final r = open(t);
        r.w.agenda.events.value = [
          DayEvent('ev-1', meeting('a', '产品评审', DateTime(2026, 11, 26, 14), DateTime(2026, 11, 26, 15))),
        ];
        r.web.reply('李想');
        r.show();
        r.wait(2);
        expect(r.peers.single.eventTitle, '产品评审');
        expect(r.w.agenda.mets, {'ev-1': '李想'});
        expect(r.clip.peers.single.eventId, 'ev-1');
        expect(r.w.today.cards.values.single.lines, ['在「产品评审」上把名片回给你了。']);
        r.wait(3600 + 600);
        r.web.reply('王敏');
        r.show();
        r.wait(2);
        expect(r.peers.first.eventTitle, '产品评审');
        r.wait(900);
        r.web.reply('赵磊');
        r.show();
        r.wait(2);
        expect((r.peers.first.name, r.peers.first.eventTitle), ('赵磊', null));
      });
    });

    test('同一个人又回递一次：不多一张，后写的算数，没写的留着', () {
      fakeAsync((t) {
        final r = open(t);
        r.web.reply('李想', more: {'org': '远山设计', 'phone': '137-0000-0000'});
        r.show();
        r.wait(10);
        final id = r.peers.single.id;
        r.web.reply('李想', more: {'title': '设计总监', 'phone': '13700000000'});
        r.wait(10);
        final p = r.peers.single;
        expect((p.id, p.org, p.title, p.phone), (id, '远山设计', '设计总监', '13700000000'));
        expect(r.clip.peers.single.title, '设计总监', reason: '背夹上也跟着改');
        r.run(() => r.m.removePeer(id));
        r.wait(5);
        expect(r.web.me.peers, isEmpty, reason: '两次回递的都要删');
      });
    });

    test('隔天又回递一次，那时没在开会：不再写上次那场会', () {
      fakeAsync((t) {
        final r = open(t);
        r.w.agenda.events.value = [
          DayEvent('ev-1', meeting('a', '产品评审', DateTime(2026, 11, 26, 14), DateTime(2026, 11, 26, 15))),
        ];
        r.web.reply('李想', more: {'org': '远山设计'});
        r.show();
        r.wait(60);
        r.web.reply('李想', more: {'org': '远山设计', 'title': '总监'});
        r.show();
        r.wait(2);
        expect((r.peers.single.title, r.peers.single.eventTitle), ('总监', '产品评审'));
        r.wait(86400);
        r.web.reply('李想', more: {'org': '远山设计'});
        r.show();
        r.wait(2);
        expect((r.peers.single.title, r.peers.single.eventTitle), ('总监', null));
      });
    });

    test('换了一个账号登录：那个账号以前收的也拉过来，原来的留着', () {
      fakeAsync((t) {
        final r = open(t);
        final mine = r.web.me;
        final other = r.web.me = Account();
        r.web.reply('那个号的');
        other
          ..card = {...mine.card!, 'title': '总监'}
          ..on = true
          ..slug = 'slug888888';
        r.web
          ..me = mine
          ..reply('这个号的');
        r.show();
        r.wait(5);
        expect(r.names, ['这个号的']);
        r.web
          ..me = other
          ..who = '139****0002'
          ..on = true;
        r.wait(10);
        expect(r.names, unorderedEquals(['这个号的', '那个号的']));
        expect(r.mine.title, '总监');
      });
    });

    test('光名字一样的是两个人', () {
      fakeAsync((t) {
        final r = open(t);
        r.web
          ..reply('王芳', more: {'org': '甲公司', 'phone': '137 0000 0001'})
          ..reply('王芳', more: {'org': '乙公司', 'phone': '137 0000 0002'});
        r.show();
        r.wait(2);
        expect([for (final p in r.peers) p.org], ['乙公司', '甲公司']);
      });
    });

    test('云端把同一张又给一遍，不重复收，背夹也不重复响', () {
      fakeAsync((t) {
        final r = open(t);
        r.web.reply('李想');
        r.show();
        r.wait(2);
        final evts = r.evts.length;
        r.web.twist = (key, rsp) => key == _peers
            ? {
                ...rsp,
                'peers': [for (final p in r.web.me.peers) Map.of(p)..remove('seq')],
              }
            : rsp;
        r.wait(60);
        expect(r.names, ['李想']);
        expect(r.evts, hasLength(evts));
      });
    });

    test('一下子来了 230 张：分页拉完，最多收 200 张，不丢旧的；腾出地方接着收', () {
      fakeAsync((t) {
        final r = open(t);
        // 先来 50 张，后面整页整页地来，第 200 张落在一页中间。
        for (var i = 0; i < 230; i++) {
          if (i == 50) {
            r.show();
            r.wait(1);
            expect(r.peers, hasLength(50));
          }
          r.web.reply('第$i位', more: {'phone': '1370000${1000 + i}'});
        }
        r.show();
        r.wait(1);
        expect(r.peers, hasLength(200), reason: '一页接一页，不用等下一次');
        expect((r.names.last, r.names.first), ('第0位', '第199位'));
        expect(r.mine.webText, '收到的名片满 200 张了，新的先放在云端，最多放 30 天。删掉几张就接着收。');
        r.web.visit(r.web.url);
        r.wait(10);
        expect(r.mine.opened, 1, reason: '满了也照样数打开几次');
        for (final p in [...r.peers.reversed.take(30)]) {
          r.run(() => r.m.removePeer(p.id));
        }
        r.wait(60);
        expect(r.peers, hasLength(200));
        expect((r.names.last, r.names.first), ('第30位', '第229位'));
        r.run(() => r.m.removePeer(r.peers.first.id));
        r.wait(30);
        expect(r.mine.webText, '网页开着，对方扫码或碰一碰就能看到。');
      });
    });

    test('不可信的内容：认不出的不要，超长的截短，看不见的字符去掉，假时间不信', () {
      fakeAsync((t) {
        final r = open(t);
        final good = r.web.reply(
          '李\u202e想\u200b${'长' * 40}',
          more: {
            'org': '远山\n设计\u0007',
            'title': 12,
            'phone': '<script>',
            'email': 'a@b',
            'note': 'x' * 5000,
            'at': DateTime(2030).millisecondsSinceEpoch,
          },
        );
        r.web.twist = (key, rsp) => key == _peers
            ? {
                ...rsp,
                'peers': <Object?>[
                  ...rsp['peers'] as List<Object?>,
                  null,
                  'x',
                  {'id': 'p1'},
                  {'id': '../../etc', 'name': '坏编号'},
                  {'id': 'p2', 'name': '\u200b'},
                  {'id': 7, 'name': '编号是数'},
                ],
              }
            : rsp;
        r.show();
        r.wait(2);
        expect(good, isNotEmpty);
        final p = r.peers.single;
        expect(p.name, '李想${'长' * 14}');
        expect(utf8.encode(p.name), hasLength(48));
        expect((p.org, p.title, p.phone, p.email), ('远山 设计', '', '', ''));
        expect(p.note, hasLength(120));
        expect(p.at.isAfter(r.now), isFalse);
        expect(r.clip.peers.single.name, p.name);
      });
    });

    test('整个应答看不懂：什么都不动，位置不往前走', () {
      fakeAsync((t) {
        final r = open(t);
        r.web.reply('李想');
        r.web.twist = (key, rsp) => key == _peers ? {'peers': '?', 'next': 99} : rsp;
        r.show();
        r.wait(5);
        expect(r.peers, isEmpty);
        expect((r.w.trace.steps.last.step, r.w.trace.steps.last.s), ('badge.peers', 'upstream'));
        r.web.twist = (_, rsp) => rsp;
        r.show();
        r.wait(2);
        expect(r.names, ['李想']);
      });
    });

    test('重启以后都在；拉到一半被关掉，接着拉，不重复', () {
      fakeAsync((t) {
        final r = open(t);
        r.web.reply('李想');
        r.show();
        r.wait(5);
        r.web.reply('王敏');
        final r2 = r.restart()..wait(5);
        expect(r2.names, ['王敏', '李想']);
        expect(r2.web.calls(_peers).last['after'], '1');
      });
    });
  });

  test('手机上的存档坏了：说一声，登录着、网页开着的从云端补回来', () {
    fakeAsync((t) {
      final r = open(t);
      r.web.reply('李想');
      r.show();
      r.wait(5);
      r.w.store.files['badge.json'] = utf8.encode('{');
      final r2 = r.restart();
      expect((r2.mine.name, r2.peers.length), ('', 0));
      final b = r2.w.k.banner.value!;
      expect(
        (b.title, b.text, b.level, b.route),
        ('名片打不开了', '手机上存的那份坏了。网页开着的，登录以后会从云端补回来；没开的，要重新填一次。收到的名片能补回最近 30 天的。', Level.warn, '/card'),
      );
      r2.wait(10);
      expect((r2.mine.name, r2.mine.on, r2.names.join()), ('周宁', true, '李想'));
      expect(r2.restart().w.k.banner.value, isNull);
    });
  });

  group('删除和导出', () {
    test('删一张：手机、「今天」页、云端都没了；再拉也不回来', () {
      fakeAsync((t) {
        final r = open(t);
        r.web.reply('李想');
        r.show();
        r.wait(5);
        r.web.down = Web.offline;
        r.run(() => r.m.removePeer(r.peers.single.id));
        r.wait(2);
        expect(r.peers, isEmpty);
        expect(r.w.today.cards, isEmpty);
        expect(r.disk['drops'], hasLength(1));
        final r2 = r.restart();
        r2.web
          ..down = null
          ..twist = (key, rsp) => key == _peers
              ? {
                  ...rsp,
                  'peers': [for (final p in r.web.me.peers) Map.of(p)..remove('seq')],
                }
              : rsp;
        r2.wait(10);
        expect(r2.peers, isEmpty);
        expect(r2.web.me.peers, isEmpty);
        expect(r2.disk.containsKey('drops'), isFalse);
      });
    });

    test('云端那边还没删成，又把它给回来：照样不收', () {
      fakeAsync((t) {
        final r = open(t);
        r.web.reply('李想');
        final all = [for (final p in r.web.me.peers) Map.of(p)..remove('seq')];
        r.show();
        r.wait(5);
        r.web.twist = (key, rsp) => switch (key) {
          'POST /v1/badge/peers/delete' => throw Web.offline,
          _peers => {...rsp, 'peers': all},
          _ => rsp,
        };
        r.run(() => r.m.removePeer(r.peers.single.id));
        r.show();
        r.wait(30);
        expect(r.peers, isEmpty);
        expect(r.disk['drops'], hasLength(1));
      });
    });

    test('删一张早就没了的：不报错', () {
      fakeAsync((t) {
        final r = open(t);
        r.run(() => r.m.removePeer('pe-xx'));
        expect(r.web.calls('POST /v1/badge/peers/delete'), isEmpty);
      });
    });

    test('存进通讯录：内容、文件名', () {
      fakeAsync((t) {
        final r = open(t);
        r.w.agenda.events.value = [
          DayEvent('ev-1', meeting('a', '评审;第二轮', DateTime(2026, 11, 26, 14), DateTime(2026, 11, 26, 15))),
        ];
        r.web.reply(
          '李想/设计',
          more: {
            'org': '远山,设计',
            'title': '设计师',
            'phone': '137 0000 0000',
            'email': 'li@example.com',
            'note': '做包装的',
          },
        );
        r.show();
        r.wait(2);
        expect(r.run(() => r.m.peerCard(r.peers.single.id)), 'mem:/李想 设计.vcf');
        expect(utf8.decode(r.w.store.exported['李想 设计.vcf']!).split('\r\n'), [
          'BEGIN:VCARD',
          'VERSION:3.0',
          'N:李想/设计;;;;',
          'FN:李想/设计',
          r'ORG:远山\,设计',
          'TITLE:设计师',
          'TEL;TYPE=CELL:137 0000 0000',
          'EMAIL;TYPE=INTERNET:li@example.com',
          r'NOTE:做包装的\n2026年11月26日，评审\;第二轮',
          'END:VCARD',
          '',
        ]);
        final e = r.fail(() => r.m.peerCard('pe-xx'));
        expect((e.code, e.text), ('gone', '这张名片已经删掉了。'));
        r.w.store.broken = true;
        expect(r.fail(() => r.m.peerCard(r.peers.single.id)).text, '手机存不下这个文件，清出一些空间再试。');
      });
    });
  });

  group('vCard 的写法', () {
    test('一行不超过 75 字节，不从汉字中间切；接起来一个字不差', () {
      final note = '一二三四五六七八九十' * 9;
      final v = vcard(name: '周宁', note: note);
      for (final l in v.split('\r\n')) {
        expect(utf8.encode(l).length, lessThanOrEqualTo(75));
      }
      expect(v.replaceAll('\r\n ', ''), contains('NOTE:$note\r\n'));
    });

    test('别人填的内容塞不出新的一行', () {
      final v = vcard(name: r'甲\', note: 'a\r\nTEL:110\nb;c,d');
      expect(v.split('\r\n'), [
        'BEGIN:VCARD',
        'VERSION:3.0',
        r'N:甲\\;;;;',
        r'FN:甲\\',
        r'NOTE:a\nTEL:110\nb\;c\,d',
        'END:VCARD',
        '',
      ]);
    });
  });

  group('背夹', () {
    test('一样的不重发：断开再连、App 重启都一样', () {
      fakeAsync((t) {
        final r = open(t);
        final n = r.sets.length;
        r
          ..down()
          ..up()
          ..wait(60);
        expect(r.sets, hasLength(n));
        final r2 = r.restart()..up();
        expect(r2.sets, isEmpty);
      });
    });

    test('App 刚打开，存盘还没读完背夹就连上了：不会先把背夹上的冲成空的', () {
      fakeAsync((t) {
        final r = open(t)..down();
        final w = FakeWorld(at: r.now, real: {'cloud'});
        w.k.cloud = r.web;
        w.store.files.addAll(r.w.store.files);
        final m = BadgeModule(w.k);
        m.start();
        w.bus.up(r.clip.state());
        t.elapse(const Duration(seconds: 1));
        expect(m.mine.value.name, '周宁');
        expect(w.bus.sent<BadgeSetReq>(), isEmpty);
      });
    });

    test('背夹上是别人的旧名片，手机上还没做：清掉', () {
      fakeAsync((t) {
        final r = Rig(t);
        r.clip.badge = const BadgeInfo(rev: 77, ready: true, name: '旧的');
        r.up();
        expect(r.clip.badge.toJson(), {'rev': 0, 'ready': false});
      });
    });

    test('没连着时有人打开、有人回递：连上后补说一次（BADGE-04）', () {
      fakeAsync((t) {
        final r = open(t)..down();
        r.web
          ..visit(r.web.url)
          ..visit(r.web.url)
          ..reply('李想')
          ..reply('王敏');
        r.front(on: false);
        r.wait(120);
        r.front(on: true);
        r.wait(5);
        expect((r.mine.opened, r.names.length, r.clip.opens, r.clip.peers.length), (2, 2, 0, 0));
        r.up();
        expect((r.clip.opens, [for (final p in r.clip.peers) p.name].join(',')), (1, '李想,王敏'));
        r
          ..down()
          ..up();
        final r2 = r.restart()..up();
        expect((r2.clip.opens, r2.evts.length), (1, 0), reason: '说过的不再说');
      });
    });

    test('昨天就打开过的不说了：背夹上那句话没写时间', () {
      fakeAsync((t) {
        final r = open(t)..down();
        r.web.visit(r.web.url);
        r.wait(2 * 86400);
        r.up();
        expect((r.mine.opened, r.clip.opens), (1, 0));
        expect(r.disk['opened_told'], 1);
      });
    });

    test('攒下很多张：只补说最近 10 张，从旧到新', () {
      fakeAsync((t) {
        final r = open(t)..down();
        for (var i = 0; i < 15; i++) {
          r.web.reply('第$i位', more: {'phone': '1370000${1000 + i}'});
        }
        r.front(on: false);
        r.wait(120);
        r.front(on: true);
        r.wait(5);
        r.up();
        expect([for (final p in r.clip.peers) p.name], [for (var i = 5; i < 15; i++) '第$i位']);
        r
          ..down()
          ..up();
        expect(r.clip.peers, hasLength(10));
      });
    });

    test('背夹没应答：过几秒再发；断开了就等连上', () {
      fakeAsync((t) {
        final r = Rig(t)..up();
        var n = 0;
        r.w.bus.on_<BadgeSetReq>((q) {
          if (++n < 3) throw const BrainError('背夹没回话。', code: ClipErr.timeout);
          r.clip.badge = q.badge;
          return const Ack();
        });
        r.save(card());
        r.wait(1);
        expect(n, 1);
        r.wait(5);
        expect(n, 2);
        r.wait(15);
        expect((n, r.clip.badge.name), (3, '周宁'));
      });
    });

    test('背夹不收这一张：不反复发；改过再发', () {
      fakeAsync((t) {
        final r = Rig(t)..up();
        r.w.bus.on_<BadgeSetReq>((q) => throw const BrainError('', code: ClipErr.badField));
        r.save(card());
        r.wait(600);
        expect(r.sets, hasLength(1));
        r.save(card(title: '总监'));
        r.wait(5);
        expect(r.sets, hasLength(2));
      });
    });

    test('解绑以后绑一台新的：名片送过去，以前收的不再当新的说', () {
      fakeAsync((t) {
        final r = open(t)..down();
        r.web
          ..visit(r.web.url)
          ..reply('李想');
        r.front(on: false);
        r.wait(120);
        r.front(on: true);
        r.wait(5);
        r.run(r.m.unbound);
        r.clip.badge = const BadgeInfo(rev: 0, ready: false);
        r.up();
        expect((r.clip.badge.name, r.clip.opens, r.clip.peers.length), ('周宁', 0, 0));
        expect(r.names, ['李想'], reason: '手机上的留着');
      });
    });
  });

  test('「今天」页只放今天的，最多三张', () {
    fakeAsync((t) {
      final r = open(t, at: DateTime(2026, 11, 26, 23, 50));
      for (var i = 0; i < 5; i++) {
        r.web.reply('第$i位', more: {'phone': '1370000${1000 + i}'});
      }
      r.show();
      r.wait(5);
      expect([for (final c in r.w.today.cards.values) c.title], unorderedEquals(['第2位', '第3位', '第4位']));
      r.wait(900);
      r.web.reply('后来的');
      r.show();
      r.wait(5);
      expect([for (final c in r.w.today.cards.values) c.title], ['后来的']);
    });
  });
}

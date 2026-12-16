/// 我的名片：检查、存盘、名片网页开关和换链接、到期、没登录、没网、被系统关掉。
library;

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  group('填的内容', () {
    void refused(MyBadge b, String code, String text) => fakeAsync((t) {
      final r = Rig(t, login: true);
      final e = r.fail(() => r.m.save(b));
      expect((e.code, e.text), (code, text));
      expect(r.w.store.files, isEmpty);
      r.wait(5);
      expect(r.web.calls('POST /v1/badge'), isEmpty);
    });

    test('名字空着', () => refused(card(name: ' \n '), 'empty_name', '名字不能空着。对方先看的就是名字。'));
    test('名字太长，不悄悄截短', () {
      refused(card(name: '字' * 17), 'too_long', '「名字」写得太长了，最多 16 个汉字。删短一点再存。');
      refused(card(note: '字' * 41), 'too_long', '「一句话介绍」写得太长了，最多 40 个汉字。删短一点再存。');
    });
    test('电话、邮箱的样子不对', () {
      refused(card(phone: '打我微信'), 'bad_phone', '电话只能写数字、空格和 + - ( )，分机前面写「转」。');
      refused(card(email: 'ning＠example'), 'bad_email', '邮箱的样子不对，例如 name@example.com。');
    });

    test('刚好写满的存得下，云端也收', () {
      fakeAsync((t) {
        final r = Rig(t, login: true);
        r.save(
          card(
            name: '字' * 16,
            org: '司' * 32,
            title: '职' * 21,
            phone: '0755-1234 5678 转 90',
            note: '介' * 40,
            on: true,
          ),
        );
        r.wait(5);
        expect(r.web.me.card!['name'], '字' * 16);
        expect(r.web.me.card!['phone'], '0755-1234 5678 转 90');
        expect(r.mine.webText, '网页开着，对方扫码或碰一碰就能看到。');
      });
    });

    test('换行、前后的空格收拾掉', () {
      fakeAsync((t) {
        final r = Rig(t)..save(card(name: ' 周宁\n', org: '晨星\t科技'));
        expect((r.mine.name, r.mine.org), ('周宁', '晨星 科技'));
      });
    });

    test('手机存不下：报错，原来的没变', () {
      fakeAsync((t) {
        final r = Rig(t)..save(card());
        r.w.store.broken = true;
        expect(r.fail(() => r.m.save(card(name: '别人'))).code, 'io');
        expect(r.mine.name, '周宁');
      });
    });
  });

  group('没有登录', () {
    test('背夹上照样能亮名字，扫码和碰一碰说清楚为什么不行', () {
      fakeAsync((t) {
        final r = Rig(t)..up();
        expect(r.mine.webText, '先把名字填上，名片就能亮出来。');
        r.save(card(on: true));
        r.wait(5);
        expect(r.mine.on, isFalse);
        expect((r.mine.webLevel, r.mine.webFix, r.mine.webArg), (Level.plain, Fix.configure, 'cloud'));
        expect(r.mine.webText, '扫码和碰一碰要登录以后才能用。背夹上照样能亮出你的名字。');
        expect(r.w.k.banner.value!.text, '名片网页要登录以后才有。背夹上照样能亮出来。');
        expect(r.web.log, isEmpty);
        expect(r.clip.badge.toJson(), {
          'rev': r.clip.badge.rev,
          'ready': true,
          'name': '周宁',
          'org': '晨星科技',
          'title': '产品经理',
        });
        expect(r.clip.badge.rev, greaterThan(0));
      });
    });

    test('后来登录了，也不会自己把网页开起来', () {
      fakeAsync((t) {
        final r = Rig(t)..save(card(on: true));
        r.web.on = true;
        r.wait(10);
        expect(r.web.calls('POST /v1/badge'), isEmpty);
        expect((r.mine.on, r.mine.webText), (false, '网页关着，对方打不开。'));
      });
    });

    test('换链接：先去登录', () {
      fakeAsync((t) {
        final r = Rig(t)..save(card());
        final e = r.fail(r.m.renew);
        expect(
          (e.code, e.fix, e.arg, e.text),
          ('no_cloud', Fix.configure, 'cloud', '名片网页要登录以后才有。先去「账号」里登录。'),
        );
      });
    });

    test('网页开着的时候退出登录：说清楚现在管不了；这时候关掉的，一登录就去关', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(on: true));
        r.wait(5);
        final link = r.web.url;
        expect(r.web.visit(link), isNotNull);
        r.web.on = false;
        r.wait(5);
        expect(r.mine.webText, '没有登录，之前开着的名片网页改不了，也关不掉。重新登录就能管；注销过账号的，网页已经一起关了。');
        expect((r.mine.webLevel, r.mine.webFix, r.mine.webArg), (Level.warn, Fix.configure, 'cloud'));
        r.save(card());
        r.wait(60);
        expect(r.web.visit(link), isNotNull, reason: '没登录，确实还关不掉');
        r.web.on = true;
        r.wait(10);
        expect(r.web.visit(link), isNull);
        expect(r.mine.webText, '网页关着，对方打不开。');
      });
    });

    test('网页开着时退出登录，再登录的是另一个账号：不替那个账号开网页', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(on: true));
        r.wait(5);
        r.web.on = false;
        r.wait(5);
        r.save(card(title: '总监', on: true));
        r.web
          ..me = Account()
          ..on = true;
        r.wait(10);
        expect(r.web.me.card, isNull);
        expect((r.mine.on, r.mine.title, r.mine.url), (false, '总监', null));
      });
    });

    test('没退出，直接换成另一个账号登录：照那个账号的来', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(on: true));
        r.wait(5);
        r.web
          ..me = Account()
          ..who = '139****0002'
          ..on = true;
        r.wait(10);
        expect((r.mine.on, r.mine.name, r.mine.url), (false, '周宁', null));
        expect(r.web.me.card, isNull);
      });
    });

    test('正在看的时候换了账号：上一个账号的内容不算数', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(on: true));
        r.wait(5);
        final r2 = r.restart();
        r2.web.took = const Duration(seconds: 2);
        r2.wait(4);
        expect(r2.web.log.last.$1, 'GET /v1/badge');
        r2.web
          ..me = Account()
          ..who = '139****0002'
          ..on = true;
        r2.wait(20);
        expect((r2.mine.on, r2.mine.url), (false, null));
      });
    });

    test('刚启动先等几秒；账号页别的字变了，不用重新去看', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..wait(2);
        expect(r.web.log, isEmpty);
        r.wait(2);
        expect(r.web.calls('GET /v1/badge'), hasLength(1));
        for (var i = 0; i < 5; i++) {
          r.web.tell();
          r.wait(5);
        }
        expect(r.web.calls('GET /v1/badge'), hasLength(1));
      });
    });

    test('正在发的时候退出又登录：上一次没发成的不算数，不用干等', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..wait(5);
        r.web
          ..took = const Duration(seconds: 2)
          ..down = Web.expired;
        r.save(card(on: true));
        r.wait(1);
        r.web.on = false;
        t.flushMicrotasks();
        r.web.on = true;
        r.wait(1);
        r.web.down = null;
        r.wait(10);
        expect(r.web.me.on, isTrue);
      });
    });
  });

  group('名片网页', () {
    test('打开：发给云端的、背夹拿到的、界面上写的', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..up();
        r.save(card(showPhone: false, until: DateTime(2026, 12, 20), on: true));
        expect(r.mine.webText, '正在更新网页…');
        r.wait(5);
        expect(r.web.calls('POST /v1/badge').single, {
          'name': '周宁',
          'org': '晨星科技',
          'title': '产品经理',
          'phone': '',
          'email': 'ning@example.com',
          'note': '做随身硬件',
          'show_phone': false,
          'show_email': true,
          'until': DateTime(2026, 12, 21).millisecondsSinceEpoch,
          'on': true,
        });
        expect((r.mine.on, '${r.mine.url}', r.mine.phone), (true, r.web.url, '138 0000 0000'));
        expect((r.mine.webLevel, r.mine.webText), (Level.ok, '网页开着，对方扫码或碰一碰就能看到。'));
        expect(r.clip.badge.toJson(), {
          'rev': r.clip.badge.rev,
          'ready': true,
          'name': '周宁',
          'org': '晨星科技',
          'title': '产品经理',
          'url': r.web.url,
          'nfc': true,
        });
        for (final s in r.sets) {
          expect('${s.toJson()}', isNot(anyOf(contains('138'), contains('@'))), reason: '电话和邮箱不进背夹');
        }
      });
    });

    test('改一个字：云端跟着改，链接不变；只改电话的，背夹不用再发', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..up();
        r.save(card(on: true));
        r.wait(5);
        final link = r.web.url, n = r.sets.length;
        r.save(card(phone: '139 0000 0000', on: true));
        r.wait(5);
        expect(r.web.visit(link)!['phone'], '139 0000 0000');
        expect(r.sets, hasLength(n));
        r.save(card(phone: '139 0000 0000', title: '总监', on: true));
        r.wait(5);
        expect((r.web.url, r.clip.badge.title, r.clip.badge.url), (link, '总监', link));
        expect(r.sets, hasLength(n + 1));
      });
    });

    test('关掉：云端一个字都不留，背夹上的二维码也撤掉', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..up();
        r.save(card(on: true));
        r.wait(5);
        final link = r.web.url;
        r.save(card());
        r.wait(5);
        expect(r.web.calls('POST /v1/badge').last, {'on': false});
        expect(r.web.visit(link), isNull);
        expect(r.web.me.card!.values.whereType<String>().toSet(), {''});
        expect((r.clip.badge.name, r.clip.badge.url, r.clip.badge.nfc), ('周宁', null, null));
        expect(r.mine.webText, '网页关着，对方打不开。');
      });
    });

    test('从来没开过网页：改多少次都不往云端送', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..wait(5);
        r.save(card());
        r.save(card(title: '总监'));
        r.wait(60);
        expect(r.web.calls('POST /v1/badge'), isEmpty);
        expect(r.disk.containsKey('owe'), isFalse);
      });
    });

    test('到期：那天还能用，过了零点就撤掉；往后改日子又能用', () {
      fakeAsync((t) {
        final r = Rig(t, at: DateTime(2026, 11, 26, 23, 50), login: true)..up();
        r.save(card(until: DateTime(2026, 11, 26), on: true));
        r.wait(5);
        final link = r.web.url;
        expect(r.web.visit(link), isNotNull);
        expect(r.clip.badge.url, link);
        r.wait(600);
        expect(r.web.visit(link), isNull);
        expect(r.clip.badge.url, isNull);
        expect((r.mine.on, r.mine.webLevel, r.mine.webText), (true, Level.warn, '过了你设的日子，网页已经自己关掉。'));
        r.save(card(until: DateTime(2026, 12, 31), on: true));
        r.wait(5);
        expect(r.web.visit(link), isNotNull);
        expect(r.clip.badge.url, link);
      });
    });

    test('设成昨天到期：收下，马上打不开（BADGE-06）', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..up();
        r.save(card(on: true));
        r.wait(5);
        final link = r.web.url;
        r.save(card(until: DateTime(2026, 11, 25), on: true));
        r.wait(5);
        expect(r.web.visit(link), isNull);
        expect((r.clip.badge.url, r.mine.webText), (null, '过了你设的日子，网页已经自己关掉。'));
      });
    });

    test('换链接：旧的马上打不开，背夹换上新的，次数从头数', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..up();
        r.save(card(on: true));
        r.wait(5);
        final old = r.web.url;
        r.web.visit(old);
        r.show();
        r.wait(5);
        expect((r.mine.opened, r.clip.opens), (1, 1));
        r.run(r.m.renew);
        r.wait(5);
        expect(r.web.visit(old), isNull);
        expect((r.mine.opened, '${r.mine.url}', r.clip.badge.url), (0, r.web.url, r.web.url));
        r.web.visit(r.web.url);
        r.wait(5);
        expect((r.mine.opened, r.clip.opens), (1, 2));
      });
    });

    test('换链接没听到回话：看一眼就知道换没换成，不会再换一次', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(on: true));
        r.wait(5);
        final old = r.web.url;
        r.web.lose = true;
        final pending = r.m.renew();
        t.elapse(const Duration(milliseconds: 100));
        r.web.lose = false;
        r.run(() => pending);
        expect('${r.mine.url}', r.web.url);
        expect(r.web.url, isNot(old));
        expect(r.web.calls('POST /v1/badge/renew'), hasLength(1));
      });
    });

    test('换链接没听到回话，其实没换成：照实说', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(on: true));
        r.wait(5);
        r.web.down = Web.silent;
        Object? err;
        r.m.renew().catchError((Object e) => err = e);
        t.elapse(const Duration(milliseconds: 100));
        r.web.down = null;
        r.wait(1);
        expect((err! as BrainError).text, '链接没换成，再点一次。');
      });
    });

    test('换链接没听到回话，看也看不了：原样说清楚，等连上再对一遍', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(on: true));
        r.wait(5);
        r.web.lose = true;
        final e = r.fail(r.m.renew);
        expect((e.maybeDone, e.text), (true, Web.silent.text));
        r.web.lose = false;
        r.wait(120);
        expect('${r.mine.url}', r.web.url);
      });
    });

    test('网页没开就换链接：先把网页打开', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card());
        expect(r.fail(r.m.renew).text, '名片网页还没打开，没有链接可换。先把网页打开。');
        expect(r.web.calls('POST /v1/badge/renew'), isEmpty);
      });
    });

    test('另一部手机上改过：拿它的；藏起来的电话留着自己的', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(showPhone: false, on: true));
        r.wait(5);
        r.web.me
          ..card = {...r.web.me.card!, 'title': '总监', 'note': '换岗了'}
          ..slug = 'slug999999'
          ..until = DateTime(2027).millisecondsSinceEpoch;
        final r2 = r.restart()..wait(5);
        expect(
          (r2.mine.title, r2.mine.note, r2.mine.phone, r2.mine.showPhone),
          ('总监', '换岗了', '138 0000 0000', false),
        );
        expect((r2.mine.until, '${r2.mine.url}'), (DateTime(2026, 12, 31), r2.web.url));
        r2.web.me.on = false;
        final r3 = r2.restart()..wait(5);
        expect((r3.mine.on, r3.mine.title, r3.mine.webText), (false, '总监', '网页关着，对方打不开。'));
        expect(r3.web.calls('POST /v1/badge'), hasLength(1));
      });
    });

    test('别处换了链接，这边离开一会儿再回来，背夹上就是新的', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..up();
        r.save(card(on: true));
        r.wait(5);
        r.front(on: false);
        r.web.me.slug = 'slug777777';
        r.wait(3600);
        r.front(on: true);
        r.wait(5);
        expect((r.clip.badge.url, '${r.mine.url}'), (r.web.url, r.web.url));
      });
    });
  });

  group('网不好', () {
    test('没网时改：照存，说清楚；连上自己补，隔 1、5、30 分钟试', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(on: true));
        r.wait(5);
        r.web.down = Web.offline;
        r.save(card(title: '总监', on: true));
        r.wait(1);
        expect((r.mine.title, r.mine.webLevel, r.mine.webFix), ('总监', Level.warn, Fix.retry));
        expect(r.mine.webText, '网页上还是旧的：手机没网，连上后会自己补上。');
        int tries() => r.web.calls('POST /v1/badge').length;
        final n = tries();
        final at = <int>[];
        for (var s = 0, had = n; s < 5000; s++) {
          r.wait(1);
          if (tries() > had) at.add(s);
          had = tries();
        }
        expect(
          [at[0], at[1] - at[0], at[2] - at[1], at[3] - at[2]],
          [closeTo(60, 2), closeTo(300, 2), closeTo(1800, 2), closeTo(1800, 2)],
        );
        r.web.down = null;
        r.wait(1800);
        expect(r.web.me.card!['title'], '总监');
        expect(r.mine.webText, '网页开着，对方扫码或碰一碰就能看到。');
      });
    });

    test('回到 App 马上再试，不等那半小时', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..save(card(on: true));
        r.wait(5);
        r.web.down = Web.offline;
        r.save(card(title: '总监', on: true));
        r.wait(3600);
        r.web.down = null;
        r.front(on: false);
        r.front(on: true);
        r.wait(1);
        expect(r.web.me.card!['title'], '总监');
      });
    });

    test('要关掉却没网：照实说对方还打得开', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..up();
        r.save(card(on: true));
        r.wait(5);
        r.web.down = Web.offline;
        r.save(card());
        r.wait(1);
        expect(r.mine.webText, '网页还没关掉，对方仍然打得开：手机没网，连上后会自己补上。');
        expect(r.clip.badge.url, isNull, reason: '背夹上先撤掉，不再往外给');
        expect(r.web.visit(r.web.url), isNotNull);
      });
    });

    test('回话丢了：再发一遍，结果一样', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..wait(5);
        r.web.lose = true;
        r.save(card(on: true));
        r.wait(2);
        expect(r.mine.webText, '网页上还是旧的：云端没有回应，过一会儿会自己再试。');
        r.web.lose = false;
        r.wait(61);
        expect('${r.mine.url}', r.web.url);
        expect(r.web.calls('POST /v1/badge'), hasLength(2));
      });
    });

    test('云端不收：把它的话说出来', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..wait(5);
        r.web.down = const BrainError('云端没认出手机发的内容。把 App 更新到最新再试。', code: 'badRequest');
        r.save(card(on: true));
        r.wait(2);
        expect((r.mine.webText, r.mine.webFix), ('网页上还是旧的：云端没认出手机发的内容。把 App 更新到最新再试。', Fix.none));
        final bad = r.w.trace.steps.lastWhere((s) => !s.ok);
        expect((bad.step, bad.layer, bad.s), ('badge.web', ELayer.app, 'badRequest'));
      });
    });

    test('正在发的时候又改了：最后云端上是新的', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..wait(5);
        r.web.took = const Duration(seconds: 2);
        r.save(card(on: true));
        r.wait(1);
        r.save(card(title: '总监', on: true));
        r.wait(10);
        expect(r.web.me.card!['title'], '总监');
        expect(r.disk.containsKey('owe'), isFalse);
      });
    });
  });

  group('被系统关掉', () {
    test('存好了还没告诉云端：重启后接着办', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..wait(5);
        r.web.down = Web.offline;
        r.save(card(on: true));
        expect(r.disk['owe'], 'all');
        final r2 = r.restart();
        expect((r2.mine.name, r2.mine.on), ('周宁', true));
        r2.web.down = null;
        r2.wait(5);
        expect(r2.web.me.card!['name'], '周宁');
        expect(r2.mine.webText, '网页开着，对方扫码或碰一碰就能看到。');
      });
    });

    test('登录信息晚一点才读出来，在后台也能办', () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..wait(5);
        r.web.down = Web.offline;
        r.save(card(on: true));
        r.web
          ..down = null
          ..on = false;
        final r2 = r.restart(front: false)..wait(1);
        r2.web.on = true;
        r2.wait(5);
        expect(r2.web.me.on, isTrue);
      });
    });

    test('刚启动，手机的钟往回拨了一天：照常办，不会一直空转', () {
      fakeAsync((t) {
        final r = Rig(t, login: true);
        r.w.skew = const Duration(days: -1);
        r.wait(10);
        expect(r.web.calls('GET /v1/badge'), hasLength(1));
        r.save(card(on: true));
        r.wait(5);
        expect(r.web.me.on, isTrue);
      });
    });

    test('到期日只记日子，重启后一天不差', () {
      fakeAsync((t) {
        final r = Rig(t)..save(card(until: DateTime(2027, 3, 1, 15, 30)));
        expect(r.disk['until'], [2027, 3, 1]);
        expect(r.restart().mine.until, DateTime(2027, 3));
      });
    });
  });

  group('云端回的内容不对', () {
    void weird(String why, Map<String, dynamic> Function(Map<String, dynamic> b) f) => test(why, () {
      fakeAsync((t) {
        final r = Rig(t, login: true)..up();
        r.web.twist = (key, rsp) => key == 'POST /v1/badge'
            ? {
                ...rsp,
                'badge': f({...rsp['badge'] as Map<String, dynamic>}),
              }
            : rsp;
        r.save(card(on: true));
        r.wait(5);
        expect(r.mine.url, isNull);
        expect(r.mine.webText, '网页上还是旧的：云端回的内容看不懂。把 App 更新到最新再试。');
        expect([for (final s in r.sets) ?s.url], isEmpty);
      });
    });

    weird('没有链接', (b) => b..remove('url'));
    weird('链接不是加密的', (b) => b..['url'] = 'http://next.example.com/c/a');
    weird('不是网页链接', (b) => b..['url'] = 'javascript:alert(1)');
    weird('链接里藏了账号', (b) => b..['url'] = 'https://pisen.com@evil.example/c/a');
    weird('链接太长，背夹放不下', (b) => b..['url'] = 'https://next.example.com/c/${'a' * 128}');
    weird('链接里有空格', (b) => b..['url'] = 'https://next.example.com/c/a b');
    weird('到期的时间大得没边', (b) => b..['until'] = 1 << 60);

    test('开发版连本机的云端，可以不加密', () {
      fakeAsync((t) {
        final r = Rig(t, login: true);
        r.w.host.devBuild = true;
        r.web.twist = (key, rsp) => {
          ...rsp,
          if (rsp['badge'] case final Map<String, dynamic> b)
            'badge': {...b, 'url': 'http://127.0.0.1:8080/c/a'},
        };
        r.save(card(on: true));
        r.wait(5);
        expect('${r.mine.url}', 'http://127.0.0.1:8080/c/a');
      });
    });
  });

  test('清空数据之前关掉网页；关不掉就报错，什么都不改', () {
    fakeAsync((t) {
      final r = Rig(t, login: true)..save(card(on: true));
      r.wait(5);
      final link = r.web.url;
      r.web.down = Web.offline;
      expect(r.fail(r.m.closePage).code, 'offline');
      expect(r.mine.on, isTrue);
      r.web.down = null;
      r.run(r.m.closePage);
      expect(r.web.visit(link), isNull);
      expect(r.mine.on, isFalse);
      final n = r.web.log.length;
      r.run(r.m.closePage);
      expect(r.web.log, hasLength(n), reason: '已经关了的不用再关');
    });
  });

  test('清空以后：盘上、界面上都没有了；手里没办完的不会又写回来；接着能用', () {
    fakeAsync((t) {
      final r = Rig(t, login: true)..up();
      r.save(card(on: true));
      r.wait(5);
      r.web
        ..took = const Duration(seconds: 2)
        ..reply('李想');
      r.show();
      r.wait(1);
      r.run(r.m.wipe);
      // 别的模块还在清、文件还没删的时候，用户切走又切回来。
      r.front(on: true);
      r.run(r.w.store.wipe);
      r.web
        ..on = false
        ..took = Duration.zero;
      r.wait(30);
      expect(r.w.store.files, isEmpty);
      expect((r.mine.name, r.mine.on, r.mine.url), ('', false, null));
      expect(r.peers, isEmpty);
      expect(r.w.agenda.mets, isEmpty);
      r.save(card(name: '新的人'));
      expect(r.restart().mine.name, '新的人');
    });
  });

  test('日志里没有名字、公司、电话、邮箱、链接', () {
    fakeAsync((t) {
      final r = Rig(t, login: true)..up();
      r.save(card(on: true));
      r.wait(5);
      r.web.reply('李想', more: {'phone': '137 0000 0000'});
      r.show(tapped: true);
      r.wait(30);
      r.web.down = Web.offline;
      r.save(card(title: '总监', on: true));
      r.wait(30);
      final all = r.w.trace.steps.map((s) => '$s').join('\n');
      expect(all, contains('badge.web'));
      for (final s in ['周宁', '李想', '晨星', '138', '137', '@', 'slug']) {
        expect(all, isNot(contains(s)));
      }
    });
  });
}

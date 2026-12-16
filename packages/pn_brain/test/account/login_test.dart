/// 登录、令牌、退出、注销、换模式、清空。背夹用假的（ClipSim），云端也是假的。
library;

import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_brain/src/account/wire.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;
import 'package:test/test.dart';

import 'rig.dart';

/// 反向代理、要网页登录的 Wi-Fi 会回这种。
final WireRsp kHtml = CloudSim.reply(200, '<html>请先登录上网</html>');

extension on World {
  Future<void> open() => app.alone();
  AccountApi get api => app.acc;
  List<Hit> get sent => cloud.log;
}

void main() {
  group('发验证码', () {
    play('写法不一样的手机号都认，发出去的是 11 位', (w) async {
      await w.open();
      for (final s in [
        '13800136688',
        ' +86 138-0013-6688 ',
        '０１３８００１３６６８８'.substring(1),
        '008613800136688',
        '86 13800136688',
      ]) {
        await w.api.sendCode(s);
      }
      expect({for (final h in w.sent) h.what}, {'POST /v1/auth/sms'});
      expect({for (final h in w.sent) h.body['phone']}, {kPhone});
    });

    play('明显不对的不发', (w) async {
      await w.open();
      for (final s in [
        '',
        '1380013668',
        '138001366889',
        '23800136688',
        '12800136688',
        'abc',
        '+1 13800136688',
      ]) {
        await expectLater(w.api.sendCode(s), brainError('bad_phone', text: '手机号要 11 位数字，再看一下。'), reason: s);
      }
      expect(w.sent, isEmpty);
    });

    play('没听到回话：短信可能发了，不重发，说清楚等多久', (w) async {
      await w.open();
      w.cloud.fail('POST /v1/auth/sms', CloudSim.lost);
      await expectLater(
        w.api.sendCode(kPhone),
        brainError('timeout', text: '云端没有回音，短信可能已经发出。等一分钟，没收到再重新发。', maybeDone: true),
      );
      expect(w.sent, hasLength(1));
    });

    play('云端说不行的几种，各说各的', (w) async {
      await w.open();
      Future<void> says(Object how, String code, String text) async {
        w.cloud.fail('POST /v1/auth/sms', how);
        await expectLater(w.api.sendCode(kPhone), brainError(code, text: text));
      }

      Object rate(int s) => CloudSim.reply(429, {'code': 'RATE_LIMIT', 'message': 'x', 'retry_after': s});
      await says(rate(40), 'rateLimit', '太频繁了，40 秒后再试。');
      await says(rate(300), 'rateLimit', '太频繁了，5 分钟后再试。');
      await says(rate(7200), 'rateLimit', '太频繁了，2 小时后再试。');
      await says(rate(-5), 'rateLimit', '太频繁了，过一会儿再试。');
      await says(rate(1 << 50), 'rateLimit', '太频繁了，24 小时后再试。');
      await says('sms_down', 'upstream', '短信现在发不出去，过几分钟再试。');
      await says(
        CloudSim.reply(403, {'code': 'denied', 'message': '这个账号停用了，联系客服'}),
        'denied',
        '这个账号停用了，联系客服。',
      );
      await says(kHtml, 'upstream', '云端出了点问题，过几分钟再试。');
      await says(const WireFail(WireErr.tls), 'upstream', '和云端之间的加密没建起来。这个 Wi-Fi 可能要先在网页上登录，也看一下手机的日期对不对。');
      await says(CloudSim.unsent, 'upstream', '云端出了点问题，过几分钟再试。');
      w.net = false;
      await expectLater(
        w.api.sendCode(kPhone),
        brainError('offline', text: '手机现在没网。连上网再试一次。', fix: Fix.retry),
      );
    });
  });

  group('登录', () {
    play('报上去的内容、存下来的内容、账号页', (w) async {
      w.app.host.phoneModel = '老王的\u202eiPhone\n${'长' * 40}';
      await w.open();
      expect(w.app.view.text, '还没登录。');
      expect(w.app.acc.on, isFalse);
      await w.api.sendCode(kPhone);
      await w.api.signIn('138 0013 6688', ' ２４６ 810 ');
      final b = w.cloud.hits('POST /v1/auth/login').single.body;
      expect(b.keys, unorderedEquals(['phone', 'code', 'phone_id', 'platform', 'model', 'app_ver']));
      expect((b['phone'], b['code'], b['platform'], b['app_ver']), (kPhone, kCode, 'ios', '0.1.0 (1)'));
      expect(b['model'], startsWith('老王的 iPhone 长长'));
      expect(utf8.encode(b['model'] as String).length, lessThanOrEqualTo(64));
      expect(b['phone_id'], w.app.me!['phone'], reason: '手机编号要先存好再报');
      expect(w.app.login, {
        'server': 'https://cloud.test/api',
        'access': isA<String>(),
        'refresh': isA<String>(),
        'account_id': w.cloud.accounts[kPhone],
        'acct_mask': kMask,
      });
      expect(
        (w.app.view.signedIn, w.app.view.who, w.app.view.level, w.app.view.text),
        (true, kMask, Level.ok, '已登录'),
      );
      expect(w.app.acc.on, isTrue);
      expect(w.app.trace.steps.map((s) => (s.step, s.ok)), contains(('acct.login', true)));

      // 重开不用再登录，令牌还能用
      w.sent.clear();
      await w.reopen().alone();
      expect((w.app.view.signedIn, w.app.view.who), (true, kMask));
      await w.app.acc.get('/v1/echo');
      expect(w.sent.map((h) => h.what), isNot(contains('POST /v1/auth/login')));
    });

    play('验证码格式不对不发；云端说不对，说清楚怎么办', (w) async {
      await w.open();
      for (final s in ['', '12345', '1234567', 'abcdef']) {
        await expectLater(w.api.signIn(kPhone, s), brainError('bad_code', text: '验证码是 6 位数字，再看一下短信。'));
      }
      expect(w.sent, isEmpty);
      await w.api.sendCode(kPhone);
      await expectLater(
        w.api.signIn(kPhone, '000000'),
        brainError('bad_code', text: '验证码不对，或者已经过期。看一下最新那条短信，也可以重新发一次。'),
      );
      expect(w.app.view.signedIn, isFalse);
      final t = w.app.trace.steps.last;
      expect((t.step, t.ok, t.s), ('acct.login', false, 'bad_code'));
    });

    play('没听到回话：不自动重发，请用户再点一次；再点就成', (w) async {
      await w.open();
      await w.api.sendCode(kPhone);
      w.cloud.fail('POST /v1/auth/login', const WireFail(WireErr.silent));
      w.cloud.fail('POST /v1/auth/login', CloudSim.lost);
      await expectLater(w.api.signIn(kPhone, kCode), brainError('timeout', text: '云端没有回应，过一会儿再试。'));
      await expectLater(
        w.api.signIn(kPhone, kCode),
        brainError('timeout', text: '云端没有回音。再点一次「登录」；还不行就重新发一条验证码。', fix: Fix.retry),
      );
      expect(w.cloud.hits('POST /v1/auth/login'), hasLength(2));
      expect(w.app.login, isNull);
      await w.app.signIn();
      expect(w.app.view.signedIn, isTrue);
    });

    play('服务器回的缺东西：不算登录成', (w) async {
      await w.open();
      for (final j in <Object>[
        <String, dynamic>{},
        {'access': 'x', 'refresh': 'y'},
        {'access': 'x' * 5000, 'refresh': 'y', 'account_id': 'z', 'acct_mask': 'w'},
        {'access': 1, 'refresh': 'y', 'account_id': 'z'},
        '[]',
      ]) {
        w.cloud.fail('POST /v1/auth/login', CloudSim.reply(200, j));
        await expectLater(w.api.signIn(kPhone, kCode), brainError('upstream'));
        expect(w.app.login, isNull);
      }
    });

    for (final (String what, Future<void> Function(World w) f) in [
      ('点了退出', (w) => w.api.signOut()),
      ('改成了只用本机', (w) => w.api.useLocal()),
      ('清空了手机上的数据', (w) => w.app.acc.wipe()),
    ]) {
      play('登录到一半$what：晚到的结果作废，令牌还给服务器', (w) async {
        await w.open();
        await w.api.sendCode(kPhone);
        final late_ = expectLater(w.api.signIn(kPhone, kCode), brainError('cancelled', text: '已取消。'));
        await pass(ms * 10);
        await f(w);
        await late_;
        await pass(sec);
        expect(w.app.login, isNull);
        expect(w.app.view.signedIn, isFalse);
        expect(w.cloud.sessions, isEmpty, reason: '拿到手的令牌不用了，要跟服务器说一声');
      });
    }

    play('令牌存不进手机：算没登录成，令牌还给服务器', (w) async {
      await w.open();
      await w.api.sendCode(kPhone);
      final no = expectLater(w.api.signIn(kPhone, kCode), brainError('not_saved', text: '手机没存下来。重启一下手机再试。'));
      await pass(ms * 10);
      w.app.host.vault.locked = true;
      await no;
      await pass(sec);
      expect(w.app.view.signedIn, isFalse);
      expect(w.cloud.sessions, isEmpty);
    });

    play('换一个号登录：上一个号的东西不留，上一次的令牌还给服务器', (w) async {
      await w.open();
      await w.app.signIn();
      w.cloud.bindings['PSN-0000-0001'] = Bound('aa' * 16, w.cloud.accounts[kPhone]!, 'ph-x');
      await w.app.acc.askRelease('PSN-1111-2222', '');
      await pass(min * 11);
      w.app.host.frontTo(true);
      await pass(sec);
      expect(w.app.view.devices, hasLength(1));
      await w.app.signIn(kOther);
      expect(w.app.view.who, kOtherMask);
      expect(w.app.view.devices, isEmpty);
      expect(w.cloud.sessions.values.single.account, w.cloud.accounts[kOther]);
      expect(w.app.login!['account_id'], w.cloud.accounts[kOther]);
    });
  });

  group('令牌', () {
    play('一小时到期：五个请求同时过期，只换一次，全都办成', (w) async {
      await w.open();
      await w.app.signIn();
      final old = w.app.login!['refresh'];
      w.sent.clear();
      await pass(const Duration(minutes: 61));
      w.sent.clear();
      final all = await Future.wait([
        for (var i = 0; i < 5; i++) w.app.acc.get('/v1/echo', query: {'n': '$i'}),
      ]);
      expect([for (final j in all) (j['query'] as Json)['n']], ['0', '1', '2', '3', '4']);
      expect(w.cloud.hits('POST /v1/auth/refresh'), hasLength(1));
      expect(w.cloud.hits('POST /v1/auth/refresh').single.token, isNull, reason: '换令牌不带旧的 access');
      expect(w.app.login!['refresh'], isNot(old));
      w.sent.clear();
      await w.reopen().alone();
      await w.app.acc.get('/v1/echo');
      expect(w.cloud.hits('POST /v1/auth/refresh'), isEmpty, reason: '新令牌存好了，重开接着用');
    });

    play('写操作遇到令牌过期：换完再发，还是同一个幂等键', (w) async {
      await w.open();
      await w.app.signIn();
      w.cloud.expireAccess();
      w.sent.clear();
      await w.app.acc.post('/v1/echo', {'a': 1});
      final two = w.cloud.hits('POST /v1/echo').toList();
      expect(two, hasLength(2));
      expect(two[0].key, isNotNull);
      expect(two[0].key, two[1].key);
      await w.app.acc.post('/v1/echo', {'a': 1});
      expect(w.cloud.hits('POST /v1/echo').last.key, isNot(two[0].key), reason: '另一次点的是另一件事');
    });

    play('换好了、回话丢了：60 秒内拿旧的再换，登录保住', (w) async {
      await w.open();
      await w.app.signIn();
      w.cloud.expireAccess();
      w.cloud.fail('POST /v1/auth/refresh', CloudSim.lost);
      expect(await w.app.acc.get('/v1/echo'), isNotEmpty);
      expect(w.app.view.signedIn, isTrue);
    });

    play('换的时候没网：还登录着，请求说没网；网回来照常', (w) async {
      await w.open();
      await w.app.signIn();
      w.cloud.expireAccess();
      final no = expectLater(w.app.acc.get('/v1/echo'), brainError('offline'));
      await pass(ms * 60);
      w.net = false;
      await no;
      expect(w.app.view.signedIn, isTrue);
      expect(w.app.view.text, '手机没网，登录状态先用本机记的。');
      w.net = true;
      await pass(min);
      expect(w.app.view.text, '已登录', reason: '网回来以后自己改过来，不用等用户点');
    });

    play('在别处被踢下线：说一次，请重新登录；背夹的事不受影响', (w) async {
      await w.open();
      await w.app.signIn();
      w.cloud.kickAll();
      await expectLater(
        w.app.acc.get('/v1/echo'),
        brainError('no_login', text: '登录过期了。重新登录一次，背夹不受影响。', fix: Fix.configure, arg: 'cloud'),
      );
      expect(w.app.login, isNull);
      expect(w.app.view.signedIn, isFalse);
      expect(w.app.view.text, '登录过期了，或者在别处退出了。重新登录一次，背夹不受影响。');
      await pass(ms);
      expect((w.app.banners.single.title, w.app.banners.single.route), ('登录过期了', '/login'));
      expect(
        w.app.trace.steps.map((s) => (s.step, s.ok, s.s)),
        contains(('acct.token', false, 'need_login')),
      );
      w.sent.clear();
      await expectLater(w.app.acc.get('/v1/echo'), brainError('no_login'));
      expect(w.sent, isEmpty, reason: '没有令牌就不用问了');
      await pass(sec * 10);
      expect(w.app.k.banner.value, isNull, reason: '横幅过几秒自己收');
      await w.app.signIn();
      expect(w.app.view.text, '已登录');
    });

    play('不是我们的服务器回的 401、403：不当真，不踢下线', (w) async {
      await w.open();
      await w.app.signIn();
      for (final r in [
        CloudSim.reply(401, '<html>Proxy auth</html>'),
        CloudSim.reply(401, {'error': 'unauthorized'}),
        CloudSim.reply(403, {'code': 403}),
        CloudSim.reply(407, {'code': '请登录\n网络'}),
        CloudSim.reply(200, 'null'),
      ]) {
        w.cloud.fail('GET /v1/echo', r);
        await expectLater(w.app.acc.get('/v1/echo'), brainError('upstream'));
        w.cloud.expireAccess();
        w.cloud.fail('POST /v1/auth/refresh', r, times: 2);
        await expectLater(w.app.acc.get('/v1/echo'), brainError('upstream'));
        w.cloud.bad.clear();
      }
      expect(w.app.view.signedIn, isTrue);
      expect(await w.app.acc.get('/v1/echo'), isNotEmpty);
    });

    play('换来的令牌是别人的：不收', (w) async {
      await w.open();
      await w.app.signIn();
      final was = w.app.login;
      w.cloud.expireAccess();
      w.cloud.fail(
        'POST /v1/auth/refresh',
        CloudSim.reply(200, {'access': 'x', 'refresh': 'y', 'account_id': '别人', 'acct_mask': ''}),
      );
      await expectLater(w.app.acc.get('/v1/echo'), brainError('upstream'));
      expect(w.app.login, was);
    });

    play('新令牌没存进手机：先用着，能存的时候补存，重开还登录着', (w) async {
      await w.open();
      await w.app.signIn();
      w.cloud.expireAccess();
      w.app.host.vault.locked = true;
      expect(await w.app.acc.get('/v1/echo'), isNotEmpty);
      w.app.host.vault.locked = false;
      w.app.host.frontTo(true);
      await pass(min * 5);
      await w.reopen().alone();
      expect(await w.app.acc.get('/v1/echo'), isNotEmpty);
    });

    play('手机时间改来改去：不影响登录', (w) async {
      await w.open();
      await w.app.signIn();
      w.sent.clear();
      for (final d in [const Duration(days: 400), const Duration(days: -400)]) {
        w.skew = d;
        expect(await w.app.acc.get('/v1/echo'), isNotEmpty);
        await w.reopen().alone();
        expect(w.app.view.signedIn, isTrue);
        expect(await w.app.acc.get('/v1/echo'), isNotEmpty);
      }
      expect(w.cloud.hits('POST /v1/auth/refresh'), isEmpty);
    });
  });

  group('退出、注销', () {
    play('退出：手机上马上没有，跟服务器说一声', (w) async {
      await w.open();
      await w.app.signIn();
      await w.api.signOut();
      expect(w.app.login, isNull);
      expect((w.app.view.signedIn, w.app.view.who), (false, ''));
      await pass(sec);
      expect(w.cloud.sessions, isEmpty);
      await w.reopen().alone();
      expect(w.app.view.signedIn, isFalse);
      await w.api.signOut();
    });

    play('没网也能退出', (w) async {
      await w.open();
      await w.app.signIn();
      w.net = false;
      await w.api.signOut();
      expect(w.app.login, isNull);
      expect(w.app.view.text, '已经退出登录。背夹照样能用，升级和名片网页要登录后才有。');
    });

    play('手机里删不掉登录：说没退出成，不装作退出了', (w) async {
      await w.open();
      await w.app.signIn();
      w.app.host.vault.locked = true;
      await expectLater(w.api.signOut(), brainError('not_saved', text: '没退出成，手机里的登录没删掉。重启一下手机再试。'));
      expect(w.app.view.signedIn, isTrue);
    });

    play('注销：云端的账号没了，手机上关于它的也没了；这个号还能重新登录', (w) async {
      await w.open();
      await w.app.signIn();
      await w.api.deleteAccount();
      expect(w.cloud.accounts, isEmpty);
      expect(w.app.login, isNull);
      expect(w.app.view.text, '账号注销了，云端的数据都删了。');
      expect(w.app.banners, isEmpty, reason: '自己注销的，不用再说登录过期');
      await w.app.signIn();
      expect(w.app.view.text, '已登录');
    });

    play('登录超过 10 分钟：请重新登录再来', (w) async {
      await w.open();
      await w.app.signIn();
      await pass(min * 11);
      await expectLater(
        w.api.deleteAccount(),
        brainError('stale_login', text: '要确认是你本人。先退出登录，再重新登录，10 分钟以内来注销。'),
      );
      expect(w.app.view.signedIn, isTrue);
    });

    play('名下还有背夹（不在这部手机上）：说出是哪几台、怎么办', (w) async {
      await w.open();
      await w.app.signIn();
      final me = w.cloud.accounts[kPhone]!;
      w.cloud.bindings['PSN-0000-0001'] = Bound('aa' * 16, me, 'ph-x');
      w.cloud.bindings['PSN-0000-0002'] = Bound('bb' * 16, me, 'ph-x', state: 'UNBIND_PENDING');
      await expectLater(
        w.api.deleteAccount(),
        brainError('bound', text: '云端记着名下还有背夹 PSN-0000-0001，先解绑再注销。它不在这部手机上的话，先点「换到这台手机」。'),
      );
      expect(w.cloud.accounts, isNotEmpty);
    });

    play('注销没听到回话：不猜，查一下再说', (w) async {
      await w.open();
      await w.app.signIn();
      // 其实注销成了
      w.cloud.fail('DELETE /v1/me', CloudSim.lost);
      await w.api.deleteAccount();
      expect(w.cloud.hits('DELETE /v1/me'), hasLength(1), reason: '不许重发');
      expect(w.app.view.text, '账号注销了，云端的数据都删了。');
      expect(w.app.banners, isEmpty);
      // 其实没到
      await w.app.signIn();
      w.cloud.fail('DELETE /v1/me', CloudSim.reply(502, '<html>bad gateway</html>'));
      await expectLater(w.api.deleteAccount(), brainError('timeout', text: '没注销成，账号还在。过一会儿再试。'));
      expect(w.app.view.signedIn, isTrue);
      // 一直连不上，说不准
      w.cloud.fail('DELETE /v1/me', CloudSim.lost);
      w.cloud.fail('GET /v1/me/devices', CloudSim.unsent, times: 2);
      await expectLater(
        w.api.deleteAccount(),
        brainError('timeout', text: '云端没有回音，说不准注销成没有。过一会儿回到这里看：还写着「已登录」，就是没成。', maybeDone: true),
      );
    });

    play('没登录就点注销', (w) async {
      await w.open();
      await expectLater(w.api.deleteAccount(), brainError('no_login', text: '先登录要注销的那个账号。'));
      expect(w.sent, isEmpty);
    });
  });

  group('给别的模块', () {
    const no = '这一项要有云端服务才能用。';
    play('没有云端：各个入口都说清楚，一个请求也不发', (w) async {
      await w.open();
      final c = w.app.acc;
      expect(c.on, isFalse);
      expect(
        (w.app.view.mode, w.app.view.server, w.app.view.text),
        (AccountMode.local, null, '没有登录，绑定信息只存在这部手机上。'),
      );
      final fix = brainError('no_cloud', text: no, fix: Fix.configure, arg: 'cloud', maybeDone: false);
      await expectLater(c.get('/v1/echo'), fix);
      await expectLater(c.post('/v1/echo', {}), fix);
      await expectLater(c.download(Uri.parse('https://x.test/a')), fix);
      const say = '这个版本还没有接云端，登录不了。不登录也能用，绑定信息只存在这部手机上。';
      await expectLater(c.sendCode(kPhone), brainError('no_cloud', text: say));
      await expectLater(c.signIn(kPhone, kCode), brainError('no_cloud', text: say));
      await expectLater(c.deleteAccount(), fix);
      await expectLater(c.askRelease(kId, ''), fix);
      await c.signOut();
      await c.useLocal();
      expect(w.sent, isEmpty);
      expect(await c.issuer(), isNotNull);
    }, cloudUrl: '');

    play('有云端没登录：说先登录', (w) async {
      await w.open();
      final c = w.app.acc;
      final fix = brainError('no_login', text: '这一项要登录账号才能用。先登录。', fix: Fix.configure, arg: 'cloud');
      await expectLater(c.get('/v1/echo'), fix);
      await expectLater(c.post('/v1/echo', {}), fix);
      await expectLater(c.download(Uri.parse('https://x.test/a')), fix);
      await expectLater(
        c.issuer(),
        brainError('no_login', text: '先登录账号，再来添加背夹。不想登录，就到「账号」里改成只用本机。', fix: Fix.configure),
      );
      expect(w.sent, isEmpty);
    });

    play('读：连接断了当场再来一次；写：一次都不重发', (w) async {
      await w.open();
      await w.app.signIn();
      w.sent.clear();
      w.cloud.fail('GET /v1/echo', CloudSim.unsent);
      expect(await w.app.acc.get('/v1/echo', query: {'a': '甲 乙'}), {
        'query': {'a': '甲 乙'},
        'body': <String, dynamic>{},
      });
      expect(w.cloud.hits('GET /v1/echo'), hasLength(2));
      w.cloud.fail('GET /v1/echo', CloudSim.unsent, times: 2);
      await expectLater(w.app.acc.get('/v1/echo'), brainError('upstream', maybeDone: false));

      w.cloud.fail('POST /v1/echo', CloudSim.unsent);
      await expectLater(w.app.acc.post('/v1/echo', {}), brainError('upstream', maybeDone: false));
      w.cloud.fail('POST /v1/echo', CloudSim.lost);
      await expectLater(
        w.app.acc.post('/v1/echo', {}),
        brainError('timeout', text: '云端没有回音，说不准这次办成没有。过一会儿先看看结果，别急着再来一次。', maybeDone: true),
      );
      w.cloud.fail('POST /v1/echo', CloudSim.reply(504, 'timeout'));
      await expectLater(w.app.acc.post('/v1/echo', {}), brainError('timeout', maybeDone: true));
      expect(w.cloud.hits('POST /v1/echo'), hasLength(3));
      // 发出去以后断了网
      final late_ = expectLater(
        w.app.acc.post('/v1/echo', {}),
        brainError('offline', text: '手机刚断了网，说不准这次办成没有。连上网先看看结果，别急着再来一次。', maybeDone: true),
      );
      await pass(ms * 20);
      w.net = false;
      await late_;
    });

    play('云端不认识这个接口、认为内容不对', (w) async {
      await w.open();
      await w.app.signIn();
      await expectLater(w.app.acc.get('/v1/none'), brainError('notFound', text: '云端没有这一项。把 App 更新到最新再看看。'));
      w.cloud.fail('GET /v1/echo', CloudSim.reply(400, {'code': 'bad_field:phone', 'message': 'x'}));
      await expectLater(
        w.app.acc.get('/v1/echo'),
        brainError('badRequest', text: '云端没认出手机发的内容。把 App 更新到最新再试。'),
      );
      w.cloud.fail('GET /v1/echo', CloudSim.reply(409, {'code': 'whatever', 'message': '今天的额度用完了'}));
      await expectLater(w.app.acc.get('/v1/echo'), brainError('unknown', text: '今天的额度用完了。'));
    });
  });

  group('下载', () {
    final file = Uint8List.fromList([for (var i = 0; i < 5500; i++) i % 251]);
    final at = Uri.parse('https://cdn.test/fw.bin');

    Future<void> signedIn(World w) async {
      await w.open();
      await w.app.signIn();
      w.app.wire.files['$at'] = file;
    }

    play('收全了才给，一路报进度；不带登录令牌', (w) async {
      await signedIn(w);
      final got = <int>[];
      expect(await w.app.acc.download(at, onProgress: (n, all) => got.add(n)), file);
      expect(got, [0, 1000, 2000, 3000, 4000, 5000]);
      expect(w.app.wire.asked.single.keys, isNot(contains('authorization')));
    });

    play('取消', (w) async {
      await signedIn(w);
      final stop = CancelToken();
      final no = expectLater(w.app.acc.download(at, cancel: stop), brainError('cancelled', text: '已取消。'));
      await pass(ms * 25);
      stop.cancel();
      await no;
    });

    play('跳转照跟，但只许去安全的地址，也不没完没了地跳', (w) async {
      await signedIn(w);
      w.app.wire.files['https://a.test/1'] = '/2?x=1';
      w.app.wire.files['https://a.test/2?x=1'] = '$at';
      expect(await w.app.acc.download(Uri.parse('https://a.test/1')), file);
      w.app.wire.files['https://a.test/3'] = 'http://cdn.test/fw.bin';
      await expectLater(
        w.app.acc.download(Uri.parse('https://a.test/3')),
        brainError('bad_url', text: '下载地址不安全，没有下载。把 App 更新到最新再试。'),
      );
      w.app.wire.files['https://a.test/4'] = '/4';
      w.app.wire.asked.clear();
      await expectLater(w.app.acc.download(Uri.parse('https://a.test/4')), brainError('upstream'));
      expect(w.app.wire.asked, hasLength(4));
      await expectLater(w.app.acc.download(Uri.parse('file:///etc/hosts')), brainError('bad_url'));
      await expectLater(w.app.acc.download(Uri.parse('http://192.168.1.5/a')), brainError('bad_url'));
    });

    play('没下成的几种，各说各的', (w) async {
      await signedIn(w);
      final f = w.app.wire.files;
      f['$at'] = const WireFail(WireErr.tooBig, sent: true);
      await expectLater(w.app.acc.download(at), brainError('too_big', text: '文件大得不对，没有下载。过一会儿再试。'));
      f['$at'] = 404;
      await expectLater(
        w.app.acc.download(at),
        brainError('notFound', text: '云端没有这个文件了，这个版本可能收回了。重新检查一次更新。'),
      );
      f['$at'] = 500;
      await expectLater(w.app.acc.download(at), brainError('upstream', text: '下载没成，过几分钟再试。', fix: Fix.retry));
      f['$at'] = const WireFail(WireErr.silent, sent: true);
      await expectLater(w.app.acc.download(at), brainError('timeout', fix: Fix.retry, maybeDone: false));
      w.net = false;
      await expectLater(w.app.acc.download(at), brainError('offline'));
    });
  });

  group('申请放开', () {
    play('交上去、审过了：说能添加了，只说一次', (w) async {
      await w.open();
      await w.app.signIn();
      w.sent.clear();
      await w.api.askRelease(' psn-4e1a-07c2 ', '二手买的\n订单 123\u202e');
      expect(w.cloud.hits('POST /v1/release-tickets').single.body, {'device_id': kId, 'note': '二手买的 订单 123'});
      await pass(ms);
      expect((w.app.banners.last.title, w.app.banners.last.text), ('申请交上去了', '客服核对购买凭证后会放开，一般要 1–2 个工作日。'));
      expect(w.app.file!['tickets'], hasLength(1));
      await w.reopen().alone();
      await pass(sec * 5);
      expect(w.app.banners, isEmpty, reason: '还没审，不打扰');
      w.cloud.tickets.values.single['status'] = 'approved';
      await pass(min * 11);
      w.app.host.frontTo(true);
      await pass(sec);
      expect((w.app.banners.single.title, w.app.banners.single.text), ('背夹放开了', '客服审过了，$kId 现在可以添加。'));
      expect(w.app.banners.single.route, '/device/add');
      expect(w.app.file!['tickets'], isNull);
      await w.reopen().alone();
      await pass(min * 40);
      expect(w.app.banners, isEmpty);
    });

    play('没通过：把客服的话带上，说怎么补；单子没了就不再问', (w) async {
      await w.open();
      await w.app.signIn();
      await w.api.askRelease(kId, '');
      await w.api.askRelease('PSN-0000-0001', '');
      expect(w.cloud.hits('POST /v1/release-tickets').first.body, {'device_id': kId}, reason: '没写说明就不带');
      w.cloud.tickets.values.first
        ..['status'] = 'rejected'
        ..['note'] = '看不清订单号' * 40;
      w.cloud.tickets.remove(w.cloud.tickets.keys.last);
      await pass(ms);
      w.app.banners.clear();
      await pass(min * 11);
      w.app.host.frontTo(true);
      await pass(sec);
      final b = w.app.banners.single;
      expect(b.title, '放开申请没通过');
      expect(b.text, startsWith('客服说：看不清订单号看不清订单号'));
      expect(b.text, endsWith('说明里写上在哪买的、订单号，再申请一次。'));
      expect(b.text.length, lessThan(120));
      expect(w.app.file!['tickets'], isNull);
    });

    play('编号不对、说明太长：不发，说清楚', (w) async {
      await w.open();
      await w.app.signIn();
      w.sent.clear();
      for (final s in ['', '4E1A-07C2', 'PSN-4E1A-07C', 'PSN-4E1G-07C2', '../me']) {
        await expectLater(w.api.askRelease(s, ''), brainError('bad_id', text: '设备编号是 PSN- 开头的，印在包装盒和背夹屏幕上。'));
      }
      await expectLater(
        w.api.askRelease(kId, '买' * 201),
        brainError('bad_note', text: '说明写得太长了，留 200 个字以内，要紧的写前面。'),
      );
      await w.api.askRelease(kId, '买' * 200);
      expect(w.sent.where((h) => h.method == 'POST'), hasLength(1));
    });

    play('没登录、没回音、一天交太多次', (w) async {
      await w.open();
      await expectLater(w.api.askRelease(kId, ''), brainError('no_login', text: '申请放开要先登录，审完了才知道告诉谁。'));
      await w.app.signIn();
      w.cloud.fail('POST /v1/release-tickets', CloudSim.lost);
      await expectLater(
        w.api.askRelease(kId, ''),
        brainError('timeout', text: '云端没有回音，不知道交上去没有。过几分钟再交一次，重复的不要紧。', maybeDone: true),
      );
      expect(w.cloud.hits('POST /v1/release-tickets'), hasLength(1));
      w.cloud.fail(
        'POST /v1/release-tickets',
        CloudSim.reply(429, {'code': 'RATE_LIMIT', 'retry_after': 40000}),
      );
      await expectLater(w.api.askRelease(kId, ''), brainError('rateLimit', text: '太频繁了，12 小时后再试。'));
    });

    play('换了一个号：上一个号的申请不拿他的登录去问', (w) async {
      await w.open();
      await w.app.signIn();
      await w.api.askRelease(kId, '');
      await w.app.signIn(kOther);
      w.sent.clear();
      await pass(min * 35);
      expect(w.sent.where((h) => h.path.startsWith('/v1/release-tickets')), isEmpty);
      await w.app.signIn();
      expect(w.sent.where((h) => h.path.startsWith('/v1/release-tickets/')), isNotEmpty);
    });
  });

  group('换一种账号', () {
    play('只用本机：重开以后还是；再登录就换回来', (w) async {
      await w.open();
      await w.app.signIn();
      await w.api.useLocal();
      expect((w.app.view.mode, w.app.view.signedIn), (AccountMode.local, false));
      expect(w.app.view.server, CloudSim.at, reason: '以后想登录，还知道去哪');
      await pass(sec);
      expect(w.cloud.sessions, isEmpty);
      await w.reopen().alone();
      expect((w.app.view.mode, w.app.view.text), (AccountMode.local, '没有登录，绑定信息只存在这部手机上。'));
      await expectLater(w.app.acc.get('/v1/echo'), brainError('no_login'));
      expect(await w.app.acc.issuer(), isNotNull);
      await w.app.signIn();
      expect((w.app.view.mode, w.app.view.text), (AccountMode.cloud, '已登录'));
      await w.reopen().alone();
      expect(w.app.view.mode, AccountMode.cloud);
    });

    play('换一台服务器：旧令牌只还给旧的那台，不会发到新的去', (w) async {
      await w.open();
      await w.app.signIn();
      final old = w.app.login!['access'];
      await w.api.useCloud(Uri.parse('https://cloud.test/api'));
      expect(w.app.view.signedIn, isTrue, reason: '地址没变，什么也不动');
      w.sent.clear();
      await w.api.useCloud(Uri.parse('https://cloud.test/api/b/'));
      await pass(sec);
      expect(w.app.login, isNull);
      expect('${w.app.view.server}', 'https://cloud.test/api/b');
      expect(w.sent.single.what, 'POST /v1/auth/logout');
      expect(w.sent.single.token, old);
      await w.reopen().alone();
      expect('${w.app.view.server}', 'https://cloud.test/api/b');
      w.sent.clear();
      await expectLater(
        w.app.acc.sendCode(kPhone),
        brainError('bad_server', text: '这个地址上没有找到 PISEN 云端服务。看一下服务器地址有没有填错。'),
      );
      expect(w.sent.single.token, isNull);
      // 换回编译时给的那台
      await w.app.acc.useCloud(CloudSim.at);
      expect(w.app.me!['server'], isNull);
      await w.app.signIn();
      expect(w.app.view.signedIn, isTrue);
    });

    play('地址不行的：当场说清楚，原来的不动', (w) async {
      await w.open();
      const https = '服务器地址要以 https:// 开头，再看一下有没有填错。';
      for (final (String s, String text) in [
        ('http://a.test', https),
        ('http://192.168.1.5:8080', https),
        ('ftp://a.test', https),
        ('a.test', https),
        ('', https),
        ('https://u:p@a.test', '服务器地址里不能带用户名和密码。把「@」和它前面那一段去掉。'),
        ('https://a.test/x?y=1', '服务器地址里「?」「#」和后面那一段去掉。'),
      ]) {
        await expectLater(w.api.useCloud(Uri.parse(s)), brainError('bad_server', text: text), reason: s);
      }
      expect(w.app.view.server, CloudSim.at);
      expect(w.app.me, isNull);
    });

    play('自己填的地址连不上：提醒看看地址', (w) async {
      await w.open();
      await w.api.useCloud(Uri.parse('https://cloud.test/api/b'));
      w.cloud.fail('POST /b/v1/auth/sms', CloudSim.unsent);
      await expectLater(
        w.api.sendCode(kPhone),
        brainError('upstream', text: '云端出了点问题，过几分钟再试。一直这样，就看一下服务器地址有没有填错。'),
      );
    });

    play('编译时给的地址写错了：只用本机，说更新 App', (w) async {
      await w.open();
      expect((w.app.view.mode, w.app.view.server), (AccountMode.local, null));
      expect(w.app.view.text, '这个版本的云端地址不对，先只用本机。把 App 更新到最新就好。');
      await expectLater(
        w.api.sendCode(kPhone),
        brainError('no_cloud', text: '这个版本的云端地址不对，登录不了。把 App 更新到最新再试。'),
      );
      expect(await w.app.acc.issuer(), isNotNull);
    }, cloudUrl: 'http://cloud.test');

    play(
      '开发版：局域网的 http 也能用',
      (w) async {
        await w.open();
        expect('${w.app.view.server}', 'http://192.168.1.5:8080');
        await w.api.useCloud(Uri.parse('http://localhost:9000'));
        await expectLater(w.api.useCloud(Uri.parse('http://a.test')), brainError('bad_server'));
      },
      cloudUrl: 'http://192.168.1.5:8080/',
      dev: true,
    );
  });

  group('密钥库还锁着（手机重启后没解锁过）', () {
    play('什么都不改，每个入口都请用户解锁；解锁后原来的全在', (w) async {
      await w.open();
      await w.app.signIn();
      final keys = {...w.app.keys};
      await w.reopen(locked: true).alone();
      const say = '手机重启后还没解锁过，账号读不出来。解锁一次再试。';
      expect(w.app.view.text, '手机重启后还没解锁过，账号先读不出来。解锁一次就好。');
      final c = w.app.acc;
      for (final f in <Future<Object?> Function()>[
        () => c.get('/v1/echo'),
        () => c.post('/v1/echo', {}),
        c.issuer,
        () => c.sendCode(kPhone),
        () => c.signIn(kPhone, kCode),
        c.signOut,
        c.deleteAccount,
        c.useLocal,
        () => c.useCloud(Uri.parse('https://b.test')),
        () => c.askRelease(kId, ''),
      ]) {
        await expectLater(f(), brainError('locked', text: say));
      }
      await pass(const Duration(hours: 2));
      expect(w.app.keys, keys);
      w.app.host.vault.locked = false;
      w.app.host.frontTo(true);
      await pass(sec);
      expect((w.app.view.signedIn, w.app.view.text), (true, '已登录'));
    });

    play('存着的东西坏了：当没登录，能重新登录', (w) async {
      await w.open();
      await w.app.signIn();
      w.app.keys['pn.account.login'] = '{"access":';
      w.app.keys['pn.account.me'] = '[1,2]';
      w.app.disk.files['account.json'] = utf8.encode(
        '{"devices":[1,{"device_id":"../x"}],"owed":[null],"tickets":{},"said":[]}',
      );
      await w.reopen().alone();
      expect((w.app.view.signedIn, w.app.view.text), (false, '还没登录。'));
      await w.app.signIn();
      expect(w.app.view.text, '已登录');
    });
  });

  group('清空手机上的全部数据', () {
    play('密钥库里三样全没了，账号页回到刚装好的样子，接着能用', (w) async {
      await w.open();
      await w.app.signIn();
      await w.api.askRelease(kId, '');
      final id = w.app.me!['phone'];
      await w.api.useLocal();
      final iss = await w.app.acc.issuer();
      expect(iss, isNotNull);
      await w.app.acc.wipe();
      // 文件由 prefs 统一删
      await w.app.disk.wipe();
      expect(w.app.keys, isEmpty);
      expect((w.app.view.mode, w.app.view.signedIn, w.app.view.text), (AccountMode.cloud, false, '还没登录。'));
      await w.app.signIn();
      expect(w.app.me!['phone'], isNot(id), reason: '清空以后是一部新手机');
      expect(w.app.file!['tickets'], isNull);
      expect(w.app.view.text, '已登录');
    });

    play('登录着清空：令牌还给服务器；没网也能清', (w) async {
      await w.open();
      await w.app.signIn();
      await w.app.acc.wipe();
      await pass(sec);
      expect(w.cloud.sessions, isEmpty);
      await w.app.signIn();
      w.net = false;
      await w.app.acc.wipe();
      expect(w.app.keys, isEmpty);
    });

    play('密钥库删不掉：报错，别装作清干净了；下次还能再清', (w) async {
      await w.open();
      await w.app.signIn();
      w.app.host.vault.locked = true;
      await expectLater(w.app.acc.wipe(), throwsStateError);
      expect(w.app.view.text, '手机重启后还没解锁过，账号先读不出来。解锁一次就好。');
      w.app.host.vault.locked = false;
      await w.app.acc.wipe();
      expect(w.app.keys, isEmpty);
      expect(w.app.view.text, '还没登录。');
    });
  });

  play('停下以后什么都不再发生，还能再起来', (w) async {
    await w.open();
    await w.app.signIn();
    await w.app.acc.stop();
    w.sent.clear();
    await pass(const Duration(hours: 3));
    w.app.host.frontTo(true);
    await pass(min);
    expect(w.sent, isEmpty);
  });
}

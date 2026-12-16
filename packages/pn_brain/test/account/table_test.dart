/// 一行一行对的：地址规矩、错误怎么说、账号页写什么。
library;

import 'dart:convert';

import 'package:pn_brain/src/account/book.dart';
import 'package:pn_brain/src/account/errors.dart';
import 'package:pn_brain/src/account/server.dart';
import 'package:pn_brain/src/account/words.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  group('云端地址', () {
    test('末尾的斜杠去掉，中间那段路径留着', () {
      for (final (String s, String to) in [
        ('https://a.test', 'https://a.test'),
        ('https://a.test/', 'https://a.test'),
        ('https://a.test:8443/pn/v/', 'https://a.test:8443/pn/v'),
        ('https://a.test/x/../y/', 'https://a.test/y'),
      ]) {
        final u = checkServer(Uri.parse(s), dev: false);
        expect('$u', to);
        expect('${apiUri(u, '/v1/me/devices')}', '$to/v1/me/devices');
      }
      expect(
        '${apiUri(Uri.parse('https://a.test/p'), '/v1/x', {'q': '甲&b=1'})}',
        'https://a.test/p/v1/x?q=%E7%94%B2%26b%3D1',
      );
    });

    test('正式版只收 https；开发版多放行本机和局域网的 http', () {
      const near = [
        'localhost',
        '127.0.0.1',
        '10.0.0.3',
        '172.16.0.1',
        '172.31.255.1',
        '192.168.1.5',
        '169.254.1.1',
        'mac.local', //
        '[::1]', '[fd00::1]', '[fe80::1]',
      ];
      const far = [
        'a.test',
        '8.8.8.8',
        '172.32.0.1',
        '11.0.0.1',
        '192.169.1.1',
        '[2001:db8::1]',
        'localhost.evil.com',
        '10.0.0.3.nip.io',
      ];
      for (final h in near) {
        expect(allowed(Uri.parse('http://$h:8080/'), dev: true), isTrue, reason: h);
        expect(allowed(Uri.parse('http://$h:8080/'), dev: false), isFalse, reason: h);
      }
      for (final h in far) {
        expect(allowed(Uri.parse('http://$h/'), dev: true), isFalse, reason: h);
        expect(allowed(Uri.parse('https://$h/'), dev: false), isTrue, reason: h);
      }
      for (final s in ['ws://localhost', 'file:///a', 'javascript:alert(1)', '/a', '']) {
        expect(allowed(Uri.parse(s), dev: true), isFalse, reason: s);
      }
    });

    test('太长、带用户名密码、带问号的都不收', () {
      for (final s in [
        'https://${'a' * 300}.test',
        'https://u@a.test',
        'https://u:p@a.test',
        'https://a.test/#x',
        'https://a.test?x',
      ]) {
        expect(() => checkServer(Uri.parse(s), dev: true), brainError('bad_server'), reason: s);
      }
    });

    test('服务器不收的字换成空格', () {
      expect(plain('\u202eA\u0000B\u2028\r\nC\ufeff '), 'A B C');
      expect(plain('王的 iPhone'), '王的 iPhone');
    });
  });

  group('出错时怎么说', () {
    /// 接口.md 第 1 节和 cloud/lib 里会回的全部错误码。
    const codes = [
      'bad_json',
      'too_big',
      'bad_field:phone',
      'need_login',
      'denied',
      'bad_code',
      'not_found',
      'bad_method', //
      'has_device',
      'sms_down',
      'slow',
      'internal',
      'off',
      'RATE_LIMIT',
      'NOT_OWNER',
      'TAKEN',
      'RECLAIM_OTHER',
      'UNKNOWN_DEVICE', 'BLOCKED', 'BUSY_BOUND', 'NOT_BOUND', 'TOKEN_EXPIRED', 'TOKEN_REPLAY', 'SIG_BAD',
      'offline', 'silent', 'tls', 'broken', 'odd', 'something_new',
    ];

    test('每个错误码都有一句完整的大白话，告诉用户下一步；对绑定也是', () {
      for (final c in codes) {
        for (final text in [
          brainOf(CloudFail(c)).text,
          brainOf(CloudFail(c, unsure: true), write: true).text,
          bindOf(CloudFail(c)).userText,
        ]) {
          expect(text, isNot(matches(kBanned)), reason: c);
          expect(text, isNot(contains(RegExp('[a-zA-Z_]{4,}'))), reason: '$c：$text');
          expect(text.length, greaterThan(5), reason: c);
        }
        expect(brainOf(CloudFail(c)).text, endsWith('。'), reason: c);
        expect(brainOf(CloudFail(c)).code, isNotEmpty);
        expect(brainOf(CloudFail(c)).maybeDone, isFalse);
        expect(brainOf(CloudFail(c, unsure: true), write: true).maybeDone, isTrue);
      }
    });

    test('只有真没网才对绑定说没网；要登录的给「去登录」', () {
      expect(bindOf(const CloudFail('offline')).code, BindError.netDown);
      for (final c in ['silent', 'tls', 'broken', 'odd', 'internal', 'slow']) {
        expect(bindOf(CloudFail(c)).code, 'CLOUD_FAIL', reason: c);
      }
      expect(bindOf(const CloudFail('need_login')).code, BindError.noLocal);
      expect(bindOf(const CloudFail('need_login')).userText, '登录过期了。重新登录一次，背夹不受影响。');
      expect(bindOf(const CloudFail('RATE_LIMIT', wait: 30)).userText, '太频繁了，30 秒后再试。');
      for (final c in ['TAKEN', 'NOT_OWNER', 'RECLAIM_OTHER', 'BLOCKED']) {
        expect(bindOf(CloudFail(c)).code, c);
      }
    });

    test('服务器给的字不可信：太长的截断，怪的错误码不认', () {
      CloudFail of(int status, Object body) {
        try {
          readReply(CloudSim.reply(status, body));
        } on CloudFail catch (e) {
          return e;
        }
        fail('没抛错');
      }

      final long = of(409, {'code': 'x', 'message': '长' * 900, 'retry_after': '9'});
      expect(utf8.encode(long.say).length, lessThanOrEqualTo(180));
      expect(long.wait, isNull);
      for (final c in <Object?>[null, 1, '', 'a b', '<script>', 'x' * 65, '请重试']) {
        expect(of(401, {'code': c}).code, 'odd', reason: '$c');
      }
      expect(of(502, 'x').unsure, isTrue);
      expect(of(404, 'x').unsure, isFalse);
      expect(of(200, '[1]').unsure, isTrue, reason: '办成了没有，看不出来');
      expect(
        '${of(403, {'code': 'denied', 'message': '13800136688'})}',
        'CloudFail(denied)',
        reason: '日志里不带服务器说的话',
      );
    });
  });

  group('账号页上写什么', () {
    final at = Uri.parse('https://a.test');
    final me = Login(server: at, access: 'a', refresh: 'r', account: 'acct1', who: kMask);
    Held held(AccountMode by, {String signer = 'acct1', String who = kMask}) =>
        Held(dev: kId, bid: 'ab' * 16, by: by, signer: signer, who: who);
    const cloud = AccountMode.cloud, local = AccountMode.local;

    test('每一种情况一句话，颜色也对', () {
      for (final (AccountView v, Level level, String text) in [
        (viewOf(mode: local), Level.plain, '没有登录，绑定信息只存在这部手机上。'),
        (viewOf(mode: local, server: at), Level.plain, '没有登录，绑定信息只存在这部手机上。'),
        (viewOf(mode: local, badBuilt: true), Level.warn, '这个版本的云端地址不对，先只用本机。把 App 更新到最新就好。'),
        (viewOf(mode: local, held: held(local)), Level.plain, '没有登录，绑定信息只存在这部手机上。'),
        (
          viewOf(mode: local, server: at, held: held(local)),
          Level.plain,
          '背夹绑在这部手机上，没有登录账号。想改用账号，先解绑，登录以后重新添加。解绑会清掉背夹上的录音，要留的先传到手机。',
        ),
        (viewOf(mode: cloud, server: at), Level.plain, '还没登录。'),
        (
          viewOf(
            mode: cloud,
            server: at,
            held: held(cloud, who: ''),
          ),
          Level.warn,
          '还没登录。背夹绑在另一个账号名下，照样能用；要解绑、换手机，先用这个号登录。',
        ),
        (viewOf(mode: cloud, server: at, just: Just.deleted), Level.plain, '账号注销了，云端的数据都删了。'),
        (viewOf(mode: cloud, server: at, login: me), Level.ok, '已登录'),
        (viewOf(mode: cloud, server: at, login: me, held: held(cloud)), Level.ok, '已登录'),
        (viewOf(mode: cloud, server: at, login: me, offline: true), Level.warn, '手机没网，登录状态先用本机记的。'),
        (viewOf(mode: cloud, server: at, login: me, locked: true), Level.warn, '手机重启后还没解锁过，账号先读不出来。解锁一次就好。'),
      ]) {
        expect((v.level, v.text), (level, text));
        expect(v.text, isNot(matches(kBanned)));
        expect(v.signedIn, v.who.isNotEmpty);
      }
    });

    test('名下的背夹', () {
      final ds = [
        const CloudDevice(id: 'A', state: 'BOUND', phoneId: 'me', phone: 'iPhone'),
        const CloudDevice(id: 'B', state: 'BOUND', phoneId: 'x', phone: 'Mate 70'),
        const CloudDevice(id: 'C', state: 'BOUND', phoneId: 'x', phone: ''),
        const CloudDevice(id: 'D', state: 'UNBIND_PENDING', phoneId: 'me', phone: ''),
        const CloudDevice(id: 'E', state: 'RECLAIM', phoneId: 'me', phone: ''),
      ];
      final v = viewOf(mode: cloud, server: at, login: me, devices: ds, phoneId: 'me');
      expect(
        [for (final d in v.devices) (d.here, d.level, d.text)],
        [
          (true, Level.ok, '配对的是这部手机'),
          (false, Level.plain, '配对的是「Mate 70」'),
          (false, Level.plain, '配对的是另一部手机'),
          (true, Level.warn, '等背夹确认解绑'),
          (true, Level.warn, '恢复过出厂，等你确认是不是本人操作的'),
        ],
      );
      expect(
        viewOf(mode: cloud, server: at, devices: ds).devices,
        isEmpty,
        reason: '没登录就不给看',
      );
      expect(sameView(v, viewOf(mode: cloud, server: at, login: me, devices: ds, phoneId: 'me')), isTrue);
      expect(sameView(v, viewOf(mode: cloud, server: at, login: me, devices: ds, phoneId: 'x')), isFalse);
    });
  });
}

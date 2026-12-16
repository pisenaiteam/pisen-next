/// 对着真的云端走一遍：在本机起 cloud/ 里的服务，端口随机，数据和密钥都现生成、放在临时目录，跑完就删。
/// 要编译一次云端，还要等一分钟的短信间隔，所以平时不跑：
///
///     PN_REAL_CLOUD=1 dart test test/account/real_cloud_test.dart
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

/// 在本机跑着的云端。
class _Server {
  _Server(this._p, this._dir, this.port, this.pub, this._lines);

  static Future<_Server> start() async {
    final dir = Directory.systemTemp.createTempSync('pn_account_cloud');
    final env = {
      'PN_LISTEN': '127.0.0.1:0', 'PN_PUBLIC_URL': 'http://127.0.0.1', //
      'PN_DATA_DIR': '${dir.path}/data', 'PN_SECRETS_DIR': '${dir.path}/secrets',
    };
    const cloud = '../../cloud';
    final made = await Process.run(
      Platform.resolvedExecutable,
      ['run', 'bin/cloud.dart', 'keygen'],
      workingDirectory: cloud,
      environment: env,
    );
    final pub = RegExp(r'^[0-9a-f]{128}$', multiLine: true).firstMatch('${made.stdout}')?[0];
    if (pub == null) fail('云端没准备好（退出码 ${made.exitCode}）：${made.stderr}');
    final p = await Process.start(
      Platform.resolvedExecutable,
      ['run', 'bin/cloud.dart'],
      workingDirectory: cloud,
      environment: env,
    );
    final lines = <String>[], port = Completer<int>();
    p.stdout.transform(utf8.decoder).transform(const LineSplitter()).listen((l) {
      lines.add(l);
      final m = RegExp(r' start at=127\.0\.0\.1:(\d+)').firstMatch(l);
      if (m != null) port.complete(int.parse(m[1]!));
    });
    p.stderr.transform(utf8.decoder).listen(lines.add);
    final n = await port.future.timeout(const Duration(minutes: 3));
    return _Server(p, dir, n, hexDecode(pub), lines);
  }

  final Process _p;
  final Directory _dir;
  final int port;
  final List<int> pub;
  final List<String> _lines;

  /// 没接短信，验证码打在服务端日志里。
  Future<String> code() async {
    for (var i = 0; i < 100; i++) {
      final m = RegExp(r' login\.code to=138\*\*\*\*6688 code=(\d{6})').firstMatch(_lines.join('\n'));
      if (m != null) {
        _lines.clear();
        return m[1]!;
      }
      await pass(ms * 50);
    }
    fail('日志里没有验证码');
  }

  /// 产线登记一台。
  Future<FakeClip> make(String id) async {
    final key = randomBytes(32), http = HttpClient();
    final token = File('${_dir.path}/secrets/factory.token').readAsStringSync().trim();
    final r = await http.postUrl(Uri.parse('http://127.0.0.1:$port/factory/v1/devices'));
    r.headers
      ..contentType = ContentType.json
      ..set('authorization', 'Bearer $token');
    r.write(
      jsonEncode({
        'device_id': id,
        'sn': 'SN261200001',
        'mac_c6': '10:bd:a3:01:83:01',
        'model': 'PN1',
        'hw_rev': 'V3', //
        'batch': 'T0', 'secret': hexEncode(key),
      }),
    );
    expect((await r.close()).statusCode, 200);
    http.close();
    return FakeClip(
      deviceId: id,
      deviceKey: key,
      localIssuer: false,
      kidKeys: {Kid.cloud1: hexDecode(hexEncode(pub))},
    );
  }

  Future<void> stop() async {
    _p.kill();
    await _p.exitCode;
    _dir.deleteSync(recursive: true);
  }
}

void main() {
  test(
    '真的云端：登录、添加、换令牌、换手机、解绑、申请放开、注销',
    () async {
      final server = await _Server.start();
      addTearDown(server.stop);
      final time = Stopwatch()..start();
      final w = World(
        () => time.elapsed,
        cloudUrl: 'http://127.0.0.1:${server.port}',
        devBuild: true,
        live: true,
      );

      // 登录、添加
      await w.app.boot();
      expect(w.app.view.text, '还没登录。');
      await w.app.acc.sendCode(kPhone);
      await expectLater(
        w.app.acc.sendCode(kPhone),
        brainError('rateLimit', text: matches(r'^太频繁了，\d+ 秒后再试。$')),
      );
      await expectLater(w.app.acc.signIn(kPhone, '000000'), brainError('bad_code'));
      final waited = Stopwatch()..start();
      await w.app.acc.signIn(kPhone, await server.code());
      expect((w.app.view.signedIn, w.app.view.who), (true, kMask));
      final clip = await server.make(kId);
      w.come(clip);
      await w.app.bind(clip);
      expect((clip.st, clip.acct), (EBindSt.bound, kMask));
      await w.app.until(() => w.app.view.devices.isNotEmpty, what: '名下的背夹');
      expect((w.app.view.devices.single.id, w.app.view.devices.single.here), (kId, true));

      // access 不认了：自己换一对新的，接着办
      final was = w.app.login!;
      w.app.keys['pn.account.login'] = jsonEncode({...was, 'access': 'x' * 42});
      await w.reopen().boot();
      expect((await w.app.acc.get('/v1/me/devices'))['devices'], hasLength(1));
      expect(w.app.login!['refresh'], isNot(was['refresh']));
      await w.app.phase(ClipPhase.ready);

      // 换到另一部手机
      final old = w.app..host.near = false;
      clip.cut('lost:8');
      await pass(const Duration(seconds: 61) - waited.elapsed);
      final next = w.another();
      await next.boot();
      await next.acc.sendCode(kPhone);
      await next.acc.signIn(kPhone, await server.code());
      final bid = hexEncode(clip.bindId!);
      final end = (await next.link.swapHere().toList()).last;
      expect(end.stage, BindStage.done, reason: end.text);
      await next.phase(ClipPhase.ready);
      expect(hexEncode(clip.bindId!), isNot(bid));
      await next.until(() => next.view.devices.any((d) => d.here), what: '云端知道换手机了');

      // 旧手机上点解绑：拦下
      final no = (await old.link.unbind().toList()).last;
      expect(no.text, startsWith('这台背夹已经换到「Mate 70」上用了'));
      expect(clip.st, EBindSt.bound);

      // 名下有背夹不许注销；解绑以后可以
      await expectLater(old.acc.get('/v1/none'), brainError('notFound'));
      expect((await next.link.unbind().toList()).last.stage, UnbindStage.done);
      await next.until(() => next.view.devices.isEmpty, what: '回执报上去');
      expect(clip.st, EBindSt.unbound);
      await next.acc.askRelease(kId, '二手买的，订单 1');
      expect(next.file!['tickets'], hasLength(1));
      await next.acc.deleteAccount();
      expect(next.view.text, '账号注销了，云端的数据都删了。');
      // 注销以后，另一部手机上的登录也不认了
      await expectLater(old.acc.get('/v1/me/devices'), brainError('no_login'));
      expect(old.view.signedIn, isFalse);
      w.noLeak();
      await old.acc.stop();
      await next.acc.stop();
      await old.link.stop();
      await next.link.stop();
    },
    skip: Platform.environment['PN_REAL_CLOUD'] == null ? '要真的云端：PN_REAL_CLOUD=1' : null,
    timeout: const Timeout(Duration(minutes: 8)),
  );
}

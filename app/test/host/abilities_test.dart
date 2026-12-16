import 'dart:io';
import 'dart:ui' show AppLifecycleState;

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/app/dev.dart';
import 'package:pisen_next/host/app_host.dart';
import 'package:pisen_next/host/calendar.dart';
import 'package:pisen_next/host/native.dart';
import 'package:pn_brain/pn_brain.dart' show Host, HostCloud, HostVersions, NoteKind, PhonePhase;
import 'package:pn_services/pn_services.dart' show Reply;

import '../support/fake_native.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  late FakeNative native;
  late AppHost host;

  setUp(() async {
    await setLife(AppLifecycleState.resumed);
    native = FakeNative();
    native.replies['open.url'] = (_) => true;
    host = await native.host();
  });

  test('可选的接口都在：大脑用 is 来认，漏了编译不报错，但正式版登录不了', () {
    final Host h = host;
    expect(
      h,
      isA<HostVersions>().having((v) => (v.appVersion, v.osVersion), '版本', ('0.1.0 (1)', 'iOS 26.5')),
    );
    const cloud = (String.fromEnvironment('PN_CLOUD'), kDevBuild);
    expect(h, isA<HostCloud>().having((c) => (c.cloudUrl, c.devBuild), '云端', cloud));
  });

  group('打开别的 App', () {
    final app = Uri.parse('https://page.dingtalk.com/x?a=1&b=%E4%BD%A0');
    final web = Uri.parse('https://example.com/h5?q=1 2');

    test('在前台直接打开', () async {
      expect(await host.opener.open(app), isTrue);
      expect(native.last('open.url'), {'url': '$app', 'app': false});
      expect(native.names, isNot(contains('note.show')));
    });

    test('没装对应的 App：先问 App，再落到网页', () async {
      native.replies['open.url'] = (a) => a['app'] == false;
      expect(await host.opener.open(app, fallback: web), isTrue);
      final opened = [
        for (final c in native.calls)
          if (c.$1 == 'open.url') (c.$2['url'], c.$2['app']),
      ];
      expect(opened, [('$app', true), ('$web', false)]);
    });

    test('在后台：不硬开，改成一条通知，返回 false；点了通知打开的还是同两个地址', () async {
      await setLife(AppLifecycleState.paused);
      expect(await host.opener.open(app, fallback: web), isFalse);
      expect(native.names, isNot(contains('open.url')));
      final note = native.last('note.show');
      expect(note['body'], '打开「钉钉」');

      await setLife(AppLifecycleState.resumed);
      native.replies['open.url'] = (a) => a['app'] == false;
      expect(await host.opener.openRoute(note['route']! as String), isTrue);
      final opened = [
        for (final c in native.calls)
          if (c.$1 == 'open.url') c.$2['url'],
      ];
      expect(opened, ['$app', '$web']);
    });

    test('不放行会碰到本机文件或别的 App 内部页面的协议', () async {
      for (final s in const [
        'file:///etc/passwd',
        'intent://x#Intent;end',
        'content://sms',
        'javascript:alert(1)',
        'data:text/html,x',
        'no-scheme',
      ]) {
        expect(await host.opener.open(Uri.parse(s)), isFalse, reason: s);
      }
      expect(native.names, isNot(contains('open.url')));
    });

    test('网页授权：回跳地址原样给出，用户关掉是 null', () async {
      native.replies['open.auth'] = (_) => 'pisennext://auth/dingtalk?code=abc&state=1';
      final back = await host.opener.authorize(Uri.parse('https://login.dingtalk.com/oauth2/auth'));
      expect(back!.queryParameters['code'], 'abc');
      native.replies['open.auth'] = (_) => null;
      expect(await host.opener.authorize(Uri.parse('https://login.dingtalk.com/oauth2/auth')), isNull);
    });
  });

  group('日历', () {
    Map<String, Object?> row(Map<String, Object?> more) => {
      'id': '1',
      'title': ' 周会 ',
      'start': DateTime(2026, 12, 16, 10).millisecondsSinceEpoch,
      'end': DateTime(2026, 12, 16, 11).millisecondsSinceEpoch,
      ...more,
    };

    test('没授权返回 null，也不去读', () async {
      expect(await host.calendar.list(DateTime(2026), DateTime(2027)), isNull);
      expect(native.names, isNot(contains('cal.list')));
    });

    test('按开始时间排好，字段对上', () async {
      native.perms['calendar'] = 'granted';
      native.replies['cal.list'] = (_) => [
        row({'id': 'b', 'start': DateTime(2026, 12, 16, 15).millisecondsSinceEpoch}),
        row({
          'id': 'a',
          'place': '3 楼',
          'organizer': '王工',
          'people': 5,
          'reply': 'tentative',
          'cancelled': true,
        }),
      ];
      final list = (await host.calendar.list(DateTime(2026, 12, 16), DateTime(2026, 12, 17)))!;
      expect([for (final e in list) e.id], ['a', 'b']);
      final e = list.first;
      expect(
        (e.title, e.place, e.organizer, e.people, e.myReply, e.cancelled),
        ('周会', '3 楼', '王工', 5, Reply.tentative, true),
      );
      expect(list.last.myReply, Reply.none);
    });

    test('入会链接只认会议软件的域名，中文标点不带进去', () {
      Uri? find(String s) => findJoinUrl([null, s]);
      expect(
        '${find('点击链接入会：https://meeting.tencent.com/dm/AbC123。会议号 123')}',
        'https://meeting.tencent.com/dm/AbC123',
      );
      expect('${find('入会（https://vc.feishu.cn/j/123456789）')}', 'https://vc.feishu.cn/j/123456789');
      expect('${find('https://us02web.zoom.us/j/89?pwd=x')}', 'https://us02web.zoom.us/j/89?pwd=x');
      expect(find('资料 https://docs.qq.com/doc/abc'), isNull);
      expect(find('假的 https://meeting.tencent.com.evil.cn/dm/1'), isNull);
      expect(find('假的 https://evilzoom.us/j/1'), isNull);
    });
  });

  group('定位', () {
    test('没授权、超时、系统报错：都是 null，调用方退回常用地点', () async {
      expect(await host.places.here(), isNull);
      expect(native.names, isNot(contains('loc.here')));
      native.perms['location'] = 'granted';
      native.replies['loc.here'] = (_) => null;
      expect(await host.places.here(), isNull);
      native.replies['loc.here'] = (_) => throw PlatformException(code: 'failed');
      expect(await host.places.here(), isNull);
    });

    test('拿到的是 wgs84，不冒充国内地图坐标', () async {
      native.perms['location'] = 'granted';
      native.replies['loc.here'] = (_) => {'lat': 22.54, 'lng': 114.05, 'acc': 30.0};
      final p = (await host.places.here())!;
      expect((p.lat, p.lng, p.crs, host.places.accuracy), (22.54, 114.05, 'wgs84', 30.0));
    });
  });

  group('电话', () {
    test('能力位照系统说的报，没有的就是 false', () async {
      expect(host.phone.caps.see, isFalse);
      native.replies['phone.caps'] = (_) => {
        'see': true,
        'answer': true,
        'reject': true,
        'sms': false,
        'hangup': true,
        'dial': true,
      };
      await host.phone.refresh();
      final c = host.phone.caps;
      expect((c.see, c.answer, c.reject, c.sms, c.hangup, c.dial), (true, true, true, false, true, true));
    });

    test('来电事件、拒接带短信、拨号盘', () async {
      native.replies
        ..['phone.reject'] = ((_) => true)
        ..['phone.dial'] = ((_) => true);
      final got = host.phone.events.take(2).toList();
      await pumpEventQueue();
      native
        ..emit({'t': 'phone', 'phase': 'ringing', 'number': '10086', 'name': null, 'at': 1000})
        ..emit({'t': 'phone', 'phase': 'missed', 'number': null, 'name': null, 'at': 2000});
      final [a, b] = await got;
      expect((a.phase, a.number, a.at!.millisecondsSinceEpoch), (PhonePhase.ringing, '10086', 1000));
      expect((b.phase, b.number), (PhonePhase.missed, null));
      expect(await host.phone.reject(sms: '稍后回电'), isTrue);
      expect(native.last('phone.reject'), {'sms': '稍后回电'});
      await host.phone.dialPad('+86 138-0000 0000');
      expect(native.last('phone.dial'), {'number': '+8613800000000'});
    });

    test('来电把 App 叫起来的：开始听就先补报正在响的那一通，不重复', () async {
      const ring = {'phase': 'ringing', 'number': '10086', 'name': '移动', 'at': 1000};
      native.replies['phone.now'] = (_) => [ring];
      final got = <PhonePhase>[];
      final sub = host.phone.events.listen((e) => got.add(e.phase));
      await pumpEventQueue();
      expect(got, [PhonePhase.ringing]);
      native
        ..emit({'t': 'phone', ...ring})
        ..emit({'t': 'phone', ...ring, 'phase': 'active', 'at': 3000});
      await pumpEventQueue();
      expect(got, [PhonePhase.ringing, PhonePhase.active]);
      await sub.cancel();
    });

    test('这台手机没有这种能力：返回 false，不抛异常', () async {
      native.replies['phone.answer'] = (_) => throw MissingPluginException();
      expect(await host.phone.answer(), isFalse);
    });
  });

  test('放音：苹果换成 CAF，安卓原样；放完的最后一次进度等于总长', () async {
    final ogg = File('assets/probe/chime.ogg').readAsBytesSync();
    final m4a = File('assets/probe/chime.m4a').readAsBytesSync();
    Uint8List sent() => native.last('audio.play')['data']! as Uint8List;

    await host.audio.play(ogg);
    expect(String.fromCharCodes(sent().take(4)), 'caff');
    await host.audio.play(m4a, mime: 'audio/mp4');
    expect(sent(), m4a);

    // 坏数据要从 Future 里报出来，不能在调用那一刻就抛。
    final bad = host.audio.play(Uint8List(10));
    await expectLater(bad, throwsFormatException);

    final pos = host.audio.position.take(2).toList();
    await pumpEventQueue();
    native
      ..emit({'t': 'audio', 'ms': 200})
      ..emit({'t': 'audio', 'ms': 1300});
    expect([for (final p in await pos) p.inMilliseconds], [200, 1300]);

    native = FakeNative(platform: 'android');
    host = await native.host();
    await host.audio.play(ogg);
    expect(sent(), ogg);
  });

  test('通知：种类和去哪一页都带上；点开后给出那一页', () async {
    await host.notifier.show('n1', NoteKind.result, '纪要写好了', '产品周会', route: '/records/minutes?id=7');
    expect(native.last('note.show'), {
      'id': 'n1',
      'kind': 'result',
      'title': '纪要写好了',
      'body': '产品周会',
      'route': '/records/minutes?id=7',
    });
    final tap = host.notifier.taps.first;
    await pumpEventQueue();
    native.emit({'t': 'note.tap', 'route': '/records/minutes?id=7'});
    expect(await tap, '/records/minutes?id=7');
  });

  test('常驻服务：苹果没有这回事，叫了不报错；安卓没给蓝牙权限要报出来', () async {
    native.replies['bg.start'] = (_) => throw MissingPluginException();
    await host.background.start('背夹已连接');
    native.replies['bg.start'] = (_) => throw PlatformException(code: 'denied', message: 'bluetooth');
    await expectLater(
      host.background.start('背夹已连接'),
      throwsA(isA<HostError>().having((e) => e.code, 'code', 'denied')),
    );
  });

  test('联网、Wi-Fi 名：问不到时给保守的答案', () async {
    native.replies['net.online'] = (_) => throw PlatformException(code: 'failed');
    expect(await host.net.online(), isFalse);
    native.replies['net.wifi'] = (_) => '';
    expect(await host.net.wifiName(), isNull);
  });
}

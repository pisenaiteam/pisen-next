import 'dart:convert';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/host/native.dart';
import 'package:pn_protocol/pn_protocol.dart';

import '../support/fake_native.dart';

/// 线的另一头：把背夹要发的帧按 USB 外层包好，从原生侧冒出来。
void clipSays(FakeNative n, int chan, List<int> body) =>
    n.emit({'t': 'usb', 'data': UsbCodec.encode(chan, Uint8List.fromList(body))});

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  test('打开、写、读；拔掉就是断开；再开一个会先关掉上一个', () async {
    final n = FakeNative(platform: 'macos');
    n.replies['usb.list'] = (_) => ['/dev/cu.usbmodem1101', '/dev/cu.usbmodem1103'];
    final host = await n.host();
    expect(await host.serial.ports(), ['/dev/cu.usbmodem1101', '/dev/cu.usbmodem1103']);

    final a = await host.serial.open('/dev/cu.usbmodem1101');
    expect(n.last('usb.open'), {'path': '/dev/cu.usbmodem1101'});
    expect(a.kind, LineKind.usb);
    await a.secure();
    expect(n.last('usb.write')['data'], UsbCodec.encode(Chan.link, utf8.encode('{"lc":"usb"}')));

    final info = a.read(Chan.devInfo);
    await pumpEventQueue();
    clipSays(n, Chan.devInfo, utf8.encode('{"id":"X"}'));
    expect(utf8.decode(await info), '{"id":"X"}');

    final b = await host.serial.open('/dev/cu.usbmodem1103');
    expect(a.state.phase, LinkPhase.down);
    expect(n.names.where((m) => m.startsWith('usb.')).toList().sublist(4), ['usb.close', 'usb.open']);

    n.emit({'t': 'usb'});
    await pumpEventQueue();
    expect(b.state.phase, LinkPhase.down);
    await expectLater(b.send(Chan.ctlRx, Uint8List(8)), throwsA(isA<LinkClosed>()));
  });

  test('打不开：说原因，不留下半开的监听', () async {
    final n = FakeNative(platform: 'macos');
    n.replies['usb.open'] = (_) => throw PlatformException(code: 'failed', message: 'Resource busy');
    final host = await n.host();
    await expectLater(
      host.serial.open('/dev/cu.x'),
      throwsA(isA<HostError>().having((e) => e.detail, 'detail', 'Resource busy')),
    );
    // 没有东西在听了：这一条要是被谁收到，会往已经没人要的流里加。
    clipSays(n, Chan.link, const [1]);
    await pumpEventQueue();
  });

  test('手机上没有串口：列表是空的，硬开报 unsupported', () async {
    final n = FakeNative();
    n.replies['usb.list'] = (_) => throw MissingPluginException();
    n.replies['usb.open'] = (_) => throw MissingPluginException();
    final host = await n.host();
    expect(await host.serial.ports(), isEmpty);
    await expectLater(
      host.serial.open('/dev/cu.x'),
      throwsA(isA<HostError>().having((e) => e.code, 'code', 'unsupported')),
    );
  });
}

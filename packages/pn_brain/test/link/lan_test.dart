/// 局域网直连。要真套接字，所以这个文件里走真时间，其余的都在假时钟里测。
/// 加解密是纯 Dart 算的，电脑忙的时候会慢，所以时限放宽。
@Timeout(Duration(minutes: 2))
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/link/link.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/fake_clip.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;
import 'package:test/test.dart';

Uint8List noise(int n) {
  final r = Random(5);
  return Uint8List.fromList([for (var i = 0; i < n; i++) r.nextInt(256)]);
}

void main() {
  late FakeClip clip;
  late LinkModule link;
  late FakeTrace trace;
  late MemoryLink ble;
  late FakeHost host;

  /// 走蓝牙过来的文件内容有几字节，走局域网的不算。
  var byBle = 0;

  setUp(() async {
    clip = FakeClip()..net = const WifiNet(st: EWifiSt.up, ssid: 'Home', ip: '127.0.0.1');
    host = FakeHost(DateTime.now)..platform = 'android';
    String? ltk;
    host.linkFor = (_) {
      ble = clip.connect(ltk: ltk, confirmNumber: (_) async => true);
      ble.states.listen((s) {
        if (s.encrypted) ltk = ble.ltk;
      });
      return ble;
    };
    final k = Kernel(host: host, hub: FakeHub(), store: MemStore())
      ..trace = trace = FakeTrace()
      ..cloud = FakeCloud();
    k.clip = link = LinkModule(k);
    k.modules.add(link);
    await link.start();
    final adv = ClipAdv(
      remoteId: 'R1',
      name: 'PISEN 4E1A',
      proto: 1,
      pairing: true,
      bound: false,
      hasEnded: false,
      lowBatt: false,
      tail: '4E1A',
      rssi: -50,
    );
    final end = (await link.bind(adv).toList()).last;
    expect(end.stage, BindStage.done, reason: end.text);
    // 等第一条状态：里面写着背夹连着 Wi-Fi
    while (link.state == null) {
      await Future<void>.delayed(const Duration(milliseconds: 5));
    }
    byBle = 0;
    // 内存里的「蓝牙」一眨眼就传完了。每次确认都拖一下，局域网才来得及打开
    clip.delay = const Duration(milliseconds: 20);
    clip.onTx = (c, f) {
      if (c == Chan.bulkTx) byBle += f.length;
      return [f];
    };
  });
  tearDown(() => link.stop());

  Iterable<({String step, bool ok, ELayer? layer, int? a, int? b, int? c, String? s})> traced(String s) =>
      trace.steps.where((x) => x.step == s);

  test('小的不开局域网', () async {
    final b = clip.files['rec/a/x'] = noise(50000);
    expect(await link.fetch(EXferSrc.rec, 'a', 'x'), b);
    expect(traced(TraceName.lanOpen), isEmpty);
  });

  test('大的走局域网，内容一样；后面的接着用，不重开', () async {
    final b = clip.files['rec/a/x'] = noise(600000);
    expect(await link.fetch(EXferSrc.rec, 'a', 'x'), b);
    expect(traced(TraceName.lanOpen).single.a, 600000 ~/ 1024);
    expect(traced(TraceName.lanConn).single.ok, isTrue);
    expect(traced(TraceName.lanMove), hasLength(1));
    final c = clip.files['rec/b/x'] = noise(300000);
    expect(await link.fetch(EXferSrc.rec, 'b', 'x'), c);
    expect(traced(TraceName.lanOpen), hasLength(1));
  });

  test('开不起来：照走蓝牙，一会儿之内不再试', () async {
    clip.on['lan_open'] = (_) => {'st': 'off'};
    for (final id in ['a', 'b']) {
      final b = clip.files['rec/$id/x'] = noise(300000);
      expect(await link.fetch(EXferSrc.rec, id, 'x'), b);
    }
    expect(traced(TraceName.lanConn).single.ok, isFalse);
    expect(byBle, greaterThan(600000));
  });

  test('连不上那个地址：也退回蓝牙', () async {
    clip.on['lan_open'] = (_) => {'st': 'ready', 'ip': '127.0.0.1', 'port': 1, 'sid': '0' * 32};
    final b = clip.files['rec/a/x'] = noise(300000);
    expect(await link.fetch(EXferSrc.rec, 'a', 'x'), b);
    expect(traced(TraceName.lanConn).single.ok, isFalse);
  });

  /// 先传一个把局域网打开，再传第二个，它整个在局域网上；传到一半掐断蓝牙。
  Future<Uint8List> fetchCut(void Function() onCut, {CancelToken? cancel}) async {
    clip.files['rec/a/x'] = noise(300000);
    await link.fetch(EXferSrc.rec, 'a', 'x');
    expect(traced(TraceName.lanConn).single.ok, isTrue);
    var cut = false;
    final got = await link.fetch(
      EXferSrc.rec,
      'b',
      'x',
      cancel: cancel,
      onProgress: (d, _) {
        if (cut || d < 200000) return;
        cut = true;
        onCut();
        ble.close().ignore();
      },
    );
    expect(cut, isTrue);
    return got;
  }

  test('蓝牙断了没回来：局域网上那个文件照样传完', () async {
    final b = clip.files['rec/b/x'] = noise(1200000);
    expect(await fetchCut(() => host.linkFor = (_) => throw const LinkClosed('timeout')), b);
    expect(link.ready.value, isFalse);
    expect(traced(TraceName.xferHalf), isEmpty);
  });

  test('传到一半蓝牙断了又连回来：文件从断点接着，说话声马上听得到，都不卡在旧的局域网上', () async {
    clip.files['rec/b/x'] = noise(8000000);
    final say = [for (var i = 0; i < 5; i++) FakeClip.fakeOpus(40 + i)];
    final heard = <Future<List<Uint8List>>>[];
    link.on<PushAiBegin>((p) async => heard.add(link.hear(p.stream).packets.toList()));
    final back = Completer<void>(), stop = CancelToken();
    final file = expectLater(
      fetchCut(() => link.ready.changes.firstWhere((v) => v).then((_) => back.complete()), cancel: stop),
      throwsA(isA<BrainError>().having((e) => e.code, 'code', ClipErr.cancelled)),
    );
    await back.future;
    // 背夹要过一小会儿才发现旧的局域网关了，头一句可能还往那边送。旧的要是没关，得等这个大文件传完才听得到
    var ok = false;
    for (var i = 0; i < 3 && !ok; i++) {
      await clip.speak(say);
      final got = await heard.last;
      ok = got.every((p) => p.isNotEmpty);
      if (ok) expect(got, say);
    }
    expect(ok, isTrue);
    final opens = [
      for (final c in clip.calls)
        if (c.op == 'file_open' && c.req['id'] == 'b') c.req['off'] as int? ?? 0,
    ];
    expect(opens.last, greaterThan(200000));
    stop.cancel();
    await file;
  });

  test('升级包也走局域网', () async {
    final b = noise(600000);
    final o = await link.call(
      OtaBeginReq(
        target: EOtaTarget.p4,
        ver: '0.2.0',
        size: b.length,
        sha256: hexEncode(sha256(b)),
        kid: 3,
        sig: '0' * 128,
      ),
    );
    await link.sendFile(o.xfer, o.off, b);
    await link.opDone((await link.call(const OtaEndReq(target: EOtaTarget.p4))).opId);
    expect(clip.otaReady[EOtaTarget.p4], b);
    expect(traced(TraceName.lanMove), hasLength(1));
  });
}

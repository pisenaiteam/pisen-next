import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart' show FakeHost;
import 'package:pn_brain/src/kernel.dart' show ClipBus;
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

class SimHost extends FakeHost {
  SimHost(this.http, this.ble, String root) : super(DateTime.now) {
    dataDir = root;
    platform = 'android';
    devBuild = true;
  }
  final int http, ble;
  final client = HttpClient()..findProxy = (_) => 'DIRECT';
  String? key;
  bool compared = false;
  Future<Map<String, dynamic>> request(
    String path, [
    Map<String, dynamic>? body,
  ]) async {
    final uri = Uri.parse('http://127.0.0.1:$http$path');
    final req = await client.openUrl(body == null ? 'GET' : 'POST', uri);
    if (body != null) {
      req.headers.contentType = ContentType.json;
      req.write(jsonEncode(body));
    }
    final resp = await req.close();
    final text = await utf8.decodeStream(resp);
    if (resp.statusCode != 200) throw StateError('Simulator $path: $text');
    return jsonDecode(text) as Map<String, dynamic>;
  }

  @override
  Future<ClipLink> connect(
    String remoteId, {
    Duration timeout = const Duration(seconds: 15),
  }) async {
    final link = await TcpLink.connect(
      '127.0.0.1',
      ble,
      ltk: key,
      timeout: timeout,
      confirmNumber: (code) async {
        final expected = code.toString().padLeft(6, '0');
        await request('/wait?path=model.pair.code&eq=$expected&ms=5000');
        final state = await request('/state');
        if (state['model']['pair']['code'] != expected) return false;
        compared = true;
        await request('/key', {'key': 'left', 'ms': 80});
        return true;
      },
    );
    link.states.listen((s) {
      if (s.encrypted && link.ltk != null) key = link.ltk;
    });
    return link;
  }

  @override
  Future<bool?> isBonded(String remoteId) async => key != null;
}

Future<void> until(FutureOr<bool> Function() check, String label) async {
  final timer = Stopwatch()..start();
  while (!await check()) {
    if (timer.elapsed.inSeconds > 15) fail('Timeout: $label');
    await Future<void>.delayed(const Duration(milliseconds: 250));
  }
}

void main() {
  test(
    'Dart brain ↔ C core: bind, todo, diagnostics, recording, trash, restore, call',
    () async {
      final dir = await Directory.systemTemp.createTemp('pn-integration-');
      final exe =
          Platform.environment['PN_SIM_BIN'] ??
          '${Platform.environment['HOME']}/esp/pisen-next-build/sim/asan/pn_sim';
      final proc = await Process.start(exe, [
        '--data',
        '${dir.path}/clip',
        '--die-with-parent',
      ]);
      final errors = utf8.decodeStream(proc.stderr);
      addTearDown(() async {
        proc.kill();
        final code = await proc.exitCode.timeout(
          const Duration(seconds: 10),
          onTimeout: () {
            proc.kill(ProcessSignal.sigkill);
            return -1;
          },
        );
        final err = await errors;
        await dir.delete(recursive: true);
        expect(code, 0, reason: err);
        expect(err, isNot(contains('runtime error:')));
      });
      final ready = jsonDecode(
        await proc.stdout
            .transform(utf8.decoder)
            .transform(const LineSplitter())
            .first,
      );
      final host = SimHost(ready['http'], ready['ble'], '${dir.path}/phone');
      addTearDown(() => host.client.close(force: true));
      final state = await host.request('/state');
      expect(state['sim']['stubs'], isEmpty);
      final probe = await TcpLink.connect('127.0.0.1', host.ble);
      final info = DevInfo.parse(await probe.read(Chan.devInfo))!;
      await probe.close();
      final adv = ClipAdv(
        remoteId: 'local',
        name: 'PISEN',
        proto: info.proto,
        pairing: true,
        bound: false,
        hasEnded: false,
        lowBatt: false,
        tail: info.deviceId.split('-')[1],
        rssi: -40,
      );
      host.nearby = [adv];
      final brain = await startBrain(host);
      addTearDown(brain.close);
      await for (final p in brain.clip.bind(adv)) {
        print('bind ${p.stage.name} ${p.fail ?? ''}');
        expect(p.fail, isNull, reason: p.text);
      }
      expect(host.compared, isTrue);
      await until(
        () => brain.clip.view.value.phase == ClipPhase.ready,
        'session ready',
      );
      final bus = brain.clip as ClipBus;
      final id = await brain.todos.add(const TodoDraft('V3 联调读回'));
      await until(
        () async => (await bus.call(
          const TodoPullReq(limit: 8),
        )).items.any((t) => t.id == id && t.title == 'V3 联调读回'),
        'todo pull',
      );
      print('todo id and text matched on C side');
      await brain.todos.setDone(id, true);
      await until(
        () async => (await bus.call(
          const TodoPullReq(limit: 8),
        )).items.any((t) => t.id == id && t.state == ETodoState.done),
        'todo done',
      );
      await brain.diag.startItems(['chip.rev', 'mem.size']);
      await until(
        () =>
            !brain.diag.view.value.running &&
            brain.diag.view.value.rows.length >= 2,
        'diag done',
      );
      final diag = await bus.call(const DiagLastReq(from: 0));
      expect(
        diag.items.map((d) => d.id),
        containsAll(['chip.rev', 'mem.size']),
      );
      expect(diag.items.every((d) => d.st == EDiagSt.pass), isTrue);
      final log = await bus.call(const EvtPullReq(since: 0, limit: 30));
      expect(log.items, isNotEmpty);
      print('diag ${diag.items.length}, trace ${log.items.length}');
      await until(() async {
        final page = (await host.request('/state'))['model']['page'];
        if (page == 'HOME') return true;
        print('finish device onboarding: $page');
        if (page == 'PAIR' || page == 'ONBOARD')
          await host.request('/key', {'key': 'left', 'ms': 80});
        return false;
      }, 'home');
      final records = brain.records;
      await records.start(title: '端到端听记');
      await until(() => records.live.value != null, 'recording');
      final rid = records.live.value!.id;
      await until(
        () => (records.live.value?.dur.inSeconds ?? 0) >= 4,
        "four seconds recorded",
      );
      await records.mark();
      await until(() => records.live.value!.marks.isNotEmpty, 'mark');
      await records.stop();
      await until(() => records.live.value == null, 'stopped');
      Future<bool> hasFile(EFsKind kind) async =>
          (await brain.files.list(kind)).items.any((item) => item.id == rid);
      await until(() => hasFile(EFsKind.rec), 'recording saved');
      await brain.files.refresh();
      expect(brain.files.info.value, isNotNull);
      print('recording, mark, stop, storage list matched');
      await brain.files.remove(EFsKind.rec, [rid]);
      await until(() => hasFile(EFsKind.trash), 'in trash');
      expect(await hasFile(EFsKind.rec), isFalse);
      await brain.files.restore([rid]);
      await until(() => hasFile(EFsKind.rec), 'restored');
      expect(await hasFile(EFsKind.trash), isFalse);
      print('trash and restore matched');
      await brain.calls.simulate(script: 'parcel');
      Future<bool> visible(String text) async {
        final texts = (await host.request('/texts'))['texts'] as List;
        return texts.any((t) => t['text'].toString().contains(text));
      }

      await Future<void>.delayed(const Duration(milliseconds: 950));
      await until(() => visible('挂断'), 'incoming call controls');
      await until(() => visible('快递员'), 'live caption');
      final shots = Platform.environment['PN_E2E_SHOTS'];
      Future<void> shot(String file) async {
        if (shots == null) return;
        final req = await host.client.getUrl(
          Uri.parse('http://127.0.0.1:${host.http}/screen.png'),
        );
        await (await req.close()).pipe(File('$shots/$file.png').openWrite());
      }

      await shot('call');
      expect((await host.request('/touch', {'text': '挂断'}))['felt'], isTrue);
      await until(
        () => brain.calls.live.value?.phase == ECallPhase.ended,
        'call ended on phone',
      );
      await until(() => visible('完成'), 'call summary');
      await Future<void>.delayed(const Duration(milliseconds: 450));
      await shot('ended');
      print('demo transcript and touch hangup acknowledged');

      expect((await host.request('/state'))['sim']['violations'], 0);
    },
    timeout: const Timeout(Duration(seconds: 90)),
  );
}

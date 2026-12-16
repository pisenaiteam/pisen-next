import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_brain/src/call/call.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

void main() {
  test('captions require active call, per-call permission, matching id and cloud consent', () async {
    final w = FakeWorld(real: {'calls'});
    w.hub.stt = FakeStt([])..live = ['你好', '你好。'];
    final c = CallModule(w.k);
    w.k.calls = c;
    await c.start();
    addTearDown(c.stop);
    w.bus.ready.value = true;
    w.host.phoneC.add(const PhoneEvent(PhonePhase.active, name: '测试'));
    await Future<void>.delayed(Duration.zero);
    final id = c.live.value!.id;
    Future<void> mic(int n, String callId) async {
      await w.bus.push(PushAiBegin(reqId: 'v-$n', stream: n, kind: EVoiceKind.listen, callId: callId, at: 0));
    }

    await mic(1, id);
    expect(w.bus.voices, isEmpty);
    await c.cmd(ECallCmd.listen);
    await mic(2, 'other');
    expect(w.bus.voices, isEmpty);
    await mic(3, id);
    await mic(3, id);
    await w.bus.speak(3);
    await w.bus.push(const PushAiEnd(reqId: 'v-3', ms: 1800, cancelled: false));
    await Future<void>.delayed(const Duration(milliseconds: 20));
    expect(c.live.value!.lines.single.text, '你好。');
    expect(w.bus.sent<CallLineReq>().single.callId, id);
    w.bus.settings.value = const ClipSettings(cloudOk: false);
    await Future<void>.delayed(Duration.zero);
    expect(c.live.value!.listening, isFalse);
    await expectLater(c.cmd(ECallCmd.listen), throwsA(isA<BrainError>()));
    await mic(4, id);
    expect(w.bus.voices.containsKey(4), isFalse);
    w.host.phoneC.add(const PhoneEvent(PhonePhase.ended));
    w.host.phoneC.add(const PhoneEvent(PhonePhase.active));
    await Future<void>.delayed(Duration.zero);
    expect(c.live.value!.id, isNot(id));
    expect(c.live.value!.listening, isFalse);
    expect(c.live.value!.lines, isEmpty);
  });
}

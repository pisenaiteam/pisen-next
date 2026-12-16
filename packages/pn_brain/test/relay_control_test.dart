import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_brain/src/call/call.dart';
import 'package:test/test.dart';

void main() {
  test('relay only uploads on explicit enable and checks server readback', () async {
    final world = FakeWorld(real: {'calls'});
    final c = CallModule(world.k);
    world.k.calls = c;
    await c.start();
    addTearDown(c.stop);
    final cloud = world.cloud;
    await expectLater(c.setRelay(true), throwsA(isA<BrainError>()));
    expect(cloud.log, isEmpty);
    cloud.on = true;
    const post = 'POST /v1/calls/setup', get = 'GET /v1/calls/setup';
    cloud.rsp[post] = {'on': true};
    cloud.rsp[get] = {'on': false};
    await expectLater(c.setRelay(true), throwsA(isA<BrainError>()));
    expect(c.relay.value.on, isFalse);
    cloud.rsp[get] = {'on': true, 'number': 'demo-000', 'demo': true, 'fresh': true};
    await c.setRelay(true);
    expect(cloud.log[2].$2['book'], isA<Map<String, dynamic>>());
    expect(c.relay.value.text, contains('模拟'));
    cloud.rsp['POST /v1/calls/verify'] = {'window_s': 120};
    await c.verifyRelay(start: true);
    expect(c.relay.value.text, contains('120'));
    cloud.rsp[post] = cloud.rsp[get] = {'on': false};
    await c.setRelay(false);
    expect(cloud.log[cloud.log.length - 2].$2, {'on': false});
    expect(c.relay.value.on, isFalse);
  });
}

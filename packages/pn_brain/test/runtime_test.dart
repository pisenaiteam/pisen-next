import 'dart:io';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

void main() {
  test('real modules cold start, task persistence, completion, undo, shutdown', () async {
    final home = await Directory.systemTemp.createTemp('pn-runtime-');
    addTearDown(() => home.delete(recursive: true));
    final host = FakeHost(DateTime.now)..dataDir = home.path;
    final b = await startBrain(host);
    final id = await b.todos.add(const TodoDraft('核对 V3 版本'));
    expect(b.todos.items.value.single.todo.id, id);
    await b.todos.setDone(id, true);
    expect(b.todos.items.value.single.todo.state, ETodoState.done);
    await b.close();
    final again = await startBrain(host);
    addTearDown(again.close);
    expect(again.todos.items.value.single.todo.state, ETodoState.done);
    await again.todos.remove(id);
    expect(again.todos.items.value, isEmpty);
    expect(await again.todos.undo(), isTrue);
    expect(again.todos.items.value.single.todo.id, id);
    expect(again.calls.abilities.value, isNotEmpty);
    await again.calls.simulate();
    expect(again.calls.live.value!.demo, isTrue);
    await again.calls.cmd(ECallCmd.hangup);
    await Future<void>.delayed(const Duration(milliseconds: 150));
    expect(again.calls.live.value?.phase, ECallPhase.ended);
  });
}

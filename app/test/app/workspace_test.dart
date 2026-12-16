import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/app/app.dart';
import 'package:pisen_next/app/routes.dart';
import 'package:pisen_next/pages/workspace.dart';
import 'package:pn_brain/demo.dart';
import 'package:pn_protocol/pn_protocol.dart';

import '../support/app_frame.dart';
import '../support/fake_native.dart';

void main() {
  testWidgets('create and complete through the rendered Flutter controls', (t) async {
    setScreen(t, normal);
    final host = (await t.runAsync(FakeNative().host))!;
    final brain = DemoBrain(scene: DemoScene.empty);
    await t.pumpWidget(PisenApp(host: host, brain: brain));
    await t.pumpAndSettle();
    await t.tap(find.text('待办').first);
    await t.pumpAndSettle();
    await t.tap(find.text('新建待办'));
    await t.pumpAndSettle();
    await t.enterText(find.byType(TextFormField), '装机前自检');
    await t.tap(find.text('确定'));
    await t.pumpAndSettle();
    await t.pump(const Duration(seconds: 1));
    await t.pumpAndSettle();
    expect(find.text('装机前自检'), findsOneWidget);
    await t.tap(find.text('装机前自检'));
    await t.pumpAndSettle();
    await t.pump(const Duration(seconds: 1));
    await t.pumpAndSettle();
    expect(brain.todos.items.value.single.todo.state, ETodoState.done);
    await t.pumpWidget(const SizedBox.shrink());
  });
  testWidgets('all live routes render on a narrow phone', (t) async {
    setScreen(t, narrow);
    final host = (await t.runAsync(FakeNative().host))!;
    final brain = DemoBrain();
    for (final route in WorkspacePage.paths) {
      await t.pumpWidget(
        frame(
          host,
          (_) => WorkspacePage(key: ValueKey(route), brain: brain, spec: pageOf(route)!, args: const {}),
        ),
      );
      await t.pump(const Duration(seconds: 2));
      expect(t.takeException(), isNull, reason: route);
    }
    await t.pumpWidget(const SizedBox.shrink());
    await brain.close();
  });
}

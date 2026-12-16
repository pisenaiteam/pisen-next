import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/debug/wires.dart';
import 'package:pisen_next/host/scanner.dart';

import '../support/app_frame.dart';
import '../support/fake_native.dart';

void main() {
  for (final platform in ['ios', 'android', 'macos']) {
    testWidgets('$platform：同一个码 3 秒只报一次；换一个马上报；打不开说原因；离开就不听了', (tester) async {
      final n = FakeNative(platform: platform);
      final host = await tester.runAsync(n.host);
      final got = <String>[], bad = <String>[];
      await tester.pumpWidget(
        Directionality(
          textDirection: TextDirection.ltr,
          child: Center(
            child: SizedBox.square(
              dimension: 200,
              child: CodeScanner(host: host!, onCode: got.add, onFail: bad.add),
            ),
          ),
        ),
      );
      await tester.pump();
      expect(n.views, ['pisen_next/scan']);

      for (var i = 0; i < 5; i++) {
        n.emit({'t': 'scan', 'text': 'A'});
      }
      await tester.pump();
      expect(got, ['A']);
      n.emit({'t': 'scan', 'text': 'B'});
      await tester.pump();
      expect(got, ['A', 'B']);
      await tester.pump(const Duration(seconds: 3));
      n.emit({'t': 'scan', 'text': 'B'});
      await tester.pump();
      expect(got, ['A', 'B', 'B']);

      n.emit({'t': 'scan', 'why': 'no_camera'});
      await tester.pump();
      expect(bad, ['no_camera']);

      await tester.pumpWidget(const SizedBox());
      n.emit({'t': 'scan', 'text': 'C'});
      await tester.pump();
      expect(got, hasLength(3));
    });
  }

  testWidgets('先问过相机才放取景框；关掉就从页面上拿走', (t) async {
    setScreen(t, const Size(390, 1200));
    final n = FakeNative();
    final host = await t.runAsync(n.host);
    await t.pumpWidget(frame(host, (_) => const ScanDebugPage()));
    await t.tap(find.text('打开相机'));
    await t.pumpAndSettle();
    expect(n.views, isEmpty);
    await t.tap(find.text('继续'));
    await t.pumpAndSettle();
    expect(n.views, ['pisen_next/scan']);
    n.emit({'t': 'scan', 'text': 'https://example.test/d/4E1A'});
    await t.pumpAndSettle();
    expect(find.textContaining('example.test/d/4E1A'), findsOneWidget);
    await t.tap(find.text('关掉相机'));
    await t.pumpAndSettle();
    expect(find.byType(CodeScanner), findsNothing);
  });
}

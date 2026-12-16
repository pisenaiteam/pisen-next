import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/app/entry.dart';

import '../support/app_frame.dart';

void main() {
  test('acceptance survives restart and is invalidated when text changes', () async {
    final dir = await Directory.systemTemp.createTemp('pn-agree');
    addTearDown(() => dir.delete(recursive: true));
    final file = File('${dir.path}/v1');
    final c = Consent(file, 'first');
    expect(await c.accepted(), isFalse);
    await c.accept();
    expect(await Consent(file, 'first').accepted(), isTrue);
    expect(await Consent(file, 'second').accepted(), isFalse);
  });
  testWidgets('preview and legal navigation do not start the host', (t) async {
    setScreen(t, normal);
    int starts = 0;
    await t.pumpWidget(
      Welcome(
        accept: () async {
          starts++;
        },
      ),
    );
    await t.pumpAndSettle();
    Future<void> tap(String label) async {
      final button = find.text(label);
      await t.ensureVisible(button);
      await t.pumpAndSettle();
      await t.tap(button);
      await t.pumpAndSettle();
    }

    await tap('先看看');
    await tap('隐私政策');
    await tap('返回');
    expect(starts, 0);
    await tap('同意并继续');
    expect(starts, 1);
  });
}

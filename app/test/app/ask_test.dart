import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/app/ask.dart';
import 'package:pisen_next/host/perms.dart';

import '../support/app_frame.dart';
import '../support/fake_native.dart';

void main() {
  late FakeNative native;
  bool? got;

  /// 点一下「用日历」，走到 [ensurePerm] 停下来等用户为止。
  Future<void> start(WidgetTester t, Perm p, {String? state, String answer = 'granted'}) async {
    got = null;
    native = FakeNative(platform: 'android')..answer = answer;
    if (state != null) native.perms[p.name] = state;
    final host = (await t.runAsync(native.host))!;
    await t.pumpWidget(
      frame(
        host,
        (c) => Scaffold(
          body: TextButton(onPressed: () async => got = await ensurePerm(c, p), child: const Text('用一下')),
        ),
      ),
    );
    await t.tap(find.text('用一下'));
    await t.pumpAndSettle();
  }

  bool asked() => native.names.contains('perm.request');

  testWidgets('已经给过：什么都不弹', (t) async {
    await start(t, Perm.calendar, state: 'granted');
    expect(got, isTrue);
    expect(asked(), isFalse);
  });

  testWidgets('没问过：先说为什么，点了「继续」才弹系统的框', (t) async {
    await start(t, Perm.calendar);
    expect(find.textContaining('用来做会前提醒'), findsOneWidget);
    expect(find.textContaining('只用钉钉里的日程'), findsOneWidget);
    expect(asked(), isFalse);
    expect(got, isNull);
    await t.tap(find.text('继续'));
    await t.pumpAndSettle();
    expect(asked(), isTrue);
    expect(got, isTrue);
  });

  testWidgets('说明页里点空白：当作没同意，系统的框留着下次再弹', (t) async {
    await start(t, Perm.calendar);
    await t.tapAt(const Offset(10, 10));
    await t.pumpAndSettle();
    expect(got, isFalse);
    expect(asked(), isFalse);
  });

  testWidgets('在系统框里拒绝了：说明后果，给去设置的路', (t) async {
    await start(t, Perm.location, answer: 'blocked');
    await t.tap(find.text('继续'));
    await t.pumpAndSettle();
    expect(find.text('「位置」没有打开'), findsOneWidget);
    expect(find.textContaining('常用地点'), findsOneWidget);
    await t.tap(find.text('去设置'));
    await t.pumpAndSettle();
    expect(native.last('perm.settings'), {'p': 'location'});
    expect(got, isFalse);
  });

  testWidgets('以前拒绝过：不再解释一遍，直接给去设置的路', (t) async {
    await start(t, Perm.camera, state: 'blocked');
    expect(find.text('继续'), findsNothing);
    expect(find.text('去设置'), findsOneWidget);
    expect(asked(), isFalse);
  });

  testWidgets('这台设备没有这种能力：说清楚，不给没用的按钮', (t) async {
    await start(t, Perm.phone, state: 'none');
    expect(find.textContaining('用不了「来电」'), findsOneWidget);
    expect(find.text('去设置'), findsNothing);
    await t.tapAt(const Offset(10, 10));
    await t.pumpAndSettle();
    expect(got, isFalse);
  });

  testWidgets('来电关联没做完：系统设置里没有开关，不叫用户去找', (t) async {
    await start(t, Perm.phone, answer: 'ask');
    await t.tap(find.text('继续'));
    await t.pumpAndSettle();
    expect(find.text('没有完成关联'), findsOneWidget);
    expect(find.text('去设置'), findsNothing);
    await t.tapAt(const Offset(10, 10));
    await t.pumpAndSettle();
    expect(got, isFalse);
  });

  test('每种权限都有解释和「不给会怎样」', () {
    for (final p in Perm.values) {
      expect(kPermTexts[p]!.why, isNotEmpty);
      expect(kPermTexts[p]!.without, isNotEmpty);
    }
  });
}

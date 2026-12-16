import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/app/dev.dart';
import 'package:pisen_next/design/design.dart';
import 'package:pisen_next/pages/settings/about.dart';

import '../support/app_frame.dart';
import '../support/fake_native.dart';

void main() {
  testWidgets('三个页签来回切；再点回来滚动位置还在', (t) async {
    await startApp(t);
    expect(find.text('还没有背夹'), findsOneWidget);
    await t.tap(find.text('设备'));
    await t.pumpAndSettle();
    final before = t.getTopLeft(find.text('能力')).dy;
    await t.drag(find.text('能力'), const Offset(0, -150));
    await t.pumpAndSettle();
    final y = t.getTopLeft(find.text('能力')).dy;
    expect(y, lessThan(before));
    await t.tap(find.text('记录'));
    await t.pumpAndSettle();
    expect(find.text('还没有记录'), findsOneWidget);
    await t.tap(find.text('设备').last);
    await t.pumpAndSettle();
    expect(t.getTopLeft(find.text('能力')).dy, y);
  });

  testWidgets('读屏：页签说得清第几个、选没选中', (t) async {
    await startApp(t);
    final tab = find.bySemanticsLabel('记录，第 2 个，共 3 个');
    expect(t.getSemantics(tab), isSemantics(isButton: true, isSelected: false, hasTapAction: true));
    await t.tap(tab);
    await t.pumpAndSettle();
    expect(t.getSemantics(tab), isSemantics(isSelected: true));
  });

  testWidgets('进二级页再返回', (t) async {
    await startApp(t);
    await t.tap(find.text('添加设备'));
    await t.pumpAndSettle();
    expect(topTitle(t), '添加设备');
    await t.tap(find.bySemanticsLabel('返回设备'));
    await t.pumpAndSettle();
    expect(topTitle(t), isNot('添加设备'));
    expect(find.text('还没有背夹'), findsOneWidget);
  });

  testWidgets('安卓返回键：先回「今天」，不是直接退出', (t) async {
    await startApp(t, platform: 'android');
    await t.tap(find.text('设备'));
    await t.pumpAndSettle();
    expect(find.text('添加设备').hitTestable(), findsOneWidget);
    await t.binding.handlePopRoute();
    await t.pumpAndSettle();
    expect(find.text('绑好以后，背夹上推过、办过的事，会在这里留一份。').hitTestable(), findsOneWidget);
  });

  group('通知', () {
    testWidgets('App 开着时点通知：去那一页', (t) async {
      final native = await startApp(t);
      native.emit({'t': 'note.tap', 'route': '/records/minutes?id=7'});
      await t.pumpAndSettle();
      expect(topTitle(t), '会议纪要');
    });

    testWidgets('通知把 App 打开：启动后直接到那一页，只去一次', (t) async {
      final native = await startApp(t, setUp: (n) => n.replies['note.launch'] = (_) => '/diagnose');
      expect(topTitle(t), '诊断');
      expect(native.names.where((m) => m == 'note.launch'), hasLength(1));
    });

    testWidgets('指向页签的通知：收起上面的页再切过去', (t) async {
      final native = await startApp(t);
      await t.tap(find.text('添加设备'));
      await t.pumpAndSettle();
      native.emit({'t': 'note.tap', 'route': '/records'});
      await t.pumpAndSettle();
      expect(find.text('还没有记录').hitTestable(), findsOneWidget);
      expect(t.state<NavigatorState>(find.byType(Navigator)).canPop(), isFalse);
    });

    testWidgets('「点一下继续」的通知：打开的是别的 App，不跳页', (t) async {
      final native = await startApp(t, setUp: (n) => n.replies['open.url'] = (_) => true);
      native.emit({'t': 'note.tap', 'route': 'open:https://meeting.tencent.com/dm/1'});
      await t.pumpAndSettle();
      expect(native.last('open.url')['url'], 'https://meeting.tencent.com/dm/1');
      expect(find.text('还没有背夹').hitTestable(), findsOneWidget);
    });

    testWidgets('旧版本留下的、现在没有的页：不动，不崩', (t) async {
      final native = await startApp(t);
      native.emit({'t': 'note.tap', 'route': '/gone'});
      await t.pumpAndSettle();
      expect(t.takeException(), isNull);
      expect(find.text('还没有背夹').hitTestable(), findsOneWidget);
    });
  });

  testWidgets('调试入口只在开发版出现；点得进每一种能力', (t) async {
    await startApp(t, size: const Size(390, 2400));
    await t.tap(find.text('设备'));
    await t.pumpAndSettle();
    final entry = find.text('能力调试（开发版）');
    if (!kDevBuild) return expect(entry, findsNothing);
    await t.tap(entry);
    await t.pumpAndSettle();
    final names = [for (final r in t.widgetList<PnRow>(find.byType(PnRow).hitTestable())) r.title];
    expect(names, [
      ...['蓝牙', '权限', '钥匙串', '日历', '定位和联网', '通知', '打开别的 App', '电话', '放音', '扫码', 'USB 串口', '后台'],
      '设计系统',
    ]);
    for (final n in names.take(12)) {
      await t.tap(find.text(n).hitTestable());
      await t.pumpAndSettle();
      expect(topTitle(t), n);
      await t.tap(find.bySemanticsLabel('返回能力调试').hitTestable());
      await t.pumpAndSettle();
    }
  });

  testWidgets('权限页：回到前台会重新看一遍授权', (t) async {
    final native = await startApp(t, size: const Size(390, 2400));
    await t.tap(find.text('设备'));
    await t.pumpAndSettle();
    await t.tap(find.text('手机权限'));
    await t.pumpAndSettle();
    expect(find.text('已允许'), findsNothing);
    native.perms['calendar'] = 'granted';
    await setLife(AppLifecycleState.paused);
    await setLife(AppLifecycleState.resumed);
    await t.pumpAndSettle();
    expect(find.text('已允许'), findsOneWidget);
  });

  testWidgets('开源许可：C 和安卓原生的库也列出来，原文是全的', (t) async {
    final host = await t.runAsync(FakeNative(platform: 'android').host);
    await t.pumpWidget(frame(host, (_) => const LicensesPage()));
    for (var i = 0; i < 50 && find.text('ZXing').evaluate().isEmpty; i++) {
      await t.runAsync(() => Future<void>.delayed(const Duration(milliseconds: 10)));
      await t.pump();
    }
    expect(find.text('cJSON'), findsOneWidget);
    await t.tap(find.text('ZXing'));
    await t.pumpAndSettle();
    final text = t.widget<SelectableText>(find.byType(SelectableText)).data!;
    expect(text, contains('Copyright 2007 ZXing authors'));
    expect(text, contains('END OF TERMS AND CONDITIONS'));
  });
}

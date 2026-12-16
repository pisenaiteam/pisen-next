import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/app/app.dart';
import 'package:pisen_next/app/nav.dart';
import 'package:pisen_next/design/design.dart';
import 'package:pisen_next/host/app_host.dart';

import 'fake_native.dart';

/// 现在还能买到的最窄的手机：375 宽。开了「放大显示」后是 320。
const narrow = Size(320, 640);
const normal = Size(390, 844);

void setScreen(WidgetTester t, Size size) {
  t.view
    ..physicalSize = size * 2
    ..devicePixelRatio = 2;
  addTearDown(t.view.reset);
}

/// 单独看一页或一个组件。
Widget frame(
  AppHost? host,
  WidgetBuilder home, {
  Brightness brightness = Brightness.light,
  double scale = 1,
  AppNav? nav,
}) {
  final app = MaterialApp(
    theme: pnTheme(brightness),
    builder: (c, w) => MediaQuery(
      data: MediaQuery.of(c).copyWith(textScaler: TextScaler.linear(scale)),
      child: w!,
    ),
    home: Builder(builder: home),
  );
  return host == null ? app : AppScope(host: host, nav: nav ?? AppNav(), child: app);
}

/// 跑真正的 App，从启动开始。
Future<FakeNative> startApp(
  WidgetTester t, {
  String platform = 'ios',
  Size size = normal,
  void Function(FakeNative n)? setUp,
}) async {
  setScreen(t, size);
  final native = FakeNative(platform: platform);
  setUp?.call(native);
  final host = (await t.runAsync(native.host))!;
  await t.pumpWidget(PisenApp(host: host));
  await t.pumpAndSettle();
  return native;
}

/// 现在最上面一页的大标题。
String topTitle(WidgetTester t) => t.widgetList<PnPage>(find.byType(PnPage)).last.title;

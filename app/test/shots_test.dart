/// 把每一页画成图片，人眼看排版用。平时跳过，要看时：
///   PN_SHOTS=~/esp/pisen-next-build/app-shots flutter test test/shots_test.dart
library;

import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/app/nav.dart';
import 'package:pisen_next/app/routes.dart';
import 'package:pisen_next/app/shell.dart';
import 'package:pisen_next/design/design.dart';

import 'support/fake_native.dart';

void main() {
  final dir = Platform.environment['PN_SHOTS'];
  testWidgets('每页一张图', skip: dir == null, (t) async {
    // 测试环境没有中文字体，借系统里的一份；只影响这里的图。
    await t.runAsync(() {
      final f = File('/System/Library/Fonts/Supplemental/Arial Unicode.ttf').readAsBytesSync();
      return (FontLoader('shots')..addFont(Future.value(ByteData.sublistView(f)))).load();
    });
    t.view
      ..physicalSize = const Size(780, 1688)
      ..devicePixelRatio = 2;
    addTearDown(t.view.reset);
    final host = (await t.runAsync(FakeNative().host))!;
    for (final (tag, b, scale) in [
      ('light', Brightness.light, 1.0),
      ('dark', Brightness.dark, 1.0),
      ('big', Brightness.light, 2.0),
    ]) {
      for (final p in [...kPages.map((p) => p.path), 'shell']) {
        final theme = pnTheme(b);
        final key = GlobalKey();
        await t.pumpWidget(
          RepaintBoundary(
            key: key,
            child: AppScope(
              host: host,
              nav: AppNav(),
              child: MaterialApp(
                key: ValueKey('$tag$p'),
                debugShowCheckedModeBanner: false,
                theme: theme.copyWith(textTheme: theme.textTheme.apply(fontFamily: 'shots')),
                builder: (c, w) => MediaQuery(
                  data: MediaQuery.of(c).copyWith(textScaler: TextScaler.linear(scale)),
                  child: DefaultTextStyle.merge(
                    style: const TextStyle(fontFamily: 'shots'),
                    child: w!,
                  ),
                ),
                home: Builder(builder: (c) => p == 'shell' ? const Shell() : buildPage(c, p)),
              ),
            ),
          ),
        );
        await t.pump(const Duration(milliseconds: 300));
        await t.runAsync(() async {
          final img = await (key.currentContext!.findRenderObject()! as RenderRepaintBoundary).toImage(
            pixelRatio: 2,
          );
          final png = await img.toByteData(format: ui.ImageByteFormat.png);
          final name = p == 'shell' ? 'shell' : p.substring(1).replaceAll('/', '_');
          File('$dir/$tag/$name.png')
            ..createSync(recursive: true)
            ..writeAsBytesSync(png!.buffer.asUint8List());
        });
      }
    }
  });
}

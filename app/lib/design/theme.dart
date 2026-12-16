import 'package:flutter/cupertino.dart' show CupertinoPageTransitionsBuilder;
import 'package:flutter/material.dart';

import 'tokens.dart';

/// 两套主题。页面用的是本设计系统的组件，这里只把系统自带的控件（日期选择、选中文字菜单）调到同一套颜色。
/// 不指定字体：中文跟系统走（苹果是苹方，安卓是厂商自带），读屏和大字号也由系统接管。
ThemeData pnTheme(Brightness brightness) {
  final c = brightness == Brightness.dark ? PnColors.dark : PnColors.light;
  final scheme = ColorScheme.fromSeed(seedColor: c.green, brightness: brightness).copyWith(
    primary: c.ink,
    onPrimary: c.onInk,
    surface: c.card,
    onSurface: c.ink,
    error: c.red,
    outline: c.line,
  );
  return ThemeData(
    brightness: brightness,
    colorScheme: scheme,
    scaffoldBackgroundColor: c.bg,
    splashFactory: NoSplash.splashFactory,
    highlightColor: Colors.transparent,
    textSelectionTheme: TextSelectionThemeData(
      cursorColor: c.ink,
      selectionColor: c.green.withValues(alpha: .28),
      selectionHandleColor: c.green,
    ),
    pageTransitionsTheme: const PageTransitionsTheme(
      builders: {
        TargetPlatform.iOS: CupertinoPageTransitionsBuilder(),
        TargetPlatform.macOS: CupertinoPageTransitionsBuilder(),
        TargetPlatform.android: PredictiveBackPageTransitionsBuilder(),
      },
    ),
    extensions: [c],
  );
}

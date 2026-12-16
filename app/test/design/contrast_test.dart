import 'dart:math' as math;

import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/design/design.dart';

/// WCAG 2.2 的对比度算法。
double contrast(Color a, Color b) {
  double lum(Color c) {
    double f(double v) => v <= .04045 ? v / 12.92 : math.pow((v + .055) / 1.055, 2.4).toDouble();
    return .2126 * f(c.r) + .7152 * f(c.g) + .0722 * f(c.b);
  }

  final x = lum(a), y = lum(b);
  return (math.max(x, y) + .05) / (math.min(x, y) + .05);
}

void main() {
  for (final (name, c) in [('浅色', PnColors.light), ('深色', PnColors.dark)]) {
    test('$name：会用来写字的配色都不低于 4.5', () {
      final pairs = <(String, Color, Color)>[
        for (final (bn, b) in [('页面', c.bg), ('卡片', c.card)]) ...[
          ('主字/$bn', c.ink, b),
          ('次要字/$bn', c.sub, b),
          ('链接/$bn', c.blue, b),
          ('绿字/$bn', c.greenInk, b),
          ('黄字/$bn', c.amberInk, b),
          ('红字/$bn', c.redInk, b),
          ('危险操作/$bn', c.red, b),
        ],
        ('次按钮', c.ink, c.chip),
        ('次按钮/危险', c.red, c.chip),
        ('主按钮', c.onInk, c.ink),
        for (final t in Tone.values) ('标签和提示条/${t.name}', c.toneInk(t), c.toneBg(t)),
      ];
      for (final (what, fg, bg) in pairs) {
        expect(contrast(fg, bg), greaterThanOrEqualTo(4.5), reason: what);
      }
    });

    test('$name：有含义的图标和圆点不低于 3', () {
      for (final t in Tone.values) {
        expect(contrast(c.toneIcon(t), c.card), greaterThanOrEqualTo(3), reason: '${t.name}/卡片');
        expect(contrast(c.toneIcon(t), c.toneBg(t)), greaterThanOrEqualTo(3), reason: '${t.name}/圆底');
      }
      expect(contrast(c.card, c.green), greaterThanOrEqualTo(3), reason: '完成的勾');
    });
  }
}

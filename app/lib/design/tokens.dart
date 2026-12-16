/// 设计取值。来自原型手机端（mvp30/next.css，手机框 390×844，数值直接可用）。
/// 原型只有浅色；深色是照同一套层级配的。对比度由 test/design/contrast_test.dart 把关。
library;

import 'package:flutter/widgets.dart';
import 'package:flutter/material.dart' show Theme, ThemeExtension;

/// 颜色。页面里用 `context.pn.ink` 取，不要写死色值。
class PnColors extends ThemeExtension<PnColors> {
  const PnColors({
    required this.ink,
    required this.sub,
    required this.weak,
    required this.bg,
    required this.card,
    required this.line,
    required this.chip,
    required this.bar,
    required this.green,
    required this.greenInk,
    required this.greenBg,
    required this.amber,
    required this.amberInk,
    required this.amberBg,
    required this.red,
    required this.redInk,
    required this.redBg,
    required this.blue,
    required this.switchOn,
    required this.scrim,
  });

  /// 主字，也是主按钮的底色。
  final Color ink;

  /// 次要文字。
  final Color sub;

  /// 只给图标、分隔点、没激活的元素用，对比度不够当正文。
  final Color weak;
  final Color bg;
  final Color card;
  final Color line;

  /// 次按钮、标签、滑条轨道的底色。
  final Color chip;

  /// 页签栏（略透明）。
  final Color bar;

  /// 绿 = 正常；amber = 要注意；red = 出错或危险操作。
  /// 图标和圆点用本色，写在浅底上的字用 …Ink。
  final Color green, greenInk, greenBg;
  final Color amber, amberInk, amberBg;
  final Color red, redInk, redBg;

  /// 系统操作表里的取消、链接。
  final Color blue;
  final Color switchOn;
  final Color scrim;

  static const light = PnColors(
    ink: Color(0xFF111113),
    sub: Color(0xFF6C6C72),
    weak: Color(0xFFA2A2A8),
    bg: Color(0xFFF2F2F7),
    card: Color(0xFFFFFFFF),
    line: Color(0xFFE3E3E8),
    chip: Color(0xFFEFEFF3),
    bar: Color(0xF0F9F9FB),
    green: Color(0xFF1C8B57),
    greenInk: Color(0xFF13683F),
    greenBg: Color(0xFFE3F3EA),
    amber: Color(0xFFA86A0C),
    amberInk: Color(0xFF6E4A0A),
    amberBg: Color(0xFFFBF0DC),
    red: Color(0xFFC2381E),
    redInk: Color(0xFFA52C15),
    redBg: Color(0xFFFDECE8),
    blue: Color(0xFF0A64D8),
    switchOn: Color(0xFF34C759),
    scrim: Color(0x59000000),
  );

  static const dark = PnColors(
    ink: Color(0xFFF4F4F6),
    sub: Color(0xFFA6A6AE),
    weak: Color(0xFF6E6E76),
    bg: Color(0xFF0C0C0E),
    card: Color(0xFF1B1B1F),
    line: Color(0xFF2E2E34),
    chip: Color(0xFF2A2A2F),
    bar: Color(0xF0151518),
    green: Color(0xFF45BD83),
    greenInk: Color(0xFF7EDCAC),
    greenBg: Color(0xFF14301F),
    amber: Color(0xFFE0A23E),
    amberInk: Color(0xFFF2CF93),
    amberBg: Color(0xFF33260E),
    red: Color(0xFFFF7A62),
    redInk: Color(0xFFFFA694),
    redBg: Color(0xFF3B1810),
    blue: Color(0xFF64A8FF),
    switchOn: Color(0xFF30D158),
    scrim: Color(0x8C000000),
  );

  /// 主按钮上的字：和 [ink] 反过来。
  Color get onInk => card;

  @override
  PnColors copyWith() => this;

  @override
  PnColors lerp(PnColors? other, double t) {
    if (other == null) return this;
    Color f(Color a, Color b) => Color.lerp(a, b, t)!;
    return PnColors(
      ink: f(ink, other.ink),
      sub: f(sub, other.sub),
      weak: f(weak, other.weak),
      bg: f(bg, other.bg),
      card: f(card, other.card),
      line: f(line, other.line),
      chip: f(chip, other.chip),
      bar: f(bar, other.bar),
      green: f(green, other.green),
      greenInk: f(greenInk, other.greenInk),
      greenBg: f(greenBg, other.greenBg),
      amber: f(amber, other.amber),
      amberInk: f(amberInk, other.amberInk),
      amberBg: f(amberBg, other.amberBg),
      red: f(red, other.red),
      redInk: f(redInk, other.redInk),
      redBg: f(redBg, other.redBg),
      blue: f(blue, other.blue),
      switchOn: f(switchOn, other.switchOn),
      scrim: f(scrim, other.scrim),
    );
  }
}

extension PnContext on BuildContext {
  PnColors get pn => Theme.of(this).extension<PnColors>()!;

  /// 用户在系统里开了「减弱动态效果」。
  bool get still => MediaQuery.disableAnimationsOf(this);
}

/// 语气：决定标签、提示条、图标的颜色。
enum Tone { plain, ok, warn, bad }

extension ToneColors on PnColors {
  Color toneIcon(Tone t) => switch (t) {
    Tone.plain => sub,
    Tone.ok => green,
    Tone.warn => amber,
    Tone.bad => red,
  };
  Color toneInk(Tone t) => switch (t) {
    Tone.plain => sub,
    Tone.ok => greenInk,
    Tone.warn => amberInk,
    Tone.bad => redInk,
  };
  Color toneBg(Tone t) => switch (t) {
    Tone.plain => chip,
    Tone.ok => greenBg,
    Tone.warn => amberBg,
    Tone.bad => redBg,
  };
}

/// 间距。
abstract final class PnSpace {
  /// 页面左右边距。
  static const double page = 16;

  /// 卡片之间。
  static const double gap = 10;

  /// 分组之间。
  static const double section = 22;

  /// 卡片内边距。
  static const card = EdgeInsets.symmetric(horizontal: 16, vertical: 14);

  /// 列表行内边距。
  static const row = EdgeInsets.symmetric(horizontal: 16, vertical: 12);
}

/// 圆角。
abstract final class PnRadius {
  static const double button = 12;
  static const double notice = 14;
  static const double card = 16;
  static const double pill = 999;
}

/// 动效。
abstract final class PnMotion {
  static const Duration toggle = Duration(milliseconds: 200);
  static const Duration dialog = Duration(milliseconds: 220);
  static const Duration sheet = Duration(milliseconds: 250);
  static const Duration spin = Duration(seconds: 1);
  static const Curve out = Cubic(.2, .8, .2, 1);
}

/// 字号。颜色由组件按场合配，这里不带。
abstract final class PnText {
  static const large = TextStyle(fontSize: 32, fontWeight: FontWeight.w700, height: 1.2);
  static const title = TextStyle(fontSize: 18, fontWeight: FontWeight.w600, height: 1.35);
  static const button = TextStyle(fontSize: 15, fontWeight: FontWeight.w600, height: 1.3);
  static const nav = TextStyle(fontSize: 16, fontWeight: FontWeight.w500, height: 1.3);
  static const row = TextStyle(fontSize: 14.5, height: 1.4);
  static const body = TextStyle(fontSize: 14, height: 1.5);
  static const section = TextStyle(fontSize: 13, fontWeight: FontWeight.w600, height: 1.4);
  static const status = TextStyle(fontSize: 13, height: 1.4);
  static const note = TextStyle(fontSize: 12.5, height: 1.5);
  static const small = TextStyle(fontSize: 12, height: 1.4);
  static const tag = TextStyle(fontSize: 11.5, fontWeight: FontWeight.w600, height: 1.3);
  static const tab = TextStyle(fontSize: 11, height: 1.2);

  /// 编号、日志、原始数据。
  static const mono = TextStyle(
    fontSize: 12,
    height: 1.5,
    fontFamily: 'Menlo',
    fontFamilyFallback: ['monospace'],
  );
}

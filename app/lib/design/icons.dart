/// 线条图标：24 格、线宽 1.7、圆头，画法和原型 phone.js 的 P_IC 一致。
/// 用路径字符串存，不引 svg 库；只认这里用到的几个命令（M m L l H h V v C c Z z）和圆、圆角矩形。
library;

import 'dart:ui' show PathMetric;

import 'package:flutter/widgets.dart';

import 'tokens.dart';

/// 一个图标：若干条路径，外加圆 (cx, cy, r) 和圆角矩形 (x, y, w, h, r)。
enum PnIcons {
  today(['M4 6h16M4 12h16M4 18h10']),
  records(
    ['M9 17v2M15 17v2M12 14v7M8 21h8'],
    rects: [(9, 3, 6, 11, 3)],
    extra: ['M6 10v1c0 3.3 2.7 6 6 6c3.3 0 6-2.7 6-6v-1'],
  ),
  device(['M10.5 17.5h3'], rects: [(7, 3, 10, 18, 3)]),
  back(['M15 5l-7 7 7 7']),
  chevron(['M9 6l6 6-6 6']),
  check(['M5 12.5l4.5 4.5L19 7.5']),
  close(['M6 6l12 12M18 6L6 18']),
  plus(['M12 5v14M5 12h14']),
  more(['M5 12h.01M12 12h.01M19 12h.01']),
  info(['M12 11v6M12 7.5v.5'], circles: [(12, 12, 9)]),
  help(
    ['M9.5 9.7c0-1.5 1.1-2.6 2.5-2.6c1.4 0 2.5 1 2.5 2.4c0 1.8-2.5 2-2.5 3.9M12 16.4v.4'],
    circles: [(12, 12, 9)],
  ),
  warn(['M12 4L2.8 20h18.4ZM12 10v4.5M12 17.2v.3']),
  bluetooth(['M7 7l10 10-5 4V3l5 4L7 17']),
  wifi(['M3 9.5c5-4.7 13-4.7 18 0M6 13c3.4-3 8.6-3 12 0M9 16.4c1.7-1.5 4.3-1.5 6 0M12 19.6v.1']),
  battery(['M21 10.5v3M6 10v4M9.5 10v4'], rects: [(3, 7, 15.5, 10, 2.5)]),
  mic(['M5.5 11v.5c0 3.6 2.9 6.5 6.5 6.5c3.6 0 6.5-2.9 6.5-6.5V11M12 18v3'], rects: [(9, 3, 6, 11.5, 3)]),
  phone([
    'M6.5 4h3l1.5 4.5-2 1.5c1 2.2 2.8 4 5 5l1.5-2L20 14.5v3c0 1.4-1.1 2.5-2.5 2.5C10.6 20 4 13.4 4 6.5C4 5.1 5.1 4 6.5 4Z',
  ]),
  calendar(['M4 10h16M8.5 3.5v3M15.5 3.5v3'], rects: [(4, 5, 16, 15.5, 3)]),
  car(['M4 16v-3.5l2-5.5h12l2 5.5V16M4 16h16M4 12.5h16M6.5 16v2.5M17.5 16v2.5']),
  ticket(['M4 7h16v3.5c-1.6 0-1.6 3 0 3V17H4v-3.500c1.6 0 1.6-3 0-3ZM14 7v10']),
  card(
    ['M13.5 10h4M13.5 14h4M6.500 15.500c.4-1.600 3.600-1.600 4 0'],
    rects: [(3, 5, 18, 14, 3)],
    circles: [(8.5, 10.5, 1.7)],
  ),
  todo(['M8 12l2.800 2.800L16.500 9'], rects: [(4, 4, 16, 16, 4)]),
  note(['M8 8.500h8M8 12h8M8 15.500h5'], rects: [(5, 3, 14, 18, 3)]),
  link([
    'M10 14c1.700 1.700 4.200 1.700 5.800 0l3-3c1.600-1.600 1.600-4.100 0-5.700c-1.600-1.600-4.100-1.600-5.700 0l-1.300 1.300',
    'M14 10c-1.700-1.700-4.200-1.700-5.800 0l-3 3c-1.600 1.600-1.600 4.100 0 5.700c1.600 1.600 4.100 1.600 5.700 0l1.300-1.300',
  ]),
  key(['M11 12h10M18 12v3.500M15 12v2.500'], circles: [(7.5, 12, 3.5)]),
  lock(['M8 10.500V8c0-2.200 1.800-4 4-4c2.200 0 4 1.800 4 4v2.500'], rects: [(5, 10.5, 14, 9.5, 2.5)]),
  shield([
    'M12 3l7.500 3v5.500c0 4.500-3 7.800-7.500 9.500c-4.500-1.700-7.500-5-7.500-9.500V6ZM8.700 12l2.300 2.300 4.300-4.600',
  ]),
  bell([
    'M6 16.500V11c0-3.300 2.700-6 6-6c3.300 0 6 2.700 6 6v5.500l1.500 1.500h-15ZM10 20.500c1 .9 3 .9 4 0M12 5V3.500',
  ]),
  pin(
    [
      'M12 21c4.300-4.300 6.500-7.800 6.500-11c0-3.600-2.900-6.500-6.500-6.500c-3.600 0-6.500 2.900-6.500 6.500c0 3.200 2.200 6.700 6.500 11Z',
    ],
    circles: [(12, 10, 2.3)],
  ),
  scan([
    'M4 8V6c0-1.100.9-2 2-2h2M16 4h2c1.100 0 2 .9 2 2v2M20 16v2c0 1.100-.9 2-2 2h-2M8 20H6c-1.100 0-2-.9-2-2v-2M4 12h16',
  ]),
  sun(
    [
      'M12 3v1.800M12 19.200V21M3 12h1.800M19.200 12H21M5.600 5.600l1.300 1.300M17.100 17.100l1.300 1.300M5.600 18.400l1.300-1.300M17.100 6.900l1.300-1.300',
    ],
    circles: [(12, 12, 3.8)],
  ),
  moon([
    'M19.500 14.200C18.500 14.700 17.400 15 16.200 15C12.200 15 9 11.800 9 7.800C9 6.600 9.300 5.500 9.800 4.500C6.400 5.500 4 8.500 4 12.200C4 16.500 7.500 20 11.800 20C15.500 20 18.500 17.600 19.500 14.200Z',
  ]),
  volume([
    'M4 10v4h3.500l4.500 3.500v-11L7.500 10ZM15.500 9.200c1.500 1.600 1.500 4 0 5.600M18 6.800c2.800 2.900 2.800 7.500 0 10.400',
  ]),
  gear(['M4 7h9M17 7h3M4 17h3M11 17h9'], circles: [(15, 7, 2), (9, 17, 2)]),
  trash(['M4.500 7h15M9 7V4.500h6V7M6.500 7l.8 13h9.400l.8-13M10 10.500v6M14 10.500v6']),
  download(['M12 4v11M7.500 11l4.500 4.500L16.500 11M5 19.500h14']),
  upload(['M12 16V5M7.500 9L12 4.500L16.500 9M5 19.500h14']),
  refresh([
    'M19.500 5v4.500H15M19 9.500C17.900 6.700 15.200 4.800 12 4.800C8 4.800 4.800 8 4.800 12C4.800 16 8 19.200 12 19.200C14.900 19.200 17.400 17.500 18.500 15',
  ]),
  search(['M15.800 15.800L20 20'], circles: [(11, 11, 6.5)]),
  play(['M8 5l11 7-11 7Z']),
  stop([], rects: [(6, 6, 12, 12, 2.5)]),
  user(['M5 20c.8-3.700 3.500-5.500 7-5.500c3.500 0 6.200 1.800 7 5.500'], circles: [(12, 8, 4)]),
  folder([
    'M4 18V6.500C4 5.700 4.700 5 5.500 5H10l2 2.500h6.500c.8 0 1.500.7 1.500 1.500v9c0 .8-.7 1.500-1.500 1.500h-13C4.700 19.500 4 18.800 4 18Z',
  ]),
  chip(
    ['M9.500 3v3M14.500 3v3M9.500 18v3M14.500 18v3M3 9.500h3M3 14.500h3M18 9.500h3M18 14.500h3'],
    rects: [(6, 6, 12, 12, 2.5)],
  ),
  bug(
    [
      'M12 8v12M4 13h4M16 13h4M5.500 7.500L8.300 10M18.500 7.500L15.700 10M5.500 19l2.800-2.500M18.500 19l-2.800-2.500M9.500 7.500c0-1.400 1.100-2.500 2.500-2.500c1.400 0 2.500 1.100 2.500 2.500',
    ],
    rects: [(8, 8, 8, 12, 4)],
  ),
  swap(['M7 4L3.500 7.500L7 11M3.500 7.500h14M17 13l3.500 3.500L17 20M20.500 16.500h-14']);

  const PnIcons(this.paths, {this.circles = const [], this.rects = const [], this.extra = const []});
  final List<String> paths;
  final List<String> extra;
  final List<(double, double, double)> circles;
  final List<(double, double, double, double, double)> rects;
}

class PnIcon extends StatelessWidget {
  const PnIcon(this.icon, {super.key, this.size = 22, this.color, this.label});
  final PnIcons icon;
  final double size;
  final Color? color;

  /// 读屏念的字。为空 = 装饰，读屏跳过。
  final String? label;

  @override
  Widget build(BuildContext context) {
    final w = CustomPaint(size: Size.square(size), painter: _IconPainter(icon, color ?? context.pn.ink));
    return label == null ? ExcludeSemantics(child: w) : Semantics(label: label, image: true, child: w);
  }
}

class _IconPainter extends CustomPainter {
  _IconPainter(this.icon, this.color);
  final PnIcons icon;
  final Color color;

  static final Map<PnIcons, Path> _cache = {};

  @override
  void paint(Canvas canvas, Size size) {
    final k = size.width / 24;
    canvas.scale(k);
    canvas.drawPath(
      _cache[icon] ??= buildIconPath(icon),
      Paint()
        ..color = color
        ..style = PaintingStyle.stroke
        ..strokeWidth = 1.7
        ..strokeCap = StrokeCap.round
        ..strokeJoin = StrokeJoin.round,
    );
  }

  @override
  bool shouldRepaint(_IconPainter old) => old.icon != icon || old.color != color;
}

@visibleForTesting
Path buildIconPath(PnIcons icon) {
  final p = Path();
  for (final d in [...icon.paths, ...icon.extra]) {
    _addSvg(p, d);
  }
  for (final (x, y, r) in icon.circles) {
    p.addOval(Rect.fromCircle(center: Offset(x, y), radius: r));
  }
  for (final (x, y, w, h, r) in icon.rects) {
    p.addRRect(RRect.fromRectAndRadius(Rect.fromLTWH(x, y, w, h), Radius.circular(r)));
  }
  assert(p.computeMetrics().every((PathMetric m) => m.length.isFinite));
  return p;
}

final _token = RegExp(r'[MmLlHhVvCcZz]|-?(?:\d+\.?\d*|\.\d+)');

void _addSvg(Path p, String d) {
  final t = _token.allMatches(d).map((m) => m[0]!).toList();
  var i = 0;
  var cmd = '';
  var x = 0.0, y = 0.0, sx = 0.0, sy = 0.0;
  double n() => double.parse(t[i++]);
  while (i < t.length) {
    if (RegExp('[A-Za-z]').hasMatch(t[i])) {
      cmd = t[i++];
    }
    final rel = cmd.toLowerCase() == cmd;
    final ox = rel ? x : 0.0, oy = rel ? y : 0.0;
    switch (cmd.toLowerCase()) {
      case 'm':
        x = ox + n();
        y = oy + n();
        sx = x;
        sy = y;
        p.moveTo(x, y);
        // 规范：M 后面多出来的坐标按 L 处理。
        cmd = rel ? 'l' : 'L';
      case 'l':
        x = ox + n();
        y = oy + n();
        p.lineTo(x, y);
      case 'h':
        x = ox + n();
        p.lineTo(x, y);
      case 'v':
        y = oy + n();
        p.lineTo(x, y);
      case 'c':
        final a = ox + n(), b = oy + n(), c = ox + n(), e = oy + n();
        x = ox + n();
        y = oy + n();
        p.cubicTo(a, b, c, e, x, y);
      case 'z':
        p.close();
        x = sx;
        y = sy;
      default:
        throw FormatException('图标路径里有不认识的命令：$cmd', d);
    }
  }
}

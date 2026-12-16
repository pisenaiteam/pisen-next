import 'dart:math' as math;

import 'package:flutter/material.dart';

import 'buttons.dart';
import 'icons.dart';
import 'tokens.dart';

/// 转圈。
class PnSpinner extends StatefulWidget {
  const PnSpinner({super.key, this.size = 20, this.color});
  final double size;
  final Color? color;

  @override
  State<PnSpinner> createState() => _PnSpinnerState();
}

class _PnSpinnerState extends State<PnSpinner> with SingleTickerProviderStateMixin {
  late final AnimationController _c = AnimationController(vsync: this, duration: PnMotion.spin)..repeat();

  @override
  void dispose() {
    _c.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => ExcludeSemantics(
    child: RotationTransition(
      turns: _c,
      child: CustomPaint(
        size: Size.square(widget.size),
        painter: _ArcPainter(widget.color ?? context.pn.sub),
      ),
    ),
  );
}

class _ArcPainter extends CustomPainter {
  _ArcPainter(this.color);
  final Color color;
  @override
  void paint(Canvas canvas, Size size) {
    final w = size.width / 10;
    final r = (Offset.zero & size).deflate(w / 2);
    final p = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = w
      ..strokeCap = StrokeCap.round;
    canvas.drawArc(r, 0, math.pi * 2, false, p..color = color.withValues(alpha: .22));
    canvas.drawArc(r, -math.pi / 2, math.pi * .6, false, p..color = color);
  }

  @override
  bool shouldRepaint(_ArcPainter old) => old.color != color;
}

/// 「正在找附近的背夹…」
class PnBusyLine extends StatelessWidget {
  const PnBusyLine(this.text, {super.key});
  final String text;

  @override
  Widget build(BuildContext context) => Semantics(
    liveRegion: true,
    child: Padding(
      padding: const EdgeInsets.symmetric(vertical: 14, horizontal: 4),
      child: Row(
        children: [
          const PnSpinner(size: 18),
          const SizedBox(width: 10),
          Expanded(
            child: Text(text, style: PnText.body.copyWith(color: context.pn.sub)),
          ),
        ],
      ),
    ),
  );
}

/// 状态标签。
class PnTag extends StatelessWidget {
  const PnTag(this.text, {super.key, this.tone = Tone.plain});
  final String text;
  final Tone tone;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
      decoration: BoxDecoration(color: c.toneBg(tone), borderRadius: BorderRadius.circular(PnRadius.pill)),
      child: Text(text, style: PnText.tag.copyWith(color: c.toneInk(tone))),
    );
  }
}

class PnStep {
  const PnStep(this.title, [this.sub]);
  final String title;
  final String? sub;
}

/// 竖排步骤。绑定、解绑、换手机给 [current]，显示进度；不给就是一份说明，只编号。
class PnSteps extends StatelessWidget {
  const PnSteps({super.key, required this.steps, this.current, this.failed = false});
  final List<PnStep> steps;

  /// 正在做第几步（从 0 起）。等于总数 = 全部做完。
  final int? current;

  /// [current] 这一步失败了。
  final bool failed;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    return Container(
      padding: const EdgeInsets.symmetric(vertical: 4),
      decoration: BoxDecoration(color: c.card, borderRadius: BorderRadius.circular(PnRadius.card)),
      child: Column(
        children: [
          for (final (i, s) in steps.indexed)
            MergeSemantics(
              child: Semantics(
                liveRegion: i == current,
                label: '第 ${i + 1} 步${_progress(i)}',
                child: Padding(
                  padding: PnSpace.row,
                  child: Row(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      _dot(c, i),
                      const SizedBox(width: 12),
                      Expanded(
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                            Text(
                              s.title,
                              style: PnText.row.copyWith(color: i > (current ?? i) ? c.sub : c.ink),
                            ),
                            if (s.sub != null) Text(s.sub!, style: PnText.small.copyWith(color: c.sub)),
                          ],
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            ),
        ],
      ),
    );
  }

  String _progress(int i) {
    final now = current;
    if (now == null) return '';
    if (i != now) return i < now ? '，已完成' : '，还没开始';
    return failed ? '，没成功' : '，正在进行';
  }

  Widget _dot(PnColors c, int i) {
    final now = current;
    if (i == now && !failed) return PnSpinner(size: 22, color: c.ink);
    final (bg, child) = now == null
        ? (
            c.chip,
            // 编号在圆圈里，不跟着系统放大，读屏已经念了「第几步」。
            ExcludeSemantics(
              child: Text(
                '${i + 1}',
                textScaler: TextScaler.noScaling,
                style: PnText.tag.copyWith(color: c.ink),
              ),
            ),
          )
        : i < now
        ? (c.green, PnIcon(PnIcons.check, size: 14, color: c.card))
        : i == now
        ? (c.red, PnIcon(PnIcons.close, size: 14, color: c.card))
        : (c.line, null);
    return Container(
      width: 22,
      height: 22,
      alignment: Alignment.center,
      decoration: BoxDecoration(color: bg, shape: BoxShape.circle),
      child: child,
    );
  }
}

/// 空状态：说清楚为什么空、下一步做什么。
class PnEmpty extends StatelessWidget {
  const PnEmpty({super.key, required this.icon, required this.title, this.text, this.action, this.onAction});
  final PnIcons icon;
  final String title;
  final String? text;
  final String? action;
  final VoidCallback? onAction;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    return Padding(
      padding: const EdgeInsets.symmetric(horizontal: 24, vertical: 40),
      child: Column(
        children: [
          PnAvatarLarge(icon),
          const SizedBox(height: 14),
          Text(
            title,
            textAlign: TextAlign.center,
            style: PnText.title.copyWith(color: c.ink),
          ),
          if (text != null)
            Padding(
              padding: const EdgeInsets.only(top: 6),
              child: Text(
                text!,
                textAlign: TextAlign.center,
                style: PnText.body.copyWith(color: c.sub),
              ),
            ),
          if (action != null)
            Padding(
              padding: const EdgeInsets.only(top: 18),
              child: PnButton.primary(action!, onTap: onAction, wide: false),
            ),
        ],
      ),
    );
  }
}

class PnAvatarLarge extends StatelessWidget {
  const PnAvatarLarge(this.icon, {super.key});
  final PnIcons icon;

  @override
  Widget build(BuildContext context) => Container(
    width: 64,
    height: 64,
    alignment: Alignment.center,
    decoration: BoxDecoration(color: context.pn.chip, shape: BoxShape.circle),
    child: PnIcon(icon, size: 30, color: context.pn.sub),
  );
}

/// 提示条和错误条。出错时 [tone] 用 bad，文案要带上下一步，给按钮 [action]。
class PnNotice extends StatelessWidget {
  const PnNotice(
    this.text, {
    super.key,
    this.title,
    this.tone = Tone.warn,
    this.action,
    this.onAction,
    this.onClose,
  });
  final String? title;
  final String text;
  final Tone tone;
  final String? action;
  final VoidCallback? onAction;
  final VoidCallback? onClose;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    final ink = tone == Tone.plain ? c.ink : c.toneInk(tone);
    return Semantics(
      liveRegion: true,
      container: true,
      child: Container(
        width: double.infinity,
        padding: const EdgeInsets.fromLTRB(14, 12, 14, 12),
        decoration: BoxDecoration(
          color: c.toneBg(tone),
          borderRadius: BorderRadius.circular(PnRadius.notice),
        ),
        child: Row(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  if (title != null)
                    Text(
                      title!,
                      style: PnText.row.copyWith(color: ink, fontWeight: FontWeight.w600),
                    ),
                  Text(text, style: PnText.body.copyWith(fontSize: 13.5, color: ink)),
                  if (action != null)
                    PnTap(
                      onTap: onAction,
                      child: Container(
                        constraints: const BoxConstraints(minHeight: 44),
                        alignment: Alignment.centerLeft,
                        child: Text(
                          action!,
                          style: PnText.button.copyWith(
                            color: ink,
                            decoration: TextDecoration.underline,
                            decorationColor: ink,
                          ),
                        ),
                      ),
                    ),
                ],
              ),
            ),
            if (onClose != null)
              PnTap(
                label: '关闭提示',
                onTap: onClose,
                child: SizedBox(
                  width: 44,
                  height: 44,
                  child: Center(child: PnIcon(PnIcons.close, size: 16, color: ink)),
                ),
              ),
          ],
        ),
      ),
    );
  }
}

/// 骨架屏：数据还没到时占住位置。系统开了「减弱动态效果」就不闪。
class PnSkeleton extends StatefulWidget {
  const PnSkeleton({super.key, this.rows = 3});

  /// 画几行列表。
  final int rows;

  @override
  State<PnSkeleton> createState() => _PnSkeletonState();
}

class _PnSkeletonState extends State<PnSkeleton> with SingleTickerProviderStateMixin {
  late final AnimationController _c = AnimationController(
    vsync: this,
    duration: const Duration(milliseconds: 900),
  );

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    if (context.still) {
      _c
        ..stop()
        ..value = 0;
    } else if (!_c.isAnimating) {
      _c.repeat(reverse: true);
    }
  }

  @override
  void dispose() {
    _c.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    Widget bar(double w, double h) => FractionallySizedBox(
      widthFactor: w,
      alignment: Alignment.centerLeft,
      child: Container(
        height: h,
        decoration: BoxDecoration(color: c.chip, borderRadius: BorderRadius.circular(6)),
      ),
    );
    return Semantics(
      label: '正在加载',
      child: FadeTransition(
        opacity: Tween<double>(begin: 1, end: .45).animate(_c),
        child: Container(
          decoration: BoxDecoration(color: c.card, borderRadius: BorderRadius.circular(PnRadius.card)),
          padding: const EdgeInsets.symmetric(vertical: 6),
          child: Column(
            children: [
              for (var i = 0; i < widget.rows; i++)
                Padding(
                  padding: PnSpace.row,
                  child: Row(
                    children: [
                      Container(
                        width: 34,
                        height: 34,
                        decoration: BoxDecoration(color: c.chip, shape: BoxShape.circle),
                      ),
                      const SizedBox(width: 12),
                      Expanded(
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                            bar(i.isEven ? .62 : .48, 13),
                            const SizedBox(height: 7),
                            bar(i.isEven ? .4 : .7, 10),
                          ],
                        ),
                      ),
                    ],
                  ),
                ),
            ],
          ),
        ),
      ),
    );
  }
}

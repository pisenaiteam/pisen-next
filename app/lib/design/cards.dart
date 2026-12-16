import 'package:flutter/material.dart';

import 'buttons.dart';
import 'icons.dart';
import 'tokens.dart';

/// 卡片。[eyebrow] 是标题上面那行小字（「打车 · 滴滴」）。
class PnCard extends StatelessWidget {
  const PnCard({
    super.key,
    this.eyebrow,
    this.title,
    this.children = const [],
    this.onTap,
    this.padding = PnSpace.card,
  });
  final String? eyebrow;
  final String? title;
  final List<Widget> children;
  final VoidCallback? onTap;
  final EdgeInsets padding;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    final box = Container(
      width: double.infinity,
      padding: padding,
      decoration: BoxDecoration(color: c.card, borderRadius: BorderRadius.circular(PnRadius.card)),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        mainAxisSize: MainAxisSize.min,
        children: [
          if (eyebrow != null) Text(eyebrow!, style: PnText.note.copyWith(color: c.sub)),
          if (title != null)
            Padding(
              padding: EdgeInsets.only(top: eyebrow == null ? 0 : 4, bottom: children.isEmpty ? 0 : 6),
              child: Text(title!, style: PnText.title.copyWith(color: c.ink)),
            ),
          ...children,
        ],
      ),
    );
    return onTap == null ? box : PnTap(onTap: onTap, radius: PnRadius.card, child: box);
  }
}

/// 分组标题，可以带右边的小按钮。
class PnSection extends StatelessWidget {
  const PnSection(this.title, {super.key, this.action, this.onAction});
  final String title;
  final String? action;
  final VoidCallback? onAction;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    return Padding(
      padding: const EdgeInsets.fromLTRB(4, PnSpace.section - PnSpace.gap, 4, 0),
      child: Row(
        children: [
          Expanded(
            child: Semantics(
              header: true,
              child: Text(title, style: PnText.section.copyWith(color: c.sub)),
            ),
          ),
          if (action != null) PnButton(action!, onTap: onAction, kind: PnButtonKind.link, wide: false),
        ],
      ),
    );
  }
}

/// 分组下面的说明文字。
class PnFootnote extends StatelessWidget {
  const PnFootnote(this.text, {super.key});
  final String text;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.symmetric(horizontal: 4),
    child: Text(text, style: PnText.note.copyWith(color: context.pn.sub)),
  );
}

/// 一组列表行，合成一张卡片，中间自动加分隔线。
class PnList extends StatelessWidget {
  const PnList({super.key, required this.children});
  final List<Widget> children;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    return Container(
      decoration: BoxDecoration(color: c.card, borderRadius: BorderRadius.circular(PnRadius.card)),
      clipBehavior: Clip.antiAlias,
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          for (final (i, w) in children.indexed) ...[
            if (i > 0) Divider(height: 1, thickness: .5, indent: 16, color: c.line),
            w,
          ],
        ],
      ),
    );
  }
}

/// 列表行。
class PnRow extends StatelessWidget {
  const PnRow(
    this.title, {
    super.key,
    this.sub,
    this.icon,
    this.leading,
    this.value,
    this.trailing,
    this.onTap,
    this.tone = Tone.plain,
    this.danger = false,
  });
  final String title;
  final String? sub;
  final PnIcons? icon;
  final Widget? leading;

  /// 右边的文字，如「已允许」。大字号时自动换到下一行。
  final String? value;
  final Widget? trailing;
  final VoidCallback? onTap;

  /// [value] 的颜色。
  final Tone tone;
  final bool danger;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    final big = MediaQuery.textScalerOf(context).scale(10) > 15;
    final lead = leading ?? (icon == null ? null : PnAvatar(icon!));
    final valueText = value == null
        ? null
        : Text(value!, style: PnText.status.copyWith(color: tone == Tone.plain ? c.sub : c.toneInk(tone)));
    final row = Container(
      constraints: const BoxConstraints(minHeight: 48),
      padding: PnSpace.row,
      child: Row(
        children: [
          if (lead != null) Padding(padding: const EdgeInsets.only(right: 12), child: lead),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              mainAxisSize: MainAxisSize.min,
              children: [
                Text(title, style: PnText.row.copyWith(color: danger ? c.red : c.ink)),
                if (sub != null) Text(sub!, style: PnText.small.copyWith(color: c.sub)),
                if (big && valueText != null) valueText,
              ],
            ),
          ),
          if (!big && valueText != null)
            Flexible(
              flex: 0,
              child: ConstrainedBox(
                constraints: const BoxConstraints(maxWidth: 170),
                child: Padding(padding: const EdgeInsets.only(left: 10), child: valueText),
              ),
            ),
          if (trailing != null) Padding(padding: const EdgeInsets.only(left: 10), child: trailing),
          if (onTap != null && trailing == null)
            Padding(
              padding: const EdgeInsets.only(left: 6),
              child: PnIcon(PnIcons.chevron, size: 16, color: c.weak),
            ),
        ],
      ),
    );
    return onTap == null ? MergeSemantics(child: row) : PnTap(onTap: onTap, radius: 0, child: row);
  }
}

/// 圆底图标。
class PnAvatar extends StatelessWidget {
  const PnAvatar(this.icon, {super.key, this.tone = Tone.plain, this.size = 34});
  final PnIcons icon;
  final Tone tone;
  final double size;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    return Container(
      width: size,
      height: size,
      alignment: Alignment.center,
      decoration: BoxDecoration(color: c.toneBg(tone), shape: BoxShape.circle),
      child: PnIcon(icon, size: size * .56, color: tone == Tone.plain ? c.ink : c.toneIcon(tone)),
    );
  }
}

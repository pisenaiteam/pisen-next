import 'package:flutter/material.dart';

import 'icons.dart';
import 'status.dart' show PnSpinner;
import 'tokens.dart';

/// 所有能点的东西都走它：按下变淡、键盘能选中、读屏念成按钮。
class PnTap extends StatefulWidget {
  const PnTap({
    super.key,
    required this.onTap,
    required this.child,
    this.label,
    this.selected,
    this.radius = PnRadius.button,
  });
  final VoidCallback? onTap;
  final Widget child;

  /// 读屏念的字；不给就念里面的文字。
  final String? label;

  /// 一组里选中的那个（页签）。读屏会念「已选中」。
  final bool? selected;
  final double radius;

  @override
  State<PnTap> createState() => _PnTapState();
}

class _PnTapState extends State<PnTap> {
  bool _down = false, _focus = false;

  void _set(bool v) {
    if (mounted && _down != v) setState(() => _down = v);
  }

  @override
  Widget build(BuildContext context) {
    final on = widget.onTap != null;
    return MergeSemantics(
      child: Semantics(
        button: true,
        enabled: on,
        selected: widget.selected,
        label: widget.label,
        excludeSemantics: widget.label != null,
        onTap: widget.onTap,
        child: FocusableActionDetector(
          enabled: on,
          mouseCursor: on ? SystemMouseCursors.click : MouseCursor.defer,
          onShowFocusHighlight: (v) => setState(() => _focus = v),
          actions: {ActivateIntent: CallbackAction<ActivateIntent>(onInvoke: (_) => widget.onTap?.call())},
          child: GestureDetector(
            behavior: HitTestBehavior.opaque,
            onTap: widget.onTap,
            onTapDown: on ? (_) => _set(true) : null,
            onTapUp: on ? (_) => _set(false) : null,
            onTapCancel: on ? () => _set(false) : null,
            child: DecoratedBox(
              position: DecorationPosition.foreground,
              decoration: BoxDecoration(
                borderRadius: BorderRadius.circular(widget.radius),
                border: _focus ? Border.all(color: context.pn.blue, width: 2) : null,
              ),
              child: AnimatedOpacity(
                opacity: _down ? .55 : 1,
                duration: _down ? Duration.zero : PnMotion.toggle,
                child: widget.child,
              ),
            ),
          ),
        ),
      ),
    );
  }
}

enum PnButtonKind {
  /// 黑底白字。一屏最多一个。
  primary,
  secondary,

  /// 次按钮的样子、红字：解绑、删除。
  danger,

  /// 只有字。
  link,
}

class PnButton extends StatelessWidget {
  const PnButton(
    this.label, {
    super.key,
    required this.onTap,
    this.kind = PnButtonKind.secondary,
    this.icon,
    this.busy = false,
    this.wide = true,
  });
  const PnButton.primary(
    String label, {
    Key? key,
    required VoidCallback? onTap,
    PnIcons? icon,
    bool busy = false,
    bool wide = true,
  }) : this(label, key: key, onTap: onTap, kind: PnButtonKind.primary, icon: icon, busy: busy, wide: wide);

  final String label;
  final VoidCallback? onTap;
  final PnButtonKind kind;
  final PnIcons? icon;

  /// 正在办：显示转圈，点不动。
  final bool busy;

  /// 占满一行。
  final bool wide;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    final on = onTap != null && !busy;
    final (bg, fg) = switch (kind) {
      PnButtonKind.primary => (c.ink, c.onInk),
      PnButtonKind.secondary => (c.chip, c.ink),
      PnButtonKind.danger => (c.chip, c.red),
      PnButtonKind.link => (null, c.blue),
    };
    final body = Row(
      mainAxisSize: wide ? MainAxisSize.max : MainAxisSize.min,
      mainAxisAlignment: MainAxisAlignment.center,
      children: [
        if (busy)
          Padding(
            padding: const EdgeInsets.only(right: 8),
            child: PnSpinner(size: 16, color: fg),
          )
        else if (icon != null)
          Padding(
            padding: const EdgeInsets.only(right: 6),
            child: PnIcon(icon!, size: 18, color: fg),
          ),
        Flexible(
          child: Text(
            label,
            textAlign: TextAlign.center,
            style: PnText.button.copyWith(color: fg),
          ),
        ),
      ],
    );
    return PnTap(
      onTap: on ? onTap : null,
      child: Opacity(
        opacity: onTap == null ? .4 : 1,
        child: Container(
          // 原型画的是 40；按苹果的最小点击区放到 44。
          constraints: const BoxConstraints(minHeight: 44, minWidth: 44),
          alignment: wide ? Alignment.center : null,
          padding: EdgeInsets.symmetric(horizontal: kind == PnButtonKind.link ? 8 : 16, vertical: 10),
          decoration: BoxDecoration(color: bg, borderRadius: BorderRadius.circular(PnRadius.button)),
          child: body,
        ),
      ),
    );
  }
}

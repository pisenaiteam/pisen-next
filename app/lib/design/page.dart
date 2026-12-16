import 'package:flutter/material.dart';

import 'buttons.dart';
import 'icons.dart';
import 'tokens.dart';

/// 一页的骨架：返回栏（二级页才有）、大标题、状态行、内容。子项之间自动留 10。
class PnPage extends StatelessWidget {
  const PnPage({
    super.key,
    required this.title,
    this.back,
    this.status,
    this.statusTone = Tone.plain,
    this.actions = const [],
    this.footer,
    required this.children,
  });
  final String title;

  /// 返回栏上的字：从哪来就写哪，如「设备」。为空 = 一级页。
  final String? back;

  /// 大标题下面的一行：「PISEN 背夹 · 已连接」。
  final String? status;
  final Tone statusTone;

  /// 返回栏右侧的图标按钮。
  final List<Widget> actions;

  /// 固定在底部的按钮。
  final Widget? footer;
  final List<Widget> children;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    return Scaffold(
      backgroundColor: c.bg,
      body: SafeArea(
        bottom: footer == null,
        child: Center(
          child: ConstrainedBox(
            // 平板和 macOS 上不要拉成一整行。
            constraints: const BoxConstraints(maxWidth: 640),
            child: Column(
              children: [
                if (back != null || actions.isNotEmpty) _bar(context, c),
                Expanded(
                  child: ListView(
                    padding: EdgeInsets.fromLTRB(PnSpace.page, back == null ? 12 : 2, PnSpace.page, 28),
                    children: [
                      Semantics(
                        header: true,
                        child: Text(title, style: PnText.large.copyWith(color: c.ink)),
                      ),
                      if (status != null)
                        Padding(
                          padding: const EdgeInsets.only(top: 4),
                          child: Row(
                            children: [
                              if (statusTone != Tone.plain)
                                Container(
                                  width: 7,
                                  height: 7,
                                  margin: const EdgeInsets.only(right: 7),
                                  decoration: BoxDecoration(
                                    color: c.toneIcon(statusTone),
                                    shape: BoxShape.circle,
                                  ),
                                ),
                              Expanded(
                                child: Text(status!, style: PnText.status.copyWith(color: c.sub)),
                              ),
                            ],
                          ),
                        ),
                      const SizedBox(height: 8),
                      for (final w in children)
                        Padding(
                          padding: const EdgeInsets.only(top: PnSpace.gap),
                          child: w,
                        ),
                    ],
                  ),
                ),
                if (footer != null)
                  SafeArea(
                    top: false,
                    child: Padding(
                      padding: const EdgeInsets.fromLTRB(PnSpace.page, 10, PnSpace.page, 12),
                      child: footer,
                    ),
                  ),
              ],
            ),
          ),
        ),
      ),
    );
  }

  Widget _bar(BuildContext context, PnColors c) => Padding(
    padding: const EdgeInsets.symmetric(horizontal: 6),
    child: Row(
      children: [
        if (back != null)
          Flexible(
            child: PnTap(
              label: '返回$back',
              onTap: () => Navigator.maybePop(context),
              child: Container(
                constraints: const BoxConstraints(minHeight: 44, minWidth: 44),
                padding: const EdgeInsets.only(left: 4, right: 10),
                child: Row(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    PnIcon(PnIcons.back, color: c.ink),
                    const SizedBox(width: 2),
                    Flexible(
                      child: Text(
                        back!,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: PnText.nav.copyWith(color: c.ink),
                      ),
                    ),
                  ],
                ),
              ),
            ),
          ),
        const Spacer(),
        ...actions,
      ],
    ),
  );
}

/// 返回栏右侧的图标按钮。
class PnIconButton extends StatelessWidget {
  const PnIconButton(this.icon, {super.key, required this.label, required this.onTap});
  final PnIcons icon;
  final String label;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) => PnTap(
    label: label,
    onTap: onTap,
    child: SizedBox(
      width: 44,
      height: 44,
      child: Center(child: PnIcon(icon, color: context.pn.ink)),
    ),
  );
}

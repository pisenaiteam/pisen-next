import 'package:flutter/material.dart';

import 'buttons.dart';
import 'tokens.dart';

Duration _ms(BuildContext c, Duration d) => c.still ? Duration.zero : d;

/// 底部弹层。内容高过屏幕时自己滚动。
Future<T?> showPnSheet<T>(BuildContext context, {required String title, required List<Widget> children}) =>
    _fromBottom(
      context,
      label: title,
      child: Builder(
        builder: (context) {
          final c = context.pn;
          final inset = MediaQuery.viewInsetsOf(context).bottom;
          return Container(
            width: double.infinity,
            constraints: BoxConstraints(maxHeight: MediaQuery.sizeOf(context).height * .88),
            decoration: BoxDecoration(
              color: c.bg,
              borderRadius: const BorderRadius.vertical(top: Radius.circular(PnRadius.card)),
            ),
            child: SafeArea(
              top: false,
              child: SingleChildScrollView(
                padding: EdgeInsets.fromLTRB(PnSpace.page, 18, PnSpace.page, 16 + inset),
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Semantics(
                      header: true,
                      child: Text(title, style: PnText.title.copyWith(color: c.ink)),
                    ),
                    for (final w in children)
                      Padding(
                        padding: const EdgeInsets.only(top: PnSpace.gap),
                        child: w,
                      ),
                  ],
                ),
              ),
            ),
          );
        },
      ),
    );

class PnAction<T> {
  const PnAction(this.label, this.value, {this.danger = false});
  final String label;
  final T value;
  final bool danger;
}

/// 系统样式的操作表（「解绑这台背夹？」）。点空白处或「取消」返回 null。
Future<T?> showPnActions<T>(
  BuildContext context, {
  required String title,
  String? text,
  required List<PnAction<T>> actions,
  String cancel = '取消',
}) => _fromBottom(
  context,
  label: title,
  child: Builder(
    builder: (context) {
      final c = context.pn;
      Widget group(List<Widget> w) => Container(
        width: double.infinity,
        decoration: BoxDecoration(color: c.card, borderRadius: BorderRadius.circular(PnRadius.notice)),
        clipBehavior: Clip.antiAlias,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            for (final (i, x) in w.indexed) ...[
              if (i > 0) Divider(height: 1, thickness: .5, color: c.line),
              x,
            ],
          ],
        ),
      );
      Widget item(String label, VoidCallback onTap, {bool danger = false, bool bold = false}) => PnTap(
        onTap: onTap,
        radius: 0,
        child: Container(
          constraints: const BoxConstraints(minHeight: 54),
          alignment: Alignment.center,
          padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 10),
          child: Text(
            label,
            textAlign: TextAlign.center,
            style: PnText.title.copyWith(
              color: danger ? c.red : c.blue,
              fontWeight: bold ? FontWeight.w600 : FontWeight.w400,
            ),
          ),
        ),
      );
      return SafeArea(
        child: Padding(
          padding: const EdgeInsets.all(PnSpace.gap),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              Flexible(
                child: SingleChildScrollView(
                  child: group([
                    Padding(
                      padding: const EdgeInsets.fromLTRB(16, 16, 16, 14),
                      child: Column(
                        children: [
                          Text(
                            title,
                            textAlign: TextAlign.center,
                            style: PnText.section.copyWith(color: c.sub),
                          ),
                          if (text != null)
                            Padding(
                              padding: const EdgeInsets.only(top: 5),
                              child: Text(
                                text,
                                textAlign: TextAlign.center,
                                style: PnText.note.copyWith(color: c.sub),
                              ),
                            ),
                        ],
                      ),
                    ),
                    for (final a in actions)
                      item(a.label, () => Navigator.pop(context, a.value), danger: a.danger),
                  ]),
                ),
              ),
              const SizedBox(height: 8),
              group([item(cancel, () => Navigator.pop(context), bold: true)]),
            ],
          ),
        ),
      );
    },
  ),
);

/// 居中的确认框。确认返回 true，取消或点空白返回 false。
Future<bool> showPnConfirm(
  BuildContext context, {
  required String title,
  String? text,
  required String ok,
  String cancel = '取消',
  bool danger = false,
}) async {
  final r = await showGeneralDialog<bool>(
    context: context,
    barrierDismissible: true,
    barrierLabel: cancel,
    barrierColor: context.pn.scrim,
    transitionDuration: _ms(context, PnMotion.dialog),
    transitionBuilder: (context, a, _, child) => FadeTransition(
      opacity: a,
      child: ScaleTransition(
        scale: Tween<double>(begin: 1.06, end: 1).animate(CurvedAnimation(parent: a, curve: PnMotion.out)),
        child: child,
      ),
    ),
    pageBuilder: (context, _, _) {
      final c = context.pn;
      // 大字号时横排放不下，两颗按钮改成上下放。
      final big = MediaQuery.textScalerOf(context).scale(10) > 15;
      final no = PnButton(cancel, onTap: () => Navigator.pop(context, false));
      final yes = PnButton(
        ok,
        onTap: () => Navigator.pop(context, true),
        kind: danger ? PnButtonKind.danger : PnButtonKind.primary,
      );
      return Center(
        child: Semantics(
          scopesRoute: true,
          namesRoute: true,
          explicitChildNodes: true,
          label: title,
          child: DefaultTextStyle(
            style: PnText.body.copyWith(color: c.ink),
            child: Container(
              width: big ? 330 : 272,
              margin: const EdgeInsets.all(16),
              padding: const EdgeInsets.fromLTRB(16, 18, 16, 14),
              decoration: BoxDecoration(color: c.card, borderRadius: BorderRadius.circular(PnRadius.card)),
              child: SingleChildScrollView(
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    Text(
                      title,
                      textAlign: TextAlign.center,
                      style: PnText.nav.copyWith(color: c.ink, fontWeight: FontWeight.w600),
                    ),
                    if (text != null)
                      Padding(
                        padding: const EdgeInsets.only(top: 6),
                        child: Text(
                          text,
                          textAlign: TextAlign.center,
                          style: PnText.status.copyWith(color: c.sub),
                        ),
                      ),
                    const SizedBox(height: 16),
                    if (big) ...[
                      yes,
                      const SizedBox(height: 8),
                      no,
                    ] else
                      Row(
                        children: [
                          Expanded(child: no),
                          const SizedBox(width: 8),
                          Expanded(child: yes),
                        ],
                      ),
                  ],
                ),
              ),
            ),
          ),
        ),
      );
    },
  );
  return r ?? false;
}

Future<T?> _fromBottom<T>(BuildContext context, {required String label, required Widget child}) =>
    showGeneralDialog<T>(
      context: context,
      barrierDismissible: true,
      barrierLabel: '关闭',
      barrierColor: context.pn.scrim,
      transitionDuration: _ms(context, PnMotion.sheet),
      transitionBuilder: (context, a, _, w) => FadeTransition(
        opacity: a,
        child: AnimatedBuilder(
          animation: a,
          builder: (_, w) =>
              Transform.translate(offset: Offset(0, 24 * (1 - Curves.easeOut.transform(a.value))), child: w),
          child: w,
        ),
      ),
      pageBuilder: (context, _, _) => Align(
        alignment: Alignment.bottomCenter,
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 560),
          child: Semantics(
            scopesRoute: true,
            namesRoute: true,
            explicitChildNodes: true,
            label: label,
            child: DefaultTextStyle(style: PnText.body, child: child),
          ),
        ),
      ),
    );

import 'package:flutter/material.dart';

import '../design/design.dart';
import 'nav.dart';
import 'routes.dart';

/// 三个页签的外壳。切页签不重建，滚动位置留着。
class Shell extends StatelessWidget {
  const Shell({super.key});

  static const _icons = [PnIcons.today, PnIcons.records, PnIcons.device];

  @override
  Widget build(BuildContext context) {
    final tab = context.nav.tab;
    return ValueListenableBuilder(
      valueListenable: tab,
      builder: (context, i, _) => PopScope(
        // 安卓返回键：先回到「今天」，再退出。
        canPop: i == 0,
        onPopInvokedWithResult: (done, _) {
          if (!done) tab.value = 0;
        },
        child: Scaffold(
          backgroundColor: context.pn.bg,
          body: IndexedStack(index: i, children: [for (final t in kTabs) buildPage(context, t)]),
          bottomNavigationBar: _bar(context, i, tab),
        ),
      ),
    );
  }

  Widget _bar(BuildContext context, int now, ValueNotifier<int> tab) {
    final c = context.pn;
    return DecoratedBox(
      decoration: BoxDecoration(
        color: c.bar,
        border: Border(top: BorderSide(color: c.line, width: .5)),
      ),
      child: SafeArea(
        top: false,
        child: Row(
          children: [
            for (final (i, t) in kTabs.indexed)
              Expanded(
                child: PnTap(
                  label: '${pageOf(t)!.title}，第 ${i + 1} 个，共 ${kTabs.length} 个',
                  selected: i == now,
                  onTap: () => tab.value = i,
                  child: Padding(
                    padding: const EdgeInsets.symmetric(vertical: 6),
                    child: Column(
                      mainAxisSize: MainAxisSize.min,
                      children: [
                        PnIcon(_icons[i], size: 26, color: i == now ? c.ink : c.sub),
                        const SizedBox(height: 2),
                        // 页签字不跟着系统放大（和系统自带 App 一样），不然三个页签会挤掉内容。
                        Text(
                          pageOf(t)!.title,
                          textScaler: MediaQuery.textScalerOf(context).clamp(maxScaleFactor: 1.4),
                          style: PnText.tab.copyWith(
                            color: i == now ? c.ink : c.sub,
                            fontWeight: i == now ? FontWeight.w600 : FontWeight.w400,
                          ),
                        ),
                      ],
                    ),
                  ),
                ),
              ),
          ],
        ),
      ),
    );
  }
}

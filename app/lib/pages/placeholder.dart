import 'package:flutter/material.dart';

import '../app/page_spec.dart';
import '../design/design.dart';

/// 还没做的页：把这一页该有什么列出来，方便接手的人对照。
class PlaceholderPage extends StatelessWidget {
  const PlaceholderPage(this.spec, {super.key});
  final PageSpec spec;

  @override
  Widget build(BuildContext context) => PnPage(
    title: spec.title,
    back: spec.back.isEmpty ? null : spec.back,
    children: [
      const PnNotice('这一页还在做。', tone: Tone.plain),
      if (spec.outline.isNotEmpty) PnList(children: [for (final s in spec.outline) PnRow(s)]),
    ],
  );
}

class UnknownPage extends StatelessWidget {
  const UnknownPage({super.key});

  @override
  Widget build(BuildContext context) => const PnPage(
    title: '没有这一页',
    back: '返回',
    children: [PnNotice('可能是旧通知里的链接。更新 App 后再试。', tone: Tone.plain)],
  );
}

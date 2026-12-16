import 'package:flutter/foundation.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart' show rootBundle;

import '../../app/dev.dart';
import '../../app/nav.dart';
import '../../design/design.dart';

class AboutPage extends StatelessWidget {
  const AboutPage({super.key});

  @override
  Widget build(BuildContext context) {
    final env = context.host.env;
    return PnPage(
      title: '关于',
      back: '设备',
      children: [
        PnList(
          children: [
            PnRow('PISEN Next', value: '${env.appVersion}${kDevBuild ? ' 开发版' : ''}'),
            PnRow('这台设备', value: '${env.model}\n${env.osVersion}'),
            PnRow('开源许可', onTap: () => context.go('/about/licenses')),
          ],
        ),
      ],
    );
  }
}

/// 用到的开源软件和许可原文。Dart 包的由 Flutter 编译时收集；C 和安卓原生的它不管，放在 `assets/licenses/`，
/// 加了这类库要自己补。
class LicensesPage extends StatefulWidget {
  const LicensesPage({super.key});

  @override
  State<LicensesPage> createState() => _LicensesPageState();
}

class _LicensesPageState extends State<LicensesPage> {
  late final Future<Map<String, List<String>>> _all = () async {
    final m = <String, List<String>>{};
    final ours = ['cJSON', if (context.host.platform == 'android') 'ZXing'];
    for (final name in ours) {
      m[name] = [await rootBundle.loadString('assets/licenses/$name.txt')];
    }
    await for (final l in LicenseRegistry.licenses) {
      final text = l.paragraphs.map((p) => p.text).join('\n\n');
      for (final name in l.packages) {
        (m[name] ??= []).add(text);
      }
    }
    final names = m.keys.toList()..sort((a, b) => a.toLowerCase().compareTo(b.toLowerCase()));
    return {for (final k in names) k: m[k]!};
  }();

  @override
  Widget build(BuildContext context) => FutureBuilder(
    future: _all,
    builder: (context, snap) => PnPage(
      title: '开源许可',
      back: '关于',
      children: [
        if (!snap.hasData)
          const PnSkeleton()
        else
          PnList(
            children: [
              for (final e in snap.data!.entries)
                PnRow(
                  e.key,
                  onTap: () => showPnSheet<void>(
                    context,
                    title: e.key,
                    children: [
                      SelectableText(
                        e.value.join('\n\n———\n\n'),
                        style: PnText.mono.copyWith(color: context.pn.ink),
                      ),
                    ],
                  ),
                ),
            ],
          ),
      ],
    ),
  );
}

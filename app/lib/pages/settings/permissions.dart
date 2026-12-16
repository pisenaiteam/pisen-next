import 'dart:async';

import 'package:flutter/material.dart';

import '../../app/ask.dart';
import '../../app/nav.dart';
import '../../design/design.dart';
import '../../host/perms.dart';

/// 每项权限现在给没给、给了做什么、不给会怎样。
class PermissionsPage extends StatefulWidget {
  const PermissionsPage({super.key});

  @override
  State<PermissionsPage> createState() => _PermissionsPageState();
}

class _PermissionsPageState extends State<PermissionsPage> {
  Map<Perm, PermState>? _states;
  late final AppLifecycleListener _back = AppLifecycleListener(onResume: _load);

  @override
  void initState() {
    super.initState();
    _back;
    unawaited(_load());
  }

  @override
  void dispose() {
    _back.dispose();
    super.dispose();
  }

  Future<void> _load() async {
    final perms = context.host.perms;
    final m = {for (final p in Perm.values) p: await perms.status(p)};
    if (mounted) setState(() => _states = m);
  }

  Future<void> _tap(Perm p, PermState s) async {
    if (s == PermState.granted) {
      await context.host.perms.openSettings(p);
    } else {
      await ensurePerm(context, p);
    }
    await _load();
  }

  @override
  Widget build(BuildContext context) {
    final states = _states;
    return PnPage(
      title: '手机权限',
      back: '设备',
      children: [
        const PnFootnote('用到时才会问你。随时可以在系统设置里关掉。'),
        if (states == null)
          const PnSkeleton(rows: 5)
        else
          PnList(
            children: [
              for (final e in states.entries)
                if (e.value != PermState.none)
                  PnRow(
                    kPermTexts[e.key]!.name,
                    icon: kPermTexts[e.key]!.icon,
                    sub: e.value == PermState.granted ? kPermTexts[e.key]!.why : kPermTexts[e.key]!.without,
                    value: switch (e.value) {
                      PermState.granted => '已允许',
                      PermState.blocked => '没打开',
                      _ => '用到时问',
                    },
                    tone: switch (e.value) {
                      PermState.granted => Tone.ok,
                      PermState.blocked => Tone.warn,
                      _ => Tone.plain,
                    },
                    onTap: () => unawaited(_tap(e.key, e.value)),
                  ),
            ],
          ),
      ],
    );
  }
}

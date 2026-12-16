import 'dart:async';

import 'package:flutter/material.dart';

import '../../app/nav.dart';
import '../../design/design.dart';
import '../../host/background.dart';

/// 让 App 在后台也能和背夹保持连接。安卓要用户自己放行厂商的限制，iPhone 只要不手动划掉。
class BackgroundPage extends StatefulWidget {
  const BackgroundPage({super.key});

  @override
  State<BackgroundPage> createState() => _BackgroundPageState();
}

class _BackgroundPageState extends State<BackgroundPage> {
  BackgroundState? _s;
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
    final s = await context.host.background.state();
    if (mounted) setState(() => _s = s);
  }

  @override
  Widget build(BuildContext context) {
    final s = _s;
    final host = context.host;
    return PnPage(
      title: '后台运行',
      back: '设备',
      children: [
        if (s == null)
          const PnSkeleton(rows: 2)
        else if (host.platform == 'android') ...[
          PnList(
            children: [
              PnRow(
                '保持和背夹的连接',
                sub: '绑定后自动打开，通知栏会有一条「背夹已连接」',
                value: s.running ? '在运行' : '没运行',
                tone: s.running ? Tone.ok : Tone.plain,
              ),
              PnRow(
                '不受省电限制',
                sub: '不放行的话，熄屏一阵子后背夹会断开',
                value: s.batteryFree ? '已放行' : '没放行',
                tone: s.batteryFree ? Tone.ok : Tone.warn,
                onTap: s.batteryFree ? null : () => unawaited(host.background.askBattery()),
              ),
            ],
          ),
          const PnSection('手机厂商的后台限制'),
          PnSteps(steps: vendorSteps(s.maker)),
          PnButton.primary('去打开', onTap: () => unawaited(host.background.openAppPage())),
          const PnFootnote('会打开 App 的详情页，开关在那一页或它的下一级。不同系统版本里叫法可能不一样，找不到就在系统设置里搜「自启动」或「后台」。'),
        ] else
          const PnSteps(
            steps: [
              PnStep('不要在多任务里把 App 划掉', '划掉以后系统不再叫醒它，要自己再打开一次'),
              PnStep('打开「后台 App 刷新」', '设置 › 通用 › 后台 App 刷新 › PISEN Next'),
              PnStep('重启手机后先解锁一次', '没解锁过，App 读不到钥匙串里的配置'),
            ],
          ),
      ],
    );
  }
}

/// 各家的入口叫法。只写到「去哪找」，不写死每一级菜单：同一家不同版本也不一样。
/// 【待实机】没有逐家核对过，拿到真机后按实际叫法改。
@visibleForTesting
List<PnStep> vendorSteps(String maker) {
  final m = maker.toLowerCase();
  bool any(List<String> l) => l.any(m.contains);
  const lock = PnStep('在多任务里锁住 App', '打开多任务，长按或下拉 PISEN Next 的卡片，点锁');
  if (any(['xiaomi', 'redmi', 'poco'])) {
    return const [PnStep('允许自启动', '手机管家或应用设置里的「自启动」'), PnStep('省电策略选「无限制」', '应用详情 › 省电策略'), lock];
  }
  if (any(['huawei', 'honor'])) {
    return const [PnStep('应用启动管理改成手动', '三个开关都打开：自启动、关联启动、后台活动'), PnStep('允许忽略电池优化', '电池里的「更多电池设置」'), lock];
  }
  if (any(['oppo', 'realme', 'oneplus'])) {
    return const [PnStep('允许自启动', '应用管理里的「自启动」'), PnStep('耗电管理里允许后台运行', '应用详情 › 耗电管理'), lock];
  }
  if (any(['vivo', 'iqoo'])) {
    return const [PnStep('允许自启动', 'i 管家 › 应用管理 › 自启动'), PnStep('允许后台高耗电', '电池里的「后台耗电管理」'), lock];
  }
  if (m.contains('samsung')) {
    return const [PnStep('电池选「不受限制」', '应用信息 › 电池'), PnStep('不要放进「休眠应用」', '电池里的「后台使用限制」')];
  }
  return const [PnStep('允许自启动', '在系统设置里搜「自启动」'), PnStep('电池选「不受限制」', '应用信息 › 电池'), lock];
}

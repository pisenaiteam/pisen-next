import 'package:flutter/material.dart';

import '../../app/dev.dart';
import '../../app/nav.dart';
import '../../design/design.dart';

/// 设备首页。绑定后上面是三层绑定状态（账号、蓝牙、通知共享），接业务大脑时补。
class DevicePage extends StatelessWidget {
  const DevicePage({super.key});

  @override
  Widget build(BuildContext context) {
    Widget row(PnIcons icon, String title, String route) =>
        PnRow(title, icon: icon, onTap: () => context.go(route));
    return PnPage(
      title: '设备',
      status: '还没有绑定背夹',
      children: [
        PnCard(
          title: '还没有背夹',
          children: [
            Text('一台背夹只能绑一个账号。', style: PnText.body.copyWith(color: context.pn.sub)),
            const SizedBox(height: 12),
            PnButton.primary('添加设备', onTap: () => context.go('/device/add')),
          ],
        ),
        const PnSection('能力'),
        PnList(
          children: [
            row(PnIcons.link, '连接与授权', '/services'),
            row(PnIcons.phone, '来电助理', '/call'),
            row(PnIcons.card, '我的名片', '/card'),
            row(PnIcons.bell, '提醒偏好', '/push'),
          ],
        ),
        const PnSection('背夹'),
        PnList(
          children: [
            row(PnIcons.gear, '背夹设置', '/device/settings'),
            row(PnIcons.wifi, '背夹的 Wi-Fi', '/device/wifi'),
            row(PnIcons.folder, '存储与文件', '/device/storage'),
            row(PnIcons.download, '固件升级', '/device/firmware'),
            row(PnIcons.chip, '硬件自检', '/device/selftest'),
          ],
        ),
        const PnSection('手机和账号'),
        PnList(
          children: [
            row(PnIcons.user, '账号', '/account'),
            row(PnIcons.lock, '手机权限', '/permissions'),
            row(PnIcons.refresh, '后台运行', '/background'),
            row(PnIcons.shield, '隐私', '/privacy'),
            row(PnIcons.search, '诊断', '/diagnose'),
            row(PnIcons.help, '帮助与反馈', '/help'),
            row(PnIcons.info, '关于', '/about'),
            if (kDevBuild) row(PnIcons.bug, '能力调试（开发版）', '/debug'),
          ],
        ),
      ],
    );
  }
}

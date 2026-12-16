import 'package:flutter/material.dart';

import '../../app/nav.dart';
import '../../design/design.dart';

/// 背夹推过、办过的事，在手机上留一份：打车、名片、比价、纪要、会议（调研 02 §1.3）。
/// 接上业务大脑前只有「还没有背夹」这一种样子。
class TodayPage extends StatelessWidget {
  const TodayPage({super.key});

  @override
  Widget build(BuildContext context) => PnPage(
    title: '今天',
    status: '还没有绑定背夹',
    children: [
      PnEmpty(
        icon: PnIcons.today,
        title: '还没有背夹',
        text: '绑好以后，背夹上推过、办过的事，会在这里留一份。',
        action: '添加设备',
        onAction: () => context.go('/device/add'),
      ),
    ],
  );
}

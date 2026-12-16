import 'package:flutter/material.dart';

import '../../app/nav.dart';
import '../../design/design.dart';

class RecordsPage extends StatelessWidget {
  const RecordsPage({super.key});

  @override
  Widget build(BuildContext context) => PnPage(
    title: '记录',
    children: [
      PnList(
        children: [
          PnRow('会议纪要', icon: PnIcons.note, value: '0', onTap: () => context.go('/records/minutes')),
          PnRow('待办', icon: PnIcons.todo, value: '0', onTap: () => context.go('/records/todos')),
          PnRow('说过的话', icon: PnIcons.mic, value: '0', onTap: () => context.go('/records/talk')),
          PnRow('通话', icon: PnIcons.phone, value: '0', onTap: () => context.go('/records/call')),
        ],
      ),
      const PnEmpty(icon: PnIcons.records, title: '还没有记录', text: '在背夹上按住左键就能开始录音，结束后纪要会出现在这里。'),
    ],
  );
}

import 'package:flutter/widgets.dart';

import '../../app/page_spec.dart';
import 'today.dart';

const List<PageSpec> todayPages = [
  PageSpec('/today', '今天', back: '', build: _today),
  PageSpec(
    '/today/events',
    '日程',
    back: '今天',
    outline: ['昨天到 14 天后，按天分组', '钉钉、手机日历各自的状态和刷新', '每条写着助理替它做到哪一步'],
  ),
  PageSpec('/today/event', '日程详情', back: '日程', outline: ['时间、地点、入会链接', '回复参加、不参加', '打开会议、估价叫车']),
];

Widget _today(BuildContext c, Map<String, String> a) => const TodayPage();

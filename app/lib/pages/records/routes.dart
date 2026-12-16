import 'package:flutter/widgets.dart';

import '../../app/page_spec.dart';
import 'records.dart';

const List<PageSpec> recordsPages = [
  PageSpec('/records', '记录', back: '', build: _records),
  PageSpec(
    '/records/minutes',
    '会议纪要',
    back: '记录',
    outline: ['三句话总结', '待办逐条确认：勾选、修改、去掉、写到哪里', '听记全文，按说话人分段', '播放原声，跳到标记的地方', '导出、删除'],
  ),
  PageSpec('/records/live', '正在录', back: '记录', outline: ['录了多久、音量、还能录多久', '打标记、实时字幕', '停止']),
  PageSpec('/records/memo', '闪记', back: '记录', outline: ['一句话原文、播放原声', '转成待办、删除']),
  PageSpec('/records/talk', '说过的话', back: '记录', outline: ['按住 AI 键说的原话', '听成了什么、办成了什么', '没办成的可以再办一次']),
  PageSpec('/records/call', '通话', back: '记录', outline: ['谁打来的、几点、多久', '通话纪要和待办', '回拨']),
  PageSpec('/records/todos', '待办', back: '记录', outline: ['全部待办，按到期时间排', '完成、推迟、修改、删除', '同步到钉钉或手机提醒事项的状态']),
  PageSpec('/records/todo', '待办详情', back: '待办', outline: ['标题、备注、时间、重复、重要', '来自哪场会，点了回到纪要', '地址里没有 id 就是新建']),
  PageSpec('/records/todos/deleted', '最近删除', back: '待办', outline: ['删掉的待办，能恢复']),
];

Widget _records(BuildContext c, Map<String, String> a) => const RecordsPage();

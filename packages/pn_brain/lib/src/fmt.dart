/// 日期、时长、大小的写法。背夹和手机共用一套说法，别在页面里另写。
library;

const _wd = ['一', '二', '三', '四', '五', '六', '日'];

String _two(int v) => v.toString().padLeft(2, '0');

/// 14:05
String fmtClock(DateTime t) => '${_two(t.hour)}:${_two(t.minute)}';

/// 周四
String fmtWeekday(DateTime t) => '周${_wd[t.weekday - 1]}';

/// 今天、明天、昨天、周五（一周内）、11月26日、2027年1月3日
String fmtDay(DateTime t, DateTime now) {
  final d = DateTime(t.year, t.month, t.day).difference(DateTime(now.year, now.month, now.day)).inHours / 24;
  final days = d.round();
  return switch (days) {
    0 => '今天',
    1 => '明天',
    2 => '后天',
    -1 => '昨天',
    > 2 && < 7 => fmtWeekday(t),
    _ => t.year == now.year ? '${t.month}月${t.day}日' : '${t.year}年${t.month}月${t.day}日',
  };
}

/// 今天 14:05；全天的只写日子
String fmtWhen(DateTime t, DateTime now, {bool allDay = false}) =>
    allDay ? fmtDay(t, now) : '${fmtDay(t, now)} ${fmtClock(t)}';

/// 12:34、1:02:03。录音、播放的计时。
String fmtTimer(Duration d) {
  final s = d.inSeconds;
  return s >= 3600 ? '${s ~/ 3600}:${_two(s ~/ 60 % 60)}:${_two(s % 60)}' : '${_two(s ~/ 60)}:${_two(s % 60)}';
}

/// 32 分钟、1 小时 5 分钟、不到 1 分钟
String fmtSpan(Duration d) {
  final m = d.inMinutes;
  if (m < 1) return '不到 1 分钟';
  if (m < 60) return '$m 分钟';
  return m % 60 == 0 ? '${m ~/ 60} 小时' : '${m ~/ 60} 小时 ${m % 60} 分钟';
}

/// 多久以前：刚刚、5 分钟前、今天 09:12
String fmtAgo(DateTime t, DateTime now) {
  final d = now.difference(t);
  if (d.inMinutes < 1) return '刚刚';
  if (d.inMinutes < 60) return '${d.inMinutes} 分钟前';
  return fmtWhen(t, now);
}

/// 860 KB、12.5 MB、1.2 GB
String fmtKb(int kb) {
  if (kb < 1000) return '$kb KB';
  final mb = kb / 1024;
  if (mb < 1000) return '${mb >= 100 ? mb.round() : mb.toStringAsFixed(1)} MB';
  return '${(mb / 1024).toStringAsFixed(1)} GB';
}

/// AI 写的内容导出、分享、复制时带上的一行（docs/08 第 13 节，国家规定要标）。后一个用在有录音可对的内容上。
const String kAiMark = '由 AI 生成，可能有错';
const String kAiMarkRec = '以上由 AI 生成，可能有错，以录音为准';

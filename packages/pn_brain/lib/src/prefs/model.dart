/// 偏好存盘的样子，和存之前的检查。
library;

import '../api.dart';
import '../ids.dart';
import '../live.dart';
import '../trip/places.dart' show placeFrom, placeJson;

/// 常用词最多几个、一个多长。识别服务收得更多，界面上列不下（和演示版一样）。
const int kWordsMax = 50;
const int _kWordBytes = 48;

const int _kCityBytes = 48;

/// 「出发前多留几分钟」最多留两小时，再多就该改日程了。
const int _kSpareMax = 120;

/// 原声最多留几天，十年。再长就是一直留，填 0。
const int _kKeepMax = 3650;

Map<String, dynamic> prefsJson(Prefs p) => {
  'v': 1,
  'home_city': p.homeCity,
  if (p.office case final o?) 'office': placeJson(o),
  if (p.home case final h?) 'home': placeJson(h),
  'spare_min': p.spareMin,
  'use_dingtalk': p.useDingtalk,
  'use_phone_cal': p.usePhoneCal,
  'todo_writer': p.todoWriter.name,
  'fetch': p.fetch.name,
  'keep_audio_days': p.keepAudioDays,
  'hotwords': p.hotwords,
  'voice': p.voice,
  'send_trace': p.sendTrace,
  'direct_only': p.directOnly,
};

/// 哪一项看不懂，就只有那一项回到默认的。
Prefs prefsFrom(Map<String, dynamic> j) {
  const d = Prefs();
  String s(String key) => j[key] is String ? j[key] as String : '';
  bool b(String key, bool or) => j[key] is bool ? j[key] as bool : or;
  int n(String key, int or) => j[key] is int ? j[key] as int : or;
  final words = j['hotwords'];
  return _tidy(
    Prefs(
      homeCity: s('home_city'),
      office: placeFrom(j['office']),
      home: placeFrom(j['home']),
      spareMin: n('spare_min', d.spareMin),
      useDingtalk: b('use_dingtalk', d.useDingtalk),
      usePhoneCal: b('use_phone_cal', d.usePhoneCal),
      todoWriter: TodoWriter.values.asNameMap()[j['todo_writer']] ?? d.todoWriter,
      fetch: FetchWhen.values.asNameMap()[j['fetch']] ?? d.fetch,
      keepAudioDays: n('keep_audio_days', d.keepAudioDays),
      hotwords: words is List ? words.whereType<String>().toList() : d.hotwords,
      voice: s('voice'),
      sendTrace: b('send_trace', d.sendTrace),
      directOnly: b('direct_only', d.directOnly),
    ),
  );
}

/// 用户改好要存的。办不到、装不下的抛 [BrainError] 说清楚，不悄悄丢掉。
Prefs checkPrefs(Prefs p) {
  if (p.todoWriter == TodoWriter.reminders) {
    throw const BrainError('这台手机还不支持存到「提醒事项」。先选钉钉，或者不另存。', code: 'no_reminders');
  }
  final long = p.hotwords.where((w) => cut(w, _kWordBytes) != cut(w, 1 << 20)).firstOrNull;
  if (long != null) {
    throw BrainError('「${cut(long, 18)}」这个常用词太长了，最多 ${_kWordBytes ~/ 3} 个汉字。删短一点再存。', code: 'too_long');
  }
  final r = _tidy(p);
  if (r.hotwords.length > kWordsMax) {
    throw const BrainError('常用词最多 $kWordsMax 个。先删掉几个用不着的。', code: 'too_many');
  }
  return r;
}

Prefs _tidy(Prefs p) => p.copyWith(
  homeCity: cut(p.homeCity, _kCityBytes),
  spareMin: p.spareMin.clamp(0, _kSpareMax),
  keepAudioDays: p.keepAudioDays.clamp(0, _kKeepMax),
  // 写重了的、空着的不要。
  hotwords: {
    for (final w in p.hotwords)
      if (cut(w, _kWordBytes).isNotEmpty) cut(w, _kWordBytes),
  }.toList(),
);

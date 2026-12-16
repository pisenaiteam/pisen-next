import 'package:pn_brain/pn_brain.dart' show HostCalendar;
import 'package:pn_services/pn_services.dart' show CalEvent, Reply;

import 'native.dart';
import 'perms.dart';

class NativeCalendar implements HostCalendar {
  NativeCalendar(this._native, this._perms);
  final Native _native;
  final Perms _perms;

  @override
  Future<List<CalEvent>?> list(DateTime from, DateTime to) async {
    if (await _perms.status(Perm.calendar) != PermState.granted) return null;
    final rows = await _native.call<List<Object?>>('cal.list', {
      'from': from.millisecondsSinceEpoch,
      'to': to.millisecondsSinceEpoch,
    });
    return [for (final r in rows ?? const []) calEventOf((r! as Map).cast<String, Object?>())]
      ..sort((a, b) => a.start.compareTo(b.start));
  }
}

CalEvent calEventOf(Map<String, Object?> m) {
  DateTime at(String k) => DateTime.fromMillisecondsSinceEpoch(m[k]! as int);
  return CalEvent(
    id: m['id']! as String,
    source: 'phone',
    title: (m['title'] as String?)?.trim() ?? '',
    start: at('start'),
    end: at('end'),
    allDay: m['allDay'] == true,
    place: (m['place'] as String?)?.trim() ?? '',
    organizer: m['organizer'] as String? ?? '',
    people: m['people'] as int? ?? 0,
    joinUrl: findJoinUrl([m['url'], m['place'], m['notes']]),
    myReply: Reply.values.asNameMap()[m['reply']] ?? Reply.none,
    cancelled: m['cancelled'] == true,
  );
}

/// 会议软件的入会链接通常塞在备注里，日历没有专门的字段。按域名认，认不出就返回 null，
/// 不把备注里随便一个网址当成入会链接。备注原文用完就丢，不往上传。
final _meeting = RegExp(
  r'https?://(?:[\w-]+\.)*(?:meeting\.tencent\.com|meeting\.dingtalk\.com|vc\.feishu\.cn|zoom\.us|zoom\.com\.cn|teams\.microsoft\.com|meet\.google\.com|[\w-]+\.webex\.com)/[^\s<>"，。；）)】]+',
  caseSensitive: false,
);

Uri? findJoinUrl(Iterable<Object?> texts) {
  for (final t in texts) {
    final m = t is String ? _meeting.firstMatch(t) : null;
    if (m != null) return Uri.tryParse(m[0]!);
  }
  return null;
}

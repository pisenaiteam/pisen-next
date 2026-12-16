/// 日程上的几条判断：地点去不去得了、链接能不能用来入会、算哪种日程。全是纯函数，不碰状态。
library;

import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart' show EEventKind;

import '../ids.dart';

/* ================= 地点 ================= */

/// 地点栏里写的是不是一个「得出门去」的地方。会议室、线上、网址都不是。
///
/// 地点是人随手填的，拿不准的一律当作不是：少一颗「叫车」，好过叫车去「3 号会议室」。
/// 写了几处的（钉钉会把地点和会议室连在一起），有一处去得了就算。
bool isRealPlace(String place) => place.replaceAll(_url, '、').split(_between).any(_outside);

final _url = RegExp(
  r'(?:[a-z][a-z0-9+.-]*://|www\.)\S+|(?<![\w@])[\w-]+(?:\.[\w-]+)*\.(?:com|cn|net|org|us|io|me)\b\S*',
  caseSensitive: false,
);
final _between = RegExp(r'[、，,;；|/+＋\n]');

/// 线上开的。英文词前后要断开，不然「Zoomlion 大厦」也会中。
final _online = RegExp(
  r'线上|在线|远程|云端|视频会|电话会|网络会|语音会|会议号|会议\s*id|会议链接|入会|腾讯会议|钉钉会议|飞书会议|华为云会议|'
  r'\b(?:zoom|teams|google\s*meet|webex|skype|welink|online|virtual|remote|dial[- ]?in)\b|'
  r'^(?:钉钉|飞书|微信|企业微信|电话|视频|语音|直播)$',
  caseSensitive: false,
);

/// 看到这些字就知道在外面。带「会议室」也算：「××大厦 3 楼会议室」是去得了的。
final _address = RegExp(
  r'[路街道巷弄]\s*\d+|胡同|大厦|广场|机场|航站楼|火车站|高铁站|汽车站|地铁|酒店|宾馆|饭店|餐厅|酒楼|医院|诊所|大学|学院|'
  r'园区|公园|(?:科技|科学|软件|创业|创意|产业|工业|生态|文化|物流)园|商场|商城|购物|剧院|影城|体育馆|体育场|展馆|展览馆|'
  r'博览|博物馆|图书馆|小区|公寓|银行',
);

/// 公司里的一间屋子，地图上搜不到。
final _room = RegExp(
  r'会议[室间厅]|会客[室厅]|接待室|贵宾室|[洽面]谈[室间区]|讨论[室间区]|培训室|教室|报告厅|多功能厅|演播室|直播间|茶水间|休息区|'
  r'样机间|实验室|办公[室区]|工位|前台|大堂|\b(?:meeting\s*|conference\s*|board\s*)?room\b',
  caseSensitive: false,
);

/// 楼号、楼层、房号用的字。整段去掉它们只剩几个字母，就是「3 号楼 502」「B座1203」「12F」「A-301」这种门牌。
final _code = RegExp(r'[\d\s\-#号楼层栋座室区厅门]+');
final _fewLetters = RegExp(r'^[A-Za-z]{0,3}$');

/// 写了等于没写。「公司」「家」也在里面：拿这两个词去搜地图，搜出来的多半是别人家。
final _vague = RegExp(
  r'^(?:待定|未定|待通知|另行通知|tbd|tba|n\.?a\.?|无|暂无|没有|不限|同上|线下|现场|(?:我们?|本|咱)?公司内?|我司|单位|家里?|我家|楼下|附近|老地方)$',
  caseSensitive: false,
);

bool _outside(String part) {
  final s = part.trim();
  if (s.replaceAll(_noise, '').runes.length < 2 || _online.hasMatch(s)) return false;
  if (_address.hasMatch(s)) return true;
  return !_room.hasMatch(s) &&
      !_vague.hasMatch(s) &&
      !(_code.hasMatch(s) && _fewLetters.hasMatch(s.replaceAll(_code, '')));
}

/* ================= 入会链接 ================= */

/// 链接最长留多少。真的入会链接不到 500 个字符，再长多半是塞了别的东西。
const int _kLinkMax = 2000;

/// 会议软件自己的协议。点开只会到那个 App，不会碰别的。
const _meetingSchemes = {'dingtalk', 'wemeet', 'feishu', 'lark', 'zoomus', 'zoommtg', 'msteams'};

/// 外面给的链接先过这一道，过不了就当没有入会链接。链接是对方写的，不能拿它去打开任意东西：
/// 只放行 https 和几家会议软件的协议；`https://钉钉网址@别的网址` 这种骗眼睛的写法也不要。
Uri? safeJoinUrl(Uri? u) {
  if (u == null || '$u'.length > _kLinkMax || u.userInfo.isNotEmpty) return null;
  if (_meetingSchemes.contains(u.scheme)) return u;
  if (u.host.isEmpty) return null;
  if (u.scheme == 'https') return u;
  // 老邀请里还有 http 的。认得出是哪家的就换成 https 打开，认不出的不开。
  return u.scheme == 'http' && _appOf(u) != null ? u.replace(scheme: 'https', port: 443) : null;
}

String? _appOf(Uri u) {
  final h = u.host.toLowerCase();
  bool at(String domain) => h == domain || h.endsWith('.$domain');
  return switch (u.scheme) {
    'dingtalk' => '钉钉',
    'wemeet' => '腾讯会议',
    'feishu' || 'lark' => '飞书',
    'zoomus' || 'zoommtg' => 'Zoom',
    'msteams' => 'Teams',
    _ when at('dingtalk.com') => '钉钉',
    _ when at('meeting.tencent.com') => '腾讯会议',
    _ when at('feishu.cn') || at('larksuite.com') => '飞书',
    _ when at('zoom.us') || at('zoom.com.cn') => 'Zoom',
    _ when at('teams.microsoft.com') || at('teams.live.com') => 'Teams',
    _ when at('webex.com') => 'Webex',
    _ when at('meet.google.com') => 'Google Meet',
    _ => null,
  };
}

/// 认不出是哪家的，统一这么叫。
const String kAnyApp = '会议软件';

/// 链接打开的是哪个软件，写在按钮旁边给人看。
String meetingApp(Uri u) => _appOf(u) ?? kAnyApp;

/// 这是个什么会：「钉钉会议」「腾讯会议」「Zoom 会议」，认不出的写「线上会议」。
String meetingName(Uri u) {
  final app = _appOf(u);
  if (app == null) return '线上会议';
  if (app.endsWith('会议')) return app;
  return RegExp(r'[A-Za-z]$').hasMatch(app) ? '$app 会议' : '$app会议';
}

bool isDingLink(Uri u) => _appOf(u) == '钉钉';

/// 两条链接是不是同一场会。密码、来源这些尾巴各家给的不一样，只看是哪个网址下的哪一间。
String? linkKey(Uri? u) {
  if (u == null) return null;
  if (u.scheme != 'https') return '$u';
  final path = u.path.endsWith('/') ? u.path.substring(0, u.path.length - 1) : u.path;
  // 「/」「/j.php」这种看不出是哪一间，会议号在问号后面。
  final bare = path.isEmpty || path.endsWith('.php');
  return '${u.host.toLowerCase().replaceFirst(RegExp(r'^www\.'), '')}$path${bare ? '?${u.query}' : ''}';
}

/* ================= 标题和种类 ================= */

/// 比标题时去掉空格、标点和「已取消：」这种前缀：同一场会在两个日历里常差一对全角括号。
String titleKey(String title) {
  final t = title.toLowerCase().replaceFirst(_cancelMark, '').replaceAll(_noise, '');
  return t.isEmpty ? title.trim() : t;
}

final _cancelMark = RegExp(r'^\s*(?:已取消|取消|cancell?ed)\s*[:：]\s*', caseSensitive: false);
final _noise = RegExp(r'[\s\p{P}\p{S}]+', unicode: true);

final _travel = RegExp(r'航班|飞机|机票|登机|高铁|动车|火车|列车|出差|差旅');

/// 背夹那一行配什么图标。
EEventKind eventKind(String title, {required bool join, required bool place}) {
  if (_travel.hasMatch(title)) return EEventKind.travel;
  if (join) return EEventKind.online;
  return place ? EEventKind.place : EEventKind.other;
}

/* ================= 字 ================= */

/// 外面来的字：换行和连着的空格并成一个，去掉控制符、看不见的字和改变书写方向的字
/// （后者能让「exe.txt」显示成「txt.exe」），最多留 [max] 个字。
String tidy(String s, int max) {
  final t = s.replaceAll(_hidden, '').replaceAll(RegExp(r'[\x00-\x1f\x7f-\x9f\s]+'), ' ').trim();
  final r = t.runes;
  return r.length <= max ? t : '${String.fromCharCodes(r.take(max - 1)).trimRight()}…';
}

final _hidden = RegExp('[\u200b\u200e\u200f\u202a-\u202e\u2060-\u2069\ufeff]');

/// 截到 [max] 个字节以内，截过的补「…」。[tail] 是不能被截掉的尾巴：「×× 14:30 开始」里要紧的是时间。
String fit(String s, int max, {String tail = ''}) {
  final room = max - utf8.encode(tail).length;
  final t = cut(s, room);
  if (utf8.encode(s.trim()).length <= room) return '$t$tail';
  return '${cut(s, room - 3)}…$tail';
}

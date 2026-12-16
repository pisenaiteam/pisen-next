/// 地点：日程里写的地点像不像一个真地方、搜出来的几条认哪一条、离多远。
/// 地点文字和搜索结果都来自外面：只当数据用，长度和坐标先检查。
library;

import 'dart:math';

import 'package:pn_services/pn_services.dart';

import '../plan/rules.dart' show isRealPlace;
import 'cities.dart';
import 'util.dart';

/// 搜出来的几条隔得这么近，就当成同一个地方：一个园区的几个门、几栋楼。待样机定。
const int kSamePlaceM = 800;

/// 离市中心这么近，就算人在那个城市。大城市从中心到边上有五六十公里。待样机定。
const int kInCityM = 80 * 1000;

/// 认不准时给人挑几个。背夹上一张卡最多 4 颗小标签，留一颗给别的条件。
const int kMaxChoices = 3;

/// 日程地点最多看这么多字，再长的多半是贴进来的说明。
const int _kMaxPlaceChars = 60;

/// 「公司」「家」不用搜，用偏好里填的常用地点。
const Set<String> kOfficeWords = {'公司', '办公室', '我司', '本部', '单位', '公司总部'};
const Set<String> kHomeWords = {'家', '家里', '我家'};

bool isUsual(String words) => kOfficeWords.contains(words) || kHomeWords.contains(words);

/// 两点的直线距离，米。
double metersBetween(Place a, Place b) {
  double rad(double d) => d * pi / 180;
  final h =
      pow(sin(rad(b.lat - a.lat) / 2), 2) +
      cos(rad(a.lat)) * cos(rad(b.lat)) * pow(sin(rad(b.lng - a.lng) / 2), 2);
  return 2 * 6371000 * asin(min(1, sqrt(h)));
}

/// 一个点在哪个城市：离谁的市中心最近就算谁的。都在 [kInCityM] 以外返回空，不硬猜。
String cityNear(Place p) {
  var best = '', least = kInCityM.toDouble();
  for (final name in kCities.keys) {
    final d = metersBetween(p, cityPoint(name)!);
    if (d < least) (best, least) = (name, d);
  }
  return best;
}

bool placeOk(Place p) =>
    p.name.trim().isNotEmpty && p.lat.isFinite && p.lng.isFinite && p.lat.abs() <= 90 && p.lng.abs() <= 180;

Map<String, dynamic> placeJson(Place p) => {
  'name': p.name,
  'lat': p.lat,
  'lng': p.lng,
  if (p.address.isNotEmpty) 'addr': p.address,
  if (p.city.isNotEmpty) 'city': p.city,
  'id': ?p.id,
  if (p.crs != 'gcj02') 'crs': p.crs,
};

Place? placeFrom(Object? v) {
  final m = mapOf(v);
  final lat = m?['lat'], lng = m?['lng'];
  if (m == null || lat is! num || lng is! num) return null;
  final p = Place(
    strOf(m['name']),
    lat.toDouble(),
    lng.toDouble(),
    address: strOf(m['addr']),
    city: strOf(m['city']),
    id: strOrNull(m['id']),
    crs: strOrNull(m['crs']) ?? 'gcj02',
  );
  return placeOk(p) ? p : null;
}

final _url = RegExp(r'[A-Za-z][A-Za-z0-9+.-]*://\S+|www\.\S+');
final _between = RegExp(r'[、，,;；|/+＋]');
final _room = RegExp(
  r'[A-Za-z]?\d{1,4}\s*(号?会议室|号?洽谈室|号?培训室|室|号?房间|号房)|'
  r'([大中小]|第?[一二三四五六七八九十\d]+号?)?(会议室|洽谈室|会客室|培训室|多功能厅|报告厅|路演厅|包间|包厢|包房|雅间|卡座)|'
  r'([Bb负地下]*\d{1,3}|[负地下]*[一二三四五六七八九十]{1,3})\s*(楼|层|[Ff](?![A-Za-z]))|'
  r'(前台|大堂|门口|工位|靠窗.{0,3})$',
);
final _block = RegExp(r'[A-Za-z]?\d*\s*(号楼|栋|座|幢|单元|号)|(^|\s)[A-Za-z]?\d{1,4}(?=\s|$)');

/// 说了等于没说的地点，搜出来的只会是随便哪一家。
const _vague = {
  '待定', '园区', '食堂', '餐厅', '咖啡厅', '停车场', '酒店', '机场', '高铁站', '火车站', //
  '客户公司', '客户处', '客户那边', '对方公司', '对方办公室',
};
final _bracket = RegExp(r'（[^（）]*）|\([^()]*\)|【[^【】]*】|\[[^\[\]]*\]');

/// 括号里写的是哪家分店、哪个校区，认地点要用上。「（3 楼，到了打我电话）」这种说明不算。
final _branch = RegExp(r'[（(【\[]\s*([^（）()【】\[\]]{1,12}(?:店|校区|院区|分院|分馆|园区|厂区|广场|大厦|中心|城))\s*[）)】\]]');
final _edge = RegExp(r'^[\s·:：\-—@]+|[\s·:：\-—]+$');

/// 日程里的地点文字 → 拿去搜的字。线上会议、只写了会议室、只写了城市的返回 null：拿去搜只会搜出一个不相干的地址。
/// 写了几处的，是不是「得出门去」的地方由日程那边判断，两边说法才一致。
String? placeWords(String raw) {
  final s = raw.replaceAll(_url, '、').replaceAll(RegExp(r'[\x00-\x1f\x7f]+'), '、').trim();
  final text = String.fromCharCodes(s.runes.take(_kMaxPlaceChars));
  if (isUsual(text)) return text;
  // 括号里的逗号不是在写第二个地方，别从那儿劈开。
  final whole = text.replaceAllMapped(_bracket, (m) => m[0]!.replaceAll(_between, ' '));
  final parts = [
    for (final p in whole.split(_between))
      if (isRealPlace(p)) ?_clean(p),
  ];
  return parts.isEmpty ? null : parts.join(' ');
}

/// 括号里的说明不要；写了分店的「鹿港小镇（福田店）二楼靠窗」，只留店名和分店。
String? _clean(String part) {
  final branch = _branch.firstMatch(part),
      shop = branch == null ? null : _core(part.substring(0, branch.start));
  if (shop != null) return '$shop（${branch![1]}）';
  final open = part.replaceAll(_bracket, ' ').trim();
  return _core(open.length >= 2 ? open : part);
}

/// 去掉会议室、楼层。剩下的认不出是哪里就返回 null。
String? _core(String text) {
  final s = text.replaceAll(_room, ' ').replaceAll(RegExp(r'\s+'), ' ').replaceAll(_edge, '').trim();
  final core = s.replaceAll(_block, '').trim();
  final letters = RegExp(r'[A-Za-z]|\p{Script=Han}', unicode: true).allMatches(core).length;
  // 只有城市名，够用来查机票，不够用来叫车。
  return letters < 2 || _vague.contains(core) || kCities.containsKey(bareCity(s)) ? null : s;
}

String _norm(String s) => s.toLowerCase().replaceAll(RegExp(r'''[\s·・,，.。()（）\[\]【】\-—_/|、'"“”#]+'''), '');

/// 名字对得上：一个包着另一个，或者地址里写着。
bool _like(String q, Place p) {
  final n = _norm(p.name);
  return n.contains(q) || (n.length >= 3 && q.contains(n)) || _norm(p.address).contains(q);
}

/// 搜出来的结果里认哪一个：[one] 是认准的；[many] 是好几个都像，要人来挑；都空 = 没找到对得上名字的。
/// 歧义时不猜：猜错了车会开到另一个地方去。
({Place? one, List<Place> many}) pickPlace(String words, List<Place> results) {
  // 写了分店的「鹿港小镇（福田店）」：先按店名找，再看哪一家对得上括号里的。
  final branch = _norm(_branch.firstMatch(words)?.group(1) ?? '');
  final q = _norm(branch.isEmpty ? words : words.replaceAll(_branch, ''));
  final named = results.where((p) => placeOk(p) && _like(q, p)).toList();
  final best = [
    if (branch.isNotEmpty) named.where((p) => _norm('${p.name}${p.address}').contains(branch)),
    named.where((p) => _norm(p.name) == q),
    named,
  ].firstWhere((l) => l.isNotEmpty, orElse: () => const []);
  final apart = <Place>[];
  for (final p in best) {
    if (apart.every((x) => metersBetween(x, p) > kSamePlaceM)) apart.add(p);
  }
  return switch (apart.length) {
    0 => (one: null, many: const []),
    1 => (one: apart.first, many: const []),
    _ => (one: null, many: apart.take(kMaxChoices).toList()),
  };
}

/// 已经认准了位置（人挑过、另一家地图查到的），在这一家的结果里找同一处：名字要对得上，离得也要近。
Place? sameSpot(Place at, List<Place> results) {
  final q = _norm(at.name);
  final ok = results.where((p) => placeOk(p) && _like(q, p) && metersBetween(p, at) <= kSamePlaceM).toList();
  if (ok.isEmpty) return null;
  return ok.reduce((a, b) => metersBetween(a, at) <= metersBetween(b, at) ? a : b);
}

/// 挑地点时怎么写：同名的几家，名字里多半带着分店；不带的补上地址。
String choiceLabel(Place p, List<Place> all) {
  final twin = all.where((x) => x.name == p.name).length > 1;
  return twin && p.address.isNotEmpty ? '${p.name} · ${p.address}' : p.name;
}

/// 接着说的短句：叫车那一屏开着时的「取消」「晚十分钟再叫」「到哪了」，刚问完日程、机票时的「那明天呢」「只看直飞」。
///
/// 单看这几个字听不出在说什么，「取消」还会被当成「算了」，所以不放进 rules.dart 的表里。说的是哪辆车，看背夹按住说话时
/// 带来的 act_id（docs/07 §4）；接的是哪一问，看上一句的回答。都对不上就返回 null，照平常的听。
library;

import 'package:pn_protocol/pn_protocol.dart' show ERideSt;

import 'intent.dart';
import 'rules.dart';
import 'when.dart';

/// 再长就不是接话，是在说一件新的事了。
const _longest = 20;

/// 单子已经在滴滴那边了：取消可能要付钱，时间、地方也改不了。
const kPlaced = {ERideSt.submit, ERideSt.match, ERideSt.called, ERideSt.arrived, ERideSt.unknown};

/// 比价那一屏叫什么（固件 pn_overlay_t 的名字，`ai_begin.page`）。
const kPricePage = 'PRICE';

/// 光说「下午的」，没说哪天。机票只能按哪天查，不能当成今天。
bool partOnly(String words) => RegExp(r'^(?:早上|早晨|上午|中午|下午|傍晚|晚上|夜里|凌晨)的?$').hasMatch(words);

String _bare(String heard) => tidy(heard.trim().replaceFirst(RegExp(r'[？?\s]+$'), ''));

List<Intent>? follow(String heard, Scene s) {
  final t = _bare(heard);
  if (t.isEmpty || t.length > _longest) return null;
  final i = aboutRide(heard, s) ?? _otherRide(t, s) ?? _sameAsk(t, s);
  return i == null ? null : [i];
}

/* ---------------- 眼前这辆车 ---------------- */

final _drop = RegExp(r'^(?:取消(?:掉|了|订单|行程|这[个单趟])?|不要了?|不用了?|算了|(?:先不|不想?)[叫坐打去走]了?|退(?:掉|了)?)$');
final _where = RegExp(
  r'^(?:现在|他|她|师傅|司机|车)?(?:到哪[里儿]?了?|在哪[里儿]?|[还要有]{0,3}(?:多久|几分钟)(?:能|才|会)?(?:到|来|走)?|[来到]了(?:吗|没有?)|多少钱|贵不贵|什么车|车牌号?(?:是)?(?:多少|什么)?)$',
);

/// 取消它、问它。对着叫车卡说的也要先过这里：那边只认改条件，「车到哪了」会被当成改去「哪了」。
Intent? aboutRide(String heard, Scene s) {
  final r = s.ride, t = _bare(heard);
  if (r == null || r.st == ERideSt.none || r.st == ERideSt.cancelled) return null;
  // 上一句正等着他按确认，「算了」说的是那一句。
  if (!s.asking && _drop.hasMatch(t)) return const DropRide();
  return _where.hasMatch(t) ? const AskRide() : null;
}

final _delay = RegExp(r'^(?:再|那就?|就)?(?:晚|推迟|推后|延后|迟)(.{1,8}?)(?:再?(?:叫车?|打车|走|出发|去|说|提醒我?))?$');
final _moved = RegExp('^(?:那就?|就|还是)?(?:改[到成为]?|[推等]到|推迟到)?');
final _go = RegExp(r'^(?:[再就才]?(?:叫(?:车|我)?|打车|走|出发|去|说|来|提醒我?(?:一下)?))?$');
final _toPlace = RegExp(
  r'^(?:不去.{1,12}?了?[，,]?)?(?:那就?|就|还是)?(?:[改换][成到为]?)?去(.{2,24})$|^(?:目的地|地址|地方)?[改换][成到为](.{2,24})$',
);
final _notPlace = RegExp('^(?:吃|买|接|送|见|开|看|拿|取|找|上班|下班)|快车|专车|出租|优享|豪华|舒适|经济|拼车|特惠');

/// 还没叫上的时候换时间、换地方。
Intent? _otherRide(String t, Scene s) {
  final r = s.ride;
  if (r == null || !kPlaced.contains(r.st) && !_waiting.contains(r.st)) return null;
  final w = _later(t, s), m = w == null ? _toPlace.firstMatch(t) : null;
  final to = (m?[1] ?? m?[2] ?? '').replaceFirst(RegExp(r'[了的]$'), '');
  if (w == null && (to.length < 2 || _notPlace.hasMatch(to) || parseWhen(to, s.said) != null)) return null;
  if (kPlaced.contains(r.st)) {
    return const SmallTalk('车已经叫了，这里改不了。要换时间、换地方，先说「取消叫车」再重新叫。');
  }
  return w == null ? CallRide(dest: to) : CallRide(time: w, later: true);
}

const _waiting = {ERideSt.estimate, ERideSt.expired, ERideSt.phone};

/// 「晚十分钟再叫」「等会儿再说」「改到八点」。后面还跟着别的事就不是在说这辆车。
When? _later(String t, Scene s) {
  final long = _delay.firstMatch(t)?[1];
  if (long != null && delayOf(long, s.said) != null) return parseWhen('过$long后', s.said);
  final w = parseWhen(t.replaceFirst(_moved, ''), s.said);
  return w?.at == null || w!.many || !_go.hasMatch(w.rest) ? null : w;
}

/* ---------------- 上一句问的 ---------------- */

final _andThen = RegExp(r'^(?:那么?|再|还有|换成?|改成?|看看?|查查?|问问?)+|的?(?:呢|有吗|有没有|有什么|怎么样)$|^的$');
final _direct = RegExp(r'^(?:有没有|只|就|有|要|看)*直飞的?$|^不(?:要)?(?:转机|中转|经停)的?$');
final _anyFlight = RegExp(r'^不[限要用管]直飞的?$|^(?:转机|中转|经停)的?也?(?:行|可以)$');
final _there = RegExp(r'^(?:飞?[去到]|飞)((?:(?!的|直飞)[一-鿿]){2,5}?)的?(?:机票|航班|票)?$');

/// 「那明天呢」「周五的」：日子换了，问的还是上一句那件事。机票还能换城市、只看直飞。
Intent? _sameAsk(String t, Scene s) {
  if (s.topic.isEmpty) return null;
  final span = spanAsked(t, s.said), left = (span?.rest ?? t).replaceAll(_andThen, '');
  if (s.topic != kFlights) {
    if (span == null || left.isNotEmpty) return null;
    return s.topic == kTodos ? AskTodos(span) : AskAgenda(span);
  }
  final to = _there.firstMatch(left)?[1] ?? '';
  final direct = _direct.hasMatch(left)
      ? true
      : _anyFlight.hasMatch(left)
      ? false
      : null;
  if (left.isNotEmpty && to.isEmpty && direct == null) return null;
  final day = partOnly(t.replaceAll(_andThen, '')) ? null : span?.from;
  return day == null && left.isEmpty ? null : AskPrice(to: to, day: day, direct: direct, more: true);
}

// 由 protocol/gen.py 从 protocol/protocol.json 生成，不要手改。
// ignore_for_file: constant_identifier_names, camel_case_types, unused_element

const int kProtoVersion = 1;

abstract final class Lim {
  static const int ctlMax = 8192;
  static const int idMax = 32;
  static const int titleMax = 120;
  static const int bodyMax = 360;
  static const int lineMax = 240;
  static const int eventsMax = 96;
  static const int todosMax = 300;
  static const int cardsMax = 24;
  static const int talkMax = 30;
  static const int chipsMax = 4;
  static const int actsMax = 3;
  static const int flightsMax = 3;
  static const int recMax = 500;
  static const int recSegMs = 60000;
  static const int recLimitMs = 14400000;
  static const int voiceMaxMs = 60000;
  static const int opusFrameMs = 60;
  static const int xferWindow = 65536;
  static const int rspTimeoutMs = 3000;
  static const int rspRetry = 2;
  static const int dedupeRing = 32;
  static const int bindTokenTtlS = 300;
  static const int pairWindowS = 180;
  static const int swapWindowS = 60;
  static const int wifiMax = 5;
  static const int callLinesMax = 60;
}

abstract final class ClipErr {
  /// 不是合法的 JSON
  static const String badJson = 'bad_json';
  /// 没有这个操作
  static const String badOp = 'bad_op';
  /// 缺字段或字段不对，冒号后面是字段名
  static const String badField = 'bad_field';
  /// 太长
  static const String tooBig = 'too_big';
  /// 还没通过会话校验
  static const String noSession = 'no_session';
  /// 还没绑定
  static const String notBound = 'not_bound';
  /// 这条通道不允许
  static const String denied = 'denied';
  /// 正在忙别的
  static const String busy = 'busy';
  /// 没有这条
  static const String notFound = 'not_found';
  /// 空间不够
  static const String noSpace = 'no_space';
  /// 录音盘不可用
  static const String noMedia = 'no_media';
  /// 电量太低
  static const String lowBatt = 'low_batt';
  /// 正在录音
  static const String recording = 'recording';
  /// 正在通话
  static const String inCall = 'in_call';
  /// 过期了
  static const String expired = 'expired';
  /// 签名不对
  static const String badSig = 'bad_sig';
  /// 校验不对
  static const String badHash = 'bad_hash';
  /// 这台机器没有这个能力
  static const String notSupported = 'not_supported';
  /// 要在背夹上确认
  static const String needScreen = 'need_screen';
  /// 用户取消了
  static const String cancelled = 'cancelled';
  /// 读写失败
  static const String io = 'io';
  /// 超时
  static const String timeout = 'timeout';
  /// 内部错误
  static const String internal = 'internal';
}

const Map<String, String> kCapNames = {'sd': '录音盘能用', 'screen': '屏能用', 'touch': '触摸能用', 'nfc': 'NFC 能用', 'mic': '麦克风能用', 'spk': '喇叭能用', 'wifi': 'Wi-Fi 能用', 'ancs': 'iPhone 通知能用', 'lan': '支持局域网直连', 'usb_drive': '支持电脑只读取录音', 'sleep_light': '轻睡已打开', 'sleep_deep': '深睡已打开', 'local_issuer': '允许手机自己当签发方'};

int _i(dynamic v) => v is num ? v.toInt() : 0;
double _d(dynamic v) => v is num ? v.toDouble() : 0;
bool _b(dynamic v) => v == true;
String _s(dynamic v) => v is String ? v : '';
Map<String, dynamic> _m(dynamic v) => v is Map ? v.cast<String, dynamic>() : const {};
List<T> _l<T>(dynamic v, T Function(dynamic) f) => v is List ? v.map(f).toList() : <T>[];

enum EPlatform {
  other('other'), ios('ios'), android('android'), macos('macos'), cloud('cloud'), factory('factory');
  const EPlatform(this.wire);
  final String wire;
  static EPlatform parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EEventKind {
  other('other'), online('online'), place('place'), travel('travel');
  const EEventKind(this.wire);
  final String wire;
  static EEventKind parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EResp {
  none('none'), accepted('accepted'), declined('declined'), tentative('tentative');
  const EResp(this.wire);
  final String wire;
  static EResp parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ETodoState {
  open('open'), done('done'), dismissed('dismissed'), deleted('deleted');
  const ETodoState(this.wire);
  final String wire;
  static ETodoState parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ERepeat {
  none('none'), daily('daily'), workday('workday'), weekly('weekly'), monthly('monthly');
  const ERepeat(this.wire);
  final String wire;
  static ERepeat parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ESrcType {
  manual('manual'), calendar('calendar'), minutes('minutes'), voice('voice'), call('call'), dingtalk('dingtalk'), reminder('reminder'), message('message');
  const ESrcType(this.wire);
  final String wire;
  static ESrcType parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EActionType {
  none('none'), join('join'), record('record'), ride('ride'), navigate('navigate'), callback('callback'), price('price'), openPhone('open_phone'), badge('badge'), openRec('open_rec'), openTodo('open_todo'), todoDone('todo_done'), todoLater('todo_later'), wifi('wifi'), ota('ota');
  const EActionType(this.wire);
  final String wire;
  static EActionType parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECardKind {
  info('info'), join('join'), ride('ride'), price('price'), todo('todo'), call('call'), resume('resume'), ota('ota'), storage('storage');
  const ECardKind(this.wire);
  final String wire;
  static ECardKind parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECardState {
  pending('pending'), shown('shown'), done('done'), skipped('skipped'), expired('expired'), withdrawn('withdrawn');
  const ECardState(this.wire);
  final String wire;
  static ECardState parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECardKey {
  later('later'), yes('yes'), no('no'), expire('expire'), chip('chip');
  const ECardKey(this.wire);
  final String wire;
  static ECardKey parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EVia {
  key('key'), touch('touch'), voice('voice'), auto('auto');
  const EVia(this.wire);
  final String wire;
  static EVia parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EActSt {
  accepted('accepted'), running('running'), handedOff('handed_off'), submitted('submitted'), success('success'), unknown('unknown'), failed('failed'), needPhone('need_phone'), needConfirm('need_confirm');
  const EActSt(this.wire);
  final String wire;
  static EActSt parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ERun {
  none('none'), dingJoin('ding_join'), dingAccept('ding_accept'), dingDecline('ding_decline'), rideEstimate('ride_estimate'), rideOrder('ride_order'), rideCancel('ride_cancel'), rideOpen('ride_open'), rideCheck('ride_check'), priceQuery('price_query'), pricePick('price_pick'), nav('nav'), callback('callback'), openPhone('open_phone'), resumeDo('resume_do'), resumeDrop('resume_drop'), recRetry('rec_retry');
  const ERun(this.wire);
  final String wire;
  static ERun parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ERideSt {
  none('none'), estimate('estimate'), expired('expired'), submit('submit'), match('match'), called('called'), arrived('arrived'), trip('trip'), pay('pay'), cancelled('cancelled'), unknown('unknown'), phone('phone');
  const ERideSt(this.wire);
  final String wire;
  static ERideSt parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EPriceSt {
  none('none'), querying('querying'), ready('ready'), partial('partial'), empty('empty'), handed('handed'), expired('expired');
  const EPriceSt(this.wire);
  final String wire;
  static EPriceSt parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ETalkWho {
  ai('ai'), me('me'), sys('sys');
  const ETalkWho(this.wire);
  final String wire;
  static ETalkWho parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EAiPhase {
  thinking('thinking'), partial('partial'), result('result'), fail('fail'), needConfirm('need_confirm');
  const EAiPhase(this.wire);
  final String wire;
  static EAiPhase parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EVoiceKind {
  ask('ask'), note('note'), edit('edit'), memo('memo'), listen('listen'), callNote('call_note'), caption('caption');
  const EVoiceKind(this.wire);
  final String wire;
  static EVoiceKind parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EPokeWhy {
  calRefresh('cal_refresh'), ridePoll('ride_poll'), meetingCheck('meeting_check'), upload('upload'), time('time'), card('card');
  const EPokeWhy(this.wire);
  final String wire;
  static EPokeWhy parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ERecKind {
  meeting('meeting'), memo('memo'), chat('chat'), call('call');
  const ERecKind(this.wire);
  final String wire;
  static ERecKind parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ERecState {
  recording('recording'), saved('saved'), uploading('uploading'), transcribing('transcribing'), summarizing('summarizing'), ready('ready'), failed('failed'), trashed('trashed'), deleted('deleted');
  const ERecState(this.wire);
  final String wire;
  static ERecState parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ERecEnd {
  user('user'), storageFull('storage_full'), lowBatt('low_batt'), thermal('thermal'), limit('limit'), powerLoss('power_loss'), powerOff('power_off'), unbind('unbind'), error('error');
  const ERecEnd(this.wire);
  final String wire;
  static ERecEnd parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ERecDo {
  start('start'), stop('stop'), mark('mark'), cancel('cancel');
  const ERecDo(this.wire);
  final String wire;
  static ERecDo parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EMarkKind {
  mark('mark'), note('note'), gap('gap'), pause('pause'), resume('resume'), call('call');
  const EMarkKind(this.wire);
  final String wire;
  static EMarkKind parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EAudioWhere {
  clip('clip'), both('both'), phone('phone'), none('none');
  const EAudioWhere(this.wire);
  final String wire;
  static EAudioWhere parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EFsKind {
  rec('rec'), memo('memo'), call('call'), export('export'), log('log'), trash('trash');
  const EFsKind(this.wire);
  final String wire;
  static EFsKind parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EFsState {
  ok('ok'), off('off'), busy('busy'), usb('usb'), fault('fault'), none('none');
  const EFsState(this.wire);
  final String wire;
  static EFsState parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EXferSrc {
  rec('rec'), memo('memo'), call('call'), export('export'), log('log'), trash('trash'), crash('crash');
  const EXferSrc(this.wire);
  final String wire;
  static EXferSrc parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EOtaTarget {
  p4('p4'), c6('c6'), res('res');
  const EOtaTarget(this.wire);
  final String wire;
  static EOtaTarget parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EOtaSt {
  idle('idle'), receiving('receiving'), verifying('verifying'), ready('ready'), applying('applying'), trial('trial'), done('done'), failed('failed');
  const EOtaSt(this.wire);
  final String wire;
  static EOtaSt parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EWifiSt {
  off('off'), idle('idle'), connecting('connecting'), up('up'), failed('failed');
  const EWifiSt(this.wire);
  final String wire;
  static EWifiSt parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECallBackend {
  none('none'), ancs('ancs'), phone('phone'), relay('relay'), sim('sim');
  const ECallBackend(this.wire);
  final String wire;
  static ECallBackend parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECallPhase {
  idle('idle'), ringing('ringing'), handoff('handoff'), ai('ai'), owner('owner'), ended('ended');
  const ECallPhase(this.wire);
  final String wire;
  static ECallPhase parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECallBy {
  none('none'), owner('owner'), ai('ai');
  const ECallBy(this.wire);
  final String wire;
  static ECallBy parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECallReason {
  none('none'), remote('remote'), local('local'), rejected('rejected'), missed('missed'), handedOver('handed_over'), lost('lost'), guess('guess');
  const ECallReason(this.wire);
  final String wire;
  static ECallReason parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECallWho {
  peer('peer'), ai('ai'), owner('owner');
  const ECallWho(this.wire);
  final String wire;
  static ECallWho parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECallCmd {
  none('none'), answer('answer'), reject('reject'), handoff('handoff'), hangup('hangup'), takeover('takeover'), say('say'), mode('mode'), listen('listen'), silence('silence'), note('note'), callback('callback'), todoAccept('todo_accept'), dismiss('dismiss'), speaker('speaker');
  const ECallCmd(this.wire);
  final String wire;
  static ECallCmd parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ECallWhen {
  never('never'), busy('busy'), always('always');
  const ECallWhen(this.wire);
  final String wire;
  static ECallWhen parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EPlayKind {
  reply('reply'), call('call'), rec('rec'), tone('tone');
  const EPlayKind(this.wire);
  final String wire;
  static EPlayKind parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EPlaySt {
  started('started'), done('done'), stopped('stopped'), failed('failed');
  const EPlaySt(this.wire);
  final String wire;
  static EPlaySt parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EDiagSt {
  none('none'), pass('pass'), fail('fail'), absent('absent'), skip('skip'), human('human'), running('running');
  const EDiagSt(this.wire);
  final String wire;
  static EDiagSt parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EDiagSuite {
  quick('quick'), full('full'), factory('factory'), audio('audio'), display('display'), radio('radio'), storage('storage'), chain('chain'), aging('aging');
  const EDiagSuite(this.wire);
  final String wire;
  static EDiagSuite parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ELayer {
  none('none'), hardware('hardware'), firmware('firmware'), link('link'), app('app'), network('network'), cloud('cloud'), config('config'), user('user');
  const ELayer(this.wire);
  final String wire;
  static ELayer parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EBindSt {
  unbound('unbound'), pending('pending'), bound('bound'), unbinding('unbinding');
  const EBindSt(this.wire);
  final String wire;
  static EBindSt parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EEndedWhy {
  none('none'), unbind('unbind'), reset('reset');
  const EEndedWhy(this.wire);
  final String wire;
  static EEndedWhy parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EBootWhy {
  powerOn('power_on'), wakeDeep('wake_deep'), soft('soft'), panic('panic'), wdt('wdt'), brownout('brownout'), ota('ota');
  const EBootWhy(this.wire);
  final String wire;
  static EBootWhy parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum ELanSt {
  off('off'), ready('ready');
  const ELanSt(this.wire);
  final String wire;
  static ELanSt parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

enum EUsbMode {
  normal('normal'), drive('drive');
  const EUsbMode(this.wire);
  final String wire;
  static EUsbMode parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);
}

/// 各类数据的版本号。App 据此决定补发哪些。
class ClipRevs {
  final int cal;
  final int todo;
  final int set;
  final int badge;
  final int call;
  const ClipRevs({required this.cal, required this.todo, required this.set, required this.badge, required this.call});
  factory ClipRevs.fromJson(Map<String, dynamic> j) => ClipRevs(cal: _i(j['cal']), todo: _i(j['todo']), set: _i(j['set']), badge: _i(j['badge']), call: _i(j['call']));
  Map<String, dynamic> toJson() => {'cal': cal, 'todo': todo, 'set': set, 'badge': badge, 'call': call};
  ClipRevs copyWith({int? cal, int? todo, int? set, int? badge, int? call}) => ClipRevs(cal: cal ?? this.cal, todo: todo ?? this.todo, set: set ?? this.set, badge: badge ?? this.badge, call: call ?? this.call);
}

/// 一条待办从哪来。
class TodoSrc {
  final ESrcType type;
  /// 来源对象，写法 meeting:<id> call:<序号> memo:<id> cal:<id>
  final String? ref;
  /// 在录音里的位置
  final int? atMs;
  final String? who;
  const TodoSrc({required this.type, this.ref, this.atMs, this.who});
  factory TodoSrc.fromJson(Map<String, dynamic> j) => TodoSrc(type: ESrcType.parse(_s(j['type'])), ref: j['ref'] == null ? null : _s(j['ref']), atMs: j['at_ms'] == null ? null : _i(j['at_ms']), who: j['who'] == null ? null : _s(j['who']));
  Map<String, dynamic> toJson() => {'type': type.wire, if (ref != null) 'ref': ref, if (atMs != null) 'at_ms': atMs, if (who != null) 'who': who};
  TodoSrc copyWith({ESrcType? type, String? ref, int? atMs, String? who}) => TodoSrc(type: type ?? this.type, ref: ref ?? this.ref, atMs: atMs ?? this.atMs, who: who ?? this.who);
}

/// 一条日程、待办或 AI 结果能触发的动作。
class ClipAction {
  final EActionType type;
  /// 按钮上的字
  final String? label;
  /// open_phone 的取值见 docs/02-协议.md 第 13 节
  final String? arg;
  const ClipAction({required this.type, this.label, this.arg});
  factory ClipAction.fromJson(Map<String, dynamic> j) => ClipAction(type: EActionType.parse(_s(j['type'])), label: j['label'] == null ? null : _s(j['label']), arg: j['arg'] == null ? null : _s(j['arg']));
  Map<String, dynamic> toJson() => {'type': type.wire, if (label != null) 'label': label, if (arg != null) 'arg': arg};
  ClipAction copyWith({EActionType? type, String? label, String? arg}) => ClipAction(type: type ?? this.type, label: label ?? this.label, arg: arg ?? this.arg);
}

/// 日程。永远以日历为准，背夹只读。id 由 App 生成（外部编号的短哈希），外部编号只留在 App。
class ClipEvent {
  final String id;
  final String title;
  final int start;
  final int end;
  final bool? allDay;
  final EEventKind? kind;
  final String? place;
  /// 参加人数
  final int? people;
  /// 发起人
  final String? who;
  final EResp? resp;
  /// 手机上有入会链接
  final bool? join;
  final bool? cancelled;
  /// 助理替它做到哪一步了，优先显示
  final String? hint;
  final ClipAction? act;
  /// 有地点、值得叫车
  final bool? ride;
  /// 收过名片的人
  final String? met;
  const ClipEvent({required this.id, required this.title, required this.start, required this.end, this.allDay, this.kind, this.place, this.people, this.who, this.resp, this.join, this.cancelled, this.hint, this.act, this.ride, this.met});
  factory ClipEvent.fromJson(Map<String, dynamic> j) => ClipEvent(id: _s(j['id']), title: _s(j['title']), start: _i(j['start']), end: _i(j['end']), allDay: j['all_day'] == null ? null : _b(j['all_day']), kind: j['kind'] == null ? null : EEventKind.parse(_s(j['kind'])), place: j['place'] == null ? null : _s(j['place']), people: j['people'] == null ? null : _i(j['people']), who: j['who'] == null ? null : _s(j['who']), resp: j['resp'] == null ? null : EResp.parse(_s(j['resp'])), join: j['join'] == null ? null : _b(j['join']), cancelled: j['cancelled'] == null ? null : _b(j['cancelled']), hint: j['hint'] == null ? null : _s(j['hint']), act: j['act'] == null ? null : ClipAction.fromJson(_m(j['act'])), ride: j['ride'] == null ? null : _b(j['ride']), met: j['met'] == null ? null : _s(j['met']));
  Map<String, dynamic> toJson() => {'id': id, 'title': title, 'start': start, 'end': end, if (allDay != null) 'all_day': allDay, if (kind != null) 'kind': kind!.wire, if (place != null) 'place': place, if (people != null) 'people': people, if (who != null) 'who': who, if (resp != null) 'resp': resp!.wire, if (join != null) 'join': join, if (cancelled != null) 'cancelled': cancelled, if (hint != null) 'hint': hint, if (act != null) 'act': act!.toJson(), if (ride != null) 'ride': ride, if (met != null) 'met': met};
  ClipEvent copyWith({String? id, String? title, int? start, int? end, bool? allDay, EEventKind? kind, String? place, int? people, String? who, EResp? resp, bool? join, bool? cancelled, String? hint, ClipAction? act, bool? ride, String? met}) => ClipEvent(id: id ?? this.id, title: title ?? this.title, start: start ?? this.start, end: end ?? this.end, allDay: allDay ?? this.allDay, kind: kind ?? this.kind, place: place ?? this.place, people: people ?? this.people, who: who ?? this.who, resp: resp ?? this.resp, join: join ?? this.join, cancelled: cancelled ?? this.cancelled, hint: hint ?? this.hint, act: act ?? this.act, ride: ride ?? this.ride, met: met ?? this.met);
}

/// 待办。两边都能改，按字段组合并（docs/02-协议.md 第 11 节）。
class Todo {
  final String id;
  final String title;
  final String? note;
  final int? due;
  final bool? allDay;
  final int? remindAt;
  final int? snoozeUntil;
  final ETodoState state;
  final int? doneAt;
  final int createdAt;
  final int updatedAt;
  final TodoSrc? src;
  final String? assignee;
  final ClipAction? action;
  /// 0 普通 1 重要
  final int? pri;
  final ERepeat? repeat;
  /// 已经提醒过的时刻
  final int? remindedAt;
  final int? rev;
  /// 标题和说明最后改动的时间
  final int? gText;
  /// 时间类字段最后改动的时间
  final int? gTime;
  /// 完成状态最后改动的时间
  final int? gState;
  const Todo({required this.id, required this.title, this.note, this.due, this.allDay, this.remindAt, this.snoozeUntil, required this.state, this.doneAt, required this.createdAt, required this.updatedAt, this.src, this.assignee, this.action, this.pri, this.repeat, this.remindedAt, this.rev, this.gText, this.gTime, this.gState});
  factory Todo.fromJson(Map<String, dynamic> j) => Todo(id: _s(j['id']), title: _s(j['title']), note: j['note'] == null ? null : _s(j['note']), due: j['due'] == null ? null : _i(j['due']), allDay: j['all_day'] == null ? null : _b(j['all_day']), remindAt: j['remind_at'] == null ? null : _i(j['remind_at']), snoozeUntil: j['snooze_until'] == null ? null : _i(j['snooze_until']), state: ETodoState.parse(_s(j['state'])), doneAt: j['done_at'] == null ? null : _i(j['done_at']), createdAt: _i(j['created_at']), updatedAt: _i(j['updated_at']), src: j['src'] == null ? null : TodoSrc.fromJson(_m(j['src'])), assignee: j['assignee'] == null ? null : _s(j['assignee']), action: j['action'] == null ? null : ClipAction.fromJson(_m(j['action'])), pri: j['pri'] == null ? null : _i(j['pri']), repeat: j['repeat'] == null ? null : ERepeat.parse(_s(j['repeat'])), remindedAt: j['reminded_at'] == null ? null : _i(j['reminded_at']), rev: j['rev'] == null ? null : _i(j['rev']), gText: j['g_text'] == null ? null : _i(j['g_text']), gTime: j['g_time'] == null ? null : _i(j['g_time']), gState: j['g_state'] == null ? null : _i(j['g_state']));
  Map<String, dynamic> toJson() => {'id': id, 'title': title, if (note != null) 'note': note, if (due != null) 'due': due, if (allDay != null) 'all_day': allDay, if (remindAt != null) 'remind_at': remindAt, if (snoozeUntil != null) 'snooze_until': snoozeUntil, 'state': state.wire, if (doneAt != null) 'done_at': doneAt, 'created_at': createdAt, 'updated_at': updatedAt, if (src != null) 'src': src!.toJson(), if (assignee != null) 'assignee': assignee, if (action != null) 'action': action!.toJson(), if (pri != null) 'pri': pri, if (repeat != null) 'repeat': repeat!.wire, if (remindedAt != null) 'reminded_at': remindedAt, if (rev != null) 'rev': rev, if (gText != null) 'g_text': gText, if (gTime != null) 'g_time': gTime, if (gState != null) 'g_state': gState};
  Todo copyWith({String? id, String? title, String? note, int? due, bool? allDay, int? remindAt, int? snoozeUntil, ETodoState? state, int? doneAt, int? createdAt, int? updatedAt, TodoSrc? src, String? assignee, ClipAction? action, int? pri, ERepeat? repeat, int? remindedAt, int? rev, int? gText, int? gTime, int? gState}) => Todo(id: id ?? this.id, title: title ?? this.title, note: note ?? this.note, due: due ?? this.due, allDay: allDay ?? this.allDay, remindAt: remindAt ?? this.remindAt, snoozeUntil: snoozeUntil ?? this.snoozeUntil, state: state ?? this.state, doneAt: doneAt ?? this.doneAt, createdAt: createdAt ?? this.createdAt, updatedAt: updatedAt ?? this.updatedAt, src: src ?? this.src, assignee: assignee ?? this.assignee, action: action ?? this.action, pri: pri ?? this.pri, repeat: repeat ?? this.repeat, remindedAt: remindedAt ?? this.remindedAt, rev: rev ?? this.rev, gText: gText ?? this.gText, gTime: gTime ?? this.gTime, gState: gState ?? this.gState);
}

/// 「助理在跟进」的一件事，不能勾。
class TrackItem {
  final String id;
  final String title;
  final String hint;
  final ClipAction? act;
  const TrackItem({required this.id, required this.title, required this.hint, this.act});
  factory TrackItem.fromJson(Map<String, dynamic> j) => TrackItem(id: _s(j['id']), title: _s(j['title']), hint: _s(j['hint']), act: j['act'] == null ? null : ClipAction.fromJson(_m(j['act'])));
  Map<String, dynamic> toJson() => {'id': id, 'title': title, 'hint': hint, if (act != null) 'act': act!.toJson()};
  TrackItem copyWith({String? id, String? title, String? hint, ClipAction? act}) => TrackItem(id: id ?? this.id, title: title ?? this.title, hint: hint ?? this.hint, act: act ?? this.act);
}

/// 卡片上不说话也能改的条件。
class CardChip {
  /// accept_only 只回复参加、later10 晚 10 分钟、lux 换专车、direct 只看直飞；背夹只原样带回，不看含义
  final String key;
  final String label;
  final bool? sel;
  const CardChip({required this.key, required this.label, this.sel});
  factory CardChip.fromJson(Map<String, dynamic> j) => CardChip(key: _s(j['key']), label: _s(j['label']), sel: j['sel'] == null ? null : _b(j['sel']));
  Map<String, dynamic> toJson() => {'key': key, 'label': label, if (sel != null) 'sel': sel};
  CardChip copyWith({String? key, String? label, bool? sel}) => CardChip(key: key ?? this.key, label: label ?? this.label, sel: sel ?? this.sel);
}

/// 推送卡时间轴上的一格。
class Tl {
  final int at;
  final String label;
  const Tl({required this.at, required this.label});
  factory Tl.fromJson(Map<String, dynamic> j) => Tl(at: _i(j['at']), label: _s(j['label']));
  Map<String, dynamic> toJson() => {'at': at, 'label': label};
  Tl copyWith({int? at, String? label}) => Tl(at: at ?? this.at, label: label ?? this.label);
}

/// 推送卡。App 提前发来，背夹按 show_at 用自己的时钟弹出；手机不在身边也照常弹。
class PushCard {
  final String id;
  final ECardKind kind;
  /// 0 最急
  final int pri;
  final int showAt;
  final int? dueAt;
  final int expireAt;
  /// 勿扰、录音时也要提醒（叫车出发）
  final bool? loud;
  /// 主页和消息页的一句话
  final String pill;
  final String title;
  final String? body;
  /// 主页气泡里的事实句
  final String? facts;
  /// 主页气泡里的建议句；没有就用 title
  final String? say;
  /// 时间轴
  final List<Tl>? tl;
  /// 数据来源
  final String? src;
  /// 左键做什么
  final String yes;
  final String? no;
  final List<CardChip>? chips;
  final ERun? yesRun;
  final ERun? noRun;
  /// 办完显示什么
  final String? doneText;
  /// 手机没连时，按左键后显示什么
  final String? offText;
  /// 日程、待办或录音的编号。kind=info 且 ref 是录音编号时，按左键打开那条记录
  final String? ref;
  final int rev;
  const PushCard({required this.id, required this.kind, required this.pri, required this.showAt, this.dueAt, required this.expireAt, this.loud, required this.pill, required this.title, this.body, this.facts, this.say, this.tl, this.src, required this.yes, this.no, this.chips, this.yesRun, this.noRun, this.doneText, this.offText, this.ref, required this.rev});
  factory PushCard.fromJson(Map<String, dynamic> j) => PushCard(id: _s(j['id']), kind: ECardKind.parse(_s(j['kind'])), pri: _i(j['pri']), showAt: _i(j['show_at']), dueAt: j['due_at'] == null ? null : _i(j['due_at']), expireAt: _i(j['expire_at']), loud: j['loud'] == null ? null : _b(j['loud']), pill: _s(j['pill']), title: _s(j['title']), body: j['body'] == null ? null : _s(j['body']), facts: j['facts'] == null ? null : _s(j['facts']), say: j['say'] == null ? null : _s(j['say']), tl: j['tl'] == null ? null : _l(j['tl'], (e) => Tl.fromJson(_m(e))), src: j['src'] == null ? null : _s(j['src']), yes: _s(j['yes']), no: j['no'] == null ? null : _s(j['no']), chips: j['chips'] == null ? null : _l(j['chips'], (e) => CardChip.fromJson(_m(e))), yesRun: j['yes_run'] == null ? null : ERun.parse(_s(j['yes_run'])), noRun: j['no_run'] == null ? null : ERun.parse(_s(j['no_run'])), doneText: j['done_text'] == null ? null : _s(j['done_text']), offText: j['off_text'] == null ? null : _s(j['off_text']), ref: j['ref'] == null ? null : _s(j['ref']), rev: _i(j['rev']));
  Map<String, dynamic> toJson() => {'id': id, 'kind': kind.wire, 'pri': pri, 'show_at': showAt, if (dueAt != null) 'due_at': dueAt, 'expire_at': expireAt, if (loud != null) 'loud': loud, 'pill': pill, 'title': title, if (body != null) 'body': body, if (facts != null) 'facts': facts, if (say != null) 'say': say, if (tl != null) 'tl': tl!.map((e) => e.toJson()).toList(), if (src != null) 'src': src, 'yes': yes, if (no != null) 'no': no, if (chips != null) 'chips': chips!.map((e) => e.toJson()).toList(), if (yesRun != null) 'yes_run': yesRun!.wire, if (noRun != null) 'no_run': noRun!.wire, if (doneText != null) 'done_text': doneText, if (offText != null) 'off_text': offText, if (ref != null) 'ref': ref, 'rev': rev};
  PushCard copyWith({String? id, ECardKind? kind, int? pri, int? showAt, int? dueAt, int? expireAt, bool? loud, String? pill, String? title, String? body, String? facts, String? say, List<Tl>? tl, String? src, String? yes, String? no, List<CardChip>? chips, ERun? yesRun, ERun? noRun, String? doneText, String? offText, String? ref, int? rev}) => PushCard(id: id ?? this.id, kind: kind ?? this.kind, pri: pri ?? this.pri, showAt: showAt ?? this.showAt, dueAt: dueAt ?? this.dueAt, expireAt: expireAt ?? this.expireAt, loud: loud ?? this.loud, pill: pill ?? this.pill, title: title ?? this.title, body: body ?? this.body, facts: facts ?? this.facts, say: say ?? this.say, tl: tl ?? this.tl, src: src ?? this.src, yes: yes ?? this.yes, no: no ?? this.no, chips: chips ?? this.chips, yesRun: yesRun ?? this.yesRun, noRun: noRun ?? this.noRun, doneText: doneText ?? this.doneText, offText: offText ?? this.offText, ref: ref ?? this.ref, rev: rev ?? this.rev);
}

/// 结果卡上的按钮。
class ClipButton {
  final String label;
  final ERun? run;
  final ClipAction? do_;
  final String? arg;
  const ClipButton({required this.label, this.run, this.do_, this.arg});
  factory ClipButton.fromJson(Map<String, dynamic> j) => ClipButton(label: _s(j['label']), run: j['run'] == null ? null : ERun.parse(_s(j['run'])), do_: j['do'] == null ? null : ClipAction.fromJson(_m(j['do'])), arg: j['arg'] == null ? null : _s(j['arg']));
  Map<String, dynamic> toJson() => {'label': label, if (run != null) 'run': run!.wire, if (do_ != null) 'do': do_!.toJson(), if (arg != null) 'arg': arg};
  ClipButton copyWith({String? label, ERun? run, ClipAction? do_, String? arg}) => ClipButton(label: label ?? this.label, run: run ?? this.run, do_: do_ ?? this.do_, arg: arg ?? this.arg);
}

/// 主页展开后那条对话里的一句。
class TalkLine {
  final String id;
  final int at;
  final ETalkWho who;
  final String text;
  final String? head;
  final ClipButton? link;
  final bool? undone;
  const TalkLine({required this.id, required this.at, required this.who, required this.text, this.head, this.link, this.undone});
  factory TalkLine.fromJson(Map<String, dynamic> j) => TalkLine(id: _s(j['id']), at: _i(j['at']), who: ETalkWho.parse(_s(j['who'])), text: _s(j['text']), head: j['head'] == null ? null : _s(j['head']), link: j['link'] == null ? null : ClipButton.fromJson(_m(j['link'])), undone: j['undone'] == null ? null : _b(j['undone']));
  Map<String, dynamic> toJson() => {'id': id, 'at': at, 'who': who.wire, 'text': text, if (head != null) 'head': head, if (link != null) 'link': link!.toJson(), if (undone != null) 'undone': undone};
  TalkLine copyWith({String? id, int? at, ETalkWho? who, String? text, String? head, ClipButton? link, bool? undone}) => TalkLine(id: id ?? this.id, at: at ?? this.at, who: who ?? this.who, text: text ?? this.text, head: head ?? this.head, link: link ?? this.link, undone: undone ?? this.undone);
}

/// 当前这一单。同一时间只有一单。
class RideInfo {
  final String actId;
  final String? eventId;
  final ERideSt st;
  final String? pickup;
  final String? dest;
  /// 建议出发时间
  final int? depart;
  final int? routeS;
  final int? distM;
  final String? product;
  /// 写明是估价
  final String? priceText;
  final int? etaMin;
  final String? plate;
  final String? car;
  final String? driver;
  final String? cancelFee;
  /// 背夹隔多久催手机查一次
  final int? pollS;
  /// 这份状态是什么时候查到的
  final int at;
  final List<CardChip>? chips;
  /// 能在背夹上直接下单；没有或 false 时主钮写「去手机滴滴确认」
  final bool? direct;
  /// 要特别说一句的：「比刚才贵 ¥3」「司机取消了」
  final String? note;
  final String? err;
  /// cancelled 时：是用户自己取消的（比如在手机上点的）。没有 = 司机或平台取消的，或者不知道
  final bool? byMe;
  const RideInfo({required this.actId, this.eventId, required this.st, this.pickup, this.dest, this.depart, this.routeS, this.distM, this.product, this.priceText, this.etaMin, this.plate, this.car, this.driver, this.cancelFee, this.pollS, required this.at, this.chips, this.direct, this.note, this.err, this.byMe});
  factory RideInfo.fromJson(Map<String, dynamic> j) => RideInfo(actId: _s(j['act_id']), eventId: j['event_id'] == null ? null : _s(j['event_id']), st: ERideSt.parse(_s(j['st'])), pickup: j['pickup'] == null ? null : _s(j['pickup']), dest: j['dest'] == null ? null : _s(j['dest']), depart: j['depart'] == null ? null : _i(j['depart']), routeS: j['route_s'] == null ? null : _i(j['route_s']), distM: j['dist_m'] == null ? null : _i(j['dist_m']), product: j['product'] == null ? null : _s(j['product']), priceText: j['price_text'] == null ? null : _s(j['price_text']), etaMin: j['eta_min'] == null ? null : _i(j['eta_min']), plate: j['plate'] == null ? null : _s(j['plate']), car: j['car'] == null ? null : _s(j['car']), driver: j['driver'] == null ? null : _s(j['driver']), cancelFee: j['cancel_fee'] == null ? null : _s(j['cancel_fee']), pollS: j['poll_s'] == null ? null : _i(j['poll_s']), at: _i(j['at']), chips: j['chips'] == null ? null : _l(j['chips'], (e) => CardChip.fromJson(_m(e))), direct: j['direct'] == null ? null : _b(j['direct']), note: j['note'] == null ? null : _s(j['note']), err: j['err'] == null ? null : _s(j['err']), byMe: j['by_me'] == null ? null : _b(j['by_me']));
  Map<String, dynamic> toJson() => {'act_id': actId, if (eventId != null) 'event_id': eventId, 'st': st.wire, if (pickup != null) 'pickup': pickup, if (dest != null) 'dest': dest, if (depart != null) 'depart': depart, if (routeS != null) 'route_s': routeS, if (distM != null) 'dist_m': distM, if (product != null) 'product': product, if (priceText != null) 'price_text': priceText, if (etaMin != null) 'eta_min': etaMin, if (plate != null) 'plate': plate, if (car != null) 'car': car, if (driver != null) 'driver': driver, if (cancelFee != null) 'cancel_fee': cancelFee, if (pollS != null) 'poll_s': pollS, 'at': at, if (chips != null) 'chips': chips!.map((e) => e.toJson()).toList(), if (direct != null) 'direct': direct, if (note != null) 'note': note, if (err != null) 'err': err, if (byMe != null) 'by_me': byMe};
  RideInfo copyWith({String? actId, String? eventId, ERideSt? st, String? pickup, String? dest, int? depart, int? routeS, int? distM, String? product, String? priceText, int? etaMin, String? plate, String? car, String? driver, String? cancelFee, int? pollS, int? at, List<CardChip>? chips, bool? direct, String? note, String? err, bool? byMe}) => RideInfo(actId: actId ?? this.actId, eventId: eventId ?? this.eventId, st: st ?? this.st, pickup: pickup ?? this.pickup, dest: dest ?? this.dest, depart: depart ?? this.depart, routeS: routeS ?? this.routeS, distM: distM ?? this.distM, product: product ?? this.product, priceText: priceText ?? this.priceText, etaMin: etaMin ?? this.etaMin, plate: plate ?? this.plate, car: car ?? this.car, driver: driver ?? this.driver, cancelFee: cancelFee ?? this.cancelFee, pollS: pollS ?? this.pollS, at: at ?? this.at, chips: chips ?? this.chips, direct: direct ?? this.direct, note: note ?? this.note, err: err ?? this.err, byMe: byMe ?? this.byMe);
}

/// 一个机票方案。
class FlightOption {
  final String id;
  final String carrier;
  final String no;
  final int dep;
  final int arr;
  final String? from;
  final String? to;
  final String priceText;
  final String platform;
  /// 推荐
  final bool? rec;
  final bool? direct;
  /// 赶不上
  final bool? late;
  final String? why;
  const FlightOption({required this.id, required this.carrier, required this.no, required this.dep, required this.arr, this.from, this.to, required this.priceText, required this.platform, this.rec, this.direct, this.late, this.why});
  factory FlightOption.fromJson(Map<String, dynamic> j) => FlightOption(id: _s(j['id']), carrier: _s(j['carrier']), no: _s(j['no']), dep: _i(j['dep']), arr: _i(j['arr']), from: j['from'] == null ? null : _s(j['from']), to: j['to'] == null ? null : _s(j['to']), priceText: _s(j['price_text']), platform: _s(j['platform']), rec: j['rec'] == null ? null : _b(j['rec']), direct: j['direct'] == null ? null : _b(j['direct']), late: j['late'] == null ? null : _b(j['late']), why: j['why'] == null ? null : _s(j['why']));
  Map<String, dynamic> toJson() => {'id': id, 'carrier': carrier, 'no': no, 'dep': dep, 'arr': arr, if (from != null) 'from': from, if (to != null) 'to': to, 'price_text': priceText, 'platform': platform, if (rec != null) 'rec': rec, if (direct != null) 'direct': direct, if (late != null) 'late': late, if (why != null) 'why': why};
  FlightOption copyWith({String? id, String? carrier, String? no, int? dep, int? arr, String? from, String? to, String? priceText, String? platform, bool? rec, bool? direct, bool? late, String? why}) => FlightOption(id: id ?? this.id, carrier: carrier ?? this.carrier, no: no ?? this.no, dep: dep ?? this.dep, arr: arr ?? this.arr, from: from ?? this.from, to: to ?? this.to, priceText: priceText ?? this.priceText, platform: platform ?? this.platform, rec: rec ?? this.rec, direct: direct ?? this.direct, late: late ?? this.late, why: why ?? this.why);
}

/// 比价结果。
class PriceInfo {
  final String actId;
  final String? eventId;
  final EPriceSt st;
  final String title;
  final int at;
  final List<FlightOption> items;
  final bool? directOnly;
  final String? pick;
  /// 哪一家没查到
  final String? note;
  const PriceInfo({required this.actId, this.eventId, required this.st, required this.title, required this.at, required this.items, this.directOnly, this.pick, this.note});
  factory PriceInfo.fromJson(Map<String, dynamic> j) => PriceInfo(actId: _s(j['act_id']), eventId: j['event_id'] == null ? null : _s(j['event_id']), st: EPriceSt.parse(_s(j['st'])), title: _s(j['title']), at: _i(j['at']), items: _l(j['items'], (e) => FlightOption.fromJson(_m(e))), directOnly: j['direct_only'] == null ? null : _b(j['direct_only']), pick: j['pick'] == null ? null : _s(j['pick']), note: j['note'] == null ? null : _s(j['note']));
  Map<String, dynamic> toJson() => {'act_id': actId, if (eventId != null) 'event_id': eventId, 'st': st.wire, 'title': title, 'at': at, 'items': items.map((e) => e.toJson()).toList(), if (directOnly != null) 'direct_only': directOnly, if (pick != null) 'pick': pick, if (note != null) 'note': note};
  PriceInfo copyWith({String? actId, String? eventId, EPriceSt? st, String? title, int? at, List<FlightOption>? items, bool? directOnly, String? pick, String? note}) => PriceInfo(actId: actId ?? this.actId, eventId: eventId ?? this.eventId, st: st ?? this.st, title: title ?? this.title, at: at ?? this.at, items: items ?? this.items, directOnly: directOnly ?? this.directOnly, pick: pick ?? this.pick, note: note ?? this.note);
}

/// 我的名片。电话和邮箱不进背夹，只放网页。
class BadgeInfo {
  final int rev;
  /// 没做名片时为 false
  final bool ready;
  final String? name;
  final String? org;
  final String? title;
  final String? url;
  /// 要不要把链接写进 NFC 标签
  final bool? nfc;
  /// 收起名片后链接还留在标签里，别人随时碰得开；没有 = 收起就擦掉
  final bool? nfcKeep;
  const BadgeInfo({required this.rev, required this.ready, this.name, this.org, this.title, this.url, this.nfc, this.nfcKeep});
  factory BadgeInfo.fromJson(Map<String, dynamic> j) => BadgeInfo(rev: _i(j['rev']), ready: _b(j['ready']), name: j['name'] == null ? null : _s(j['name']), org: j['org'] == null ? null : _s(j['org']), title: j['title'] == null ? null : _s(j['title']), url: j['url'] == null ? null : _s(j['url']), nfc: j['nfc'] == null ? null : _b(j['nfc']), nfcKeep: j['nfc_keep'] == null ? null : _b(j['nfc_keep']));
  Map<String, dynamic> toJson() => {'rev': rev, 'ready': ready, if (name != null) 'name': name, if (org != null) 'org': org, if (title != null) 'title': title, if (url != null) 'url': url, if (nfc != null) 'nfc': nfc, if (nfcKeep != null) 'nfc_keep': nfcKeep};
  BadgeInfo copyWith({int? rev, bool? ready, String? name, String? org, String? title, String? url, bool? nfc, bool? nfcKeep}) => BadgeInfo(rev: rev ?? this.rev, ready: ready ?? this.ready, name: name ?? this.name, org: org ?? this.org, title: title ?? this.title, url: url ?? this.url, nfc: nfc ?? this.nfc, nfcKeep: nfcKeep ?? this.nfcKeep);
}

/// 对方回递的名片。
class PeerCard {
  final String id;
  final String name;
  final String? org;
  final String? title;
  final int at;
  final String? eventId;
  const PeerCard({required this.id, required this.name, this.org, this.title, required this.at, this.eventId});
  factory PeerCard.fromJson(Map<String, dynamic> j) => PeerCard(id: _s(j['id']), name: _s(j['name']), org: j['org'] == null ? null : _s(j['org']), title: j['title'] == null ? null : _s(j['title']), at: _i(j['at']), eventId: j['event_id'] == null ? null : _s(j['event_id']));
  Map<String, dynamic> toJson() => {'id': id, 'name': name, if (org != null) 'org': org, if (title != null) 'title': title, 'at': at, if (eventId != null) 'event_id': eventId};
  PeerCard copyWith({String? id, String? name, String? org, String? title, int? at, String? eventId}) => PeerCard(id: id ?? this.id, name: name ?? this.name, org: org ?? this.org, title: title ?? this.title, at: at ?? this.at, eventId: eventId ?? this.eventId);
}

/// 录音里的一个标记。
class RecMark {
  final int ms;
  final EMarkKind kind;
  final String? text;
  const RecMark({required this.ms, required this.kind, this.text});
  factory RecMark.fromJson(Map<String, dynamic> j) => RecMark(ms: _i(j['ms']), kind: EMarkKind.parse(_s(j['kind'])), text: j['text'] == null ? null : _s(j['text']));
  Map<String, dynamic> toJson() => {'ms': ms, 'kind': kind.wire, if (text != null) 'text': text};
  RecMark copyWith({int? ms, EMarkKind? kind, String? text}) => RecMark(ms: ms ?? this.ms, kind: kind ?? this.kind, text: text ?? this.text);
}

/// 一条记录：听记、闪记、对话或通话。id 例 r261216-1430-7f3a；没对时用 r0-<开机序号>-<随机>。
class RecItem {
  final String id;
  final ERecKind kind;
  final String title;
  final int start;
  /// false = 录的时候没对过时
  final bool clock;
  final int durMs;
  final ERecState state;
  final ERecEnd? end;
  final bool? recovered;
  final int? segs;
  final int? bytes;
  final int? marks;
  final int? notes;
  final String? eventId;
  final EAudioWhere? audio;
  /// 手机已确认收到的段数
  final int? acked;
  /// 第一句，列表里显示
  final String? line;
  final String? err;
  final int? rev;
  const RecItem({required this.id, required this.kind, required this.title, required this.start, required this.clock, required this.durMs, required this.state, this.end, this.recovered, this.segs, this.bytes, this.marks, this.notes, this.eventId, this.audio, this.acked, this.line, this.err, this.rev});
  factory RecItem.fromJson(Map<String, dynamic> j) => RecItem(id: _s(j['id']), kind: ERecKind.parse(_s(j['kind'])), title: _s(j['title']), start: _i(j['start']), clock: _b(j['clock']), durMs: _i(j['dur_ms']), state: ERecState.parse(_s(j['state'])), end: j['end'] == null ? null : ERecEnd.parse(_s(j['end'])), recovered: j['recovered'] == null ? null : _b(j['recovered']), segs: j['segs'] == null ? null : _i(j['segs']), bytes: j['bytes'] == null ? null : _i(j['bytes']), marks: j['marks'] == null ? null : _i(j['marks']), notes: j['notes'] == null ? null : _i(j['notes']), eventId: j['event_id'] == null ? null : _s(j['event_id']), audio: j['audio'] == null ? null : EAudioWhere.parse(_s(j['audio'])), acked: j['acked'] == null ? null : _i(j['acked']), line: j['line'] == null ? null : _s(j['line']), err: j['err'] == null ? null : _s(j['err']), rev: j['rev'] == null ? null : _i(j['rev']));
  Map<String, dynamic> toJson() => {'id': id, 'kind': kind.wire, 'title': title, 'start': start, 'clock': clock, 'dur_ms': durMs, 'state': state.wire, if (end != null) 'end': end!.wire, if (recovered != null) 'recovered': recovered, if (segs != null) 'segs': segs, if (bytes != null) 'bytes': bytes, if (marks != null) 'marks': marks, if (notes != null) 'notes': notes, if (eventId != null) 'event_id': eventId, if (audio != null) 'audio': audio!.wire, if (acked != null) 'acked': acked, if (line != null) 'line': line, if (err != null) 'err': err, if (rev != null) 'rev': rev};
  RecItem copyWith({String? id, ERecKind? kind, String? title, int? start, bool? clock, int? durMs, ERecState? state, ERecEnd? end, bool? recovered, int? segs, int? bytes, int? marks, int? notes, String? eventId, EAudioWhere? audio, int? acked, String? line, String? err, int? rev}) => RecItem(id: id ?? this.id, kind: kind ?? this.kind, title: title ?? this.title, start: start ?? this.start, clock: clock ?? this.clock, durMs: durMs ?? this.durMs, state: state ?? this.state, end: end ?? this.end, recovered: recovered ?? this.recovered, segs: segs ?? this.segs, bytes: bytes ?? this.bytes, marks: marks ?? this.marks, notes: notes ?? this.notes, eventId: eventId ?? this.eventId, audio: audio ?? this.audio, acked: acked ?? this.acked, line: line ?? this.line, err: err ?? this.err, rev: rev ?? this.rev);
}

/// 录音的一段，每段都是能单独播放的 Ogg Opus。
class RecSegment {
  /// 从 1 开始
  final int n;
  final int t0Ms;
  final int durMs;
  final int bytes;
  final int crc32;
  const RecSegment({required this.n, required this.t0Ms, required this.durMs, required this.bytes, required this.crc32});
  factory RecSegment.fromJson(Map<String, dynamic> j) => RecSegment(n: _i(j['n']), t0Ms: _i(j['t0_ms']), durMs: _i(j['dur_ms']), bytes: _i(j['bytes']), crc32: _i(j['crc32']));
  Map<String, dynamic> toJson() => {'n': n, 't0_ms': t0Ms, 'dur_ms': durMs, 'bytes': bytes, 'crc32': crc32};
  RecSegment copyWith({int? n, int? t0Ms, int? durMs, int? bytes, int? crc32}) => RecSegment(n: n ?? this.n, t0Ms: t0Ms ?? this.t0Ms, durMs: durMs ?? this.durMs, bytes: bytes ?? this.bytes, crc32: crc32 ?? this.crc32);
}

/// 纪要里抽出来、还没进待办的一条。
class MinuteTodo {
  final int idx;
  final String title;
  final int? due;
  final String? who;
  final bool? added;
  const MinuteTodo({required this.idx, required this.title, this.due, this.who, this.added});
  factory MinuteTodo.fromJson(Map<String, dynamic> j) => MinuteTodo(idx: _i(j['idx']), title: _s(j['title']), due: j['due'] == null ? null : _i(j['due']), who: j['who'] == null ? null : _s(j['who']), added: j['added'] == null ? null : _b(j['added']));
  Map<String, dynamic> toJson() => {'idx': idx, 'title': title, if (due != null) 'due': due, if (who != null) 'who': who, if (added != null) 'added': added};
  MinuteTodo copyWith({int? idx, String? title, int? due, String? who, bool? added}) => MinuteTodo(idx: idx ?? this.idx, title: title ?? this.title, due: due ?? this.due, who: who ?? this.who, added: added ?? this.added);
}

/// 全文里的一句。
class Utterance {
  final int i;
  final int t0Ms;
  final int spk;
  final String text;
  final bool? mark;
  const Utterance({required this.i, required this.t0Ms, required this.spk, required this.text, this.mark});
  factory Utterance.fromJson(Map<String, dynamic> j) => Utterance(i: _i(j['i']), t0Ms: _i(j['t0_ms']), spk: _i(j['spk']), text: _s(j['text']), mark: j['mark'] == null ? null : _b(j['mark']));
  Map<String, dynamic> toJson() => {'i': i, 't0_ms': t0Ms, 'spk': spk, 'text': text, if (mark != null) 'mark': mark};
  Utterance copyWith({int? i, int? t0Ms, int? spk, String? text, bool? mark}) => Utterance(i: i ?? this.i, t0Ms: t0Ms ?? this.t0Ms, spk: spk ?? this.spk, text: text ?? this.text, mark: mark ?? this.mark);
}

/// 说话人编号对应的名字。
class SpeakerName {
  final int n;
  final String name;
  const SpeakerName({required this.n, required this.name});
  factory SpeakerName.fromJson(Map<String, dynamic> j) => SpeakerName(n: _i(j['n']), name: _s(j['name']));
  Map<String, dynamic> toJson() => {'n': n, 'name': name};
  SpeakerName copyWith({int? n, String? name}) => SpeakerName(n: n ?? this.n, name: name ?? this.name);
}

/// 文件列表里的一行。
class FsItem {
  final EFsKind kind;
  final String id;
  final String title;
  final int bytes;
  final int at;
  final EAudioWhere? audio;
  final int? files;
  /// 回收站里哪天清掉
  final int? expire;
  const FsItem({required this.kind, required this.id, required this.title, required this.bytes, required this.at, this.audio, this.files, this.expire});
  factory FsItem.fromJson(Map<String, dynamic> j) => FsItem(kind: EFsKind.parse(_s(j['kind'])), id: _s(j['id']), title: _s(j['title']), bytes: _i(j['bytes']), at: _i(j['at']), audio: j['audio'] == null ? null : EAudioWhere.parse(_s(j['audio'])), files: j['files'] == null ? null : _i(j['files']), expire: j['expire'] == null ? null : _i(j['expire']));
  Map<String, dynamic> toJson() => {'kind': kind.wire, 'id': id, 'title': title, 'bytes': bytes, 'at': at, if (audio != null) 'audio': audio!.wire, if (files != null) 'files': files, if (expire != null) 'expire': expire};
  FsItem copyWith({EFsKind? kind, String? id, String? title, int? bytes, int? at, EAudioWhere? audio, int? files, int? expire}) => FsItem(kind: kind ?? this.kind, id: id ?? this.id, title: title ?? this.title, bytes: bytes ?? this.bytes, at: at ?? this.at, audio: audio ?? this.audio, files: files ?? this.files, expire: expire ?? this.expire);
}

/// 存储用量，单位 KB。
class FsInfo {
  final EFsState st;
  final int total;
  final int free;
  final int rec;
  final int text;
  final int trash;
  final int export;
  final int log;
  /// 还能录多少分钟
  final int freeMin;
  /// 几场还没传到手机
  final int unsynced;
  final int cleanable;
  final String? err;
  const FsInfo({required this.st, required this.total, required this.free, required this.rec, required this.text, required this.trash, required this.export, required this.log, required this.freeMin, required this.unsynced, required this.cleanable, this.err});
  factory FsInfo.fromJson(Map<String, dynamic> j) => FsInfo(st: EFsState.parse(_s(j['st'])), total: _i(j['total']), free: _i(j['free']), rec: _i(j['rec']), text: _i(j['text']), trash: _i(j['trash']), export: _i(j['export']), log: _i(j['log']), freeMin: _i(j['free_min']), unsynced: _i(j['unsynced']), cleanable: _i(j['cleanable']), err: j['err'] == null ? null : _s(j['err']));
  Map<String, dynamic> toJson() => {'st': st.wire, 'total': total, 'free': free, 'rec': rec, 'text': text, 'trash': trash, 'export': export, 'log': log, 'free_min': freeMin, 'unsynced': unsynced, 'cleanable': cleanable, if (err != null) 'err': err};
  FsInfo copyWith({EFsState? st, int? total, int? free, int? rec, int? text, int? trash, int? export, int? log, int? freeMin, int? unsynced, int? cleanable, String? err}) => FsInfo(st: st ?? this.st, total: total ?? this.total, free: free ?? this.free, rec: rec ?? this.rec, text: text ?? this.text, trash: trash ?? this.trash, export: export ?? this.export, log: log ?? this.log, freeMin: freeMin ?? this.freeMin, unsynced: unsynced ?? this.unsynced, cleanable: cleanable ?? this.cleanable, err: err ?? this.err);
}

/// 背夹自己的 Wi-Fi。
class WifiNet {
  final EWifiSt st;
  final String? ssid;
  final int? rssi;
  final String? ip;
  /// 没连上的原因：psk 密码不对，nofound 附近找不到，no_ip 没拿到地址，lost 用着断了，c6 无线没回应（和 events.json 的 codes.wifi 同名）；别的情况是一句给人看的话。connecting 时也可能带着：还在试
  final String? err;
  const WifiNet({required this.st, this.ssid, this.rssi, this.ip, this.err});
  factory WifiNet.fromJson(Map<String, dynamic> j) => WifiNet(st: EWifiSt.parse(_s(j['st'])), ssid: j['ssid'] == null ? null : _s(j['ssid']), rssi: j['rssi'] == null ? null : _i(j['rssi']), ip: j['ip'] == null ? null : _s(j['ip']), err: j['err'] == null ? null : _s(j['err']));
  Map<String, dynamic> toJson() => {'st': st.wire, if (ssid != null) 'ssid': ssid, if (rssi != null) 'rssi': rssi, if (ip != null) 'ip': ip, if (err != null) 'err': err};
  WifiNet copyWith({EWifiSt? st, String? ssid, int? rssi, String? ip, String? err}) => WifiNet(st: st ?? this.st, ssid: ssid ?? this.ssid, rssi: rssi ?? this.rssi, ip: ip ?? this.ip, err: err ?? this.err);
}

/// 扫到或存着的一个网络。不回密码。
class WifiAp {
  final String ssid;
  final int? rssi;
  final bool? lock;
  final bool? saved;
  final bool? up;
  const WifiAp({required this.ssid, this.rssi, this.lock, this.saved, this.up});
  factory WifiAp.fromJson(Map<String, dynamic> j) => WifiAp(ssid: _s(j['ssid']), rssi: j['rssi'] == null ? null : _i(j['rssi']), lock: j['lock'] == null ? null : _b(j['lock']), saved: j['saved'] == null ? null : _b(j['saved']), up: j['up'] == null ? null : _b(j['up']));
  Map<String, dynamic> toJson() => {'ssid': ssid, if (rssi != null) 'rssi': rssi, if (lock != null) 'lock': lock, if (saved != null) 'saved': saved, if (up != null) 'up': up};
  WifiAp copyWith({String? ssid, int? rssi, bool? lock, bool? saved, bool? up}) => WifiAp(ssid: ssid ?? this.ssid, rssi: rssi ?? this.rssi, lock: lock ?? this.lock, saved: saved ?? this.saved, up: up ?? this.up);
}

/// 三份固件的版本。
class FwVersions {
  final String p4;
  final String c6;
  final String res;
  final String core;
  const FwVersions({required this.p4, required this.c6, required this.res, required this.core});
  factory FwVersions.fromJson(Map<String, dynamic> j) => FwVersions(p4: _s(j['p4']), c6: _s(j['c6']), res: _s(j['res']), core: _s(j['core']));
  Map<String, dynamic> toJson() => {'p4': p4, 'c6': c6, 'res': res, 'core': core};
  FwVersions copyWith({String? p4, String? c6, String? res, String? core}) => FwVersions(p4: p4 ?? this.p4, c6: c6 ?? this.c6, res: res ?? this.res, core: core ?? this.core);
}

/// 设置。只发变了的字段；两边都改时以 rev 大的为准。
class ClipSettings {
  final int? rev;
  /// 0-100
  final int? bri;
  /// 0-100
  final int? vol;
  /// 0-100
  final int? callVol;
  final bool? dnd;
  /// 夜间安静
  final bool? night;
  /// 分钟
  final int? nightFrom;
  final int? nightTo;
  final bool? aod;
  final bool? autoOff;
  final int? offHomeS;
  final int? offPageS;
  /// 减少动态效果
  final bool? reduce;
  final bool? haptic;
  /// 朗读回复
  final bool? sayReply;
  /// 录完自动传到手机
  final bool? recSync;
  /// 录音时显示字幕
  final bool? caption;
  /// 同意录音上云
  final bool? cloudOk;
  final bool? autoClean;
  final bool? pushJoin;
  final bool? pushRide;
  final bool? pushPrice;
  final bool? pushTodo;
  final int? joinBeforeMin;
  final String? lang;
  /// Wi-Fi 总开关
  final bool? wifiOn;
  const ClipSettings({this.rev, this.bri, this.vol, this.callVol, this.dnd, this.night, this.nightFrom, this.nightTo, this.aod, this.autoOff, this.offHomeS, this.offPageS, this.reduce, this.haptic, this.sayReply, this.recSync, this.caption, this.cloudOk, this.autoClean, this.pushJoin, this.pushRide, this.pushPrice, this.pushTodo, this.joinBeforeMin, this.lang, this.wifiOn});
  factory ClipSettings.fromJson(Map<String, dynamic> j) => ClipSettings(rev: j['rev'] == null ? null : _i(j['rev']), bri: j['bri'] == null ? null : _i(j['bri']), vol: j['vol'] == null ? null : _i(j['vol']), callVol: j['call_vol'] == null ? null : _i(j['call_vol']), dnd: j['dnd'] == null ? null : _b(j['dnd']), night: j['night'] == null ? null : _b(j['night']), nightFrom: j['night_from'] == null ? null : _i(j['night_from']), nightTo: j['night_to'] == null ? null : _i(j['night_to']), aod: j['aod'] == null ? null : _b(j['aod']), autoOff: j['auto_off'] == null ? null : _b(j['auto_off']), offHomeS: j['off_home_s'] == null ? null : _i(j['off_home_s']), offPageS: j['off_page_s'] == null ? null : _i(j['off_page_s']), reduce: j['reduce'] == null ? null : _b(j['reduce']), haptic: j['haptic'] == null ? null : _b(j['haptic']), sayReply: j['say_reply'] == null ? null : _b(j['say_reply']), recSync: j['rec_sync'] == null ? null : _b(j['rec_sync']), caption: j['caption'] == null ? null : _b(j['caption']), cloudOk: j['cloud_ok'] == null ? null : _b(j['cloud_ok']), autoClean: j['auto_clean'] == null ? null : _b(j['auto_clean']), pushJoin: j['push_join'] == null ? null : _b(j['push_join']), pushRide: j['push_ride'] == null ? null : _b(j['push_ride']), pushPrice: j['push_price'] == null ? null : _b(j['push_price']), pushTodo: j['push_todo'] == null ? null : _b(j['push_todo']), joinBeforeMin: j['join_before_min'] == null ? null : _i(j['join_before_min']), lang: j['lang'] == null ? null : _s(j['lang']), wifiOn: j['wifi_on'] == null ? null : _b(j['wifi_on']));
  Map<String, dynamic> toJson() => {if (rev != null) 'rev': rev, if (bri != null) 'bri': bri, if (vol != null) 'vol': vol, if (callVol != null) 'call_vol': callVol, if (dnd != null) 'dnd': dnd, if (night != null) 'night': night, if (nightFrom != null) 'night_from': nightFrom, if (nightTo != null) 'night_to': nightTo, if (aod != null) 'aod': aod, if (autoOff != null) 'auto_off': autoOff, if (offHomeS != null) 'off_home_s': offHomeS, if (offPageS != null) 'off_page_s': offPageS, if (reduce != null) 'reduce': reduce, if (haptic != null) 'haptic': haptic, if (sayReply != null) 'say_reply': sayReply, if (recSync != null) 'rec_sync': recSync, if (caption != null) 'caption': caption, if (cloudOk != null) 'cloud_ok': cloudOk, if (autoClean != null) 'auto_clean': autoClean, if (pushJoin != null) 'push_join': pushJoin, if (pushRide != null) 'push_ride': pushRide, if (pushPrice != null) 'push_price': pushPrice, if (pushTodo != null) 'push_todo': pushTodo, if (joinBeforeMin != null) 'join_before_min': joinBeforeMin, if (lang != null) 'lang': lang, if (wifiOn != null) 'wifi_on': wifiOn};
  ClipSettings copyWith({int? rev, int? bri, int? vol, int? callVol, bool? dnd, bool? night, int? nightFrom, int? nightTo, bool? aod, bool? autoOff, int? offHomeS, int? offPageS, bool? reduce, bool? haptic, bool? sayReply, bool? recSync, bool? caption, bool? cloudOk, bool? autoClean, bool? pushJoin, bool? pushRide, bool? pushPrice, bool? pushTodo, int? joinBeforeMin, String? lang, bool? wifiOn}) => ClipSettings(rev: rev ?? this.rev, bri: bri ?? this.bri, vol: vol ?? this.vol, callVol: callVol ?? this.callVol, dnd: dnd ?? this.dnd, night: night ?? this.night, nightFrom: nightFrom ?? this.nightFrom, nightTo: nightTo ?? this.nightTo, aod: aod ?? this.aod, autoOff: autoOff ?? this.autoOff, offHomeS: offHomeS ?? this.offHomeS, offPageS: offPageS ?? this.offPageS, reduce: reduce ?? this.reduce, haptic: haptic ?? this.haptic, sayReply: sayReply ?? this.sayReply, recSync: recSync ?? this.recSync, caption: caption ?? this.caption, cloudOk: cloudOk ?? this.cloudOk, autoClean: autoClean ?? this.autoClean, pushJoin: pushJoin ?? this.pushJoin, pushRide: pushRide ?? this.pushRide, pushPrice: pushPrice ?? this.pushPrice, pushTodo: pushTodo ?? this.pushTodo, joinBeforeMin: joinBeforeMin ?? this.joinBeforeMin, lang: lang ?? this.lang, wifiOn: wifiOn ?? this.wifiOn);
}

/// 来电设置。
class CallConfig {
  final int? rev;
  /// 来电弹屏
  final bool? popup;
  final bool? vibrate;
  /// 什么时候让 AI 接
  final ECallWhen? answerWhen;
  /// 几秒后交给 AI
  final int? answerSec;
  final int? vipSec;
  /// 遇忙转移已经验证过
  final bool? handoffOk;
  /// 开口先说明是 AI
  final bool? disclose;
  final bool? keepAudio;
  /// 未接来电自动记待办
  final bool? missedTodo;
  /// 拒接时能选的短信
  final List<String>? sms;
  /// 云端代接的号码；从它打来的是转回来的，不再转出去
  final String? relayNo;
  const CallConfig({this.rev, this.popup, this.vibrate, this.answerWhen, this.answerSec, this.vipSec, this.handoffOk, this.disclose, this.keepAudio, this.missedTodo, this.sms, this.relayNo});
  factory CallConfig.fromJson(Map<String, dynamic> j) => CallConfig(rev: j['rev'] == null ? null : _i(j['rev']), popup: j['popup'] == null ? null : _b(j['popup']), vibrate: j['vibrate'] == null ? null : _b(j['vibrate']), answerWhen: j['answer_when'] == null ? null : ECallWhen.parse(_s(j['answer_when'])), answerSec: j['answer_sec'] == null ? null : _i(j['answer_sec']), vipSec: j['vip_sec'] == null ? null : _i(j['vip_sec']), handoffOk: j['handoff_ok'] == null ? null : _b(j['handoff_ok']), disclose: j['disclose'] == null ? null : _b(j['disclose']), keepAudio: j['keep_audio'] == null ? null : _b(j['keep_audio']), missedTodo: j['missed_todo'] == null ? null : _b(j['missed_todo']), sms: j['sms'] == null ? null : _l(j['sms'], (e) => _s(e)), relayNo: j['relay_no'] == null ? null : _s(j['relay_no']));
  Map<String, dynamic> toJson() => {if (rev != null) 'rev': rev, if (popup != null) 'popup': popup, if (vibrate != null) 'vibrate': vibrate, if (answerWhen != null) 'answer_when': answerWhen!.wire, if (answerSec != null) 'answer_sec': answerSec, if (vipSec != null) 'vip_sec': vipSec, if (handoffOk != null) 'handoff_ok': handoffOk, if (disclose != null) 'disclose': disclose, if (keepAudio != null) 'keep_audio': keepAudio, if (missedTodo != null) 'missed_todo': missedTodo, if (sms != null) 'sms': sms, if (relayNo != null) 'relay_no': relayNo};
  CallConfig copyWith({int? rev, bool? popup, bool? vibrate, ECallWhen? answerWhen, int? answerSec, int? vipSec, bool? handoffOk, bool? disclose, bool? keepAudio, bool? missedTodo, List<String>? sms, String? relayNo}) => CallConfig(rev: rev ?? this.rev, popup: popup ?? this.popup, vibrate: vibrate ?? this.vibrate, answerWhen: answerWhen ?? this.answerWhen, answerSec: answerSec ?? this.answerSec, vipSec: vipSec ?? this.vipSec, handoffOk: handoffOk ?? this.handoffOk, disclose: disclose ?? this.disclose, keepAudio: keepAudio ?? this.keepAudio, missedTodo: missedTodo ?? this.missedTodo, sms: sms ?? this.sms, relayNo: relayNo ?? this.relayNo);
}

/// 通话里抽出来的待办。
class CallTodo {
  final int idx;
  final String title;
  final String? detail;
  final int? due;
  final String? who;
  final String? number;
  final bool? added;
  final bool? auto;
  const CallTodo({required this.idx, required this.title, this.detail, this.due, this.who, this.number, this.added, this.auto});
  factory CallTodo.fromJson(Map<String, dynamic> j) => CallTodo(idx: _i(j['idx']), title: _s(j['title']), detail: j['detail'] == null ? null : _s(j['detail']), due: j['due'] == null ? null : _i(j['due']), who: j['who'] == null ? null : _s(j['who']), number: j['number'] == null ? null : _s(j['number']), added: j['added'] == null ? null : _b(j['added']), auto: j['auto'] == null ? null : _b(j['auto']));
  Map<String, dynamic> toJson() => {'idx': idx, 'title': title, if (detail != null) 'detail': detail, if (due != null) 'due': due, if (who != null) 'who': who, if (number != null) 'number': number, if (added != null) 'added': added, if (auto != null) 'auto': auto};
  CallTodo copyWith({int? idx, String? title, String? detail, int? due, String? who, String? number, bool? added, bool? auto}) => CallTodo(idx: idx ?? this.idx, title: title ?? this.title, detail: detail ?? this.detail, due: due ?? this.due, who: who ?? this.who, number: number ?? this.number, added: added ?? this.added, auto: auto ?? this.auto);
}

/// 一项自检的结果。id 见 protocol/selftest.json。
class DiagItem {
  final String id;
  final EDiagSt st;
  final double? val;
  final double? lo;
  final double? hi;
  final String? unit;
  final int? ms;
  final ELayer? layer;
  /// 坏了大概率是什么
  final String? why;
  /// 要人看的时候问什么
  final String? ask;
  /// 原始测量值
  final String? extra;
  const DiagItem({required this.id, required this.st, this.val, this.lo, this.hi, this.unit, this.ms, this.layer, this.why, this.ask, this.extra});
  factory DiagItem.fromJson(Map<String, dynamic> j) => DiagItem(id: _s(j['id']), st: EDiagSt.parse(_s(j['st'])), val: j['val'] == null ? null : _d(j['val']), lo: j['lo'] == null ? null : _d(j['lo']), hi: j['hi'] == null ? null : _d(j['hi']), unit: j['unit'] == null ? null : _s(j['unit']), ms: j['ms'] == null ? null : _i(j['ms']), layer: j['layer'] == null ? null : ELayer.parse(_s(j['layer'])), why: j['why'] == null ? null : _s(j['why']), ask: j['ask'] == null ? null : _s(j['ask']), extra: j['extra'] == null ? null : _s(j['extra']));
  Map<String, dynamic> toJson() => {'id': id, 'st': st.wire, if (val != null) 'val': val, if (lo != null) 'lo': lo, if (hi != null) 'hi': hi, if (unit != null) 'unit': unit, if (ms != null) 'ms': ms, if (layer != null) 'layer': layer!.wire, if (why != null) 'why': why, if (ask != null) 'ask': ask, if (extra != null) 'extra': extra};
  DiagItem copyWith({String? id, EDiagSt? st, double? val, double? lo, double? hi, String? unit, int? ms, ELayer? layer, String? why, String? ask, String? extra}) => DiagItem(id: id ?? this.id, st: st ?? this.st, val: val ?? this.val, lo: lo ?? this.lo, hi: hi ?? this.hi, unit: unit ?? this.unit, ms: ms ?? this.ms, layer: layer ?? this.layer, why: why ?? this.why, ask: ask ?? this.ask, extra: extra ?? this.extra);
}

/// 一条埋点。名字见 protocol/events.json。不许带标题、人名、号码、录音文字。
class TraceEvt {
  /// Unix 毫秒，没对时为 0
  final int t;
  /// 开机后的毫秒
  final int up;
  final String n;
  final ELayer? layer;
  final bool? ok;
  final int? a;
  final int? b;
  final int? c;
  final String? s;
  const TraceEvt({required this.t, required this.up, required this.n, this.layer, this.ok, this.a, this.b, this.c, this.s});
  factory TraceEvt.fromJson(Map<String, dynamic> j) => TraceEvt(t: _i(j['t']), up: _i(j['up']), n: _s(j['n']), layer: j['layer'] == null ? null : ELayer.parse(_s(j['layer'])), ok: j['ok'] == null ? null : _b(j['ok']), a: j['a'] == null ? null : _i(j['a']), b: j['b'] == null ? null : _i(j['b']), c: j['c'] == null ? null : _i(j['c']), s: j['s'] == null ? null : _s(j['s']));
  Map<String, dynamic> toJson() => {'t': t, 'up': up, 'n': n, if (layer != null) 'layer': layer!.wire, if (ok != null) 'ok': ok, if (a != null) 'a': a, if (b != null) 'b': b, if (c != null) 'c': c, if (s != null) 's': s};
  TraceEvt copyWith({int? t, int? up, String? n, ELayer? layer, bool? ok, int? a, int? b, int? c, String? s}) => TraceEvt(t: t ?? this.t, up: up ?? this.up, n: n ?? this.n, layer: layer ?? this.layer, ok: ok ?? this.ok, a: a ?? this.a, b: b ?? this.b, c: c ?? this.c, s: s ?? this.s);
}

/// 上一次绑定是怎么结束的，以及证明。
class EndedProof {
  final EEndedWhy why;
  final String bindId;
  final int ctr;
  final String mac;
  const EndedProof({required this.why, required this.bindId, required this.ctr, required this.mac});
  factory EndedProof.fromJson(Map<String, dynamic> j) => EndedProof(why: EEndedWhy.parse(_s(j['why'])), bindId: _s(j['bind_id']), ctr: _i(j['ctr']), mac: _s(j['mac']));
  Map<String, dynamic> toJson() => {'why': why.wire, 'bind_id': bindId, 'ctr': ctr, 'mac': mac};
  EndedProof copyWith({EEndedWhy? why, String? bindId, int? ctr, String? mac}) => EndedProof(why: why ?? this.why, bindId: bindId ?? this.bindId, ctr: ctr ?? this.ctr, mac: mac ?? this.mac);
}

/// 发给背夹的请求。R 是返回值的类型。
abstract interface class ClipRequest<R> {
  String get op;
  Map<String, dynamic> toJson();
  R parseRsp(Map<String, dynamic> data);
}

/// 没有返回字段的操作用它。
class Ack {
  const Ack();
}

/// 连上后第一条。
class HelloReq implements ClipRequest<HelloRsp> {
  final String nApp;
  final int proto;
  final String appVer;
  final EPlatform platform;
  final String? phoneName;
  const HelloReq({required this.nApp, required this.proto, required this.appVer, required this.platform, this.phoneName});
  factory HelloReq.fromJson(Map<String, dynamic> j) => HelloReq(nApp: _s(j['n_app']), proto: _i(j['proto']), appVer: _s(j['app_ver']), platform: EPlatform.parse(_s(j['platform'])), phoneName: j['phone_name'] == null ? null : _s(j['phone_name']));
  @override
  Map<String, dynamic> toJson() => {'op': 'hello', 'n_app': nApp, 'proto': proto, 'app_ver': appVer, 'platform': platform.wire, if (phoneName != null) 'phone_name': phoneName};
  HelloReq copyWith({String? nApp, int? proto, String? appVer, EPlatform? platform, String? phoneName}) => HelloReq(nApp: nApp ?? this.nApp, proto: proto ?? this.proto, appVer: appVer ?? this.appVer, platform: platform ?? this.platform, phoneName: phoneName ?? this.phoneName);
  @override
  String get op => 'hello';
  @override
  HelloRsp parseRsp(Map<String, dynamic> data) => HelloRsp.fromJson(data);
}

/// hello 的返回
class HelloRsp {
  final String nClip;
  final String deviceId;
  final int proto;
  final String fw;
  final EBindSt st;
  const HelloRsp({required this.nClip, required this.deviceId, required this.proto, required this.fw, required this.st});
  factory HelloRsp.fromJson(Map<String, dynamic> j) => HelloRsp(nClip: _s(j['n_clip']), deviceId: _s(j['device_id']), proto: _i(j['proto']), fw: _s(j['fw']), st: EBindSt.parse(_s(j['st'])));
  Map<String, dynamic> toJson() => {'n_clip': nClip, 'device_id': deviceId, 'proto': proto, 'fw': fw, 'st': st.wire};
  HelloRsp copyWith({String? nClip, String? deviceId, int? proto, String? fw, EBindSt? st}) => HelloRsp(nClip: nClip ?? this.nClip, deviceId: deviceId ?? this.deviceId, proto: proto ?? this.proto, fw: fw ?? this.fw, st: st ?? this.st);
}

/// 互相证明持有同一把会话密钥。过了这一步，其他操作才放行。
class AuthReq implements ClipRequest<AuthRsp> {
  final String mac;
  const AuthReq({required this.mac});
  factory AuthReq.fromJson(Map<String, dynamic> j) => AuthReq(mac: _s(j['mac']));
  @override
  Map<String, dynamic> toJson() => {'op': 'auth', 'mac': mac};
  AuthReq copyWith({String? mac}) => AuthReq(mac: mac ?? this.mac);
  @override
  String get op => 'auth';
  @override
  AuthRsp parseRsp(Map<String, dynamic> data) => AuthRsp.fromJson(data);
}

/// auth 的返回
class AuthRsp {
  final String mac;
  final int bootId;
  final bool timeOk;
  final List<String> caps;
  final ClipRevs revs;
  const AuthRsp({required this.mac, required this.bootId, required this.timeOk, required this.caps, required this.revs});
  factory AuthRsp.fromJson(Map<String, dynamic> j) => AuthRsp(mac: _s(j['mac']), bootId: _i(j['boot_id']), timeOk: _b(j['time_ok']), caps: _l(j['caps'], (e) => _s(e)), revs: ClipRevs.fromJson(_m(j['revs'])));
  Map<String, dynamic> toJson() => {'mac': mac, 'boot_id': bootId, 'time_ok': timeOk, 'caps': caps, 'revs': revs.toJson()};
  AuthRsp copyWith({String? mac, int? bootId, bool? timeOk, List<String>? caps, ClipRevs? revs}) => AuthRsp(mac: mac ?? this.mac, bootId: bootId ?? this.bootId, timeOk: timeOk ?? this.timeOk, caps: caps ?? this.caps, revs: revs ?? this.revs);
}

/// 每次连上必发。
class TimeSetReq implements ClipRequest<Ack> {
  final int epochMs;
  final int tzMin;
  final String? tz;
  const TimeSetReq({required this.epochMs, required this.tzMin, this.tz});
  factory TimeSetReq.fromJson(Map<String, dynamic> j) => TimeSetReq(epochMs: _i(j['epoch_ms']), tzMin: _i(j['tz_min']), tz: j['tz'] == null ? null : _s(j['tz']));
  @override
  Map<String, dynamic> toJson() => {'op': 'time_set', 'epoch_ms': epochMs, 'tz_min': tzMin, if (tz != null) 'tz': tz};
  TimeSetReq copyWith({int? epochMs, int? tzMin, String? tz}) => TimeSetReq(epochMs: epochMs ?? this.epochMs, tzMin: tzMin ?? this.tzMin, tz: tz ?? this.tz);
  @override
  String get op => 'time_set';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 要一次完整状态。
class StateGetReq implements ClipRequest<PushState> {
  const StateGetReq();
  factory StateGetReq.fromJson(Map<String, dynamic> j) => const StateGetReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'state_get'};
  @override
  String get op => 'state_get';
  @override
  PushState parseRsp(Map<String, dynamic> data) => PushState.fromJson(data);
}

class SettingsGetReq implements ClipRequest<SettingsGetRsp> {
  const SettingsGetReq();
  factory SettingsGetReq.fromJson(Map<String, dynamic> j) => const SettingsGetReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'settings_get'};
  @override
  String get op => 'settings_get';
  @override
  SettingsGetRsp parseRsp(Map<String, dynamic> data) => SettingsGetRsp.fromJson(data);
}

/// settings_get 的返回
class SettingsGetRsp {
  final ClipSettings set;
  final CallConfig call;
  const SettingsGetRsp({required this.set, required this.call});
  factory SettingsGetRsp.fromJson(Map<String, dynamic> j) => SettingsGetRsp(set: ClipSettings.fromJson(_m(j['set'])), call: CallConfig.fromJson(_m(j['call'])));
  Map<String, dynamic> toJson() => {'set': set.toJson(), 'call': call.toJson()};
  SettingsGetRsp copyWith({ClipSettings? set, CallConfig? call}) => SettingsGetRsp(set: set ?? this.set, call: call ?? this.call);
}

/// 只发变了的字段。
class SettingsSetReq implements ClipRequest<SettingsSetRsp> {
  final ClipSettings? set;
  final CallConfig? call;
  const SettingsSetReq({this.set, this.call});
  factory SettingsSetReq.fromJson(Map<String, dynamic> j) => SettingsSetReq(set: j['set'] == null ? null : ClipSettings.fromJson(_m(j['set'])), call: j['call'] == null ? null : CallConfig.fromJson(_m(j['call'])));
  @override
  Map<String, dynamic> toJson() => {'op': 'settings_set', if (set != null) 'set': set!.toJson(), if (call != null) 'call': call!.toJson()};
  SettingsSetReq copyWith({ClipSettings? set, CallConfig? call}) => SettingsSetReq(set: set ?? this.set, call: call ?? this.call);
  @override
  String get op => 'settings_set';
  @override
  SettingsSetRsp parseRsp(Map<String, dynamic> data) => SettingsSetRsp.fromJson(data);
}

/// settings_set 的返回
class SettingsSetRsp {
  final int rev;
  const SettingsSetRsp({required this.rev});
  factory SettingsSetRsp.fromJson(Map<String, dynamic> j) => SettingsSetRsp(rev: _i(j['rev']));
  Map<String, dynamic> toJson() => {'rev': rev};
  SettingsSetRsp copyWith({int? rev}) => SettingsSetRsp(rev: rev ?? this.rev);
}

/// 找背夹：振动加亮灯，最多 30 秒。
class LocateReq implements ClipRequest<Ack> {
  final bool on;
  const LocateReq({required this.on});
  factory LocateReq.fromJson(Map<String, dynamic> j) => LocateReq(on: _b(j['on']));
  @override
  Map<String, dynamic> toJson() => {'op': 'locate', 'on': on};
  LocateReq copyWith({bool? on}) => LocateReq(on: on ?? this.on);
  @override
  String get op => 'locate';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 录音中会先保存。
class PowerReq implements ClipRequest<Ack> {
  /// reboot 或 off
  final String do_;
  const PowerReq({required this.do_});
  factory PowerReq.fromJson(Map<String, dynamic> j) => PowerReq(do_: _s(j['do']));
  @override
  Map<String, dynamic> toJson() => {'op': 'power', 'do': do_};
  PowerReq copyWith({String? do_}) => PowerReq(do_: do_ ?? this.do_);
  @override
  String get op => 'power';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 分批发，first 是第一批，more=false 是最后一批；full 时最后一批到了才整体替换。
class CalSyncReq implements ClipRequest<CalSyncRsp> {
  final int rev;
  final bool full;
  final bool first;
  final bool more;
  final int? from;
  final int? to;
  final List<ClipEvent> events;
  final List<String>? del;
  const CalSyncReq({required this.rev, required this.full, required this.first, required this.more, this.from, this.to, required this.events, this.del});
  factory CalSyncReq.fromJson(Map<String, dynamic> j) => CalSyncReq(rev: _i(j['rev']), full: _b(j['full']), first: _b(j['first']), more: _b(j['more']), from: j['from'] == null ? null : _i(j['from']), to: j['to'] == null ? null : _i(j['to']), events: _l(j['events'], (e) => ClipEvent.fromJson(_m(e))), del: j['del'] == null ? null : _l(j['del'], (e) => _s(e)));
  @override
  Map<String, dynamic> toJson() => {'op': 'cal_sync', 'rev': rev, 'full': full, 'first': first, 'more': more, if (from != null) 'from': from, if (to != null) 'to': to, 'events': events.map((e) => e.toJson()).toList(), if (del != null) 'del': del};
  CalSyncReq copyWith({int? rev, bool? full, bool? first, bool? more, int? from, int? to, List<ClipEvent>? events, List<String>? del}) => CalSyncReq(rev: rev ?? this.rev, full: full ?? this.full, first: first ?? this.first, more: more ?? this.more, from: from ?? this.from, to: to ?? this.to, events: events ?? this.events, del: del ?? this.del);
  @override
  String get op => 'cal_sync';
  @override
  CalSyncRsp parseRsp(Map<String, dynamic> data) => CalSyncRsp.fromJson(data);
}

/// cal_sync 的返回
class CalSyncRsp {
  final int rev;
  final int n;
  const CalSyncRsp({required this.rev, required this.n});
  factory CalSyncRsp.fromJson(Map<String, dynamic> j) => CalSyncRsp(rev: _i(j['rev']), n: _i(j['n']));
  Map<String, dynamic> toJson() => {'rev': rev, 'n': n};
  CalSyncRsp copyWith({int? rev, int? n}) => CalSyncRsp(rev: rev ?? this.rev, n: n ?? this.n);
}

/// 整体替换。
class TrackPutReq implements ClipRequest<Ack> {
  final List<TrackItem> items;
  const TrackPutReq({required this.items});
  factory TrackPutReq.fromJson(Map<String, dynamic> j) => TrackPutReq(items: _l(j['items'], (e) => TrackItem.fromJson(_m(e))));
  @override
  Map<String, dynamic> toJson() => {'op': 'track_put', 'items': items.map((e) => e.toJson()).toList()};
  TrackPutReq copyWith({List<TrackItem>? items}) => TrackPutReq(items: items ?? this.items);
  @override
  String get op => 'track_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// App 的主库发给背夹。
class TodoSyncReq implements ClipRequest<TodoSyncRsp> {
  final int rev;
  final bool full;
  final bool first;
  final bool more;
  final List<Todo> items;
  final List<String>? del;
  const TodoSyncReq({required this.rev, required this.full, required this.first, required this.more, required this.items, this.del});
  factory TodoSyncReq.fromJson(Map<String, dynamic> j) => TodoSyncReq(rev: _i(j['rev']), full: _b(j['full']), first: _b(j['first']), more: _b(j['more']), items: _l(j['items'], (e) => Todo.fromJson(_m(e))), del: j['del'] == null ? null : _l(j['del'], (e) => _s(e)));
  @override
  Map<String, dynamic> toJson() => {'op': 'todo_sync', 'rev': rev, 'full': full, 'first': first, 'more': more, 'items': items.map((e) => e.toJson()).toList(), if (del != null) 'del': del};
  TodoSyncReq copyWith({int? rev, bool? full, bool? first, bool? more, List<Todo>? items, List<String>? del}) => TodoSyncReq(rev: rev ?? this.rev, full: full ?? this.full, first: first ?? this.first, more: more ?? this.more, items: items ?? this.items, del: del ?? this.del);
  @override
  String get op => 'todo_sync';
  @override
  TodoSyncRsp parseRsp(Map<String, dynamic> data) => TodoSyncRsp.fromJson(data);
}

/// todo_sync 的返回
class TodoSyncRsp {
  final int rev;
  final int n;
  const TodoSyncRsp({required this.rev, required this.n});
  factory TodoSyncRsp.fromJson(Map<String, dynamic> j) => TodoSyncRsp(rev: _i(j['rev']), n: _i(j['n']));
  Map<String, dynamic> toJson() => {'rev': rev, 'n': n};
  TodoSyncRsp copyWith({int? rev, int? n}) => TodoSyncRsp(rev: rev ?? this.rev, n: n ?? this.n);
}

/// App 读背夹的副本，用来对账。
class TodoPullReq implements ClipRequest<TodoPullRsp> {
  final String? cursor;
  final int limit;
  const TodoPullReq({this.cursor, required this.limit});
  factory TodoPullReq.fromJson(Map<String, dynamic> j) => TodoPullReq(cursor: j['cursor'] == null ? null : _s(j['cursor']), limit: _i(j['limit']));
  @override
  Map<String, dynamic> toJson() => {'op': 'todo_pull', if (cursor != null) 'cursor': cursor, 'limit': limit};
  TodoPullReq copyWith({String? cursor, int? limit}) => TodoPullReq(cursor: cursor ?? this.cursor, limit: limit ?? this.limit);
  @override
  String get op => 'todo_pull';
  @override
  TodoPullRsp parseRsp(Map<String, dynamic> data) => TodoPullRsp.fromJson(data);
}

/// todo_pull 的返回
class TodoPullRsp {
  final List<Todo> items;
  final String? next;
  const TodoPullRsp({required this.items, this.next});
  factory TodoPullRsp.fromJson(Map<String, dynamic> j) => TodoPullRsp(items: _l(j['items'], (e) => Todo.fromJson(_m(e))), next: j['next'] == null ? null : _s(j['next']));
  Map<String, dynamic> toJson() => {'items': items.map((e) => e.toJson()).toList(), if (next != null) 'next': next};
  TodoPullRsp copyWith({List<Todo>? items, String? next}) => TodoPullRsp(items: items ?? this.items, next: next ?? this.next);
}

/// 同一个 id 再发就是更新；rev 小的忽略。
class CardPutReq implements ClipRequest<Ack> {
  final PushCard card;
  const CardPutReq({required this.card});
  factory CardPutReq.fromJson(Map<String, dynamic> j) => CardPutReq(card: PushCard.fromJson(_m(j['card'])));
  @override
  Map<String, dynamic> toJson() => {'op': 'card_put', 'card': card.toJson()};
  CardPutReq copyWith({PushCard? card}) => CardPutReq(card: card ?? this.card);
  @override
  String get op => 'card_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 会议改期、手机上已经办了。
class CardDelReq implements ClipRequest<Ack> {
  final String id;
  final String? why;
  const CardDelReq({required this.id, this.why});
  factory CardDelReq.fromJson(Map<String, dynamic> j) => CardDelReq(id: _s(j['id']), why: j['why'] == null ? null : _s(j['why']));
  @override
  Map<String, dynamic> toJson() => {'op': 'card_del', 'id': id, if (why != null) 'why': why};
  CardDelReq copyWith({String? id, String? why}) => CardDelReq(id: id ?? this.id, why: why ?? this.why);
  @override
  String get op => 'card_del';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 对账用。
class CardListReq implements ClipRequest<CardListRsp> {
  const CardListReq();
  factory CardListReq.fromJson(Map<String, dynamic> j) => const CardListReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'card_list'};
  @override
  String get op => 'card_list';
  @override
  CardListRsp parseRsp(Map<String, dynamic> data) => CardListRsp.fromJson(data);
}

/// card_list 的返回
class CardListRsp {
  final List<String> ids;
  const CardListRsp({required this.ids});
  factory CardListRsp.fromJson(Map<String, dynamic> j) => CardListRsp(ids: _l(j['ids'], (e) => _s(e)));
  Map<String, dynamic> toJson() => {'ids': ids};
  CardListRsp copyWith({List<String>? ids}) => CardListRsp(ids: ids ?? this.ids);
}

/// 往对话里加；同 id 是更新。
class TalkPutReq implements ClipRequest<Ack> {
  final List<TalkLine> items;
  const TalkPutReq({required this.items});
  factory TalkPutReq.fromJson(Map<String, dynamic> j) => TalkPutReq(items: _l(j['items'], (e) => TalkLine.fromJson(_m(e))));
  @override
  Map<String, dynamic> toJson() => {'op': 'talk_put', 'items': items.map((e) => e.toJson()).toList()};
  TalkPutReq copyWith({List<TalkLine>? items}) => TalkPutReq(items: items ?? this.items);
  @override
  String get op => 'talk_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 一个动作办到哪一步了。handed_off 只表示已在手机打开，不等于办成。
class ActPutReq implements ClipRequest<Ack> {
  final String actId;
  final String? cardId;
  final ERun run;
  final EActSt st;
  final int? step;
  final List<String>? steps;
  final String? title;
  final String? text;
  final ClipButton? yes;
  final ClipButton? no;
  final String? err;
  const ActPutReq({required this.actId, this.cardId, required this.run, required this.st, this.step, this.steps, this.title, this.text, this.yes, this.no, this.err});
  factory ActPutReq.fromJson(Map<String, dynamic> j) => ActPutReq(actId: _s(j['act_id']), cardId: j['card_id'] == null ? null : _s(j['card_id']), run: ERun.parse(_s(j['run'])), st: EActSt.parse(_s(j['st'])), step: j['step'] == null ? null : _i(j['step']), steps: j['steps'] == null ? null : _l(j['steps'], (e) => _s(e)), title: j['title'] == null ? null : _s(j['title']), text: j['text'] == null ? null : _s(j['text']), yes: j['yes'] == null ? null : ClipButton.fromJson(_m(j['yes'])), no: j['no'] == null ? null : ClipButton.fromJson(_m(j['no'])), err: j['err'] == null ? null : _s(j['err']));
  @override
  Map<String, dynamic> toJson() => {'op': 'act_put', 'act_id': actId, if (cardId != null) 'card_id': cardId, 'run': run.wire, 'st': st.wire, if (step != null) 'step': step, if (steps != null) 'steps': steps, if (title != null) 'title': title, if (text != null) 'text': text, if (yes != null) 'yes': yes!.toJson(), if (no != null) 'no': no!.toJson(), if (err != null) 'err': err};
  ActPutReq copyWith({String? actId, String? cardId, ERun? run, EActSt? st, int? step, List<String>? steps, String? title, String? text, ClipButton? yes, ClipButton? no, String? err}) => ActPutReq(actId: actId ?? this.actId, cardId: cardId ?? this.cardId, run: run ?? this.run, st: st ?? this.st, step: step ?? this.step, steps: steps ?? this.steps, title: title ?? this.title, text: text ?? this.text, yes: yes ?? this.yes, no: no ?? this.no, err: err ?? this.err);
  @override
  String get op => 'act_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

class RidePutReq implements ClipRequest<Ack> {
  final RideInfo ride;
  const RidePutReq({required this.ride});
  factory RidePutReq.fromJson(Map<String, dynamic> j) => RidePutReq(ride: RideInfo.fromJson(_m(j['ride'])));
  @override
  Map<String, dynamic> toJson() => {'op': 'ride_put', 'ride': ride.toJson()};
  RidePutReq copyWith({RideInfo? ride}) => RidePutReq(ride: ride ?? this.ride);
  @override
  String get op => 'ride_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

class PricePutReq implements ClipRequest<Ack> {
  final PriceInfo price;
  const PricePutReq({required this.price});
  factory PricePutReq.fromJson(Map<String, dynamic> j) => PricePutReq(price: PriceInfo.fromJson(_m(j['price'])));
  @override
  Map<String, dynamic> toJson() => {'op': 'price_put', 'price': price.toJson()};
  PricePutReq copyWith({PriceInfo? price}) => PricePutReq(price: price ?? this.price);
  @override
  String get op => 'price_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

class BadgeSetReq implements ClipRequest<Ack> {
  final BadgeInfo badge;
  const BadgeSetReq({required this.badge});
  factory BadgeSetReq.fromJson(Map<String, dynamic> j) => BadgeSetReq(badge: BadgeInfo.fromJson(_m(j['badge'])));
  @override
  Map<String, dynamic> toJson() => {'op': 'badge_set', 'badge': badge.toJson()};
  BadgeSetReq copyWith({BadgeInfo? badge}) => BadgeSetReq(badge: badge ?? this.badge);
  @override
  String get op => 'badge_set';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 对方打开了名片页，或者回递了名片。
class BadgeEvtReq implements ClipRequest<Ack> {
  final bool? opened;
  final PeerCard? peer;
  const BadgeEvtReq({this.opened, this.peer});
  factory BadgeEvtReq.fromJson(Map<String, dynamic> j) => BadgeEvtReq(opened: j['opened'] == null ? null : _b(j['opened']), peer: j['peer'] == null ? null : PeerCard.fromJson(_m(j['peer'])));
  @override
  Map<String, dynamic> toJson() => {'op': 'badge_evt', if (opened != null) 'opened': opened, if (peer != null) 'peer': peer!.toJson()};
  BadgeEvtReq copyWith({bool? opened, PeerCard? peer}) => BadgeEvtReq(opened: opened ?? this.opened, peer: peer ?? this.peer);
  @override
  String get op => 'badge_evt';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 一次说话的中间和最终结果。
class AiPutReq implements ClipRequest<Ack> {
  final String reqId;
  final EAiPhase phase;
  /// 识别出的原话
  final String? say;
  final String? kicker;
  final String? head;
  final String? body;
  final List<ClipButton>? btns;
  final ClipButton? link;
  /// 不自动收起
  final bool? keep;
  final bool? undo;
  /// 要不要留进记录
  final ERecKind? record;
  /// 结果出来 1.6 秒后自动做，不用再按：亮出名片
  final ClipAction? auto;
  final String? err;
  const AiPutReq({required this.reqId, required this.phase, this.say, this.kicker, this.head, this.body, this.btns, this.link, this.keep, this.undo, this.record, this.auto, this.err});
  factory AiPutReq.fromJson(Map<String, dynamic> j) => AiPutReq(reqId: _s(j['req_id']), phase: EAiPhase.parse(_s(j['phase'])), say: j['say'] == null ? null : _s(j['say']), kicker: j['kicker'] == null ? null : _s(j['kicker']), head: j['head'] == null ? null : _s(j['head']), body: j['body'] == null ? null : _s(j['body']), btns: j['btns'] == null ? null : _l(j['btns'], (e) => ClipButton.fromJson(_m(e))), link: j['link'] == null ? null : ClipButton.fromJson(_m(j['link'])), keep: j['keep'] == null ? null : _b(j['keep']), undo: j['undo'] == null ? null : _b(j['undo']), record: j['record'] == null ? null : ERecKind.parse(_s(j['record'])), auto: j['auto'] == null ? null : ClipAction.fromJson(_m(j['auto'])), err: j['err'] == null ? null : _s(j['err']));
  @override
  Map<String, dynamic> toJson() => {'op': 'ai_put', 'req_id': reqId, 'phase': phase.wire, if (say != null) 'say': say, if (kicker != null) 'kicker': kicker, if (head != null) 'head': head, if (body != null) 'body': body, if (btns != null) 'btns': btns!.map((e) => e.toJson()).toList(), if (link != null) 'link': link!.toJson(), if (keep != null) 'keep': keep, if (undo != null) 'undo': undo, if (record != null) 'record': record!.wire, if (auto != null) 'auto': auto!.toJson(), if (err != null) 'err': err};
  AiPutReq copyWith({String? reqId, EAiPhase? phase, String? say, String? kicker, String? head, String? body, List<ClipButton>? btns, ClipButton? link, bool? keep, bool? undo, ERecKind? record, ClipAction? auto, String? err}) => AiPutReq(reqId: reqId ?? this.reqId, phase: phase ?? this.phase, say: say ?? this.say, kicker: kicker ?? this.kicker, head: head ?? this.head, body: body ?? this.body, btns: btns ?? this.btns, link: link ?? this.link, keep: keep ?? this.keep, undo: undo ?? this.undo, record: record ?? this.record, auto: auto ?? this.auto, err: err ?? this.err);
  @override
  String get op => 'ai_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 接着从大数据通道发语音帧，会话号 = play_id。16 kHz 单声道 Opus。
class PlayBeginReq implements ClipRequest<Ack> {
  final int playId;
  final EPlayKind kind;
  final String? text;
  const PlayBeginReq({required this.playId, required this.kind, this.text});
  factory PlayBeginReq.fromJson(Map<String, dynamic> j) => PlayBeginReq(playId: _i(j['play_id']), kind: EPlayKind.parse(_s(j['kind'])), text: j['text'] == null ? null : _s(j['text']));
  @override
  Map<String, dynamic> toJson() => {'op': 'play_begin', 'play_id': playId, 'kind': kind.wire, if (text != null) 'text': text};
  PlayBeginReq copyWith({int? playId, EPlayKind? kind, String? text}) => PlayBeginReq(playId: playId ?? this.playId, kind: kind ?? this.kind, text: text ?? this.text);
  @override
  String get op => 'play_begin';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 数据发完了；背夹放完缓冲后推 play_evt(done)。
class PlayEndReq implements ClipRequest<Ack> {
  final int playId;
  const PlayEndReq({required this.playId});
  factory PlayEndReq.fromJson(Map<String, dynamic> j) => PlayEndReq(playId: _i(j['play_id']));
  @override
  Map<String, dynamic> toJson() => {'op': 'play_end', 'play_id': playId};
  PlayEndReq copyWith({int? playId}) => PlayEndReq(playId: playId ?? this.playId);
  @override
  String get op => 'play_end';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 立刻停。
class PlayStopReq implements ClipRequest<Ack> {
  const PlayStopReq();
  factory PlayStopReq.fromJson(Map<String, dynamic> j) => const PlayStopReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'play_stop'};
  @override
  String get op => 'play_stop';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// App 远程开停、AI 听懂「开始录音」时用。
class RecCtlReq implements ClipRequest<RecCtlRsp> {
  final ERecDo do_;
  final String? title;
  final String? eventId;
  const RecCtlReq({required this.do_, this.title, this.eventId});
  factory RecCtlReq.fromJson(Map<String, dynamic> j) => RecCtlReq(do_: ERecDo.parse(_s(j['do'])), title: j['title'] == null ? null : _s(j['title']), eventId: j['event_id'] == null ? null : _s(j['event_id']));
  @override
  Map<String, dynamic> toJson() => {'op': 'rec_ctl', 'do': do_.wire, if (title != null) 'title': title, if (eventId != null) 'event_id': eventId};
  RecCtlReq copyWith({ERecDo? do_, String? title, String? eventId}) => RecCtlReq(do_: do_ ?? this.do_, title: title ?? this.title, eventId: eventId ?? this.eventId);
  @override
  String get op => 'rec_ctl';
  @override
  RecCtlRsp parseRsp(Map<String, dynamic> data) => RecCtlRsp.fromJson(data);
}

/// rec_ctl 的返回
class RecCtlRsp {
  final String? id;
  final ERecState? state;
  const RecCtlRsp({this.id, this.state});
  factory RecCtlRsp.fromJson(Map<String, dynamic> j) => RecCtlRsp(id: j['id'] == null ? null : _s(j['id']), state: j['state'] == null ? null : ERecState.parse(_s(j['state'])));
  Map<String, dynamic> toJson() => {if (id != null) 'id': id, if (state != null) 'state': state!.wire};
  RecCtlRsp copyWith({String? id, ERecState? state}) => RecCtlRsp(id: id ?? this.id, state: state ?? this.state);
}

/// 按时间倒序。
class RecListReq implements ClipRequest<RecListRsp> {
  final ERecKind? kind;
  final String? cursor;
  final int limit;
  const RecListReq({this.kind, this.cursor, required this.limit});
  factory RecListReq.fromJson(Map<String, dynamic> j) => RecListReq(kind: j['kind'] == null ? null : ERecKind.parse(_s(j['kind'])), cursor: j['cursor'] == null ? null : _s(j['cursor']), limit: _i(j['limit']));
  @override
  Map<String, dynamic> toJson() => {'op': 'rec_list', if (kind != null) 'kind': kind!.wire, if (cursor != null) 'cursor': cursor, 'limit': limit};
  RecListReq copyWith({ERecKind? kind, String? cursor, int? limit}) => RecListReq(kind: kind ?? this.kind, cursor: cursor ?? this.cursor, limit: limit ?? this.limit);
  @override
  String get op => 'rec_list';
  @override
  RecListRsp parseRsp(Map<String, dynamic> data) => RecListRsp.fromJson(data);
}

/// rec_list 的返回
class RecListRsp {
  final List<RecItem> items;
  final String? next;
  const RecListRsp({required this.items, this.next});
  factory RecListRsp.fromJson(Map<String, dynamic> j) => RecListRsp(items: _l(j['items'], (e) => RecItem.fromJson(_m(e))), next: j['next'] == null ? null : _s(j['next']));
  Map<String, dynamic> toJson() => {'items': items.map((e) => e.toJson()).toList(), if (next != null) 'next': next};
  RecListRsp copyWith({List<RecItem>? items, String? next}) => RecListRsp(items: items ?? this.items, next: next ?? this.next);
}

/// 一场录音的段和标记，多了就翻页。
class RecGetReq implements ClipRequest<RecGetRsp> {
  final String id;
  final int? segFrom;
  final int? markFrom;
  const RecGetReq({required this.id, this.segFrom, this.markFrom});
  factory RecGetReq.fromJson(Map<String, dynamic> j) => RecGetReq(id: _s(j['id']), segFrom: j['seg_from'] == null ? null : _i(j['seg_from']), markFrom: j['mark_from'] == null ? null : _i(j['mark_from']));
  @override
  Map<String, dynamic> toJson() => {'op': 'rec_get', 'id': id, if (segFrom != null) 'seg_from': segFrom, if (markFrom != null) 'mark_from': markFrom};
  RecGetReq copyWith({String? id, int? segFrom, int? markFrom}) => RecGetReq(id: id ?? this.id, segFrom: segFrom ?? this.segFrom, markFrom: markFrom ?? this.markFrom);
  @override
  String get op => 'rec_get';
  @override
  RecGetRsp parseRsp(Map<String, dynamic> data) => RecGetRsp.fromJson(data);
}

/// rec_get 的返回
class RecGetRsp {
  final RecItem rec;
  final List<RecSegment> segs;
  final List<RecMark> marks;
  final bool more;
  const RecGetRsp({required this.rec, required this.segs, required this.marks, required this.more});
  factory RecGetRsp.fromJson(Map<String, dynamic> j) => RecGetRsp(rec: RecItem.fromJson(_m(j['rec'])), segs: _l(j['segs'], (e) => RecSegment.fromJson(_m(e))), marks: _l(j['marks'], (e) => RecMark.fromJson(_m(e))), more: _b(j['more']));
  Map<String, dynamic> toJson() => {'rec': rec.toJson(), 'segs': segs.map((e) => e.toJson()).toList(), 'marks': marks.map((e) => e.toJson()).toList(), 'more': more};
  RecGetRsp copyWith({RecItem? rec, List<RecSegment>? segs, List<RecMark>? marks, bool? more}) => RecGetRsp(rec: rec ?? this.rec, segs: segs ?? this.segs, marks: marks ?? this.marks, more: more ?? this.more);
}

/// 手机已经收到并校验过这一段。只有全部确认过的录音才允许被自动清理。
class RecAckReq implements ClipRequest<RecAckRsp> {
  final String id;
  final int seg;
  final int crc32;
  const RecAckReq({required this.id, required this.seg, required this.crc32});
  factory RecAckReq.fromJson(Map<String, dynamic> j) => RecAckReq(id: _s(j['id']), seg: _i(j['seg']), crc32: _i(j['crc32']));
  @override
  Map<String, dynamic> toJson() => {'op': 'rec_ack', 'id': id, 'seg': seg, 'crc32': crc32};
  RecAckReq copyWith({String? id, int? seg, int? crc32}) => RecAckReq(id: id ?? this.id, seg: seg ?? this.seg, crc32: crc32 ?? this.crc32);
  @override
  String get op => 'rec_ack';
  @override
  RecAckRsp parseRsp(Map<String, dynamic> data) => RecAckRsp.fromJson(data);
}

/// rec_ack 的返回
class RecAckRsp {
  final int acked;
  const RecAckRsp({required this.acked});
  factory RecAckRsp.fromJson(Map<String, dynamic> j) => RecAckRsp(acked: _i(j['acked']));
  Map<String, dynamic> toJson() => {'acked': acked};
  RecAckRsp copyWith({int? acked}) => RecAckRsp(acked: acked ?? this.acked);
}

class RecRenameReq implements ClipRequest<Ack> {
  final String id;
  final String title;
  const RecRenameReq({required this.id, required this.title});
  factory RecRenameReq.fromJson(Map<String, dynamic> j) => RecRenameReq(id: _s(j['id']), title: _s(j['title']));
  @override
  Map<String, dynamic> toJson() => {'op': 'rec_rename', 'id': id, 'title': title};
  RecRenameReq copyWith({String? id, String? title}) => RecRenameReq(id: id ?? this.id, title: title ?? this.title);
  @override
  String get op => 'rec_rename';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 默认进回收站。
class RecRemoveReq implements ClipRequest<Ack> {
  final String id;
  final bool? hard;
  const RecRemoveReq({required this.id, this.hard});
  factory RecRemoveReq.fromJson(Map<String, dynamic> j) => RecRemoveReq(id: _s(j['id']), hard: j['hard'] == null ? null : _b(j['hard']));
  @override
  Map<String, dynamic> toJson() => {'op': 'rec_remove', 'id': id, if (hard != null) 'hard': hard};
  RecRemoveReq copyWith({String? id, bool? hard}) => RecRemoveReq(id: id ?? this.id, hard: hard ?? this.hard);
  @override
  String get op => 'rec_remove';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 手机告诉背夹：在传、在转写、在总结、没整理成。
class RecStatePutReq implements ClipRequest<Ack> {
  final String id;
  final ERecState state;
  final int? pct;
  final String? err;
  const RecStatePutReq({required this.id, required this.state, this.pct, this.err});
  factory RecStatePutReq.fromJson(Map<String, dynamic> j) => RecStatePutReq(id: _s(j['id']), state: ERecState.parse(_s(j['state'])), pct: j['pct'] == null ? null : _i(j['pct']), err: j['err'] == null ? null : _s(j['err']));
  @override
  Map<String, dynamic> toJson() => {'op': 'rec_state_put', 'id': id, 'state': state.wire, if (pct != null) 'pct': pct, if (err != null) 'err': err};
  RecStatePutReq copyWith({String? id, ERecState? state, int? pct, String? err}) => RecStatePutReq(id: id ?? this.id, state: state ?? this.state, pct: pct ?? this.pct, err: err ?? this.err);
  @override
  String get op => 'rec_state_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 三句话和会后待办。
class MinutesPutReq implements ClipRequest<Ack> {
  final String id;
  final int rev;
  final String title;
  final List<String> lines;
  final List<MinuteTodo> todos;
  final int pages;
  /// 全文一共几句
  final int? nUtt;
  final List<SpeakerName>? spks;
  const MinutesPutReq({required this.id, required this.rev, required this.title, required this.lines, required this.todos, required this.pages, this.nUtt, this.spks});
  factory MinutesPutReq.fromJson(Map<String, dynamic> j) => MinutesPutReq(id: _s(j['id']), rev: _i(j['rev']), title: _s(j['title']), lines: _l(j['lines'], (e) => _s(e)), todos: _l(j['todos'], (e) => MinuteTodo.fromJson(_m(e))), pages: _i(j['pages']), nUtt: j['n_utt'] == null ? null : _i(j['n_utt']), spks: j['spks'] == null ? null : _l(j['spks'], (e) => SpeakerName.fromJson(_m(e))));
  @override
  Map<String, dynamic> toJson() => {'op': 'minutes_put', 'id': id, 'rev': rev, 'title': title, 'lines': lines, 'todos': todos.map((e) => e.toJson()).toList(), 'pages': pages, if (nUtt != null) 'n_utt': nUtt, if (spks != null) 'spks': spks!.map((e) => e.toJson()).toList()};
  MinutesPutReq copyWith({String? id, int? rev, String? title, List<String>? lines, List<MinuteTodo>? todos, int? pages, int? nUtt, List<SpeakerName>? spks}) => MinutesPutReq(id: id ?? this.id, rev: rev ?? this.rev, title: title ?? this.title, lines: lines ?? this.lines, todos: todos ?? this.todos, pages: pages ?? this.pages, nUtt: nUtt ?? this.nUtt, spks: spks ?? this.spks);
  @override
  String get op => 'minutes_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 全文的一页。
class TextPutReq implements ClipRequest<Ack> {
  final String id;
  final int rev;
  final int page;
  final int pages;
  final List<Utterance> items;
  const TextPutReq({required this.id, required this.rev, required this.page, required this.pages, required this.items});
  factory TextPutReq.fromJson(Map<String, dynamic> j) => TextPutReq(id: _s(j['id']), rev: _i(j['rev']), page: _i(j['page']), pages: _i(j['pages']), items: _l(j['items'], (e) => Utterance.fromJson(_m(e))));
  @override
  Map<String, dynamic> toJson() => {'op': 'text_put', 'id': id, 'rev': rev, 'page': page, 'pages': pages, 'items': items.map((e) => e.toJson()).toList()};
  TextPutReq copyWith({String? id, int? rev, int? page, int? pages, List<Utterance>? items}) => TextPutReq(id: id ?? this.id, rev: rev ?? this.rev, page: page ?? this.page, pages: pages ?? this.pages, items: items ?? this.items);
  @override
  String get op => 'text_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 录音中的实时字幕，只显示不保存。
class CaptionPutReq implements ClipRequest<Ack> {
  final String id;
  final String text;
  final bool final_;
  const CaptionPutReq({required this.id, required this.text, required this.final_});
  factory CaptionPutReq.fromJson(Map<String, dynamic> j) => CaptionPutReq(id: _s(j['id']), text: _s(j['text']), final_: _b(j['final']));
  @override
  Map<String, dynamic> toJson() => {'op': 'caption_put', 'id': id, 'text': text, 'final': final_};
  CaptionPutReq copyWith({String? id, String? text, bool? final_}) => CaptionPutReq(id: id ?? this.id, text: text ?? this.text, final_: final_ ?? this.final_);
  @override
  String get op => 'caption_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 背夹用自己的 Wi-Fi 把一段直接 PUT 到这个地址，一段一个地址。地址只放内存，不进日志。
class UploadTicketReq implements ClipRequest<Ack> {
  final String id;
  final int seg;
  final String url;
  /// 要带的 Content-Type；没有就不带
  final String? ctype;
  final int expire;
  const UploadTicketReq({required this.id, required this.seg, required this.url, this.ctype, required this.expire});
  factory UploadTicketReq.fromJson(Map<String, dynamic> j) => UploadTicketReq(id: _s(j['id']), seg: _i(j['seg']), url: _s(j['url']), ctype: j['ctype'] == null ? null : _s(j['ctype']), expire: _i(j['expire']));
  @override
  Map<String, dynamic> toJson() => {'op': 'upload_ticket', 'id': id, 'seg': seg, 'url': url, if (ctype != null) 'ctype': ctype, 'expire': expire};
  UploadTicketReq copyWith({String? id, int? seg, String? url, String? ctype, int? expire}) => UploadTicketReq(id: id ?? this.id, seg: seg ?? this.seg, url: url ?? this.url, ctype: ctype ?? this.ctype, expire: expire ?? this.expire);
  @override
  String get op => 'upload_ticket';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 没连手机时说的备注，转成字以后写回背夹。按 ms 和 kind 找到那个标记；找不到就补一个。
class MarkPutReq implements ClipRequest<Ack> {
  final String id;
  final int ms;
  final EMarkKind kind;
  final String text;
  const MarkPutReq({required this.id, required this.ms, required this.kind, required this.text});
  factory MarkPutReq.fromJson(Map<String, dynamic> j) => MarkPutReq(id: _s(j['id']), ms: _i(j['ms']), kind: EMarkKind.parse(_s(j['kind'])), text: _s(j['text']));
  @override
  Map<String, dynamic> toJson() => {'op': 'mark_put', 'id': id, 'ms': ms, 'kind': kind.wire, 'text': text};
  MarkPutReq copyWith({String? id, int? ms, EMarkKind? kind, String? text}) => MarkPutReq(id: id ?? this.id, ms: ms ?? this.ms, kind: kind ?? this.kind, text: text ?? this.text);
  @override
  String get op => 'mark_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 手机正开着录音页。开着时背夹每秒发 rec_level；断线自动当作关。
class RecWatchReq implements ClipRequest<Ack> {
  final bool on;
  const RecWatchReq({required this.on});
  factory RecWatchReq.fromJson(Map<String, dynamic> j) => RecWatchReq(on: _b(j['on']));
  @override
  Map<String, dynamic> toJson() => {'op': 'rec_watch', 'on': on};
  RecWatchReq copyWith({bool? on}) => RecWatchReq(on: on ?? this.on);
  @override
  String get op => 'rec_watch';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

class FsStatReq implements ClipRequest<FsStatRsp> {
  const FsStatReq();
  factory FsStatReq.fromJson(Map<String, dynamic> j) => const FsStatReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'fs_stat'};
  @override
  String get op => 'fs_stat';
  @override
  FsStatRsp parseRsp(Map<String, dynamic> data) => FsStatRsp.fromJson(data);
}

/// fs_stat 的返回
class FsStatRsp {
  final FsInfo info;
  const FsStatRsp({required this.info});
  factory FsStatRsp.fromJson(Map<String, dynamic> j) => FsStatRsp(info: FsInfo.fromJson(_m(j['info'])));
  Map<String, dynamic> toJson() => {'info': info.toJson()};
  FsStatRsp copyWith({FsInfo? info}) => FsStatRsp(info: info ?? this.info);
}

class FsListReq implements ClipRequest<FsListRsp> {
  final EFsKind kind;
  final String? cursor;
  final int limit;
  const FsListReq({required this.kind, this.cursor, required this.limit});
  factory FsListReq.fromJson(Map<String, dynamic> j) => FsListReq(kind: EFsKind.parse(_s(j['kind'])), cursor: j['cursor'] == null ? null : _s(j['cursor']), limit: _i(j['limit']));
  @override
  Map<String, dynamic> toJson() => {'op': 'fs_list', 'kind': kind.wire, if (cursor != null) 'cursor': cursor, 'limit': limit};
  FsListReq copyWith({EFsKind? kind, String? cursor, int? limit}) => FsListReq(kind: kind ?? this.kind, cursor: cursor ?? this.cursor, limit: limit ?? this.limit);
  @override
  String get op => 'fs_list';
  @override
  FsListRsp parseRsp(Map<String, dynamic> data) => FsListRsp.fromJson(data);
}

/// fs_list 的返回
class FsListRsp {
  final List<FsItem> items;
  final String? next;
  const FsListRsp({required this.items, this.next});
  factory FsListRsp.fromJson(Map<String, dynamic> j) => FsListRsp(items: _l(j['items'], (e) => FsItem.fromJson(_m(e))), next: j['next'] == null ? null : _s(j['next']));
  Map<String, dynamic> toJson() => {'items': items.map((e) => e.toJson()).toList(), if (next != null) 'next': next};
  FsListRsp copyWith({List<FsItem>? items, String? next}) => FsListRsp(items: items ?? this.items, next: next ?? this.next);
}

/// 默认进回收站，7 天后清。
class FsRemoveReq implements ClipRequest<FsRemoveRsp> {
  final EFsKind kind;
  final List<String> ids;
  final bool? hard;
  const FsRemoveReq({required this.kind, required this.ids, this.hard});
  factory FsRemoveReq.fromJson(Map<String, dynamic> j) => FsRemoveReq(kind: EFsKind.parse(_s(j['kind'])), ids: _l(j['ids'], (e) => _s(e)), hard: j['hard'] == null ? null : _b(j['hard']));
  @override
  Map<String, dynamic> toJson() => {'op': 'fs_remove', 'kind': kind.wire, 'ids': ids, if (hard != null) 'hard': hard};
  FsRemoveReq copyWith({EFsKind? kind, List<String>? ids, bool? hard}) => FsRemoveReq(kind: kind ?? this.kind, ids: ids ?? this.ids, hard: hard ?? this.hard);
  @override
  String get op => 'fs_remove';
  @override
  FsRemoveRsp parseRsp(Map<String, dynamic> data) => FsRemoveRsp.fromJson(data);
}

/// fs_remove 的返回
class FsRemoveRsp {
  final int n;
  final int freedKb;
  const FsRemoveRsp({required this.n, required this.freedKb});
  factory FsRemoveRsp.fromJson(Map<String, dynamic> j) => FsRemoveRsp(n: _i(j['n']), freedKb: _i(j['freed_kb']));
  Map<String, dynamic> toJson() => {'n': n, 'freed_kb': freedKb};
  FsRemoveRsp copyWith({int? n, int? freedKb}) => FsRemoveRsp(n: n ?? this.n, freedKb: freedKb ?? this.freedKb);
}

/// 从回收站拿回。
class FsRestoreReq implements ClipRequest<FsRestoreRsp> {
  final List<String> ids;
  const FsRestoreReq({required this.ids});
  factory FsRestoreReq.fromJson(Map<String, dynamic> j) => FsRestoreReq(ids: _l(j['ids'], (e) => _s(e)));
  @override
  Map<String, dynamic> toJson() => {'op': 'fs_restore', 'ids': ids};
  FsRestoreReq copyWith({List<String>? ids}) => FsRestoreReq(ids: ids ?? this.ids);
  @override
  String get op => 'fs_restore';
  @override
  FsRestoreRsp parseRsp(Map<String, dynamic> data) => FsRestoreRsp.fromJson(data);
}

/// fs_restore 的返回
class FsRestoreRsp {
  final int n;
  const FsRestoreRsp({required this.n});
  factory FsRestoreRsp.fromJson(Map<String, dynamic> j) => FsRestoreRsp(n: _i(j['n']));
  Map<String, dynamic> toJson() => {'n': n};
  FsRestoreRsp copyWith({int? n}) => FsRestoreRsp(n: n ?? this.n);
}

/// dry=true 只算会删什么。只删已确认在手机里的声音，文字留着。
class FsCleanReq implements ClipRequest<FsCleanRsp> {
  final bool dry;
  const FsCleanReq({required this.dry});
  factory FsCleanReq.fromJson(Map<String, dynamic> j) => FsCleanReq(dry: _b(j['dry']));
  @override
  Map<String, dynamic> toJson() => {'op': 'fs_clean', 'dry': dry};
  FsCleanReq copyWith({bool? dry}) => FsCleanReq(dry: dry ?? this.dry);
  @override
  String get op => 'fs_clean';
  @override
  FsCleanRsp parseRsp(Map<String, dynamic> data) => FsCleanRsp.fromJson(data);
}

/// fs_clean 的返回
class FsCleanRsp {
  final int n;
  final int freedKb;
  const FsCleanRsp({required this.n, required this.freedKb});
  factory FsCleanRsp.fromJson(Map<String, dynamic> j) => FsCleanRsp(n: _i(j['n']), freedKb: _i(j['freed_kb']));
  Map<String, dynamic> toJson() => {'n': n, 'freed_kb': freedKb};
  FsCleanRsp copyWith({int? n, int? freedKb}) => FsCleanRsp(n: n ?? this.n, freedKb: freedKb ?? this.freedKb);
}

/// 慢操作，办完推 op_done。
class FsCheckReq implements ClipRequest<FsCheckRsp> {
  final bool? repair;
  const FsCheckReq({this.repair});
  factory FsCheckReq.fromJson(Map<String, dynamic> j) => FsCheckReq(repair: j['repair'] == null ? null : _b(j['repair']));
  @override
  Map<String, dynamic> toJson() => {'op': 'fs_check', if (repair != null) 'repair': repair};
  FsCheckReq copyWith({bool? repair}) => FsCheckReq(repair: repair ?? this.repair);
  @override
  String get op => 'fs_check';
  @override
  FsCheckRsp parseRsp(Map<String, dynamic> data) => FsCheckRsp.fromJson(data);
}

/// fs_check 的返回
class FsCheckRsp {
  final int opId;
  const FsCheckRsp({required this.opId});
  factory FsCheckRsp.fromJson(Map<String, dynamic> j) => FsCheckRsp(opId: _i(j['op_id']));
  Map<String, dynamic> toJson() => {'op_id': opId};
  FsCheckRsp copyWith({int? opId}) => FsCheckRsp(opId: opId ?? this.opId);
}

/// 要在背夹屏上按 ✓ 才执行。
class FsFormatReq implements ClipRequest<FsFormatRsp> {
  const FsFormatReq();
  factory FsFormatReq.fromJson(Map<String, dynamic> j) => const FsFormatReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'fs_format'};
  @override
  String get op => 'fs_format';
  @override
  FsFormatRsp parseRsp(Map<String, dynamic> data) => FsFormatRsp.fromJson(data);
}

/// fs_format 的返回
class FsFormatRsp {
  final int opId;
  const FsFormatRsp({required this.opId});
  factory FsFormatRsp.fromJson(Map<String, dynamic> j) => FsFormatRsp(opId: _i(j['op_id']));
  Map<String, dynamic> toJson() => {'op_id': opId};
  FsFormatRsp copyWith({int? opId}) => FsFormatRsp(opId: opId ?? this.opId);
}

/// 让电脑只读取走录音。要在背夹屏上按 ✓。
class UsbDriveReq implements ClipRequest<UsbDriveRsp> {
  final bool on;
  const UsbDriveReq({required this.on});
  factory UsbDriveReq.fromJson(Map<String, dynamic> j) => UsbDriveReq(on: _b(j['on']));
  @override
  Map<String, dynamic> toJson() => {'op': 'usb_drive', 'on': on};
  UsbDriveReq copyWith({bool? on}) => UsbDriveReq(on: on ?? this.on);
  @override
  String get op => 'usb_drive';
  @override
  UsbDriveRsp parseRsp(Map<String, dynamic> data) => UsbDriveRsp.fromJson(data);
}

/// usb_drive 的返回
class UsbDriveRsp {
  final int opId;
  const UsbDriveRsp({required this.opId});
  factory UsbDriveRsp.fromJson(Map<String, dynamic> j) => UsbDriveRsp(opId: _i(j['op_id']));
  Map<String, dynamic> toJson() => {'op_id': opId};
  UsbDriveRsp copyWith({int? opId}) => UsbDriveRsp(opId: opId ?? this.opId);
}

/// 打开后背夹从大数据通道发文件帧。
class FileOpenReq implements ClipRequest<FileOpenRsp> {
  final EXferSrc src;
  final String id;
  /// 只认名字，不认路径
  final String file;
  final int? off;
  const FileOpenReq({required this.src, required this.id, required this.file, this.off});
  factory FileOpenReq.fromJson(Map<String, dynamic> j) => FileOpenReq(src: EXferSrc.parse(_s(j['src'])), id: _s(j['id']), file: _s(j['file']), off: j['off'] == null ? null : _i(j['off']));
  @override
  Map<String, dynamic> toJson() => {'op': 'file_open', 'src': src.wire, 'id': id, 'file': file, if (off != null) 'off': off};
  FileOpenReq copyWith({EXferSrc? src, String? id, String? file, int? off}) => FileOpenReq(src: src ?? this.src, id: id ?? this.id, file: file ?? this.file, off: off ?? this.off);
  @override
  String get op => 'file_open';
  @override
  FileOpenRsp parseRsp(Map<String, dynamic> data) => FileOpenRsp.fromJson(data);
}

/// file_open 的返回
class FileOpenRsp {
  final int xfer;
  final int size;
  final int? crc32;
  const FileOpenRsp({required this.xfer, required this.size, this.crc32});
  factory FileOpenRsp.fromJson(Map<String, dynamic> j) => FileOpenRsp(xfer: _i(j['xfer']), size: _i(j['size']), crc32: j['crc32'] == null ? null : _i(j['crc32']));
  Map<String, dynamic> toJson() => {'xfer': xfer, 'size': size, if (crc32 != null) 'crc32': crc32};
  FileOpenRsp copyWith({int? xfer, int? size, int? crc32}) => FileOpenRsp(xfer: xfer ?? this.xfer, size: size ?? this.size, crc32: crc32 ?? this.crc32);
}

/// 每收满一个窗口回一次；背夹据此往下发。
class XferAckReq implements ClipRequest<Ack> {
  final int xfer;
  final int off;
  final int? crc32;
  const XferAckReq({required this.xfer, required this.off, this.crc32});
  factory XferAckReq.fromJson(Map<String, dynamic> j) => XferAckReq(xfer: _i(j['xfer']), off: _i(j['off']), crc32: j['crc32'] == null ? null : _i(j['crc32']));
  @override
  Map<String, dynamic> toJson() => {'op': 'xfer_ack', 'xfer': xfer, 'off': off, if (crc32 != null) 'crc32': crc32};
  XferAckReq copyWith({int? xfer, int? off, int? crc32}) => XferAckReq(xfer: xfer ?? this.xfer, off: off ?? this.off, crc32: crc32 ?? this.crc32);
  @override
  String get op => 'xfer_ack';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

class XferAbortReq implements ClipRequest<Ack> {
  final int xfer;
  const XferAbortReq({required this.xfer});
  factory XferAbortReq.fromJson(Map<String, dynamic> j) => XferAbortReq(xfer: _i(j['xfer']));
  @override
  Map<String, dynamic> toJson() => {'op': 'xfer_abort', 'xfer': xfer};
  XferAbortReq copyWith({int? xfer}) => XferAbortReq(xfer: xfer ?? this.xfer);
  @override
  String get op => 'xfer_abort';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// App 知道的通话状态：安卓电话、云端代接、模拟来电都用它。
class CallPutReq implements ClipRequest<Ack> {
  final String callId;
  final ECallBackend backend;
  final ECallPhase phase;
  final String? name;
  final String? number;
  /// 对来意的猜测
  final String? label;
  final ECallBy? brain;
  final ECallBy? by;
  final ECallReason? reason;
  /// 能做什么，位的含义见 docs/02-协议.md 第 10 节
  final int can;
  final int? handoffMs;
  final int? started;
  final int? durMs;
  /// 几分钟内第几次打来
  final int? repeat;
  /// 模拟来电，屏上固定写「演示」
  final bool? demo;
  const CallPutReq({required this.callId, required this.backend, required this.phase, this.name, this.number, this.label, this.brain, this.by, this.reason, required this.can, this.handoffMs, this.started, this.durMs, this.repeat, this.demo});
  factory CallPutReq.fromJson(Map<String, dynamic> j) => CallPutReq(callId: _s(j['call_id']), backend: ECallBackend.parse(_s(j['backend'])), phase: ECallPhase.parse(_s(j['phase'])), name: j['name'] == null ? null : _s(j['name']), number: j['number'] == null ? null : _s(j['number']), label: j['label'] == null ? null : _s(j['label']), brain: j['brain'] == null ? null : ECallBy.parse(_s(j['brain'])), by: j['by'] == null ? null : ECallBy.parse(_s(j['by'])), reason: j['reason'] == null ? null : ECallReason.parse(_s(j['reason'])), can: _i(j['can']), handoffMs: j['handoff_ms'] == null ? null : _i(j['handoff_ms']), started: j['started'] == null ? null : _i(j['started']), durMs: j['dur_ms'] == null ? null : _i(j['dur_ms']), repeat: j['repeat'] == null ? null : _i(j['repeat']), demo: j['demo'] == null ? null : _b(j['demo']));
  @override
  Map<String, dynamic> toJson() => {'op': 'call_put', 'call_id': callId, 'backend': backend.wire, 'phase': phase.wire, if (name != null) 'name': name, if (number != null) 'number': number, if (label != null) 'label': label, if (brain != null) 'brain': brain!.wire, if (by != null) 'by': by!.wire, if (reason != null) 'reason': reason!.wire, 'can': can, if (handoffMs != null) 'handoff_ms': handoffMs, if (started != null) 'started': started, if (durMs != null) 'dur_ms': durMs, if (repeat != null) 'repeat': repeat, if (demo != null) 'demo': demo};
  CallPutReq copyWith({String? callId, ECallBackend? backend, ECallPhase? phase, String? name, String? number, String? label, ECallBy? brain, ECallBy? by, ECallReason? reason, int? can, int? handoffMs, int? started, int? durMs, int? repeat, bool? demo}) => CallPutReq(callId: callId ?? this.callId, backend: backend ?? this.backend, phase: phase ?? this.phase, name: name ?? this.name, number: number ?? this.number, label: label ?? this.label, brain: brain ?? this.brain, by: by ?? this.by, reason: reason ?? this.reason, can: can ?? this.can, handoffMs: handoffMs ?? this.handoffMs, started: started ?? this.started, durMs: durMs ?? this.durMs, repeat: repeat ?? this.repeat, demo: demo ?? this.demo);
  @override
  String get op => 'call_put';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 一句字幕。同 seq 再发就是更新。
class CallLineReq implements ClipRequest<Ack> {
  final String callId;
  final int seq;
  final ECallWho who;
  final String text;
  final bool? partial;
  final String? st;
  const CallLineReq({required this.callId, required this.seq, required this.who, required this.text, this.partial, this.st});
  factory CallLineReq.fromJson(Map<String, dynamic> j) => CallLineReq(callId: _s(j['call_id']), seq: _i(j['seq']), who: ECallWho.parse(_s(j['who'])), text: _s(j['text']), partial: j['partial'] == null ? null : _b(j['partial']), st: j['st'] == null ? null : _s(j['st']));
  @override
  Map<String, dynamic> toJson() => {'op': 'call_line', 'call_id': callId, 'seq': seq, 'who': who.wire, 'text': text, if (partial != null) 'partial': partial, if (st != null) 'st': st};
  CallLineReq copyWith({String? callId, int? seq, ECallWho? who, String? text, bool? partial, String? st}) => CallLineReq(callId: callId ?? this.callId, seq: seq ?? this.seq, who: who ?? this.who, text: text ?? this.text, partial: partial ?? this.partial, st: st ?? this.st);
  @override
  String get op => 'call_line';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 打字模式下的三条候选。deadline_ms 是剩余时间。
class CallOptionsReq implements ClipRequest<Ack> {
  final String callId;
  final int turn;
  final List<String> options;
  final int deadlineMs;
  const CallOptionsReq({required this.callId, required this.turn, required this.options, required this.deadlineMs});
  factory CallOptionsReq.fromJson(Map<String, dynamic> j) => CallOptionsReq(callId: _s(j['call_id']), turn: _i(j['turn']), options: _l(j['options'], (e) => _s(e)), deadlineMs: _i(j['deadline_ms']));
  @override
  Map<String, dynamic> toJson() => {'op': 'call_options', 'call_id': callId, 'turn': turn, 'options': options, 'deadline_ms': deadlineMs};
  CallOptionsReq copyWith({String? callId, int? turn, List<String>? options, int? deadlineMs}) => CallOptionsReq(callId: callId ?? this.callId, turn: turn ?? this.turn, options: options ?? this.options, deadlineMs: deadlineMs ?? this.deadlineMs);
  @override
  String get op => 'call_options';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 对方有急事，请你接。
class CallAlertReq implements ClipRequest<Ack> {
  final String callId;
  final String reason;
  final int deadlineMs;
  const CallAlertReq({required this.callId, required this.reason, required this.deadlineMs});
  factory CallAlertReq.fromJson(Map<String, dynamic> j) => CallAlertReq(callId: _s(j['call_id']), reason: _s(j['reason']), deadlineMs: _i(j['deadline_ms']));
  @override
  Map<String, dynamic> toJson() => {'op': 'call_alert', 'call_id': callId, 'reason': reason, 'deadline_ms': deadlineMs};
  CallAlertReq copyWith({String? callId, String? reason, int? deadlineMs}) => CallAlertReq(callId: callId ?? this.callId, reason: reason ?? this.reason, deadlineMs: deadlineMs ?? this.deadlineMs);
  @override
  String get op => 'call_alert';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 通话后的摘要。背夹存进记录。
class CallSummaryReq implements ClipRequest<Ack> {
  final String callId;
  final String recId;
  final String? name;
  final String? label;
  final String? outcome;
  final List<String> lines;
  final List<CallTodo>? todos;
  final int durMs;
  const CallSummaryReq({required this.callId, required this.recId, this.name, this.label, this.outcome, required this.lines, this.todos, required this.durMs});
  factory CallSummaryReq.fromJson(Map<String, dynamic> j) => CallSummaryReq(callId: _s(j['call_id']), recId: _s(j['rec_id']), name: j['name'] == null ? null : _s(j['name']), label: j['label'] == null ? null : _s(j['label']), outcome: j['outcome'] == null ? null : _s(j['outcome']), lines: _l(j['lines'], (e) => _s(e)), todos: j['todos'] == null ? null : _l(j['todos'], (e) => CallTodo.fromJson(_m(e))), durMs: _i(j['dur_ms']));
  @override
  Map<String, dynamic> toJson() => {'op': 'call_summary', 'call_id': callId, 'rec_id': recId, if (name != null) 'name': name, if (label != null) 'label': label, if (outcome != null) 'outcome': outcome, 'lines': lines, if (todos != null) 'todos': todos!.map((e) => e.toJson()).toList(), 'dur_ms': durMs};
  CallSummaryReq copyWith({String? callId, String? recId, String? name, String? label, String? outcome, List<String>? lines, List<CallTodo>? todos, int? durMs}) => CallSummaryReq(callId: callId ?? this.callId, recId: recId ?? this.recId, name: name ?? this.name, label: label ?? this.label, outcome: outcome ?? this.outcome, lines: lines ?? this.lines, todos: todos ?? this.todos, durMs: durMs ?? this.durMs);
  @override
  String get op => 'call_summary';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 手机执行接听、拒接等命令的结果。
class CallCmdDoneReq implements ClipRequest<Ack> {
  final String callId;
  final ECallCmd cmd;
  final bool ok;
  final String? err;
  const CallCmdDoneReq({required this.callId, required this.cmd, required this.ok, this.err});
  factory CallCmdDoneReq.fromJson(Map<String, dynamic> j) => CallCmdDoneReq(callId: _s(j['call_id']), cmd: ECallCmd.parse(_s(j['cmd'])), ok: _b(j['ok']), err: j['err'] == null ? null : _s(j['err']));
  @override
  Map<String, dynamic> toJson() => {'op': 'call_cmd_done', 'call_id': callId, 'cmd': cmd.wire, 'ok': ok, if (err != null) 'err': err};
  CallCmdDoneReq copyWith({String? callId, ECallCmd? cmd, bool? ok, String? err}) => CallCmdDoneReq(callId: callId ?? this.callId, cmd: cmd ?? this.cmd, ok: ok ?? this.ok, err: err ?? this.err);
  @override
  String get op => 'call_cmd_done';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 结果在推送 wifi_evt 里。
class WifiScanReq implements ClipRequest<WifiScanRsp> {
  const WifiScanReq();
  factory WifiScanReq.fromJson(Map<String, dynamic> j) => const WifiScanReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'wifi_scan'};
  @override
  String get op => 'wifi_scan';
  @override
  WifiScanRsp parseRsp(Map<String, dynamic> data) => WifiScanRsp.fromJson(data);
}

/// wifi_scan 的返回
class WifiScanRsp {
  final int opId;
  const WifiScanRsp({required this.opId});
  factory WifiScanRsp.fromJson(Map<String, dynamic> j) => WifiScanRsp(opId: _i(j['op_id']));
  Map<String, dynamic> toJson() => {'op_id': opId};
  WifiScanRsp copyWith({int? opId}) => WifiScanRsp(opId: opId ?? this.opId);
}

class WifiListReq implements ClipRequest<WifiListRsp> {
  const WifiListReq();
  factory WifiListReq.fromJson(Map<String, dynamic> j) => const WifiListReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'wifi_list'};
  @override
  String get op => 'wifi_list';
  @override
  WifiListRsp parseRsp(Map<String, dynamic> data) => WifiListRsp.fromJson(data);
}

/// wifi_list 的返回
class WifiListRsp {
  final WifiNet net;
  final List<WifiAp> saved;
  const WifiListRsp({required this.net, required this.saved});
  factory WifiListRsp.fromJson(Map<String, dynamic> j) => WifiListRsp(net: WifiNet.fromJson(_m(j['net'])), saved: _l(j['saved'], (e) => WifiAp.fromJson(_m(e))));
  Map<String, dynamic> toJson() => {'net': net.toJson(), 'saved': saved.map((e) => e.toJson()).toList()};
  WifiListRsp copyWith({WifiNet? net, List<WifiAp>? saved}) => WifiListRsp(net: net ?? this.net, saved: saved ?? this.saved);
}

/// 存下并连接。密码不进日志、不回读。
class WifiSetReq implements ClipRequest<Ack> {
  final String ssid;
  final String? psk;
  final bool? hidden;
  const WifiSetReq({required this.ssid, this.psk, this.hidden});
  factory WifiSetReq.fromJson(Map<String, dynamic> j) => WifiSetReq(ssid: _s(j['ssid']), psk: j['psk'] == null ? null : _s(j['psk']), hidden: j['hidden'] == null ? null : _b(j['hidden']));
  @override
  Map<String, dynamic> toJson() => {'op': 'wifi_set', 'ssid': ssid, if (psk != null) 'psk': psk, if (hidden != null) 'hidden': hidden};
  WifiSetReq copyWith({String? ssid, String? psk, bool? hidden}) => WifiSetReq(ssid: ssid ?? this.ssid, psk: psk ?? this.psk, hidden: hidden ?? this.hidden);
  @override
  String get op => 'wifi_set';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

class WifiDelReq implements ClipRequest<Ack> {
  final String ssid;
  const WifiDelReq({required this.ssid});
  factory WifiDelReq.fromJson(Map<String, dynamic> j) => WifiDelReq(ssid: _s(j['ssid']));
  @override
  Map<String, dynamic> toJson() => {'op': 'wifi_del', 'ssid': ssid};
  WifiDelReq copyWith({String? ssid}) => WifiDelReq(ssid: ssid ?? this.ssid);
  @override
  String get op => 'wifi_del';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 在同一个 Wi-Fi 下开一条加密直连，传大文件用。
class LanOpenReq implements ClipRequest<LanOpenRsp> {
  final int ttlS;
  const LanOpenReq({required this.ttlS});
  factory LanOpenReq.fromJson(Map<String, dynamic> j) => LanOpenReq(ttlS: _i(j['ttl_s']));
  @override
  Map<String, dynamic> toJson() => {'op': 'lan_open', 'ttl_s': ttlS};
  LanOpenReq copyWith({int? ttlS}) => LanOpenReq(ttlS: ttlS ?? this.ttlS);
  @override
  String get op => 'lan_open';
  @override
  LanOpenRsp parseRsp(Map<String, dynamic> data) => LanOpenRsp.fromJson(data);
}

/// lan_open 的返回
class LanOpenRsp {
  final ELanSt st;
  final String? ip;
  final int? port;
  final String? sid;
  const LanOpenRsp({required this.st, this.ip, this.port, this.sid});
  factory LanOpenRsp.fromJson(Map<String, dynamic> j) => LanOpenRsp(st: ELanSt.parse(_s(j['st'])), ip: j['ip'] == null ? null : _s(j['ip']), port: j['port'] == null ? null : _i(j['port']), sid: j['sid'] == null ? null : _s(j['sid']));
  Map<String, dynamic> toJson() => {'st': st.wire, if (ip != null) 'ip': ip, if (port != null) 'port': port, if (sid != null) 'sid': sid};
  LanOpenRsp copyWith({ELanSt? st, String? ip, int? port, String? sid}) => LanOpenRsp(st: st ?? this.st, ip: ip ?? this.ip, port: port ?? this.port, sid: sid ?? this.sid);
}

/// 录音中、电量不到 30% 又没接电源时拒绝。签名对 sha256、目标和版本。
class OtaBeginReq implements ClipRequest<OtaBeginRsp> {
  final EOtaTarget target;
  final String ver;
  final int size;
  final String sha256;
  final int kid;
  final String sig;
  final int? off;
  const OtaBeginReq({required this.target, required this.ver, required this.size, required this.sha256, required this.kid, required this.sig, this.off});
  factory OtaBeginReq.fromJson(Map<String, dynamic> j) => OtaBeginReq(target: EOtaTarget.parse(_s(j['target'])), ver: _s(j['ver']), size: _i(j['size']), sha256: _s(j['sha256']), kid: _i(j['kid']), sig: _s(j['sig']), off: j['off'] == null ? null : _i(j['off']));
  @override
  Map<String, dynamic> toJson() => {'op': 'ota_begin', 'target': target.wire, 'ver': ver, 'size': size, 'sha256': sha256, 'kid': kid, 'sig': sig, if (off != null) 'off': off};
  OtaBeginReq copyWith({EOtaTarget? target, String? ver, int? size, String? sha256, int? kid, String? sig, int? off}) => OtaBeginReq(target: target ?? this.target, ver: ver ?? this.ver, size: size ?? this.size, sha256: sha256 ?? this.sha256, kid: kid ?? this.kid, sig: sig ?? this.sig, off: off ?? this.off);
  @override
  String get op => 'ota_begin';
  @override
  OtaBeginRsp parseRsp(Map<String, dynamic> data) => OtaBeginRsp.fromJson(data);
}

/// ota_begin 的返回
class OtaBeginRsp {
  final int xfer;
  final int off;
  const OtaBeginRsp({required this.xfer, required this.off});
  factory OtaBeginRsp.fromJson(Map<String, dynamic> j) => OtaBeginRsp(xfer: _i(j['xfer']), off: _i(j['off']));
  Map<String, dynamic> toJson() => {'xfer': xfer, 'off': off};
  OtaBeginRsp copyWith({int? xfer, int? off}) => OtaBeginRsp(xfer: xfer ?? this.xfer, off: off ?? this.off);
}

/// 校验整包，成功后推 ota_evt(ready)。
class OtaEndReq implements ClipRequest<OtaEndRsp> {
  final EOtaTarget target;
  const OtaEndReq({required this.target});
  factory OtaEndReq.fromJson(Map<String, dynamic> j) => OtaEndReq(target: EOtaTarget.parse(_s(j['target'])));
  @override
  Map<String, dynamic> toJson() => {'op': 'ota_end', 'target': target.wire};
  OtaEndReq copyWith({EOtaTarget? target}) => OtaEndReq(target: target ?? this.target);
  @override
  String get op => 'ota_end';
  @override
  OtaEndRsp parseRsp(Map<String, dynamic> data) => OtaEndRsp.fromJson(data);
}

/// ota_end 的返回
class OtaEndRsp {
  final int opId;
  const OtaEndRsp({required this.opId});
  factory OtaEndRsp.fromJson(Map<String, dynamic> j) => OtaEndRsp(opId: _i(j['op_id']));
  Map<String, dynamic> toJson() => {'op_id': opId};
  OtaEndRsp copyWith({int? opId}) => OtaEndRsp(opId: opId ?? this.opId);
}

/// 重启换新。新固件自检通过才算数，否则退回。
class OtaApplyReq implements ClipRequest<Ack> {
  const OtaApplyReq();
  factory OtaApplyReq.fromJson(Map<String, dynamic> j) => const OtaApplyReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'ota_apply'};
  @override
  String get op => 'ota_apply';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

class OtaAbortReq implements ClipRequest<Ack> {
  const OtaAbortReq();
  factory OtaAbortReq.fromJson(Map<String, dynamic> j) => const OtaAbortReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'ota_abort'};
  @override
  String get op => 'ota_abort';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 按整套或按项跑。结果逐项推。
class DiagStartReq implements ClipRequest<DiagStartRsp> {
  final EDiagSuite? suite;
  final List<String>? ids;
  const DiagStartReq({this.suite, this.ids});
  factory DiagStartReq.fromJson(Map<String, dynamic> j) => DiagStartReq(suite: j['suite'] == null ? null : EDiagSuite.parse(_s(j['suite'])), ids: j['ids'] == null ? null : _l(j['ids'], (e) => _s(e)));
  @override
  Map<String, dynamic> toJson() => {'op': 'diag_start', if (suite != null) 'suite': suite!.wire, if (ids != null) 'ids': ids};
  DiagStartReq copyWith({EDiagSuite? suite, List<String>? ids}) => DiagStartReq(suite: suite ?? this.suite, ids: ids ?? this.ids);
  @override
  String get op => 'diag_start';
  @override
  DiagStartRsp parseRsp(Map<String, dynamic> data) => DiagStartRsp.fromJson(data);
}

/// diag_start 的返回
class DiagStartRsp {
  final int run;
  final int n;
  const DiagStartRsp({required this.run, required this.n});
  factory DiagStartRsp.fromJson(Map<String, dynamic> j) => DiagStartRsp(run: _i(j['run']), n: _i(j['n']));
  Map<String, dynamic> toJson() => {'run': run, 'n': n};
  DiagStartRsp copyWith({int? run, int? n}) => DiagStartRsp(run: run ?? this.run, n: n ?? this.n);
}

class DiagStopReq implements ClipRequest<Ack> {
  const DiagStopReq();
  factory DiagStopReq.fromJson(Map<String, dynamic> j) => const DiagStopReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'diag_stop'};
  @override
  String get op => 'diag_stop';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 要人看的项，回答看到或没看到。
class DiagHumanReq implements ClipRequest<Ack> {
  final String id;
  final bool ok;
  const DiagHumanReq({required this.id, required this.ok});
  factory DiagHumanReq.fromJson(Map<String, dynamic> j) => DiagHumanReq(id: _s(j['id']), ok: _b(j['ok']));
  @override
  Map<String, dynamic> toJson() => {'op': 'diag_human', 'id': id, 'ok': ok};
  DiagHumanReq copyWith({String? id, bool? ok}) => DiagHumanReq(id: id ?? this.id, ok: ok ?? this.ok);
  @override
  String get op => 'diag_human';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 上一次的完整结果。
class DiagLastReq implements ClipRequest<DiagLastRsp> {
  final int from;
  const DiagLastReq({required this.from});
  factory DiagLastReq.fromJson(Map<String, dynamic> j) => DiagLastReq(from: _i(j['from']));
  @override
  Map<String, dynamic> toJson() => {'op': 'diag_last', 'from': from};
  DiagLastReq copyWith({int? from}) => DiagLastReq(from: from ?? this.from);
  @override
  String get op => 'diag_last';
  @override
  DiagLastRsp parseRsp(Map<String, dynamic> data) => DiagLastRsp.fromJson(data);
}

/// diag_last 的返回
class DiagLastRsp {
  final int at;
  final List<DiagItem> items;
  final bool more;
  const DiagLastRsp({required this.at, required this.items, required this.more});
  factory DiagLastRsp.fromJson(Map<String, dynamic> j) => DiagLastRsp(at: _i(j['at']), items: _l(j['items'], (e) => DiagItem.fromJson(_m(e))), more: _b(j['more']));
  Map<String, dynamic> toJson() => {'at': at, 'items': items.map((e) => e.toJson()).toList(), 'more': more};
  DiagLastRsp copyWith({int? at, List<DiagItem>? items, bool? more}) => DiagLastRsp(at: at ?? this.at, items: items ?? this.items, more: more ?? this.more);
}

/// 拉埋点。
class EvtPullReq implements ClipRequest<EvtPullRsp> {
  final int since;
  final int limit;
  const EvtPullReq({required this.since, required this.limit});
  factory EvtPullReq.fromJson(Map<String, dynamic> j) => EvtPullReq(since: _i(j['since']), limit: _i(j['limit']));
  @override
  Map<String, dynamic> toJson() => {'op': 'evt_pull', 'since': since, 'limit': limit};
  EvtPullReq copyWith({int? since, int? limit}) => EvtPullReq(since: since ?? this.since, limit: limit ?? this.limit);
  @override
  String get op => 'evt_pull';
  @override
  EvtPullRsp parseRsp(Map<String, dynamic> data) => EvtPullRsp.fromJson(data);
}

/// evt_pull 的返回
class EvtPullRsp {
  final List<TraceEvt> items;
  final int next;
  final int lost;
  const EvtPullRsp({required this.items, required this.next, required this.lost});
  factory EvtPullRsp.fromJson(Map<String, dynamic> j) => EvtPullRsp(items: _l(j['items'], (e) => TraceEvt.fromJson(_m(e))), next: _i(j['next']), lost: _i(j['lost']));
  Map<String, dynamic> toJson() => {'items': items.map((e) => e.toJson()).toList(), 'next': next, 'lost': lost};
  EvtPullRsp copyWith({List<TraceEvt>? items, int? next, int? lost}) => EvtPullRsp(items: items ?? this.items, next: next ?? this.next, lost: lost ?? this.lost);
}

/// 最近一次死机的摘要；完整转储用 file_open(src=crash)。
class CrashGetReq implements ClipRequest<CrashGetRsp> {
  const CrashGetReq();
  factory CrashGetReq.fromJson(Map<String, dynamic> j) => const CrashGetReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'crash_get'};
  @override
  String get op => 'crash_get';
  @override
  CrashGetRsp parseRsp(Map<String, dynamic> data) => CrashGetRsp.fromJson(data);
}

/// crash_get 的返回
class CrashGetRsp {
  final bool found;
  final String? why;
  final String? task;
  final String? pc;
  final String? ver;
  final int? at;
  final int? size;
  const CrashGetRsp({required this.found, this.why, this.task, this.pc, this.ver, this.at, this.size});
  factory CrashGetRsp.fromJson(Map<String, dynamic> j) => CrashGetRsp(found: _b(j['found']), why: j['why'] == null ? null : _s(j['why']), task: j['task'] == null ? null : _s(j['task']), pc: j['pc'] == null ? null : _s(j['pc']), ver: j['ver'] == null ? null : _s(j['ver']), at: j['at'] == null ? null : _i(j['at']), size: j['size'] == null ? null : _i(j['size']));
  Map<String, dynamic> toJson() => {'found': found, if (why != null) 'why': why, if (task != null) 'task': task, if (pc != null) 'pc': pc, if (ver != null) 'ver': ver, if (at != null) 'at': at, if (size != null) 'size': size};
  CrashGetRsp copyWith({bool? found, String? why, String? task, String? pc, String? ver, int? at, int? size}) => CrashGetRsp(found: found ?? this.found, why: why ?? this.why, task: task ?? this.task, pc: pc ?? this.pc, ver: ver ?? this.ver, at: at ?? this.at, size: size ?? this.size);
}

class FacInfoReq implements ClipRequest<FacInfoRsp> {
  const FacInfoReq();
  factory FacInfoReq.fromJson(Map<String, dynamic> j) => const FacInfoReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'fac_info'};
  @override
  String get op => 'fac_info';
  @override
  FacInfoRsp parseRsp(Map<String, dynamic> data) => FacInfoRsp.fromJson(data);
}

/// fac_info 的返回
class FacInfoRsp {
  final String deviceId;
  final String sn;
  final String hw;
  final String macC6;
  final bool locked;
  final FwVersions fw;
  const FacInfoRsp({required this.deviceId, required this.sn, required this.hw, required this.macC6, required this.locked, required this.fw});
  factory FacInfoRsp.fromJson(Map<String, dynamic> j) => FacInfoRsp(deviceId: _s(j['device_id']), sn: _s(j['sn']), hw: _s(j['hw']), macC6: _s(j['mac_c6']), locked: _b(j['locked']), fw: FwVersions.fromJson(_m(j['fw'])));
  Map<String, dynamic> toJson() => {'device_id': deviceId, 'sn': sn, 'hw': hw, 'mac_c6': macC6, 'locked': locked, 'fw': fw.toJson()};
  FacInfoRsp copyWith({String? deviceId, String? sn, String? hw, String? macC6, bool? locked, FwVersions? fw}) => FacInfoRsp(deviceId: deviceId ?? this.deviceId, sn: sn ?? this.sn, hw: hw ?? this.hw, macC6: macC6 ?? this.macC6, locked: locked ?? this.locked, fw: fw ?? this.fw);
}

/// 写设备 ID 和设备密钥，只能写一次。密钥不回读、不进日志。
class FacWriteReq implements ClipRequest<FacWriteRsp> {
  final String deviceId;
  final String sn;
  final String hw;
  final String secret;
  const FacWriteReq({required this.deviceId, required this.sn, required this.hw, required this.secret});
  factory FacWriteReq.fromJson(Map<String, dynamic> j) => FacWriteReq(deviceId: _s(j['device_id']), sn: _s(j['sn']), hw: _s(j['hw']), secret: _s(j['secret']));
  @override
  Map<String, dynamic> toJson() => {'op': 'fac_write', 'device_id': deviceId, 'sn': sn, 'hw': hw, 'secret': secret};
  FacWriteReq copyWith({String? deviceId, String? sn, String? hw, String? secret}) => FacWriteReq(deviceId: deviceId ?? this.deviceId, sn: sn ?? this.sn, hw: hw ?? this.hw, secret: secret ?? this.secret);
  @override
  String get op => 'fac_write';
  @override
  FacWriteRsp parseRsp(Map<String, dynamic> data) => FacWriteRsp.fromJson(data);
}

/// fac_write 的返回
class FacWriteRsp {
  final String infoMac;
  const FacWriteRsp({required this.infoMac});
  factory FacWriteRsp.fromJson(Map<String, dynamic> j) => FacWriteRsp(infoMac: _s(j['info_mac']));
  Map<String, dynamic> toJson() => {'info_mac': infoMac};
  FacWriteRsp copyWith({String? infoMac}) => FacWriteRsp(infoMac: infoMac ?? this.infoMac);
}

/// 锁定后产线操作全部关闭。
class FacLockReq implements ClipRequest<Ack> {
  const FacLockReq();
  factory FacLockReq.fromJson(Map<String, dynamic> j) => const FacLockReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'fac_lock'};
  @override
  String get op => 'fac_lock';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 模拟按键。锁定后不可用。
class FacKeyReq implements ClipRequest<Ack> {
  /// left right ai
  final String key;
  final int ms;
  const FacKeyReq({required this.key, required this.ms});
  factory FacKeyReq.fromJson(Map<String, dynamic> j) => FacKeyReq(key: _s(j['key']), ms: _i(j['ms']));
  @override
  Map<String, dynamic> toJson() => {'op': 'fac_key', 'key': key, 'ms': ms};
  FacKeyReq copyWith({String? key, int? ms}) => FacKeyReq(key: key ?? this.key, ms: ms ?? this.ms);
  @override
  String get op => 'fac_key';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 模拟手指点一下或划一下，物理像素。屏和触摸没装也能操作界面、跑自动化测试。锁定后不可用。
class FacTapReq implements ClipRequest<Ack> {
  final int x;
  final int y;
  final int? x2;
  final int? y2;
  final int? ms;
  const FacTapReq({required this.x, required this.y, this.x2, this.y2, this.ms});
  factory FacTapReq.fromJson(Map<String, dynamic> j) => FacTapReq(x: _i(j['x']), y: _i(j['y']), x2: j['x2'] == null ? null : _i(j['x2']), y2: j['y2'] == null ? null : _i(j['y2']), ms: j['ms'] == null ? null : _i(j['ms']));
  @override
  Map<String, dynamic> toJson() => {'op': 'fac_tap', 'x': x, 'y': y, if (x2 != null) 'x2': x2, if (y2 != null) 'y2': y2, if (ms != null) 'ms': ms};
  FacTapReq copyWith({int? x, int? y, int? x2, int? y2, int? ms}) => FacTapReq(x: x ?? this.x, y: y ?? this.y, x2: x2 ?? this.x2, y2: y2 ?? this.y2, ms: ms ?? this.ms);
  @override
  String get op => 'fac_tap';
  @override
  Ack parseRsp(Map<String, dynamic> data) => const Ack();
}

/// 把当前画面按 RGB565 发出来。没有屏也能看界面。
class FacShotReq implements ClipRequest<FacShotRsp> {
  const FacShotReq();
  factory FacShotReq.fromJson(Map<String, dynamic> j) => const FacShotReq();
  @override
  Map<String, dynamic> toJson() => {'op': 'fac_shot'};
  @override
  String get op => 'fac_shot';
  @override
  FacShotRsp parseRsp(Map<String, dynamic> data) => FacShotRsp.fromJson(data);
}

/// fac_shot 的返回
class FacShotRsp {
  final int xfer;
  final int w;
  final int h;
  final int size;
  const FacShotRsp({required this.xfer, required this.w, required this.h, required this.size});
  factory FacShotRsp.fromJson(Map<String, dynamic> j) => FacShotRsp(xfer: _i(j['xfer']), w: _i(j['w']), h: _i(j['h']), size: _i(j['size']));
  Map<String, dynamic> toJson() => {'xfer': xfer, 'w': w, 'h': h, 'size': size};
  FacShotRsp copyWith({int? xfer, int? w, int? h, int? size}) => FacShotRsp(xfer: xfer ?? this.xfer, w: w ?? this.w, h: h ?? this.h, size: size ?? this.size);
}

/// 背夹主动推来的消息。
sealed class ClipPush {
  const ClipPush();
  String get type;
  bool get needAck;
  Map<String, dynamic> toJson();
  static ClipPush? parse(Map<String, dynamic> j) => switch (j['type']) {
        'state' => PushState.fromJson(j),
        'settings_chg' => PushSettingsChg.fromJson(j),
        'time_req' => PushTimeReq.fromJson(j),
        'poke' => PushPoke.fromJson(j),
        'op_done' => PushOpDone.fromJson(j),
        'reject_evt' => PushRejectEvt.fromJson(j),
        'reset_notify' => PushResetNotify.fromJson(j),
        'todo_op' => PushTodoOp.fromJson(j),
        'card_ack' => PushCardAck.fromJson(j),
        'act_do' => PushActDo.fromJson(j),
        'badge_show' => PushBadgeShow.fromJson(j),
        'ai_begin' => PushAiBegin.fromJson(j),
        'ai_end' => PushAiEnd.fromJson(j),
        'ai_undo' => PushAiUndo.fromJson(j),
        'play_evt' => PushPlayEvt.fromJson(j),
        'rec_evt' => PushRecEvt.fromJson(j),
        'rec_seg' => PushRecSeg.fromJson(j),
        'rec_mark' => PushRecMark.fromJson(j),
        'rec_level' => PushRecLevel.fromJson(j),
        'text_need' => PushTextNeed.fromJson(j),
        'mtodo_add' => PushMtodoAdd.fromJson(j),
        'upload_done' => PushUploadDone.fromJson(j),
        'fs_evt' => PushFsEvt.fromJson(j),
        'xfer_ack' => PushXferAck.fromJson(j),
        'xfer_end' => PushXferEnd.fromJson(j),
        'call_evt' => PushCallEvt.fromJson(j),
        'call_cmd' => PushCallCmd.fromJson(j),
        'wifi_evt' => PushWifiEvt.fromJson(j),
        'ota_evt' => PushOtaEvt.fromJson(j),
        'diag_item' => PushDiagItem.fromJson(j),
        'diag_done' => PushDiagDone.fromJson(j),
        'evt_batch' => PushEvtBatch.fromJson(j),
        _ => null,
      };
}

/// 连上时、有变化时、每 10 分钟各发一次。
class PushState extends ClipPush {
  final int bootId;
  final EBootWhy bootWhy;
  final int upS;
  final int batt;
  final int battMv;
  final bool extPower;
  final bool low;
  final int? temp;
  final bool screen;
  final WifiNet net;
  final FsInfo fs;
  final FwVersions fw;
  /// 正在录的那场
  final String? rec;
  final bool ancs;
  final bool timeOk;
  final ClipRevs revs;
  /// 没确认送达的消息数
  final int pending;
  const PushState({required this.bootId, required this.bootWhy, required this.upS, required this.batt, required this.battMv, required this.extPower, required this.low, this.temp, required this.screen, required this.net, required this.fs, required this.fw, this.rec, required this.ancs, required this.timeOk, required this.revs, required this.pending});
  factory PushState.fromJson(Map<String, dynamic> j) => PushState(bootId: _i(j['boot_id']), bootWhy: EBootWhy.parse(_s(j['boot_why'])), upS: _i(j['up_s']), batt: _i(j['batt']), battMv: _i(j['batt_mv']), extPower: _b(j['ext_power']), low: _b(j['low']), temp: j['temp'] == null ? null : _i(j['temp']), screen: _b(j['screen']), net: WifiNet.fromJson(_m(j['net'])), fs: FsInfo.fromJson(_m(j['fs'])), fw: FwVersions.fromJson(_m(j['fw'])), rec: j['rec'] == null ? null : _s(j['rec']), ancs: _b(j['ancs']), timeOk: _b(j['time_ok']), revs: ClipRevs.fromJson(_m(j['revs'])), pending: _i(j['pending']));
  @override
  Map<String, dynamic> toJson() => {'type': 'state', 'boot_id': bootId, 'boot_why': bootWhy.wire, 'up_s': upS, 'batt': batt, 'batt_mv': battMv, 'ext_power': extPower, 'low': low, if (temp != null) 'temp': temp, 'screen': screen, 'net': net.toJson(), 'fs': fs.toJson(), 'fw': fw.toJson(), if (rec != null) 'rec': rec, 'ancs': ancs, 'time_ok': timeOk, 'revs': revs.toJson(), 'pending': pending};
  PushState copyWith({int? bootId, EBootWhy? bootWhy, int? upS, int? batt, int? battMv, bool? extPower, bool? low, int? temp, bool? screen, WifiNet? net, FsInfo? fs, FwVersions? fw, String? rec, bool? ancs, bool? timeOk, ClipRevs? revs, int? pending}) => PushState(bootId: bootId ?? this.bootId, bootWhy: bootWhy ?? this.bootWhy, upS: upS ?? this.upS, batt: batt ?? this.batt, battMv: battMv ?? this.battMv, extPower: extPower ?? this.extPower, low: low ?? this.low, temp: temp ?? this.temp, screen: screen ?? this.screen, net: net ?? this.net, fs: fs ?? this.fs, fw: fw ?? this.fw, rec: rec ?? this.rec, ancs: ancs ?? this.ancs, timeOk: timeOk ?? this.timeOk, revs: revs ?? this.revs, pending: pending ?? this.pending);
  @override
  String get type => 'state';
  @override
  bool get needAck => false;
}

/// 在背夹上改了设置。
class PushSettingsChg extends ClipPush {
  final ClipSettings? set;
  final CallConfig? call;
  const PushSettingsChg({this.set, this.call});
  factory PushSettingsChg.fromJson(Map<String, dynamic> j) => PushSettingsChg(set: j['set'] == null ? null : ClipSettings.fromJson(_m(j['set'])), call: j['call'] == null ? null : CallConfig.fromJson(_m(j['call'])));
  @override
  Map<String, dynamic> toJson() => {'type': 'settings_chg', if (set != null) 'set': set!.toJson(), if (call != null) 'call': call!.toJson()};
  PushSettingsChg copyWith({ClipSettings? set, CallConfig? call}) => PushSettingsChg(set: set ?? this.set, call: call ?? this.call);
  @override
  String get type => 'settings_chg';
  @override
  bool get needAck => true;
}

/// 时间丢了。
class PushTimeReq extends ClipPush {
  final String why;
  const PushTimeReq({required this.why});
  factory PushTimeReq.fromJson(Map<String, dynamic> j) => PushTimeReq(why: _s(j['why']));
  @override
  Map<String, dynamic> toJson() => {'type': 'time_req', 'why': why};
  PushTimeReq copyWith({String? why}) => PushTimeReq(why: why ?? this.why);
  @override
  String get type => 'time_req';
  @override
  bool get needAck => false;
}

/// 叫醒后台的 App 办一件事。
class PushPoke extends ClipPush {
  final EPokeWhy why;
  final String? actId;
  const PushPoke({required this.why, this.actId});
  factory PushPoke.fromJson(Map<String, dynamic> j) => PushPoke(why: EPokeWhy.parse(_s(j['why'])), actId: j['act_id'] == null ? null : _s(j['act_id']));
  @override
  Map<String, dynamic> toJson() => {'type': 'poke', 'why': why.wire, if (actId != null) 'act_id': actId};
  PushPoke copyWith({EPokeWhy? why, String? actId}) => PushPoke(why: why ?? this.why, actId: actId ?? this.actId);
  @override
  String get type => 'poke';
  @override
  bool get needAck => false;
}

/// 慢操作的结果。
class PushOpDone extends ClipPush {
  final int opId;
  final String op;
  final bool ok;
  final String? err;
  final String? text;
  const PushOpDone({required this.opId, required this.op, required this.ok, this.err, this.text});
  factory PushOpDone.fromJson(Map<String, dynamic> j) => PushOpDone(opId: _i(j['op_id']), op: _s(j['op']), ok: _b(j['ok']), err: j['err'] == null ? null : _s(j['err']), text: j['text'] == null ? null : _s(j['text']));
  @override
  Map<String, dynamic> toJson() => {'type': 'op_done', 'op_id': opId, 'op': op, 'ok': ok, if (err != null) 'err': err, if (text != null) 'text': text};
  PushOpDone copyWith({int? opId, String? op, bool? ok, String? err, String? text}) => PushOpDone(opId: opId ?? this.opId, op: op ?? this.op, ok: ok ?? this.ok, err: err ?? this.err, text: text ?? this.text);
  @override
  String get type => 'op_done';
  @override
  bool get needAck => true;
}

/// 有陌生手机想连。
class PushRejectEvt extends ClipPush {
  final int n;
  final int at;
  const PushRejectEvt({required this.n, required this.at});
  factory PushRejectEvt.fromJson(Map<String, dynamic> j) => PushRejectEvt(n: _i(j['n']), at: _i(j['at']));
  @override
  Map<String, dynamic> toJson() => {'type': 'reject_evt', 'n': n, 'at': at};
  PushRejectEvt copyWith({int? n, int? at}) => PushRejectEvt(n: n ?? this.n, at: at ?? this.at);
  @override
  String get type => 'reject_evt';
  @override
  bool get needAck => false;
}

/// 恢复出厂前告诉手机。
class PushResetNotify extends ClipPush {
  final EndedProof ended;
  const PushResetNotify({required this.ended});
  factory PushResetNotify.fromJson(Map<String, dynamic> j) => PushResetNotify(ended: EndedProof.fromJson(_m(j['ended'])));
  @override
  Map<String, dynamic> toJson() => {'type': 'reset_notify', 'ended': ended.toJson()};
  PushResetNotify copyWith({EndedProof? ended}) => PushResetNotify(ended: ended ?? this.ended);
  @override
  String get type => 'reset_notify';
  @override
  bool get needAck => true;
}

/// 在背夹上改了待办，带改完的整条。断线时存着，连上后补发。
class PushTodoOp extends ClipPush {
  final String opId;
  final Todo todo;
  /// add done reopen later edit del reminded
  final String what;
  const PushTodoOp({required this.opId, required this.todo, required this.what});
  factory PushTodoOp.fromJson(Map<String, dynamic> j) => PushTodoOp(opId: _s(j['op_id']), todo: Todo.fromJson(_m(j['todo'])), what: _s(j['what']));
  @override
  Map<String, dynamic> toJson() => {'type': 'todo_op', 'op_id': opId, 'todo': todo.toJson(), 'what': what};
  PushTodoOp copyWith({String? opId, Todo? todo, String? what}) => PushTodoOp(opId: opId ?? this.opId, todo: todo ?? this.todo, what: what ?? this.what);
  @override
  String get type => 'todo_op';
  @override
  bool get needAck => true;
}

/// 办、不办、先放着是三种不同的结果。
class PushCardAck extends ClipPush {
  final String id;
  final int rev;
  final ECardKey key;
  final String? chip;
  final int at;
  final EVia via;
  const PushCardAck({required this.id, required this.rev, required this.key, this.chip, required this.at, required this.via});
  factory PushCardAck.fromJson(Map<String, dynamic> j) => PushCardAck(id: _s(j['id']), rev: _i(j['rev']), key: ECardKey.parse(_s(j['key'])), chip: j['chip'] == null ? null : _s(j['chip']), at: _i(j['at']), via: EVia.parse(_s(j['via'])));
  @override
  Map<String, dynamic> toJson() => {'type': 'card_ack', 'id': id, 'rev': rev, 'key': key.wire, if (chip != null) 'chip': chip, 'at': at, 'via': via.wire};
  PushCardAck copyWith({String? id, int? rev, ECardKey? key, String? chip, int? at, EVia? via}) => PushCardAck(id: id ?? this.id, rev: rev ?? this.rev, key: key ?? this.key, chip: chip ?? this.chip, at: at ?? this.at, via: via ?? this.via);
  @override
  String get type => 'card_ack';
  @override
  bool get needAck => true;
}

/// 用户要办一件事。act_id 去重：手机见过的直接回旧结果。断线时不发也不留，卡还在，连上后由用户再按一次。
class PushActDo extends ClipPush {
  final String actId;
  final ERun run;
  final String? cardId;
  final String? ref;
  final String? arg;
  final List<String>? chips;
  final bool confirmed;
  final int at;
  const PushActDo({required this.actId, required this.run, this.cardId, this.ref, this.arg, this.chips, required this.confirmed, required this.at});
  factory PushActDo.fromJson(Map<String, dynamic> j) => PushActDo(actId: _s(j['act_id']), run: ERun.parse(_s(j['run'])), cardId: j['card_id'] == null ? null : _s(j['card_id']), ref: j['ref'] == null ? null : _s(j['ref']), arg: j['arg'] == null ? null : _s(j['arg']), chips: j['chips'] == null ? null : _l(j['chips'], (e) => _s(e)), confirmed: _b(j['confirmed']), at: _i(j['at']));
  @override
  Map<String, dynamic> toJson() => {'type': 'act_do', 'act_id': actId, 'run': run.wire, if (cardId != null) 'card_id': cardId, if (ref != null) 'ref': ref, if (arg != null) 'arg': arg, if (chips != null) 'chips': chips, 'confirmed': confirmed, 'at': at};
  PushActDo copyWith({String? actId, ERun? run, String? cardId, String? ref, String? arg, List<String>? chips, bool? confirmed, int? at}) => PushActDo(actId: actId ?? this.actId, run: run ?? this.run, cardId: cardId ?? this.cardId, ref: ref ?? this.ref, arg: arg ?? this.arg, chips: chips ?? this.chips, confirmed: confirmed ?? this.confirmed, at: at ?? this.at);
  @override
  String get type => 'act_do';
  @override
  bool get needAck => true;
}

class PushBadgeShow extends ClipPush {
  final bool on;
  /// 有手机靠近了 NFC
  final bool? tapped;
  final int at;
  const PushBadgeShow({required this.on, this.tapped, required this.at});
  factory PushBadgeShow.fromJson(Map<String, dynamic> j) => PushBadgeShow(on: _b(j['on']), tapped: j['tapped'] == null ? null : _b(j['tapped']), at: _i(j['at']));
  @override
  Map<String, dynamic> toJson() => {'type': 'badge_show', 'on': on, if (tapped != null) 'tapped': tapped, 'at': at};
  PushBadgeShow copyWith({bool? on, bool? tapped, int? at}) => PushBadgeShow(on: on ?? this.on, tapped: tapped ?? this.tapped, at: at ?? this.at);
  @override
  String get type => 'badge_show';
  @override
  bool get needAck => false;
}

/// 接着从大数据通道发语音帧，会话号 = stream。listen 和 caption 不受 60 秒上限。
class PushAiBegin extends ClipPush {
  final String reqId;
  final int stream;
  final EVoiceKind kind;
  final String? page;
  final String? cardId;
  final String? eventId;
  final String? todoId;
  /// 眼前是哪一单车、哪一次比价
  final String? actId;
  final String? callId;
  final String? recId;
  final int? recMs;
  final int at;
  const PushAiBegin({required this.reqId, required this.stream, required this.kind, this.page, this.cardId, this.eventId, this.todoId, this.actId, this.callId, this.recId, this.recMs, required this.at});
  factory PushAiBegin.fromJson(Map<String, dynamic> j) => PushAiBegin(reqId: _s(j['req_id']), stream: _i(j['stream']), kind: EVoiceKind.parse(_s(j['kind'])), page: j['page'] == null ? null : _s(j['page']), cardId: j['card_id'] == null ? null : _s(j['card_id']), eventId: j['event_id'] == null ? null : _s(j['event_id']), todoId: j['todo_id'] == null ? null : _s(j['todo_id']), actId: j['act_id'] == null ? null : _s(j['act_id']), callId: j['call_id'] == null ? null : _s(j['call_id']), recId: j['rec_id'] == null ? null : _s(j['rec_id']), recMs: j['rec_ms'] == null ? null : _i(j['rec_ms']), at: _i(j['at']));
  @override
  Map<String, dynamic> toJson() => {'type': 'ai_begin', 'req_id': reqId, 'stream': stream, 'kind': kind.wire, if (page != null) 'page': page, if (cardId != null) 'card_id': cardId, if (eventId != null) 'event_id': eventId, if (todoId != null) 'todo_id': todoId, if (actId != null) 'act_id': actId, if (callId != null) 'call_id': callId, if (recId != null) 'rec_id': recId, if (recMs != null) 'rec_ms': recMs, 'at': at};
  PushAiBegin copyWith({String? reqId, int? stream, EVoiceKind? kind, String? page, String? cardId, String? eventId, String? todoId, String? actId, String? callId, String? recId, int? recMs, int? at}) => PushAiBegin(reqId: reqId ?? this.reqId, stream: stream ?? this.stream, kind: kind ?? this.kind, page: page ?? this.page, cardId: cardId ?? this.cardId, eventId: eventId ?? this.eventId, todoId: todoId ?? this.todoId, actId: actId ?? this.actId, callId: callId ?? this.callId, recId: recId ?? this.recId, recMs: recMs ?? this.recMs, at: at ?? this.at);
  @override
  String get type => 'ai_begin';
  @override
  bool get needAck => true;
}

class PushAiEnd extends ClipPush {
  final String reqId;
  final int ms;
  final bool cancelled;
  const PushAiEnd({required this.reqId, required this.ms, required this.cancelled});
  factory PushAiEnd.fromJson(Map<String, dynamic> j) => PushAiEnd(reqId: _s(j['req_id']), ms: _i(j['ms']), cancelled: _b(j['cancelled']));
  @override
  Map<String, dynamic> toJson() => {'type': 'ai_end', 'req_id': reqId, 'ms': ms, 'cancelled': cancelled};
  PushAiEnd copyWith({String? reqId, int? ms, bool? cancelled}) => PushAiEnd(reqId: reqId ?? this.reqId, ms: ms ?? this.ms, cancelled: cancelled ?? this.cancelled);
  @override
  String get type => 'ai_end';
  @override
  bool get needAck => true;
}

class PushAiUndo extends ClipPush {
  final String reqId;
  const PushAiUndo({required this.reqId});
  factory PushAiUndo.fromJson(Map<String, dynamic> j) => PushAiUndo(reqId: _s(j['req_id']));
  @override
  Map<String, dynamic> toJson() => {'type': 'ai_undo', 'req_id': reqId};
  PushAiUndo copyWith({String? reqId}) => PushAiUndo(reqId: reqId ?? this.reqId);
  @override
  String get type => 'ai_undo';
  @override
  bool get needAck => true;
}

class PushPlayEvt extends ClipPush {
  final int playId;
  final EPlaySt st;
  final int? lost;
  const PushPlayEvt({required this.playId, required this.st, this.lost});
  factory PushPlayEvt.fromJson(Map<String, dynamic> j) => PushPlayEvt(playId: _i(j['play_id']), st: EPlaySt.parse(_s(j['st'])), lost: j['lost'] == null ? null : _i(j['lost']));
  @override
  Map<String, dynamic> toJson() => {'type': 'play_evt', 'play_id': playId, 'st': st.wire, if (lost != null) 'lost': lost};
  PushPlayEvt copyWith({int? playId, EPlaySt? st, int? lost}) => PushPlayEvt(playId: playId ?? this.playId, st: st ?? this.st, lost: lost ?? this.lost);
  @override
  String get type => 'play_evt';
  @override
  bool get needAck => false;
}

/// 开始、结束、恢复、改名、删除后各发一次。
class PushRecEvt extends ClipPush {
  final RecItem rec;
  const PushRecEvt({required this.rec});
  factory PushRecEvt.fromJson(Map<String, dynamic> j) => PushRecEvt(rec: RecItem.fromJson(_m(j['rec'])));
  @override
  Map<String, dynamic> toJson() => {'type': 'rec_evt', 'rec': rec.toJson()};
  PushRecEvt copyWith({RecItem? rec}) => PushRecEvt(rec: rec ?? this.rec);
  @override
  String get type => 'rec_evt';
  @override
  bool get needAck => true;
}

/// 封好了一段，可以来拿。
class PushRecSeg extends ClipPush {
  final String id;
  final RecSegment seg;
  const PushRecSeg({required this.id, required this.seg});
  factory PushRecSeg.fromJson(Map<String, dynamic> j) => PushRecSeg(id: _s(j['id']), seg: RecSegment.fromJson(_m(j['seg'])));
  @override
  Map<String, dynamic> toJson() => {'type': 'rec_seg', 'id': id, 'seg': seg.toJson()};
  PushRecSeg copyWith({String? id, RecSegment? seg}) => PushRecSeg(id: id ?? this.id, seg: seg ?? this.seg);
  @override
  String get type => 'rec_seg';
  @override
  bool get needAck => false;
}

class PushRecMark extends ClipPush {
  final String id;
  final RecMark mark;
  const PushRecMark({required this.id, required this.mark});
  factory PushRecMark.fromJson(Map<String, dynamic> j) => PushRecMark(id: _s(j['id']), mark: RecMark.fromJson(_m(j['mark'])));
  @override
  Map<String, dynamic> toJson() => {'type': 'rec_mark', 'id': id, 'mark': mark.toJson()};
  PushRecMark copyWith({String? id, RecMark? mark}) => PushRecMark(id: id ?? this.id, mark: mark ?? this.mark);
  @override
  String get type => 'rec_mark';
  @override
  bool get needAck => false;
}

/// 每秒一次，只在 rec_watch(on=true) 以后发。
class PushRecLevel extends ClipPush {
  final String id;
  final int ms;
  final int db;
  const PushRecLevel({required this.id, required this.ms, required this.db});
  factory PushRecLevel.fromJson(Map<String, dynamic> j) => PushRecLevel(id: _s(j['id']), ms: _i(j['ms']), db: _i(j['db']));
  @override
  Map<String, dynamic> toJson() => {'type': 'rec_level', 'id': id, 'ms': ms, 'db': db};
  PushRecLevel copyWith({String? id, int? ms, int? db}) => PushRecLevel(id: id ?? this.id, ms: ms ?? this.ms, db: db ?? this.db);
  @override
  String get type => 'rec_level';
  @override
  bool get needAck => false;
}

/// 背夹翻到了没有的一页。
class PushTextNeed extends ClipPush {
  final String id;
  final int page;
  const PushTextNeed({required this.id, required this.page});
  factory PushTextNeed.fromJson(Map<String, dynamic> j) => PushTextNeed(id: _s(j['id']), page: _i(j['page']));
  @override
  Map<String, dynamic> toJson() => {'type': 'text_need', 'id': id, 'page': page};
  PushTextNeed copyWith({String? id, int? page}) => PushTextNeed(id: id ?? this.id, page: page ?? this.page);
  @override
  String get type => 'text_need';
  @override
  bool get needAck => false;
}

/// 把会后待办转进待办。
class PushMtodoAdd extends ClipPush {
  final String id;
  final List<int> idx;
  const PushMtodoAdd({required this.id, required this.idx});
  factory PushMtodoAdd.fromJson(Map<String, dynamic> j) => PushMtodoAdd(id: _s(j['id']), idx: _l(j['idx'], (e) => _i(e)));
  @override
  Map<String, dynamic> toJson() => {'type': 'mtodo_add', 'id': id, 'idx': idx};
  PushMtodoAdd copyWith({String? id, List<int>? idx}) => PushMtodoAdd(id: id ?? this.id, idx: idx ?? this.idx);
  @override
  String get type => 'mtodo_add';
  @override
  bool get needAck => true;
}

/// Wi-Fi 直传一段的结果。
class PushUploadDone extends ClipPush {
  final String id;
  final int seg;
  final bool ok;
  final int code;
  const PushUploadDone({required this.id, required this.seg, required this.ok, required this.code});
  factory PushUploadDone.fromJson(Map<String, dynamic> j) => PushUploadDone(id: _s(j['id']), seg: _i(j['seg']), ok: _b(j['ok']), code: _i(j['code']));
  @override
  Map<String, dynamic> toJson() => {'type': 'upload_done', 'id': id, 'seg': seg, 'ok': ok, 'code': code};
  PushUploadDone copyWith({String? id, int? seg, bool? ok, int? code}) => PushUploadDone(id: id ?? this.id, seg: seg ?? this.seg, ok: ok ?? this.ok, code: code ?? this.code);
  @override
  String get type => 'upload_done';
  @override
  bool get needAck => true;
}

class PushFsEvt extends ClipPush {
  final FsInfo info;
  const PushFsEvt({required this.info});
  factory PushFsEvt.fromJson(Map<String, dynamic> j) => PushFsEvt(info: FsInfo.fromJson(_m(j['info'])));
  @override
  Map<String, dynamic> toJson() => {'type': 'fs_evt', 'info': info.toJson()};
  PushFsEvt copyWith({FsInfo? info}) => PushFsEvt(info: info ?? this.info);
  @override
  String get type => 'fs_evt';
  @override
  bool get needAck => false;
}

/// 背夹收文件时（升级包）每收满半个窗口回一次，手机据此往下发。
class PushXferAck extends ClipPush {
  final int xfer;
  final int off;
  final int? crc32;
  const PushXferAck({required this.xfer, required this.off, this.crc32});
  factory PushXferAck.fromJson(Map<String, dynamic> j) => PushXferAck(xfer: _i(j['xfer']), off: _i(j['off']), crc32: j['crc32'] == null ? null : _i(j['crc32']));
  @override
  Map<String, dynamic> toJson() => {'type': 'xfer_ack', 'xfer': xfer, 'off': off, if (crc32 != null) 'crc32': crc32};
  PushXferAck copyWith({int? xfer, int? off, int? crc32}) => PushXferAck(xfer: xfer ?? this.xfer, off: off ?? this.off, crc32: crc32 ?? this.crc32);
  @override
  String get type => 'xfer_ack';
  @override
  bool get needAck => false;
}

/// 这次传输发完或断了。
class PushXferEnd extends ClipPush {
  final int xfer;
  final bool ok;
  final int size;
  final int crc32;
  final String? err;
  const PushXferEnd({required this.xfer, required this.ok, required this.size, required this.crc32, this.err});
  factory PushXferEnd.fromJson(Map<String, dynamic> j) => PushXferEnd(xfer: _i(j['xfer']), ok: _b(j['ok']), size: _i(j['size']), crc32: _i(j['crc32']), err: j['err'] == null ? null : _s(j['err']));
  @override
  Map<String, dynamic> toJson() => {'type': 'xfer_end', 'xfer': xfer, 'ok': ok, 'size': size, 'crc32': crc32, if (err != null) 'err': err};
  PushXferEnd copyWith({int? xfer, bool? ok, int? size, int? crc32, String? err}) => PushXferEnd(xfer: xfer ?? this.xfer, ok: ok ?? this.ok, size: size ?? this.size, crc32: crc32 ?? this.crc32, err: err ?? this.err);
  @override
  String get type => 'xfer_end';
  @override
  bool get needAck => false;
}

/// 背夹自己知道的来电（iPhone 通知）。
class PushCallEvt extends ClipPush {
  final String callId;
  final ECallBackend backend;
  final ECallPhase phase;
  final String? name;
  final String? app;
  final ECallBy? by;
  final ECallReason? reason;
  final int at;
  final int? durMs;
  const PushCallEvt({required this.callId, required this.backend, required this.phase, this.name, this.app, this.by, this.reason, required this.at, this.durMs});
  factory PushCallEvt.fromJson(Map<String, dynamic> j) => PushCallEvt(callId: _s(j['call_id']), backend: ECallBackend.parse(_s(j['backend'])), phase: ECallPhase.parse(_s(j['phase'])), name: j['name'] == null ? null : _s(j['name']), app: j['app'] == null ? null : _s(j['app']), by: j['by'] == null ? null : ECallBy.parse(_s(j['by'])), reason: j['reason'] == null ? null : ECallReason.parse(_s(j['reason'])), at: _i(j['at']), durMs: j['dur_ms'] == null ? null : _i(j['dur_ms']));
  @override
  Map<String, dynamic> toJson() => {'type': 'call_evt', 'call_id': callId, 'backend': backend.wire, 'phase': phase.wire, if (name != null) 'name': name, if (app != null) 'app': app, if (by != null) 'by': by!.wire, if (reason != null) 'reason': reason!.wire, 'at': at, if (durMs != null) 'dur_ms': durMs};
  PushCallEvt copyWith({String? callId, ECallBackend? backend, ECallPhase? phase, String? name, String? app, ECallBy? by, ECallReason? reason, int? at, int? durMs}) => PushCallEvt(callId: callId ?? this.callId, backend: backend ?? this.backend, phase: phase ?? this.phase, name: name ?? this.name, app: app ?? this.app, by: by ?? this.by, reason: reason ?? this.reason, at: at ?? this.at, durMs: durMs ?? this.durMs);
  @override
  String get type => 'call_evt';
  @override
  bool get needAck => true;
}

/// 用户在背夹上按了什么。
class PushCallCmd extends ClipPush {
  final String callId;
  final ECallCmd cmd;
  final String? arg;
  final List<int>? idx;
  /// 拒接时让 AI 只说一句就挂
  final bool? drop;
  const PushCallCmd({required this.callId, required this.cmd, this.arg, this.idx, this.drop});
  factory PushCallCmd.fromJson(Map<String, dynamic> j) => PushCallCmd(callId: _s(j['call_id']), cmd: ECallCmd.parse(_s(j['cmd'])), arg: j['arg'] == null ? null : _s(j['arg']), idx: j['idx'] == null ? null : _l(j['idx'], (e) => _i(e)), drop: j['drop'] == null ? null : _b(j['drop']));
  @override
  Map<String, dynamic> toJson() => {'type': 'call_cmd', 'call_id': callId, 'cmd': cmd.wire, if (arg != null) 'arg': arg, if (idx != null) 'idx': idx, if (drop != null) 'drop': drop};
  PushCallCmd copyWith({String? callId, ECallCmd? cmd, String? arg, List<int>? idx, bool? drop}) => PushCallCmd(callId: callId ?? this.callId, cmd: cmd ?? this.cmd, arg: arg ?? this.arg, idx: idx ?? this.idx, drop: drop ?? this.drop);
  @override
  String get type => 'call_cmd';
  @override
  bool get needAck => true;
}

class PushWifiEvt extends ClipPush {
  final WifiNet net;
  final List<WifiAp>? scan;
  const PushWifiEvt({required this.net, this.scan});
  factory PushWifiEvt.fromJson(Map<String, dynamic> j) => PushWifiEvt(net: WifiNet.fromJson(_m(j['net'])), scan: j['scan'] == null ? null : _l(j['scan'], (e) => WifiAp.fromJson(_m(e))));
  @override
  Map<String, dynamic> toJson() => {'type': 'wifi_evt', 'net': net.toJson(), if (scan != null) 'scan': scan!.map((e) => e.toJson()).toList()};
  PushWifiEvt copyWith({WifiNet? net, List<WifiAp>? scan}) => PushWifiEvt(net: net ?? this.net, scan: scan ?? this.scan);
  @override
  String get type => 'wifi_evt';
  @override
  bool get needAck => false;
}

class PushOtaEvt extends ClipPush {
  final EOtaTarget target;
  final EOtaSt st;
  final int pct;
  final String? ver;
  final String? err;
  const PushOtaEvt({required this.target, required this.st, required this.pct, this.ver, this.err});
  factory PushOtaEvt.fromJson(Map<String, dynamic> j) => PushOtaEvt(target: EOtaTarget.parse(_s(j['target'])), st: EOtaSt.parse(_s(j['st'])), pct: _i(j['pct']), ver: j['ver'] == null ? null : _s(j['ver']), err: j['err'] == null ? null : _s(j['err']));
  @override
  Map<String, dynamic> toJson() => {'type': 'ota_evt', 'target': target.wire, 'st': st.wire, 'pct': pct, if (ver != null) 'ver': ver, if (err != null) 'err': err};
  PushOtaEvt copyWith({EOtaTarget? target, EOtaSt? st, int? pct, String? ver, String? err}) => PushOtaEvt(target: target ?? this.target, st: st ?? this.st, pct: pct ?? this.pct, ver: ver ?? this.ver, err: err ?? this.err);
  @override
  String get type => 'ota_evt';
  @override
  bool get needAck => false;
}

class PushDiagItem extends ClipPush {
  final int run;
  final int i;
  final int n;
  final DiagItem item;
  const PushDiagItem({required this.run, required this.i, required this.n, required this.item});
  factory PushDiagItem.fromJson(Map<String, dynamic> j) => PushDiagItem(run: _i(j['run']), i: _i(j['i']), n: _i(j['n']), item: DiagItem.fromJson(_m(j['item'])));
  @override
  Map<String, dynamic> toJson() => {'type': 'diag_item', 'run': run, 'i': i, 'n': n, 'item': item.toJson()};
  PushDiagItem copyWith({int? run, int? i, int? n, DiagItem? item}) => PushDiagItem(run: run ?? this.run, i: i ?? this.i, n: n ?? this.n, item: item ?? this.item);
  @override
  String get type => 'diag_item';
  @override
  bool get needAck => false;
}

class PushDiagDone extends ClipPush {
  final int run;
  final int pass;
  final int fail;
  final int absent;
  final int skip;
  final int human;
  final int ms;
  const PushDiagDone({required this.run, required this.pass, required this.fail, required this.absent, required this.skip, required this.human, required this.ms});
  factory PushDiagDone.fromJson(Map<String, dynamic> j) => PushDiagDone(run: _i(j['run']), pass: _i(j['pass']), fail: _i(j['fail']), absent: _i(j['absent']), skip: _i(j['skip']), human: _i(j['human']), ms: _i(j['ms']));
  @override
  Map<String, dynamic> toJson() => {'type': 'diag_done', 'run': run, 'pass': pass, 'fail': fail, 'absent': absent, 'skip': skip, 'human': human, 'ms': ms};
  PushDiagDone copyWith({int? run, int? pass, int? fail, int? absent, int? skip, int? human, int? ms}) => PushDiagDone(run: run ?? this.run, pass: pass ?? this.pass, fail: fail ?? this.fail, absent: absent ?? this.absent, skip: skip ?? this.skip, human: human ?? this.human, ms: ms ?? this.ms);
  @override
  String get type => 'diag_done';
  @override
  bool get needAck => true;
}

/// 攒够 30 条或 10 分钟发一次。
class PushEvtBatch extends ClipPush {
  final int from;
  final List<TraceEvt> items;
  const PushEvtBatch({required this.from, required this.items});
  factory PushEvtBatch.fromJson(Map<String, dynamic> j) => PushEvtBatch(from: _i(j['from']), items: _l(j['items'], (e) => TraceEvt.fromJson(_m(e))));
  @override
  Map<String, dynamic> toJson() => {'type': 'evt_batch', 'from': from, 'items': items.map((e) => e.toJson()).toList()};
  PushEvtBatch copyWith({int? from, List<TraceEvt>? items}) => PushEvtBatch(from: from ?? this.from, items: items ?? this.items);
  @override
  String get type => 'evt_batch';
  @override
  bool get needAck => true;
}

/// 业务大脑对界面的契约。页面只认这里的类型，不直接碰协议和外部服务。
///
/// 规则：
/// 1. 状态都是 [Live]：先读 value，再听 changes。页面不自己存业务状态。
/// 2. 命令失败抛 [BrainError]，text 能直接给用户看（出了什么事 + 下一步）。别的异常都算程序错误。
/// 3. 没连背夹时，能先记下的照样成功（待办、设置、名片、改标题），连上后自动补；必须连着才能办的抛 [BrainError.noClip]。
/// 4. 时间一律是本地时区的 DateTime。日期、时长、大小怎么写，用 fmt.dart 里的函数，背夹和手机说法才一致。
/// 5. 返回 Stream 的「流程」（添加、解绑、测试）：取消订阅 = 放弃；最后一个值一定是完成或失败，不抛错。
library;

import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import 'host.dart';
import 'live.dart';

abstract interface class Brain {
  ClipApi get clip;
  TodayApi get today;
  AgendaApi get agenda;
  TodoApi get todos;
  RecordApi get records;
  TalkApi get talk;
  CallApi get calls;
  BadgeApi get badge;
  FileApi get files;
  ConnectApi get connect;
  AccountApi get account;
  OtaApi get ota;
  DiagApi get diag;
  PrefsApi get prefs;

  /// 顶部掉下来的一条横幅。没有就是 null；自己会消失。
  Live<AppBanner?> get banner;
  Future<void> close();
}

class AppBanner {
  const AppBanner(this.title, this.text, {this.level = Level.plain, this.route});
  final String title;
  final String text;
  final Level level;
  final String? route;
}

/* ================= 背夹：连接、绑定、设置 ================= */

enum ClipPhase {
  /// 还没绑定过。
  none,

  /// 手机蓝牙没开。
  btOff,

  /// 没给蓝牙权限。
  btDenied,

  /// 绑过，正在找它、连它。
  connecting,

  /// 连上了，正在互相确认身份。
  checking,
  ready,

  /// 连不上：不在身边、没电或关机了。系统会一直等它回来。
  away,

  /// 手机系统里的配对没了（用户点过「忽略此设备」），要重新配对一次。
  unpaired,

  /// 背夹恢复过出厂，等用户说是不是本人弄的。
  wasReset,

  /// 已标记解绑，等背夹下次连上时自己清掉。
  unbinding,

  /// 两边版本差太多，只能先升级。
  tooOld,
}

/// 「账号绑定、蓝牙配对、通知共享」三层里的一层。
class BindLayer {
  const BindLayer(this.level, this.text);
  final Level level;
  final String text;
}

class ClipView {
  const ClipView({
    this.phase = ClipPhase.none,
    this.deviceId,
    this.title = '还没有背夹',
    this.hint,
    this.fix = Fix.none,
    this.state,
    this.stateAt,
    this.line,
    this.account = const BindLayer(Level.plain, '—'),
    this.pairing = const BindLayer(Level.plain, '—'),
    this.notify = const BindLayer(Level.plain, '—'),
    this.strangers = 0,
  });
  final ClipPhase phase;

  /// 「PSN-4E1A-07C2」，排好版的设备编号。
  final String? deviceId;

  /// 「已连接」「没连上」这种一句话状态。
  final String title;

  /// 下一步该做什么；没有就是 null。
  final String? hint;
  final Fix fix;

  /// 最近一次整机状态：电量、固件、网络、存储。没连上时是上次的，看 [stateAt]。
  final PushState? state;
  final DateTime? stateAt;
  final LineKind? line;
  final BindLayer account;
  final BindLayer pairing;
  final BindLayer notify;

  /// 最近有几次陌生手机想连它。
  final int strangers;
}

enum BindStage {
  /// 核对是不是正品。
  genuine,

  /// 核对有没有主人。
  owner,

  /// 准备配对，5 分钟内有效。
  ready,

  /// 两边核对六位数。
  code,
  secure,

  /// 背夹在核对账号。
  verify,
  commit,

  /// 等用户在 iPhone 上允许通知共享。
  notify,

  /// 发了一条测试通知，等背夹显示出来。
  test,
  done,
  failed,
}

enum BindFail {
  btOff,
  btDenied,
  net,
  unknownDevice,

  /// 绑在别的账号上。
  taken,

  /// 恢复过出厂，还登记在原来的账号下。
  waitClaim,
  expired,
  badSign,
  pairTimeout,
  pairRejected,
  codeMismatch,
  linkLost,

  /// 手机里还留着旧配对，要先「忽略此设备」。
  staleBond,
  lowBatt,
  clipOld,
  appOld,
  cancelled,
  other,
}

class BindProgress {
  const BindProgress(
    this.stage, {
    this.code,
    this.clipOk = false,
    this.deviceId,
    this.fail,
    this.text = '',
    this.fix = Fix.none,
  });
  final BindStage stage;

  /// 六位数，如 482913。系统弹窗和背夹上各显示一次。
  final int? code;

  /// 背夹上已经按了「一样」。
  final bool clipOk;
  final String? deviceId;
  final BindFail? fail;

  /// 失败原因和下一步；其他阶段是补充说明，可能为空。
  final String text;
  final Fix fix;
}

enum UnbindStage {
  check,
  tell,
  wipe,
  done,

  /// 背夹不在身边：先标记，等它回来自己清。
  pending,
  failed,
}

class UnbindProgress {
  const UnbindProgress(this.stage, {this.needForget = false, this.text = ''});
  final UnbindStage stage;

  /// iPhone 上还要用户自己去「忽略此设备」。
  final bool needForget;
  final String text;
}

enum ResetAnswer {
  /// 是我，重新绑定。
  mine,

  /// 放开，让别人能绑。
  release,

  /// 不是我操作的，保持锁定。
  notMe,
}

class WifiView {
  const WifiView({this.net, this.saved = const [], this.found = const [], this.scanning = false});
  final WifiNet? net;
  final List<WifiAp> saved;
  final List<WifiAp> found;
  final bool scanning;
}

abstract interface class ClipApi {
  Live<ClipView> get view;

  /// 背夹上的设置。没连上时是上次的；改了先记下，连上后补发。
  Live<ClipSettings> get settings;
  Live<WifiView> get wifi;

  /// 附近能添加的背夹，信号强的在前。取消订阅就停止扫描。
  Stream<List<ClipAdv>> scan();

  /// 扫背夹屏幕或包装上的码，找到正在广播的那台；30 秒没找到返回 null，不是我们的码抛 [BrainError]。
  Future<ClipAdv?> findByCode(String qr);
  Stream<BindProgress> bind(ClipAdv adv);

  /// 账号下已经有一台，换成用这部手机。
  Stream<BindProgress> swapHere();

  /// 手机里的配对没了，重新配对一次。
  Stream<BindProgress> repair();
  Stream<UnbindProgress> unbind();
  Future<void> answerReset(ResetAnswer a);
  Future<void> reconnect();
  Future<void> openBluetoothSettings();

  /// 找背夹：振动加亮灯，最多 30 秒。
  Future<void> locate(bool on);
  Future<void> power({required bool reboot});

  /// 只带变了的字段。
  Future<void> setSettings(ClipSettings patch);
  Future<void> scanWifi();
  Future<void> setWifi(String ssid, {String? password, bool hidden = false});
  Future<void> removeWifi(String ssid);
}

/* ================= 今天 ================= */

enum TodayKind { ride, price, meeting, minutes, call, badge, todo, notice }

class TodayAction {
  const TodayAction(this.key, this.label, {this.primary = false});
  final String key;
  final String label;
  final bool primary;
}

/// 「今天」页的一张卡：背夹上推过、办过的事，在手机上留一份。
class TodayCard {
  const TodayCard({
    required this.id,
    required this.kind,
    required this.kicker,
    required this.title,
    this.lines = const [],
    this.level = Level.plain,
    required this.at,
    this.actions = const [],
    this.route,
  });
  final String id;
  final TodayKind kind;

  /// 「打车 · 滴滴」
  final String kicker;
  final String title;
  final List<String> lines;
  final Level level;
  final DateTime at;
  final List<TodayAction> actions;

  /// 点卡片去哪一页；null = 点了没反应。
  final String? route;
}

abstract interface class TodayApi {
  /// 要你处理的在前，其余按时间从新到旧。过了当天自己收起。
  Live<List<TodayCard>> get cards;

  /// 助理在跟进的事。
  Live<List<TrackItem>> get tracks;
  Future<void> run(String cardId, String actionKey);
  Future<void> dismiss(String cardId);
}

/* ================= 日程 ================= */

class DayEvent {
  const DayEvent(this.id, this.raw, {this.hint = '', this.canJoin = false, this.canRide = false});

  /// 背夹上用的编号。外部日历的编号在 [raw] 里。
  final String id;
  final CalEvent raw;

  /// 助理替它做到哪一步了：「10:50 提醒你入会」。
  final String hint;
  final bool canJoin;
  final bool canRide;
}

/// 一个日历来源的状态。
class SourceView {
  const SourceView(this.source, this.name, this.level, this.text, {this.at, this.fix = Fix.none, this.arg});

  /// 'dingtalk' 'phone'
  final String source;
  final String name;
  final Level level;
  final String text;
  final DateTime? at;
  final Fix fix;
  final String? arg;
}

abstract interface class AgendaApi {
  /// 昨天到 14 天后，按开始时间排。
  Live<List<DayEvent>> get events;
  Live<List<SourceView>> get sources;
  Future<void> refresh();
  Future<void> reply(String id, Reply r);

  /// 在手机上打开会议。
  Future<void> join(String id);

  /// 估价，结果同时出现在背夹和「今天」。
  Future<void> ride(String id);
}

/* ================= 待办 ================= */

enum TodoLater { hour, tonight, tomorrow, nextWeek }

/// 待办另存到哪。
enum TodoWriter { none, dingtalk, reminders }

class TodoDraft {
  const TodoDraft(
    this.title, {
    this.note = '',
    this.due,
    this.allDay = false,
    this.remindAt,
    this.important = false,
    this.repeat = ERepeat.none,
  });
  final String title;
  final String note;
  final DateTime? due;
  final bool allDay;

  /// 空 = 有到期时间就到点提醒。
  final DateTime? remindAt;
  final bool important;
  final ERepeat repeat;
}

class TodoItem {
  const TodoItem(
    this.todo, {
    this.from = '',
    this.fromRoute,
    this.onClip = true,
    this.remote,
    this.remoteLevel = Level.plain,
    this.remoteText = '',
  });
  final Todo todo;

  /// 「来自 产品评审」；手动加的为空。
  final String from;
  final String? fromRoute;

  /// 背夹上已经是最新的。
  final bool onClip;

  /// 另存到了哪里，以及那边的状态。
  final TodoWriter? remote;
  final Level remoteLevel;
  final String remoteText;
}

class TodoSync {
  const TodoSync({this.waiting = 0, this.at});

  /// 还有几条改动没到背夹。
  final int waiting;
  final DateTime? at;
}

abstract interface class TodoApi {
  /// 没做完的在前、按时间；做完的在后、新的在前。删掉的不给。
  Live<List<TodoItem>> get items;
  Live<TodoSync> get sync;
  Future<String> add(TodoDraft d);
  Future<void> edit(String id, TodoDraft d);
  Future<void> setDone(String id, bool done);
  Future<void> later(String id, TodoLater w);
  Future<void> remove(String id);

  /// 撤销刚才的完成、推迟或删除。超过 10 秒没得撤返回 false。
  Future<bool> undo();

  /// 最近删除：30 天内删掉的，新删的在前。在背夹上删的也在这里。
  Live<List<TodoItem>> get deleted;

  /// 从「最近删除」里找回来。删之前已经做完的，找回来还是做完。
  Future<void> restore(String id);
}

/* ================= 记录：听记、闪记、对话、通话 ================= */

enum RecStage { recording, onClip, fetching, transcribing, summarizing, ready, failed }

class RecordRow {
  const RecordRow({
    required this.id,
    required this.kind,
    required this.title,
    this.start,
    this.dur = Duration.zero,
    this.stage = RecStage.ready,
    this.pct,
    this.level = Level.plain,
    this.status = '',
    this.line = '',
    this.audio = EAudioWhere.none,
    this.marks = 0,
    this.todosLeft = 0,
  });
  final String id;
  final ERecKind kind;
  final String title;

  /// null = 录的时候背夹没对过时。
  final DateTime? start;
  final Duration dur;
  final RecStage stage;

  /// 0–100；null = 说不准。
  final int? pct;
  final Level level;

  /// 「正在转写 3/12」「没整理成，原声在」；好了为空。[stage] 是 ready 却有字，是重新整理没成：
  /// 原来那份照样能看，这里说为什么没成。
  final String status;

  /// 第一句，列表里显示。
  final String line;
  final EAudioWhere audio;
  final int marks;

  /// 还有几条会后待办没处理。
  final int todosLeft;
}

class MinuteItem {
  const MinuteItem(
    this.idx,
    this.title, {
    this.due,
    this.allDay = false,
    this.who = '',
    this.added = false,
    this.dropped = false,
  });
  final int idx;
  final String title;
  final DateTime? due;

  /// 会上只说了哪天、没说几点。[due] 是那天零点，写的时候只写日子。
  final bool allDay;
  final String who;

  /// 已经转进待办。
  final bool added;
  final bool dropped;
}

class SaidLine {
  const SaidLine(this.i, this.at, this.text, {this.spk = 0, this.mark = false});
  final int i;
  final Duration at;
  final String text;

  /// 0 = 没分说话人。
  final int spk;
  final bool mark;
}

class RecordDetail {
  const RecordDetail({
    required this.row,
    this.lines = const [],
    this.todos = const [],
    this.text = const [],
    this.speakers = const {},
    this.marks = const [],
    this.body = '',
    this.facts = const [],
    this.fix = Fix.none,
    this.fixArg,
    this.canRedo = false,
    this.engine = '',
  });
  final RecordRow row;

  /// 三句话。
  final List<String> lines;
  final List<MinuteItem> todos;
  final List<SaidLine> text;
  final Map<int, String> speakers;
  final List<RecMark> marks;

  /// 闪记、对话、通话的正文。
  final String body;

  /// 通话的「谁打来的、几点、多久」等，一行一条。
  final List<String> facts;

  /// 失败时下一步做什么。
  final Fix fix;
  final String? fixArg;

  /// 能不能重新整理（比如后来填了能分说话人的服务）。
  final bool canRedo;

  /// 「百炼 · 按段识别」，写在页脚。
  final String engine;
}

/// 背夹正在录的这一场。
class LiveRec {
  const LiveRec(
    this.id, {
    this.title = '',
    this.dur = Duration.zero,
    this.level = 0,
    this.marks = const [],
    this.caption = '',
    this.left,
  });
  final String id;
  final String title;
  final Duration dur;

  /// 0–100。
  final int level;
  final List<RecMark> marks;
  final String caption;

  /// 还能录多久。
  final Duration? left;
}

class PlayView {
  const PlayView(
    this.id, {
    this.playing = false,
    this.pos = Duration.zero,
    this.dur = Duration.zero,
    this.loading = false,
  });
  final String id;
  final bool playing;
  final Duration pos;
  final Duration dur;
  final bool loading;
}

enum ExportKind { markdown, text, srt, audio }

abstract interface class RecordApi {
  /// 新的在前。
  Live<List<RecordRow>> get rows;
  Live<LiveRec?> get live;
  Live<PlayView?> get player;

  /// 一条记录的全部内容，会一直更新。没有这条给 null。
  Live<RecordDetail?> detail(String id);
  Future<List<RecordRow>> search(String words);
  Future<void> start({String? title});
  Future<void> stop();
  Future<void> mark();
  Future<void> rename(String id, String title);

  /// 手机和背夹上都删。背夹那份先进回收站。
  Future<void> remove(String id);

  /// 没整理成的，从断掉的那一步接着来。
  Future<void> retry(String id);

  /// 重新整理一遍。[speakers] 有几个人说话；要有能分说话人的服务。
  Future<void> redo(String id, {int? speakers});
  Future<void> renameSpeaker(String id, int n, String name);
  Future<void> editTodo(String id, int idx, {String? title, DateTime? due, bool clearDue = false});
  Future<void> acceptTodos(String id, List<int> idx);
  Future<void> dropTodo(String id, int idx);

  /// 把声音从背夹拿到手机。平时自动拿，这里是手动催。
  Future<void> fetchAudio(String id);
  Future<void> play(String id, {Duration? from});
  Future<void> pause();

  /// 导出成文件，返回路径，由界面交给系统分享。
  Future<String> export(String id, ExportKind kind);
}

/* ================= 说过的话 ================= */

enum TalkSt { hearing, thinking, needConfirm, done, failed, undone }

class TalkEntry {
  const TalkEntry({
    required this.id,
    required this.at,
    this.heard = '',
    this.kicker = '',
    this.head = '',
    this.body = '',
    this.st = TalkSt.done,
    this.buttons = const [],
    this.canUndo = false,
    this.canAgain = false,
    this.onPhone = false,
  });
  final String id;
  final DateTime at;
  final String heard;
  final String kicker;
  final String head;
  final String body;
  final TalkSt st;
  final List<ClipButton> buttons;
  final bool canUndo;
  final bool canAgain;

  /// 在手机上打字问的。
  final bool onPhone;
}

abstract interface class TalkApi {
  /// 新的在前，最多留 200 条。
  Live<List<TalkEntry>> get entries;

  /// 在手机上打字问。和按住 AI 键说话走同一条路，没有背夹也能用。返回条目编号。
  Future<String> ask(String text);
  Future<void> press(String id, int button);
  Future<void> undo(String id);
  Future<void> again(String id);
  Future<void> remove(String id);
}

/* ================= 来电助理 ================= */

/// 这台手机能对电话做的一件事。
class CallAbility {
  const CallAbility(this.key, this.name, this.ok, this.text, {this.fix = Fix.none, this.arg});

  /// see answer reject sms hangup dial listen simulate relay
  final String key;
  final String name;
  final bool ok;

  /// 不能时写原因和怎么打开。
  final String text;
  final Fix fix;
  final String? arg;
}

class CallLine {
  const CallLine(this.seq, this.who, this.text, {this.partial = false});
  final int seq;
  final ECallWho who;
  final String text;
  final bool partial;
}

class LiveCall {
  const LiveCall({
    required this.id,
    required this.backend,
    required this.phase,
    this.name = '',
    this.number = '',
    this.label = '',
    this.by = ECallBy.none,
    this.can = 0,
    this.lines = const [],
    this.options = const [],
    this.optionsUntil,
    this.alert,
    this.since,
    this.demo = false,
    this.listening = false,
  });
  final String id;
  final ECallBackend backend;
  final ECallPhase phase;
  final String name;
  final String number;

  /// 对来意的猜测：「像是快递」。
  final String label;
  final ECallBy by;

  /// 能做什么，位的含义见 docs/02-协议.md 第 10 节。
  final int can;
  final List<CallLine> lines;

  /// 打字模式下的候选。
  final List<String> options;
  final DateTime? optionsUntil;

  /// 对方有急事，请你接：这里是原因。
  final String? alert;
  final DateTime? since;
  final bool demo;

  /// 正在免提旁听。
  final bool listening;
}

/// 模拟来电的一个剧本。
class CallScript {
  const CallScript(this.id, this.title, this.desc);
  final String id;
  final String title;
  final String desc;
}

abstract interface class RelayVerification {
  Future<void> readRelay();
  Future<void> verifyRelay({required bool start});
}

class RelayView {
  const RelayView({this.on = false, this.level = Level.plain, this.text = '还没开通', this.number});
  final bool on;
  final Level level;
  final String text;
  final String? number;
}

/// AI 接电话时是谁、怎么说。数据结构和默认值来自 pn_callcore。
class CallPersona {
  const CallPersona(this.id, this.name, this.desc, {this.builtin = true});
  final String id;
  final String name;
  final String desc;
  final bool builtin;
}

/// 常备指令：遇到什么，怎么说。
class CallRule {
  const CallRule(this.when, this.say, {this.on = true});
  final String when;
  final String say;
  final bool on;
}

/// 一个号码或名字的特殊对待。
class CallContact {
  const CallContact(this.match, {this.name = '', this.vip = false, this.block = false, this.note = ''});

  /// 号码，或通讯录里的名字。
  final String match;
  final String name;
  final bool vip;
  final bool block;
  final String note;
}

class CallSetup {
  const CallSetup({
    this.owner = '',
    this.persona = '',
    this.voice = '',
    this.opening = '',
    this.rules = const [],
    this.contacts = const [],
    this.hotwords = const [],
  });

  /// 怎么称呼机主：「林工」。
  final String owner;
  final String persona;
  final String voice;

  /// 自己写的开场白；空 = 用人设自带的。
  final String opening;
  final List<CallRule> rules;
  final List<CallContact> contacts;
  final List<String> hotwords;
}

abstract interface class CallApi {
  Live<LiveCall?> get live;
  Live<List<CallAbility>> get abilities;

  /// 来电设置，背夹和手机共用一份。
  Live<CallConfig> get config;
  Future<void> setConfig(CallConfig patch);

  Live<CallSetup> get setup;
  Future<void> saveSetup(CallSetup s);
  List<CallPersona> get personas;

  /// 试听开场白。
  Future<void> tryVoice(String voice, String text);

  List<CallScript> get scripts;

  /// 模拟来电，走完整的识别、对话、合成，只有电话是假的。[script] 空 = 你来扮演对方。
  Future<void> simulate({String? script});

  /// 模拟来电里替对方说一句。
  Future<void> peerSay(String text);

  /// 和在背夹上按键一样。
  Future<void> cmd(ECallCmd c, {String? text, List<int>? idx});

  /// 云端代接（第三档）。
  Live<RelayView> get relay;
  Future<void> setRelay(bool on);
}

/* ================= 名片 ================= */

class MyBadge {
  const MyBadge({
    this.name = '',
    this.org = '',
    this.title = '',
    this.phone = '',
    this.email = '',
    this.note = '',
    this.showPhone = true,
    this.showEmail = true,
    this.until,
    this.on = false,
    this.url,
    this.opened = 0,
    this.webLevel = Level.plain,
    this.webText = '',
    this.webFix = Fix.none,
    this.webArg,
  });
  final String name;
  final String org;
  final String title;
  final String phone;
  final String email;
  final String note;
  final bool showPhone;
  final bool showEmail;

  /// 到这天自动失效；null = 一直有效。
  final DateTime? until;

  /// 名片网页开着，对方能打开。
  final bool on;
  final Uri? url;

  /// 被打开过几次。
  final int opened;

  /// 名片网页现在怎么样、下一步做什么：「网页开着」「还没有云端服务，扫码和碰一碰先用不了」。
  /// 按钮的意思同 [BrainError.fix]、[BrainError.arg]。只给界面看，[BadgeApi.save] 不理这四项。
  final Level webLevel;
  final String webText;
  final Fix webFix;
  final String? webArg;
}

class PeerView {
  const PeerView(
    this.id,
    this.name, {
    this.org = '',
    this.title = '',
    this.phone = '',
    this.email = '',
    this.note = '',
    required this.at,
    this.eventTitle,
  });
  final String id;
  final String name;
  final String org;
  final String title;
  final String phone;
  final String email;
  final String note;
  final DateTime at;

  /// 在哪场会上收的。
  final String? eventTitle;
}

abstract interface class BadgeApi {
  Live<MyBadge> get mine;
  Future<void> save(MyBadge b);

  /// 换一个新链接，旧的马上打不开。
  Future<void> renew();
  Live<List<PeerView>> get peers;
  Future<void> removePeer(String id);

  /// 存进通讯录用的文件，返回路径。
  Future<String> peerCard(String id);
}

/* ================= 存储与文件 ================= */

/// 一个正在下的，或者没下成的。下完就从列表里拿走。
class TransferView {
  const TransferView(this.id, this.title, this.done, this.total, {this.err});

  /// 「种类:编号」，例 rec:r261126-1000-7f3a。[FileApi.cancel] 用它。
  final String id;
  final String title;

  /// 按字节。[total] 是 0 = 还不知道有多大。
  final int done;
  final int total;

  /// 有字 = 现在没在传：断开了（连上会自己接着传），或者没下成（再点一次下载，从断的地方接着）。照着显示就行。
  final String? err;
}

abstract interface class FileApi {
  /// 没连上时是上次的。
  Live<FsInfo?> get info;
  Live<List<TransferView>> get transfers;
  Future<void> refresh();
  Future<({List<FsItem> items, String? next})> list(EFsKind kind, {String? cursor});

  /// 下载到手机，返回路径。
  Future<String> download(EFsKind kind, String id);

  /// 正在下的停掉；没下成的从列表里去掉。手机里取到的那部分一起删。
  void cancel(String transferId);

  /// 默认进回收站，7 天后清。返回腾出多少 KB。
  Future<int> remove(EFsKind kind, List<String> ids, {bool hard = false});
  Future<int> restore(List<String> ids);

  /// 先看会清掉什么，再真的清。只清已经在手机里的声音。
  Future<({int n, int kb})> cleanPreview();
  Future<({int n, int kb})> clean();

  /// 返回一句结果：「没有问题」「修好了 2 处」。
  Future<String> check({bool repair = false});

  /// 要在背夹屏上按 ✓，这里会一直等到有结果。
  Future<void> format();
  Future<void> usbDrive(bool on);
}

/* ================= 连接与授权 ================= */

enum FieldKind { text, secret, toggle, choice }

class CredField {
  const CredField(
    this.key,
    this.label, {
    this.kind = FieldKind.text,
    this.hint = '',
    this.value = '',
    this.required = false,
    this.choices = const {},
    this.advanced = false,
  });
  final String key;
  final String label;
  final FieldKind kind;
  final String hint;

  /// 密钥类只给后 4 位：「····9f2c」。
  final String value;
  final bool required;

  /// 选项：值 → 名字。
  final Map<String, String> choices;
  final bool advanced;
}

class ServiceView {
  const ServiceView({
    required this.id,
    required this.name,
    required this.gives,
    required this.without,
    required this.state,
    this.must = false,
    this.fields = const [],
    this.oauth = false,
    this.console,
  });
  final ServiceId id;
  final String name;

  /// 填了能干什么。
  final String gives;

  /// 不填会怎样。
  final String without;
  final ServiceState state;
  final bool must;
  final List<CredField> fields;

  /// 有「点一下授权」的办法。
  final bool oauth;

  /// 去哪拿 key。
  final Uri? console;
}

class ImportResult {
  const ImportResult(this.applied, this.skipped, this.problems);
  final List<String> applied;
  final List<String> skipped;
  final List<String> problems;
}

abstract interface class ConnectApi {
  Live<List<ServiceView>> get services;

  /// 空字符串 = 不改；密钥存进系统钥匙串。
  Future<void> save(ServiceId id, Map<String, String> values);

  /// 打开浏览器授权，返回时已经可用。
  Future<void> authorize(ServiceId id);

  /// 断开并删除。
  Future<void> remove(ServiceId id);

  /// 只调只读接口，不产生订单、不写数据。
  Stream<TestStep> test(ServiceId id);

  /// 只看不存：这份文件会改哪几项（密钥只写后 4 位）、哪几项不动、有什么问题。
  /// 文件不能用时抛 [BrainError]，写清楚哪里不对。
  Future<ImportResult> previewImport(Uint8List json);

  /// 一次导入 pisen-next.provision/1。先用 [previewImport] 给用户看过，他点了确认再叫。
  Future<ImportResult> importFile(Uint8List json);
}

/* ================= 账号 ================= */

enum AccountMode {
  /// 没有云端，绑定信息只在这部手机上。
  local,
  cloud,
}

/// 账号名下的一台背夹，照云端说的。
class AccountDevice {
  const AccountDevice({
    required this.id,
    required this.here,
    this.phone = '',
    this.seenAt,
    this.level = Level.plain,
    this.text = '',
  });

  /// 「PSN-4E1A-07C2」
  final String id;

  /// 现在配对的就是这部手机。
  final bool here;

  /// 现在配对的手机，「iPhone 13」。云端不知道时是空的。
  final String phone;

  /// 最近一次连上手机。
  final DateTime? seenAt;
  final Level level;

  /// 「配对的是这部手机」「等背夹确认解绑」
  final String text;
}

class AccountView {
  const AccountView({
    this.mode = AccountMode.local,
    this.server,
    this.signedIn = false,
    this.who = '',
    this.level = Level.plain,
    this.text = '',
    this.devices = const [],
  });
  final AccountMode mode;
  final Uri? server;
  final bool signedIn;

  /// 「138****6688」
  final String who;
  final Level level;
  final String text;

  /// 名下的背夹。只用本机、没登录、还没问到云端时是空的。
  final List<AccountDevice> devices;
}

abstract interface class AccountApi {
  Live<AccountView> get view;
  Future<void> useLocal();
  Future<void> useCloud(Uri server);
  Future<void> sendCode(String phone);
  Future<void> signIn(String phone, String code);
  Future<void> signOut();

  /// 注销账号：云端数据全删，要先解绑。
  Future<void> deleteAccount();

  /// 二手背夹、原账号找不回：申请人工放开。
  Future<void> askRelease(String deviceId, String note);
}

/* ================= 升级 ================= */

enum OtaPhase {
  idle,
  checking,
  upToDate,
  available,
  downloading,
  sending,
  verifying,
  ready,
  applying,
  trial,
  done,
  failed,
}

class OtaView {
  const OtaView({
    this.phase = OtaPhase.idle,
    this.pct = 0,
    this.now,
    this.next = '',
    this.notes = '',
    this.text = '',
    this.bytes = 0,
  });
  final OtaPhase phase;
  final int pct;
  final FwVersions? now;

  /// 新版本号。
  final String next;
  final String notes;

  /// 一句话说明现在在干什么，或为什么不行。
  final String text;
  final int bytes;
}

abstract interface class OtaApi {
  Live<OtaView> get view;
  Future<void> check();

  /// 用一个升级包文件，不走云端。签名不对照样会被背夹拒绝。
  Future<void> useFile(Uint8List pack);
  Future<void> start();
  Future<void> cancel();
}

/* ================= 自检与诊断 ================= */

class DiagRow {
  const DiagRow(this.item, {required this.title, required this.group, this.why = ''});
  final DiagItem item;
  final String title;
  final String group;

  /// 大概率是什么坏了。
  final String why;
}

class DiagView {
  const DiagView({
    this.running = false,
    this.suite,
    this.done = 0,
    this.total = 0,
    this.rows = const [],
    this.ask,
    this.verdict = '',
    this.level = Level.plain,
    this.at,
    this.sent = '',
  });
  final bool running;
  final EDiagSuite? suite;
  final int done;
  final int total;
  final List<DiagRow> rows;

  /// 要人看的那一项，答 [DiagApi.answer]。
  final DiagRow? ask;

  /// 一句人话结论：「录音盘没响应，多半是 U3 或它的电源」。正在测的时候是「正在测：左键。请按一下左键。」。
  final String verdict;

  /// 结论用什么颜色。有没过的也可能只是 warn：门限还没定的、差一步设置的，都不算坏。
  final Level level;
  final DateTime? at;

  /// 上次把报告发给客服的编号，找客服时报它。空 = 没发过。
  final String sent;
}

enum StepSt { todo, ok, fail, skip }

class ChainStep {
  const ChainStep(this.name, this.layer, this.st, {this.at, this.ms});
  final String name;
  final ELayer layer;
  final StepSt st;
  final DateTime? at;
  final int? ms;
}

/// 一条业务从头到尾的步骤，断在哪一步一眼看到。
class ChainView {
  const ChainView(
    this.id,
    this.title,
    this.steps, {
    this.level = Level.plain,
    this.text = '',
    this.at,
    this.see = const [],
    this.fix = Fix.none,
    this.arg,
  });
  final String id;
  final String title;
  final List<ChainStep> steps;
  final Level level;

  /// 「断在第 4 步：手机没拿到语音服务的回答。多半是网络。」
  final String text;
  final DateTime? at;

  /// 想确认是不是零件坏了，跑这几项自检：直接传给 [DiagApi.startItems]。空 = 不用跑。
  final List<String> see;

  /// 旁边那颗按钮做什么，意思同 [BrainError.fix]、[BrainError.arg]。
  final Fix fix;
  final String? arg;
}

abstract interface class DiagApi {
  Live<DiagView> get view;
  Future<void> start(EDiagSuite suite);
  Future<void> startItems(List<String> ids);
  Future<void> stop();
  Future<void> answer(String id, bool ok);

  /// 背夹上存着的上一次结果。
  Future<void> loadLast();

  /// 每条业务最近一次走到哪。
  Live<List<ChainView>> get chains;

  /// 最近的埋点，新的在前。
  Future<List<TraceEvt>> events({int limit = 200});
  Future<CrashGetRsp> crash();

  /// 诊断报告（不含日程、人名、号码、录音文字），返回文件路径。
  Future<String> report();

  /// 发给客服。没有云端时抛 [BrainError]，让用户自己分享文件。
  Future<void> upload();
}

/* ================= 偏好与隐私 ================= */

enum FetchWhen { always, wifi, manual }

class Prefs {
  const Prefs({
    this.homeCity = '',
    this.office,
    this.home,
    this.spareMin = 15,
    this.useDingtalk = true,
    this.usePhoneCal = true,
    this.todoWriter = TodoWriter.none,
    this.fetch = FetchWhen.always,
    this.keepAudioDays = 0,
    this.hotwords = const [],
    this.voice = '',
    this.sendTrace = false,
    this.directOnly = false,
  });

  /// 比价从哪个城市出发。
  final String homeCity;
  final Place? office;
  final Place? home;

  /// 出发前多留几分钟（原型取 15）。
  final int spareMin;
  final bool useDingtalk;
  final bool usePhoneCal;
  final TodoWriter todoWriter;
  final FetchWhen fetch;

  /// 手机上的原声留几天；0 = 一直留。
  final int keepAudioDays;
  final List<String> hotwords;

  /// 朗读用的声音。
  final String voice;

  /// 同意把埋点（不含内容）发给我们。默认不发。
  final bool sendTrace;
  final bool directOnly;

  Prefs copyWith({
    String? homeCity,
    Place? office,
    Place? home,
    bool clearOffice = false,
    bool clearHome = false,
    int? spareMin,
    bool? useDingtalk,
    bool? usePhoneCal,
    TodoWriter? todoWriter,
    FetchWhen? fetch,
    int? keepAudioDays,
    List<String>? hotwords,
    String? voice,
    bool? sendTrace,
    bool? directOnly,
  }) => Prefs(
    homeCity: homeCity ?? this.homeCity,
    office: clearOffice ? null : office ?? this.office,
    home: clearHome ? null : home ?? this.home,
    spareMin: spareMin ?? this.spareMin,
    useDingtalk: useDingtalk ?? this.useDingtalk,
    usePhoneCal: usePhoneCal ?? this.usePhoneCal,
    todoWriter: todoWriter ?? this.todoWriter,
    fetch: fetch ?? this.fetch,
    keepAudioDays: keepAudioDays ?? this.keepAudioDays,
    hotwords: hotwords ?? this.hotwords,
    voice: voice ?? this.voice,
    sendTrace: sendTrace ?? this.sendTrace,
    directOnly: directOnly ?? this.directOnly,
  );
}

abstract interface class PrefsApi {
  Live<Prefs> get value;
  Future<void> save(Prefs p);

  /// 搜地点，给「公司」「家」选点用。
  Future<List<Place>> searchPlace(String words);

  /// 把手机上的全部业务数据打成一个包，返回路径。不含密钥。
  Future<String> exportAll();

  /// 清掉手机上的全部业务数据和密钥。背夹要先解绑。
  Future<void> eraseAll();
}

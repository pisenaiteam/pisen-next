/// 大脑内部公用的东西：每个业务模块拿到同一个 [Kernel]，只通过这里的接口互相叫。
///
/// 模块怎么写：
/// 1. 一个模块一个目录、一个 `XxxModule extends BrainModule`，构造函数只收 [Kernel]。实现对外接口（api.dart）和对内接口（本文件的 XxxPort）。
/// 2. [BrainModule.start] 只做：读存盘、登记推送和动作、开定时器。不许等网络，不许等背夹。
/// 3. 取时间用 k.now()，不用 DateTime.now()；定时用 dart:async 的 Timer。这样测试能快进。
/// 4. 叫外部服务一律包在 k.svc() 里：它记埋点、把 [ServiceException] 换成 [BrainError]。
/// 5. 叫背夹一律走 k.clip.call()，失败时抛 [BrainError]，code 是协议里的错误名。
/// 6. 背夹、外部服务、大模型给的内容都不可信：长度、编号、时间先检查，再用、再存、再发给背夹。
/// 7. 日志和埋点不许有标题、姓名、号码、地址、原话、密钥。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import 'api.dart';
import 'host.dart';
import 'live.dart';
import 'store.dart';

/// 埋点里的三个数字，含义看 events.json 里那一步。
typedef TraceNums = ({int? a, int? b, int? c});

abstract class BrainModule {
  BrainModule(this.k);
  final Kernel k;
  Future<void> start() async {}
  Future<void> stop() async {}

  /// 解绑完成：清掉只对那台背夹有意义的东西。手机上的纪要、待办、名片留着。
  Future<void> unbound() async {}

  /// 用户要清空手机上的全部数据：停掉手里的活，丢掉内存里的，删掉自己放进钥匙串的。
  /// 之后要和刚装好时一样能接着用。文件由 prefs 统一删。
  Future<void> wipe() async {}
}

class Kernel {
  Kernel({required this.host, required this.hub, required this.store, Prefs prefs = const Prefs()}) : prefs = Cell(prefs);
  final Host host;
  final ServiceHub hub;
  final Store store;

  /// 偏好，由 prefs 模块读写；别的模块只读，自己听 changes。
  final Cell<Prefs> prefs;
  final Cell<AppBanner?> banner = Cell(null);

  /// 「助理在跟进」的全部条目。plan 模块收到 [AgendaPort.track] 后写，「今天」页（TodayApi.tracks）读。
  final Cell<List<TrackItem>> tracks = Cell(const []);

  /// 装好的全部模块，按启动的先后。startBrain 填；测试里放要测的那几个。
  /// 清空（prefs）、解绑完成（link）时挨个叫 wipe()、unbound()，一个出错不耽误其余的。
  final List<BrainModule> modules = [];

  // 启动时由 Brain 装好，所有模块的 start() 之前就位。测试里装假的。
  late final ClipBus clip;
  late final TracePort trace;
  late final CloudPort cloud;
  late final AgendaPort agenda;
  late final CardPort cards;
  late final TodayPort today;
  late final ActPort acts;
  late final RidePort ride;
  late final PricePort price;
  late final TodoPort todos;
  late final RecordPort records;
  late final TalkPort talk;
  late final CallPort calls;

  DateTime now() => host.now();

  /// 叫外部服务。[step] 是埋点名（见 protocol/events.json）。
  ///
  /// a 一律是用了多少毫秒。步骤表里这一步还有 b、c 的，由 [ok] 按结果填，它的 a 留空（docs/05 第 7 节）。
  /// [ok] 返回 null = 这只是一大步里的一小步，成功了先不记。失败时 s = 原因名，成功时 s = 对象编号。
  Future<T> svc<T>(String step, Future<T> Function() f, {String? s, TraceNums? Function(T r)? ok}) async {
    final t0 = now();
    try {
      final r = await f();
      final ms = now().difference(t0).inMilliseconds;
      final n = ok == null ? (a: ms, b: null, c: null) : ok(r);
      if (n != null) trace(step, a: n.a ?? ms, b: n.b, c: n.c, s: s);
      return r;
    } on ServiceException catch (e) {
      // 算谁的：和 protocol/events.json 的 codes.svc 一致；那张表没写的不给，用这一步自己的。
      final layer = switch (e.kind) {
        ServiceErr.offline => ELayer.network,
        ServiceErr.notConfigured || ServiceErr.auth || ServiceErr.denied || ServiceErr.quota => ELayer.config,
        ServiceErr.cancelled || ServiceErr.expired => ELayer.user,
        ServiceErr.badRequest => ELayer.app,
        ServiceErr.notFound || ServiceErr.conflict || ServiceErr.unknown => null,
        _ => ELayer.cloud,
      };
      trace(step, ok: false, layer: layer, a: now().difference(t0).inMilliseconds, s: e.kind.name);
      throw BrainError(
        e.userText,
        // 再试也没用的不给「再试一次」。
        fix: switch (e.kind) {
          ServiceErr.notConfigured || ServiceErr.auth || ServiceErr.denied || ServiceErr.quota || ServiceErr.toolMissing => Fix.configure,
          ServiceErr.badRequest || ServiceErr.notFound || ServiceErr.conflict || ServiceErr.unsupported || ServiceErr.cancelled => Fix.none,
          _ => Fix.retry,
        },
        arg: e.service.name,
        code: e.kind.name,
        maybeDone: e.maybeDone,
      );
    }
  }
}

/* ================= 和背夹说话（link 模块） ================= */

/// 一次从背夹听到的声音。
class Heard {
  const Heard(this.packets, this.lost);

  /// 16 kHz 单声道 60 ms 的 Opus 裸包，按顺序；丢的那一包给空的。
  final Stream<Uint8List> packets;

  /// 到现在丢了几包。
  final int Function() lost;
}

abstract interface class ClipBus {
  /// 身份确认过、能收发。
  Live<bool> get ready;

  /// 最近一次整机状态；这次启动后还没收到过就是上次存的，从没连过是 null。
  PushState? get state;

  /// 背夹上的设置，和 [ClipApi.settings] 是同一份：在手机上改了马上是新的，不用等背夹应答。
  /// 「同意录音上云」这类开关只认这里，不要自己另问背夹。
  Live<ClipSettings> get settings;

  /// 这台背夹有没有某个能力，名字见 kCapNames。没连着按上次的算。
  bool has(String cap);

  /// 没连着抛 [BrainError.noClip]；超时、背夹回错误都抛 [BrainError]。
  Future<R> call<R>(ClipRequest<R> r);

  /// 收一种推送。处理函数正常返回后才回「收到」，抛错就不回，背夹会重发；所以处理要可以重复。
  /// 一种推送可以有几个人听，全部办完才回。
  void on<T extends ClipPush>(Future<void> Function(T p) fn);

  /// 每次连上、身份确认后按 [order] 从小到大挨个跑：补发数据、对账。抛错只影响自己，下次连上再来。
  /// 约定：10 对时 20 设置 30 名片 40 日程 50 待办 60 推送卡 70 打车和比价 80 记录 90 其余。
  void onReady(int order, Future<void> Function(ClipRevs revs) sync);

  /// ai_begin 之后，按 stream 拿声音。
  Heard hear(int stream);

  /// 让背夹放一段声音，放完返回；被停掉、断线抛 [BrainError]。
  Future<void> play(EPlayKind kind, Stream<Uint8List> packets, {String? text, CancelToken? cancel});

  /// 慢操作：等背夹推 op_done。失败抛 [BrainError]，成功返回它带的一句话。
  Future<String> opDone(int opId, {Duration timeout = const Duration(minutes: 5)});

  /// 从背夹拿一个文件。大的自动走局域网，断了自动续。
  /// [auto]：不是用户点的，是自己在后台同步，排队时让用户点的先来。
  Future<Uint8List> fetch(EXferSrc src, String id, String file, {bool auto = false, void Function(int done, int total)? onProgress, CancelToken? cancel});

  /// 往背夹送一个文件（升级包）。先由调用方发 ota_begin 拿到传输号和起点。
  Future<void> sendFile(int xfer, int off, Uint8List data, {void Function(int done)? onProgress, CancelToken? cancel});

  /// 叫醒、保持：正在办要背夹配合的长活时，别让系统把连接省掉。
  void busy(String who, bool on);
}

/* ================= 埋点（diag 模块） ================= */

/// 步骤名用 pn_protocol 里生成的常量。[layer] 不给就用表里写的那一层。
abstract interface class TracePort {
  void call(String step, {bool ok = true, ELayer? layer, int? a, int? b, int? c, String? s});
}

/* ================= 云端（account 模块） ================= */

abstract interface class CloudPort {
  /// 有云端并且登录了。
  bool get on;

  /// 绑定、解绑、换手机现在找谁签：配了云端就是云端，没配就是这台手机自己（第一次用时才生成私钥）。
  /// 配了云端却没登录，抛 [BrainError] 请用户先登录。
  Future<Issuer> issuer();

  /// 没云端、没登录、没网都抛 [BrainError]。路径见 cloud/ 的接口说明。
  Future<Map<String, dynamic>> get(String path, {Map<String, String> query = const {}});
  Future<Map<String, dynamic>> post(String path, Map<String, dynamic> body);
  Future<Uint8List> download(Uri url, {void Function(int done, int total)? onProgress, CancelToken? cancel});
}

/* ================= 业务模块之间 ================= */

/// 日程（plan 模块）。
abstract interface class AgendaPort {
  Live<List<DayEvent>> get events;
  DayEvent? byId(String id);

  /// [t] 时正在开的，或前后 [slack] 内开始的那一场。
  DayEvent? around(DateTime t, {Duration slack = const Duration(minutes: 10)});

  /// 改日程上那句「助理做到哪了」和能点的动作，会同步到背夹。[text] 为 null = 清掉。
  void hint(String id, String? text, {ClipAction? act});

  /// 在这场会上收过谁的名片。
  void met(String id, String name);

  /// 「助理在跟进」：每个模块整批替换自己的那几条。实现把各家合起来的结果写进 [Kernel.tracks]，「今天」页从那里读。
  void track(String owner, List<TrackItem> items);
  Future<void> refresh({bool force = false});
  Future<void> reply(String id, Reply r);
}

/// 改推送卡的条件后怎么样了。
class CardEdit {
  const CardEdit(this.card, this.text);

  /// 改好的卡；null = 没改成。
  final PushCard? card;

  /// 「改成 3 点出发了」「没听懂要改什么，你可以说『改成专车』」
  final String text;
}

abstract interface class CardOwner {
  /// 用户按了什么：办、不办、先放着、过期。按「办」之后真正去做的事，背夹会另发 act_do 给 [ActPort]，这里只管卡本身。
  Future<void> onKey(PushCard c, PushCardAck a);

  /// 点了小标签（[chip]），或按着 AI 键对着卡说话（[words]）。改好后由调用方重新发卡。
  Future<CardEdit> onEdit(PushCard c, {String? chip, String? words});
}

/// 推送卡（cards 模块）：存着、按序发、补发、过期撤回、每天几张的上限。
abstract interface class CardPort {
  /// 这一类卡归谁管。一类只能有一个主人。
  void own(ECardKind kind, CardOwner o);

  /// 发或更新一张。rev 由这里加；内容没变就不发；没连着先存，连上按顺序补。
  Future<void> put(PushCard c);

  /// 收走一张。事情在手机上办完了的，[why] 写 'done_on_phone'：背夹会把它记进「已处理」，写「在手机上办了」；其余的原因直接收走。
  Future<void> del(String id, {String why = ''});
  PushCard? get(String id);

  /// 按着 AI 键对着卡说话时，voice 模块从这里进。
  Future<CardEdit> edit(String id, String words);
}

/// 「今天」页的卡（cards 模块）。
abstract interface class TodayPort {
  void put(TodayCard c, {Future<void> Function(String key)? onAction});
  void del(String id);
}

/// 一次办事。背夹发来的 act_do 和手机上点的都变成它。
abstract interface class Act {
  PushActDo get req;

  /// 在手机上点的。这时 put 只更新手机界面，连着背夹也会同步过去。
  bool get fromPhone;

  /// 报进度。文字会自动截到协议允许的长度。
  Future<void> put(EActSt st, {String? title, String? text, int? step, List<String>? steps, ClipButton? yes, ClipButton? no, String? err});
}

/// 办事（act 模块）：按 run 分派，同一个 act_id 只办一次，重复来的直接回上次的结果。
abstract interface class ActPort {
  void on(ERun run, Future<void> Function(Act a) fn);

  /// 手机界面或语音里要办一件事，走同一条路。[confirmed] 花钱、对外承诺的必须是用户刚点过确认。
  Future<({EActSt st, String text})> run(ERun run, {String? cardId, String? ref, String? arg, List<String> chips = const [], bool confirmed = false});

  /// 在手机上打开别的 App 或网页。在前台直接开，在后台改成弹一条通知。
  /// 返回 handedOff 或 needPhone，直接写进 act_put。
  Future<EActSt> openOnPhone(Uri uri, {Uri? fallback, required String title, required String text});

  /// 在手机上弹一条通知。同一个 [id] 再弹是更新；内容一模一样的一小时内不再弹，重启后又算出同一条也不会打扰两次。
  /// 锁着屏也看得见：号码只留后 4 位、网址会去掉，这两样自动做；姓名、会议标题、地址由写的人掂量，能不写就不写。
  Future<void> notify(String id, NoteKind kind, String title, String text, {String? route});

  /// 撤掉一条还没点的通知。事情在别处办完了、过期了就撤，免得点进去是过时的。没有这一条也不算错。
  Future<void> unnotify(String id);
}

/// 叫车（trip 模块）。
abstract interface class RidePort {
  /// 当前这一单，没有是 null。
  RideInfo? get current;

  /// 给语音和日程页用：估价并推到背夹。[eventId]、[dest] 至少给一个。返回一句结果。
  Future<String> estimate({String? eventId, String? dest, DateTime? depart, String? product});
}

/// 比价（trip 模块）。
abstract interface class PricePort {
  Future<String> query({String? eventId, String? to, DateTime? day, bool? directOnly});
}

/// 待办（todo 模块）。
abstract interface class TodoPort {
  List<Todo> get all;
  Todo? byId(String id);

  /// [id] 已经有了就不重复加，返回原来那条。编号规则见 docs/07 第 16 节。
  /// [from] 来自哪场会、谁的电话，如「产品评审」；手机列表上显示成来源。不给就只写「会议纪要」「通话」。
  Future<Todo> add(TodoDraft d, {String? id, TodoSrc? src, ClipAction? action, String from = ''});

  /// 整条改成 [d]：标题、时间、重复、重要。和 [TodoApi.edit] 同一个函数；说话改待办、撤销这次改动走这里。
  Future<void> edit(String id, TodoDraft d);
  Future<void> setDone(String id, bool done);
  Future<void> later(String id, DateTime at);
  Future<void> remove(String id);
}

/// 记录（rec 模块）。
abstract interface class RecordPort {
  /// 正在录的那场，没有是 null。
  LiveRec? get live;
  Future<void> start({String? title, String? eventId});
  Future<void> stop();

  /// 给正在录的那场加一条备注。
  Future<void> note(String recId, Duration at, String text);

  /// 存一条不是听记的记录：通话、手机上打字的对话。
  Future<void> save(RecItem r, {String body = '', List<String> facts = const []});

  /// 删一条，手机和背夹上都删。和 [RecordApi.remove] 同一个函数；撤销「记一条闪记」走这里。
  Future<void> remove(String id);
}

/// 对话（voice 模块）。
abstract interface class TalkPort {
  /// 助理在主页的对话里说一句，背夹和手机都留。
  Future<void> say(String text, {String head = '', ClipButton? link});

  /// 让背夹念出来。设置里没开朗读、正在录音或通话、没有语音服务时什么也不做。
  Future<void> speak(String text);
}

/// 电话（call 模块）。
abstract interface class CallPort {
  bool get busy;

  /// 回拨：打开拨号盘。[ref] 是通话记录或待办的编号。
  Future<EActSt> callback(String ref);
}

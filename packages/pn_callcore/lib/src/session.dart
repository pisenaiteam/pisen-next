import 'dart:async';
import 'dart:convert';
import 'dart:ffi';
import 'dart:math';

import 'package:ffi/ffi.dart';

import 'bindings.dart' as c;
import 'book.dart';
import 'native.dart';
import 'out.dart';

/// 本人现在方不方便，决定先响多久、要不要请他接。
enum OwnerState { free, busy, dnd }

/// 开始一通电话时要交代的。
final class CallStart {
  const CallStart({
    required this.callId,
    required this.backend,
    this.number = '',
    this.name = '',
    this.contact = false,
    this.can = 0,
    this.cfg = const {},
    this.systemPhone = true,
    this.answered = false,
    this.drop = false,
    this.remote = false,
    this.brain = true,
    this.demo = false,
    this.owner = OwnerState.free,
    this.ownerNote = '',
    this.freeAt,
    this.busyCall = false,
    this.knowsEnd = true,
    this.mode,
    this.settings = const {},
    this.at,
    this.zone,
    this.seed,
  });

  /// 字母、数字、`-`、`_`，最多 32 个。
  final String callId;

  /// 同协议 `ECallBackend`：ancs phone relay sim。sim 一律按演示处理。
  final String backend;
  final String number;
  final String name;

  /// [name] 是手机电话本给的。对方自报的、运营商标的「快递外卖」不算。
  final bool contact;

  /// 这台手机、这个来源现在做得到什么，位同 docs/02-协议.md 第 10 节。没做到的事这里不会安排。
  final int can;

  /// 协议的 `CallConfig.toJson()`。
  final Map<String, Object?> cfg;

  /// false = 微信这类别的 App 的通话，AI 接不了。
  final bool systemPhone;

  /// AI 已经接起来了，没有响铃这一段（云端那一侧）。
  final bool answered;

  /// AI 接起来后只说一句就挂（本人按的是「拒接并告诉他一声」）。
  final bool drop;

  /// 对话在云端跑，这里只管来电屏。
  final bool remote;

  /// 现在能不能让 AI 接：有网、配了语音和模型。
  final bool brain;
  final bool demo;
  final OwnerState owner;

  /// 跟对方能说的近况：「在开会」。空 = 什么都不说。
  final String ownerNote;

  /// 什么时候方便。
  final DateTime? freeAt;

  /// 手上已经有一通。
  final bool busyCall;

  /// false = 宿主不知道电话什么时候结束（iPhone 只有来电通知）。
  final bool knowsEnd;

  /// 只对这一通：auto typed listen。
  final String? mode;

  /// 只对这一通改的设置，键同存盘的 `settings`。
  final Map<String, Object?> settings;

  /// 现在；不给就取系统时间。
  final DateTime? at;

  /// 本人的时区；不给就用 [at] 的。云端的系统时区多半不是本人的。
  final Duration? zone;

  /// 随机挑说法用的种子，测试才给。
  final int? seed;

  Json toJson() {
    final t = at ?? DateTime.now();
    return {
      'call_id': callId,
      'backend': backend,
      'stage': answered ? 'ai' : 'ring',
      'app': systemPhone ? 'system' : 'other',
      'demo': demo || backend == 'sim',
      'number': number,
      'name': name,
      'contact': contact,
      'can': can,
      'cfg': cfg,
      'brain': brain,
      'remote': remote,
      'drop': drop,
      'owner': owner.name,
      'owner_note': ownerNote,
      'free_at': epochOf(freeAt),
      'busy_call': busyCall,
      'ends': knowsEnd,
      'mode': ?mode,
      'settings': settings,
      'epoch': epochOf(t),
      'tz_min': (zone ?? t.timeZoneOffset).inMinutes,
      'seed': seed ?? Random().nextInt(1 << 30),
    };
  }
}

/// 一通电话。宿主把发生的事喂进来，[out] 给出要做的事和要上屏的东西；计时由它自己管。
///
/// 用完要 [dispose]。之后再喂的一律不理：模型、合成的回音晚到是常事。
final class CallSession implements Finalizable {
  /// 起头的输出在 [out] 里等着，晚一点再听也不丢。[start] 不对抛 [CoreError]。
  ///
  /// [clock] 是单调时钟（毫秒），测试才给。
  CallSession(CallBook book, CallStart start, {int Function()? clock}) : _clock = clock ?? _monotonic() {
    _p = create(toText(start.toJson()), (t, err) => c.callNew(handleOf(book), t, _clock(), err));
    c.callFinalizer.attach(this, _p, detach: this, externalSize: 32 << 10);
    _flush();
  }

  static int Function() _monotonic() {
    final w = Stopwatch()..start();
    return () => w.elapsedMilliseconds;
  }

  final int Function() _clock;
  late Pointer<Void> _p;
  Timer? _timer;
  final _out = StreamController<OutEvent>();

  /// 只能有一个人听，顺序就是要做的顺序。[dispose] 后结束。
  Stream<OutEvent> get out => _out.stream;

  /// 来电信息或本人状态变了。只给变了的；给了 [name] 就要一起说清 [contact]。
  void info({
    String? number,
    String? name,
    bool contact = false,
    int? can,
    OwnerState? owner,
    String? ownerNote,
    DateTime? freeAt,
    bool? busyCall,
    bool? brain,
  }) => _feed({
    'ev': 'info',
    'number': ?number,
    'name': ?name,
    if (name != null) 'contact': contact,
    'can': ?can,
    'owner': ?owner?.name,
    'owner_note': ?ownerNote,
    if (freeAt != null) 'free_at': epochOf(freeAt),
    'busy_call': ?busyCall,
    'brain': ?brain,
  });

  /// 接通了。[by]：owner 本人；ai；guess = 来电通知没了，猜是本人在手机上接的。
  void active(String by) => _feed({'ev': 'active', 'by': by});

  /// 电话结束了，[reason] 同协议 `ECallReason`。
  void ended(String reason) => _feed({'ev': 'ended', 'reason': reason});

  /// 识别出一句。空的也要报：有声音没听清，会请对方再说一遍。[who] 只在旁听时用（peer owner）。
  void hear(String text, {bool partial = false, String who = 'peer'}) =>
      _feed({'ev': 'hear', 'text': text, 'partial': partial, 'who': who});

  /// 识别服务出错了。
  void hearFailed() => _feed({'ev': 'hear', 'fail': true});

  /// 对方开始、停止说话。
  void talking(bool on) => _feed({'ev': 'talking', 'on': on});

  /// [OutAsk] 的回音。
  void modelReply(int id, String text) => _feed({'ev': 'model', 'id': id, 'text': text});
  void modelFailed(int id) => _feed({'ev': 'model_fail', 'id': id});

  /// [OutSay] 念完了，或者没念成。
  void said(int id, {bool ok = true}) => _feed({'ev': 'said', 'id': id, 'ok': ok});

  /// [OutPhone] 的结果。
  void phoneDone(PhoneOp op, {required bool ok, String? err}) =>
      _feed({'ev': 'op', 'op': op.name, 'ok': ok, 'err': ?err});

  /// 背夹或手机上按的，[cmd] 同协议 `ECallCmd`；结果是 [OutCmdDone]。
  ///
  /// [verbatim]：say 用，true 一字不改，false 先顺成口语，null 跟设置走。[cid] 是这条打字消息的编号，重发时用同一个就不会念两遍。
  void command(String cmd, {String? arg, bool drop = false, bool? verbatim, String? cid}) =>
      _feed({'ev': 'cmd', 'cmd': cmd, 'arg': ?arg, 'drop': drop, 'raw': ?verbatim, 'cid': ?cid});

  /// 本人正在打字：先别替他答。
  void typing() => _feed({'ev': 'typing'});

  /// 宿主自己断网了、又通了。
  void link(bool up) => _feed({'ev': 'link', 'up': up});

  /// 挂断后口述的一句，并进纪要；要在 [dispose] 之前。
  void note(String text) => _feed({'ev': 'note', 'text': text});

  void _feed(Json ev) {
    if (_p == nullptr) return;
    final err = using((arena) {
      final p = c.callFeed(_p, toText(ev).toNativeUtf8(allocator: arena), _clock());
      return p == nullptr ? null : peekText(p);
    });
    _flush();
    if (err != null) throw CoreError(err);
  }

  void _flush() {
    while (true) {
      final t = takeText(c.callNext(_p));
      if (t == null) break;
      _out.add(parseOut(jsonDecode(t) as Json));
    }
    _timer?.cancel();
    final at = c.callDeadline(_p);
    _timer = at < 0
        ? null
        : Timer(Duration(milliseconds: max(0, at - _clock())), () => _feed(const {'ev': 'tick'}));
  }

  void dispose() {
    if (_p == nullptr) return;
    _timer?.cancel();
    c.callFinalizer.detach(this);
    c.callFree(_p);
    _p = nullptr;
    unawaited(_out.close());
  }
}

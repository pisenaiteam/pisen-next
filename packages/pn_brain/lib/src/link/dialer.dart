/// 和背夹保持一条连接：连、核对身份、断了再连。各种状态怎么进怎么出，见 words.dart 的表。
///
/// 同一时刻只有一轮在跑。每次重新开始 [_turn] 加一，旧的那一轮醒来发现对不上就自己退出，
/// 它晚到的线路当场关掉。
library;

import 'dart:async';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

import '../host.dart';
import '../ids.dart';
import '../live.dart';
import 'adverts.dart';
import 'binder.dart';
import 'consts.dart';
import 'core.dart';
import 'errors.dart';
import 'line.dart';
import 'saved.dart';
import 'words.dart';

/// 一次连接核对下来的结果。
enum CheckEnd {
  /// 互相认出来了。
  ready,

  /// 连着，但只能升级。
  old,

  /// 这次不行，等一会儿再来。
  retry,

  /// 再试也没用：要用户处理，或者这台背夹已经不归我们了。
  stop,
}

class Dialer {
  Dialer(
    this._core,
    this._adverts, {
    required Future<bool> Function(Line l, ClipPush p) own,
    required void Function() onDown,
  }) : _own = own,
       _onDown = onDown;
  final LinkCore _core;
  final Adverts _adverts;
  final Future<bool> Function(Line l, ClipPush p) _own;
  final void Function() _onDown;
  late final Binder binder;

  Wire wire = Wire.idle;
  Stuck stuck = Stuck.none;

  /// 版本对不上时，旧的是手机这边。
  bool appOld = false;
  RadioState radio = RadioState.unknown;

  /// 背夹刚说要重启，或者刚发过重启、关机命令。
  bool rebooting = false, turnedOff = false;

  final List<({int order, Future<void> Function(ClipRevs revs) run})> _syncs = [];

  int _turn = 0;
  bool _running = false;

  /// 绑定、解绑正在用蓝牙，这边先让开。
  bool _paused = false;

  /// 用户刚点了「连接」：iPhone 上也直接连一次，别只交给系统慢慢等。
  bool _direct = false;

  /// 连着失败几次；连着几次对不上身份。
  int _tries = 0, _strikes = 0;

  /// 扫描认出来的新编号，先连它看看；看过不是我们的记下来，别再连。
  String? _detour;
  final Set<String> _notOurs = {};

  /// 现在这条线路，从连上那一刻起，不等身份确认。
  Line? _line;
  int? _lostMs;
  Completer<void>? _nap, _verdict;
  Timer? _away, _seek, _reboot;
  final List<StreamSubscription<Object?>> _subs = [];

  LinkBook get _book => _core.book;
  HostLinks get _links => _core.k.host.links;

  bool get _wanted =>
      !_paused &&
      radio != RadioState.off &&
      radio != RadioState.unauthorized &&
      stuck == Stuck.none &&
      _book.reset == null &&
      !_book.gone &&
      _book.record != null;

  /// 按先后排好；同一个先后的，先登记的先跑。
  void onReady(int order, Future<void> Function(ClipRevs revs) run) {
    final i = _syncs.indexWhere((s) => s.order > order);
    _syncs.insert(i < 0 ? _syncs.length : i, (order: order, run: run));
  }

  void start() {
    radio = _links.radio;
    _subs
      ..add(_links.radioChanges.listen(_onRadio))
      ..add(_core.k.host.opener.foregroundChanges.listen(_onFront));
    kick();
  }

  void stop() {
    for (final s in _subs) {
      unawaited(s.cancel());
    }
    _subs.clear();
    _reboot?.cancel();
    halt();
  }

  void _onRadio(RadioState s) {
    radio = s;
    if (s == RadioState.off || s == RadioState.unauthorized) {
      halt();
    } else if (s == RadioState.on) {
      // 开关过一次蓝牙，之前说的「配对没了」也重新看一遍
      stuck = Stuck.none;
      _strikes = _tries = 0;
      if (_line == null) restart();
    }
    _core.changed();
  }

  void _onFront(bool on) {
    if (!on) return;
    unawaited(binder.report());
    if (!_running || _line != null) return;
    // 用户正看着，别让他等完一分钟的退避
    _tries = 0;
    _wake();
    _armSeek();
  }

  /* ================= 开始、停下 ================= */

  /// 该连就连起来；已经在跑的不打断。[from]：绑定时用过的线路，接着用。
  void kick({Line? from}) {
    if (!_running && _wanted) {
      _running = true;
      final t = ++_turn;
      unawaited(
        _loop(t, from).whenComplete(() {
          if (t != _turn) return;
          _running = false;
          _calm();
          _core.changed();
        }),
      );
    }
    _core.changed();
  }

  void halt() {
    _turn++;
    _running = false;
    _calm();
    _wake();
    final l = _line;
    _line = null;
    wire = Wire.idle;
    unawaited(l?.close());
  }

  void restart() {
    halt();
    kick();
  }

  /// 把蓝牙让给绑定。
  void pause() {
    _paused = true;
    halt();
    _core.changed();
  }

  /// 把正通着的线路让给解绑，不关。没有就返回 null。
  Line? lend() {
    final l = _core.ready.value ? _core.line : null;
    _paused = true;
    if (l != null) _line = null;
    halt();
    return l;
  }

  void resume() {
    _paused = false;
    _tries = 0;
    kick();
  }

  void _calm() {
    _away?.cancel();
    _seek?.cancel();
  }

  void _wake() {
    if (_nap case final c? when !c.isCompleted) c.complete();
  }

  void _go(Wire w) {
    if (wire == w) return;
    wire = w;
    _core.changed();
  }

  /// 说不定一会儿就连上了，先说「正在连接」，过了 [kAwayAfter] 才说「没连上」。
  void _unlinked({required bool fresh}) {
    if (fresh) {
      _away?.cancel();
      _away = Timer(kAwayAfter, () {
        if (wire == Wire.connecting) _go(Wire.away);
      });
    }
    _go(_away?.isActive ?? false ? Wire.connecting : Wire.away);
  }

  /* ================= 一轮 ================= */

  Future<void> _loop(int turn, Line? line) async {
    if (line == null) {
      _unlinked(fresh: true);
      _armSeek();
    }
    while (turn == _turn && _wanted) {
      if (line == null) {
        line = await _dial(turn);
        if (turn != _turn) return unawaited(line?.close());
        if (line == null) {
          _answer();
          await _rest();
          continue;
        }
        _line = line;
        _go(Wire.checking);
        final end = await _checked(line);
        if (turn != _turn) return unawaited(line.close());
        if (end == CheckEnd.retry || end == CheckEnd.stop) {
          _line = null;
          await line.close();
          line = null;
          if (turn != _turn) return;
          if (end == CheckEnd.stop) _go(Wire.idle);
          _answer();
          if (end == CheckEnd.stop) return;
          _unlinked(fresh: false);
          if (!(_seek?.isActive ?? false)) _armSeek();
          await _rest();
          continue;
        }
        _answer();
      }
      _line = line;
      final why = await line.client.closed;
      line = null;
      if (turn != _turn) return;
      _line = null;
      _lostMs = _core.ms();
      _core.k.trace(TraceName.relinkLost, a: lostCode(why));
      _unlinked(fresh: true);
      _armSeek();
    }
  }

  /// 连一次。连不上返回 null，原因已经记下。
  Future<Line?> _dial(int turn) async {
    final rid = _detour ?? _book.remoteId;
    // 只有设备编号、没有连接编号（重装过 App）：等扫描把它认回来
    if (rid == null) return null;
    _tries++;
    final wait = _core.iphone && !_direct && _detour == null ? kSystemWait : kConnectLimit;
    _direct = false;
    try {
      final link = await _links.connect(rid, timeout: wait);
      if (turn != _turn) {
        unawaited(link.close());
        return null;
      }
      final l = Line(_core, link, rid, own: _own);
      _core.k.trace(TraceName.sessConn, a: _kindNo(link.kind));
      return l;
    } on Object catch (e) {
      if (turn != _turn) return null;
      if (rid == _detour) _detour = null;
      // 背夹不在身边时会一直连不上，只记第一次，别把埋点刷满
      if (_tries == 1) _core.k.trace(TraceName.sessConn, ok: false, a: bleWhy(e));
      final why = e is LinkClosed ? e.reason : null;
      if (why == 'stale_bond') _stuckAt(Stuck.staleBond);
      if (why == 'radio_off' || why == 'unauthorized') {
        // 以系统现在说的为准：也许这会儿又开了
        radio = _links.radio;
        _core.changed();
      }
      return null;
    }
  }

  static int _kindNo(LineKind k) => switch (k) {
    LineKind.ble => 1,
    LineKind.lan => 2,
    LineKind.usb => 3,
    LineKind.tcp => 4,
  };

  /// 等一会儿再来。蓝牙开了、回到前台、扫到它了，都会提前叫醒。
  Future<void> _rest() async {
    var d = _book.remoteId == null && _detour == null
        ? kFindEvery
        : kBackoff[max(0, min(_tries, kBackoff.length) - 1)];
    if (_core.busy.isNotEmpty && d > kBusyBackoff) d = kBusyBackoff;
    final c = _nap = Completer();
    final t = Timer(d, _wake);
    await c.future;
    t.cancel();
  }

  void _stuckAt(Stuck s) {
    stuck = s;
    _core.changed();
  }

  /* ================= 换过地址的认回来 ================= */

  void _armSeek([Duration? after]) {
    _seek?.cancel();
    _seek = Timer(after ?? (_book.remoteId == null ? Duration.zero : kFindAfter), _lookAround);
  }

  Future<void> _lookAround() async {
    final id = _book.deviceId, turn = _turn;
    bool idle() => turn == _turn && _running && _line == null;
    if (id == null || !idle()) return;
    if (_core.k.host.opener.foreground) {
      final a = await _adverts.find(
        (a) => a.tail == tailOf(id) && a.remoteId != _book.remoteId && !_notOurs.contains(a.remoteId),
        kFindFor,
      );
      if (!idle()) return;
      if (a != null) {
        _core.k.trace(TraceName.relinkSeen, a: a.rssi);
        _detour = a.remoteId;
        // 手上那次连接可能还要等很久（iPhone 上是一天），直接换
        return restart();
      }
    }
    _armSeek(kFindEvery);
  }

  /* ================= 核对身份 ================= */

  Future<CheckEnd> _checked(Line l) async {
    try {
      return await _check(l).timeout(kCheckLimit, onTimeout: () => CheckEnd.retry);
    } on LinkClosed catch (e) {
      return _fellOff(e.reason);
    } on ClipError catch (e) {
      return _fellOff(e.detail);
    } on Object {
      // 手机存不下、没登录：都不是背夹的错，过一会儿再来
      return CheckEnd.retry;
    }
  }

  CheckEnd _fellOff(String? why) {
    if (why != 'stale_bond') return CheckEnd.retry;
    _stuckAt(Stuck.staleBond);
    return CheckEnd.stop;
  }

  Future<CheckEnd> _check(Line l) async {
    final DevInfo info;
    try {
      info = await l.client.readDevInfo();
    } on ClipError catch (e) {
      _core.k.trace(TraceName.sessInfo, ok: false, a: bleWhy(e));
      rethrow;
    }
    _core.k.trace(TraceName.sessInfo);
    if (info.deviceId != _book.deviceId) {
      // 尾号一样的另一台，或者这个地址现在归别人用了
      _notOurs.add(l.remoteId);
      if (l.remoteId == _detour) {
        _detour = null;
      } else {
        _book.remoteId = null;
        await _book.saveSoft();
        _armSeek();
      }
      return CheckEnd.retry;
    }
    _detour = null;
    if (l.remoteId != _book.remoteId) {
      _book.remoteId = l.remoteId;
      await _book.saveSoft();
    }
    await binder.noteEnded(info);
    if (_book.unbinding) return binder.deliver(l, info);
    if (_book.next != null) {
      final end = await binder.finishWrite(l, info);
      if (end != null) return end;
    }
    final rec = _book.cur;
    if (rec == null) return CheckEnd.stop;
    switch (info.st) {
      case EBindSt.unbound:
        await binder.clipIsEmpty(info);
        return CheckEnd.stop;
      case EBindSt.unbinding || EBindSt.pending:
        // 它正在清，或者别的手机正绑到一半，过会儿再看是什么结果
        return CheckEnd.retry;
      case EBindSt.bound:
        if (info.bindId != null && !bytesEqual(info.bindId!, rec.bindId)) {
          _stuckAt(Stuck.otherPhone);
          return CheckEnd.stop;
        }
    }
    return greet(l, info);
  }

  /// 加密、互相证明、开张。绑定刚办完的线路也从这里进。
  Future<CheckEnd> greet(Line l, DevInfo info) async {
    final t = _core.k.trace, c = l.client, rec = _book.cur!;
    if (!c.link.state.encrypted && !await c.link.secure()) {
      t(TraceName.sessEnc, ok: false, a: TraceWhy.blePairFail);
      // 系统里还留着配对、这次却没加密成，可能只是信号抖了一下；没留着就是真没了
      if (await _links.isBonded(l.remoteId) ?? false) return _strike();
      _stuckAt(Stuck.bond);
      return CheckEnd.stop;
    }
    t(TraceName.sessEnc, a: c.link.maxFrame);
    _core.lanLeft?.close();
    _core.lanLeft = null;
    final ClipSession s;
    try {
      s = await c.openSession(
        deviceId: rec.deviceId,
        bindId: rec.bindId,
        bindKey: rec.bindKey,
        appVer: _appVer(),
        platform: EPlatform.parse(_core.k.host.platform),
        phoneName: cut(_core.k.host.phoneModel, _kPhoneName),
      );
    } on ClipError catch (e) {
      final hello = e.op == 'hello';
      t(hello ? TraceName.sessHello : TraceName.sessAuth, ok: false, s: e.code);
      if (e.code == ClipErr.denied) return _tooOld(l, info);
      if (e.kind == ClipErrKind.auth || e.code == ClipErr.badSig || e.code == ClipErr.notBound) {
        return _strike();
      }
      rethrow;
    }
    t(TraceName.sessHello);
    t(TraceName.sessAuth);
    if (info.proto < kProtoMin) return _tooOld(l, info);
    await binder.dropPrevious();
    l.caps = _book.caps = s.caps;
    _up(l, s.auth.revs);
    return CheckEnd.ready;
  }

  /// 身份对不上。一两次可能是信号不好串了，连着几次才说配对没了。
  CheckEnd _strike() {
    if (++_strikes < kAuthStrikes) return CheckEnd.retry;
    _stuckAt(Stuck.bond);
    return CheckEnd.stop;
  }

  /// 版本号后面的括号背夹用不着，留着会超过 16 字节。
  String _appVer() {
    final h = _core.k.host;
    return h is HostVersions ? cut((h as HostVersions).appVersion.split(' ').first, _kAppVer) : '0';
  }

  /// 只放行升级和问状态（docs/02 第 12 节）。
  CheckEnd _tooOld(Line l, DevInfo info) {
    appOld = info.proto > kProtoVersion;
    l
      ..old = true
      ..caps = _book.caps;
    _join(l, Wire.old);
    // 问不到就显示上次的
    unawaited(
      l.client.request(const StateGetReq()).then((s) => _own(l, s)).then((_) {}, onError: (Object _) {}),
    );
    return CheckEnd.old;
  }

  void _join(Line l, Wire w) {
    _tries = _strikes = 0;
    _calm();
    rebooting = turnedOff = false;
    _core.line = l;
    unawaited(l.client.closed.then((_) => _down(l)));
    wire = w;
    _core.ready.value = w == Wire.ready;
    l.lane.open();
    _core.changed();
  }

  void _up(Line l, ClipRevs revs) {
    final tries = _tries;
    _join(l, Wire.ready);
    if (_lostMs case final int at) {
      _core.k.trace(TraceName.relinkOk, a: (_core.ms() - at) ~/ 1000, b: tries);
      _lostMs = null;
    }
    l.watch(l.client.bindStates.listen(_bindState));
    // 刚绑好，或者重装过 App：账号名只有背夹知道
    if (_book.acct.isEmpty) unawaited(l.client.readBindState().then(_bindState, onError: (Object _) {}));
    l.synced = _sync(l, revs);
  }

  void _bindState(BindState b) {
    _book.ancs.value = b.ancs;
    if (b.acct.isNotEmpty) _book.acct = cut(b.acct, _kAcct);
    _core.changed();
    unawaited(_book.saveSoft());
  }

  void _down(Line l) {
    if (_core.line != l) return;
    _core.line = null;
    _core.ready.value = false;
    _core.ops.lost();
    _onDown();
    _core.changed();
  }

  /// 挨个补发、对账。一个出错或卡住不耽误后面的，下次连上再来。
  Future<void> _sync(Line l, ClipRevs revs) async {
    l.syncing = true;
    var clean = true;
    for (final s in [..._syncs]) {
      if (!l.client.isUp) return;
      try {
        await s.run(revs).timeout(kSyncLimit);
      } on Object {
        clean = false;
      }
    }
    l.syncing = false;
    if (!l.client.isUp) return;
    _core.k.trace(TraceName.sessSync, ok: clean, a: l.batches, b: l.bytes);
    _core.k.trace(TraceName.sessReady, a: l.age(_core.ms()));
  }

  /* ================= 给外面用的 ================= */

  Line open(ClipLink link, String remoteId) => Line(_core, link, remoteId, own: _own);

  /// 绑定办完了，这条线路接着用。返回 false = 没接上，已经转回平时那样去连。
  Future<bool> adopt(Line l, DevInfo info) async {
    var end = CheckEnd.retry;
    stuck = Stuck.none;
    try {
      end = await greet(l, info).timeout(kCheckLimit, onTimeout: () => CheckEnd.retry);
    } on Object {
      // 断了或存不下，下面一起处理
    }
    _paused = false;
    final ok = end == CheckEnd.ready || end == CheckEnd.old;
    if (!ok) await l.close();
    kick(from: ok ? l : null);
    return ok;
  }

  /// 接下来的断开是我们要的：重启还是关机，提示语不一样。
  void expectGone({required bool reboot}) {
    rebooting = reboot;
    turnedOff = !reboot;
    _reboot?.cancel();
    if (!reboot) return;
    _reboot = Timer(kRebootSpan, () {
      rebooting = false;
      _core.changed();
    });
  }

  void _answer() {
    if (_verdict case final c? when !c.isCompleted) c.complete();
  }

  /// 用户点了「连接」：马上直接连一次，等到有结果。
  Future<void> reconnect() async {
    if (_core.ready.value || wire == Wire.old) return;
    _book.needLoaded();
    if (_paused) throw const BrainError('正在添加或解绑背夹，等它办完。', code: ClipErr.busy);
    if (_book.record == null || _book.reset != null) {
      throw const BrainError('还没有背夹。先添加一台。', code: 'no_device');
    }
    radio = _links.radio;
    needRadio();
    stuck = Stuck.none;
    _strikes = _tries = 0;
    _direct = true;
    final c = _verdict = Completer<void>();
    restart();
    // 也许它换过地址了，边连边看
    _armSeek(kFindSoon);
    await c.future.timeout(kReconnectLimit, onTimeout: () {});
    if (_core.ready.value || wire == Wire.old || _book.record == null || _book.reset != null) return;
    needRadio();
    throw stuck == Stuck.none
        ? BrainError.noClip
        : const BrainError('手机里的配对没了。先重新配对一次。', fix: Fix.connect, code: 'unpaired');
  }

  /// 蓝牙用不了就说清楚去哪打开。
  void needRadio() {
    if (radio == RadioState.off) {
      throw const BrainError('手机蓝牙没开。打开蓝牙，背夹会自己连上。', fix: Fix.open, code: 'bt_off');
    }
    if (radio == RadioState.unauthorized) {
      throw const BrainError(
        'PISEN 还没有蓝牙权限。在手机设置里允许以后再连。',
        fix: Fix.permission,
        arg: 'bluetooth',
        code: 'bt_denied',
      );
    }
  }
}

/// hello 里两项的长度（docs/02a）。
const int _kAppVer = 16;
const int _kPhoneName = 32;

/// 屏上显示的账号，背夹最多存 24 字节（固件 pn_types.h 的 PN_S_SHORT）。
const int _kAcct = 24;

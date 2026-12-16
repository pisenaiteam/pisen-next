/// 办事：背夹按下去的（act_do）和手机上点的都从这里走，按 run 分给登记了的模块。
/// 规则见 docs/08 第 5 节、docs/02 第 6 节；背夹那一侧见 docs/07 第 5 节。
///
/// 三条底线：
/// - 同一个编号只办一次。先存盘再办，App 被杀了重启也认得；再来一遍只把上次的结果重报一次。
/// - 花钱、对外承诺的，没有用户刚按过的确认就不办；办没办成说不准的报「不确定」，绝不替他重来。
/// - 进度先记下再报。断着线就留着，连上后只补最后那一次。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../cards/card_rec.dart' show cardIdOk, kTimeMin;
import '../cards/cards.dart' show kClipBackoff, kClipRefused, kDoneOnPhone;
import '../cards/disk.dart';
import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'act_rec.dart';
import 'phone.dart';

typedef ActFn = Future<void> Function(Act a);

/// 花钱、对外承诺的（docs/08 第 5 节第 2 条）：要刚按过的确认才办；说不准办没办成时，不许叫人「再按一次」。
const Set<ERun> kAskFirst = {ERun.rideOrder, ERun.rideCancel, ERun.dingAccept, ERun.dingDecline};

/// 背夹上按「办」只是打开估价、打开方案，还不算办完，不能把卡收走（docs/07 第 4 节第 5 条）。
const Set<ERun> _kOnlyOpens = {ERun.rideEstimate, ERun.priceQuery};

/// 记最近多少件。背夹没收到回话几秒内就会重发，绰绰有余。
const int kActsKept = 200;

/// 这么久一句进度都没有，就不等了。最慢的一步是估价、查价、下单，按各自 10–20 秒的超时留足余量；
/// 又要赶在背夹自己说「没了下文」之前（90 秒，pn_act.c 的 QUIET_MS）。待样机定。
const Duration kQuietMax = Duration(seconds: 60);

/// 「确认」要刚按过的才算数（docs/07 第 5 节）。背夹 3 秒重发、最多 2 次（docs/02 第 3 节），没人应就写「手机没回应」；
/// 手机睡着、隔了更久才收到的，人可能已经用别的办法办了，要再问一次。两边的钟差几秒不碍事。待样机定。
const Duration kPressFresh = Duration(seconds: 30);

/// 断线时没报出去的结果，隔了这么久就不补了：背夹 15 秒没等到，早写了「去手机上看看」。待样机定。
const Duration kActStale = Duration(hours: 1);

/// 背夹收下结果以后多久一定写进了存储：它攒 800 毫秒才写一次（pn_store.c），写不进去 5 秒后再试。
const Duration _kClipWrites = Duration(seconds: 10);

/// App 刚被背夹叫醒时，别的模块可能还没登记完，最多等这么久再说「不会办」。
const Duration _kModuleWait = Duration(seconds: 5);
const Duration _kModuleLook = Duration(milliseconds: 500);

/// 重启后查上次那件事办成没有：隔多久看一眼、看几眼。别的模块也要先读存盘、查一次单（查询 10 秒超时，调研 02 第 4.9 节）。
const Duration _kLookEvery = Duration(seconds: 2);
const int _kLooks = 10;

const String _kFile = 'acts.json';

/// 打车已经叫上了的几种状态。
const Set<ERideSt> _kRiding = {ERideSt.match, ERideSt.called, ERideSt.arrived, ERideSt.trip, ERideSt.pay};

final class ActModule extends BrainModule implements ActPort {
  ActModule(super.k);

  late final PhoneDesk _phone = PhoneDesk(k, _keep);

  /// 自己会办的。别的模块登记了同一种，就让给它。
  late final Map<ERun, ActFn> _own = {
    ERun.openPhone: _phone.page,
    ERun.nav: _phone.nav,
    ERun.callback: _phone.callback,
  };
  final _fns = <ERun, ActFn>{};

  /// 最近的 [kActsKept] 件，先来的在前。
  final _recs = <String, ActRec>{};

  /// 停掉以后不再发、不再写盘：手里的活可能还没完，重开的那一份已经接着用同一个文件了。
  bool _live = true;

  /// 上次连上时背夹是第几次开机。
  int? _boot;

  bool _pumping = false;
  bool _busy = false;
  int _fails = 0;
  late final _disk = Disk(k.store, _kFile, _load);
  Timer? _retry;
  StreamSubscription<bool>? _link;

  int get _now => toSec(k.now());

  @override
  Future<void> start() async {
    k.clip.on<PushActDo>(_take);
    // 排在推送卡（60）后面：卡上按过的先对完账。排在打车（70）、记录（80）前面：那些可能要几分钟，背夹正等着结果。
    k.clip.onReady(65, (_) async {
      await _disk.loaded;
      _fails = 0;
      // 没办完的把最后一次进度再说一遍：背夹断线后在等这一句；它自己断过电的，只记得有这么一件事（pn_act.c）。
      for (final r in _recs.values) {
        if (!r.over && !r.phone) r.sent = false;
      }
      // 背夹重启过：断电前刚收下的结果可能没写进它的存储，开机后以为还没下文，也再说一遍。
      if (k.clip.state case final s? when s.bootId != _boot) {
        _boot = s.bootId;
        final since = _now - s.upS - _kClipWrites.inSeconds;
        for (final r in _recs.values) {
          if (r.at >= since && !r.phone) r.sent = false;
        }
        await _keep();
      }
      await _pump();
    });
    _link = k.clip.ready.changes.listen((on) {
      if (!on) _calm();
    });
    await _disk.tried;
  }

  @override
  Future<void> stop() async {
    _live = false;
    _disk.stop();
    _calm();
    _phone.stop();
    for (final r in _recs.values) {
      r.quiet?.cancel();
    }
    await _link?.cancel();
  }

  @override
  Future<void> unbound() async {
    await _disk.loaded;
    _forget();
    await _phone.clear(all: false);
    await _keep();
  }

  @override
  Future<void> wipe() async {
    _disk.blank();
    _forget();
    await _phone.clear(all: true);
  }

  /// 和那台背夹之间的账作废。正在办的会接着办完，只是不再记、不再报；在手机上等结果的照样等得到。
  void _forget() {
    _calm();
    _recs.clear();
    _mind();
  }

  void _calm() {
    _retry?.cancel();
    _retry = null;
  }

  /* ================= 存盘 ================= */

  void _load(Map<String, dynamic>? j) {
    if (j == null) return;
    if (j['acts'] case final List<dynamic> l) {
      for (final v in l) {
        final r = ActRec.tryParse(v);
        if (r != null) _recs[r.id] = r;
      }
    }
    if (j['boot'] case final int n) _boot = n;
    _phone.load(j['notes']);
    for (final r in _recs.values) {
      if (!r.over) unawaited(_settle(r));
    }
  }

  Future<void> _save() async {
    if (!_live) throw StateError('已经停了');
    await k.store.putJson(_kFile, {
      'v': 1,
      'acts': [for (final r in _recs.values) r.toJson()],
      'boot': ?_boot,
      'notes': _phone.toJson(),
    });
  }

  /// 事情已经在办了，进度存不下去也不能停在半路；下一次存会把全部重写一遍。
  Future<void> _keep() async {
    try {
      await _save();
    } on Object {
      // 见上。
    }
  }

  /* ================= 别的模块用的 ================= */

  @override
  void on(ERun run, ActFn fn) {
    if (_fns.containsKey(run)) throw StateError('${run.name} 已经有人办了');
    _fns[run] = fn;
  }

  @override
  Future<EActSt> openOnPhone(Uri uri, {Uri? fallback, required String title, required String text}) async {
    await _disk.loaded;
    return _phone.open(uri, fallback: fallback, title: title, text: text);
  }

  @override
  Future<void> notify(String id, NoteKind kind, String title, String text, {String? route}) async {
    await _disk.loaded;
    await _phone.notify(id, kind, title, text, route: route);
  }

  @override
  Future<void> unnotify(String id) async {
    await _disk.loaded;
    await _phone.unnotify(id);
  }

  @override
  Future<({EActSt st, String text})> run(
    ERun run, {
    String? cardId,
    String? ref,
    String? arg,
    List<String> chips = const [],
    bool confirmed = false,
  }) async {
    await _disk.loaded;
    final q = PushActDo(
      actId: newId('ac'),
      run: run,
      cardId: cardId,
      ref: ref,
      arg: arg,
      chips: chips.isEmpty ? null : chips,
      confirmed: confirmed,
      at: _now,
    );
    // 背夹上或另一个页面正办着同一件：一起等它的结果。
    final r = _same(q) ?? await _begin(q, phone: true);
    await r.done.future;
    final p = r.put;
    return (st: p.st, text: p.text ?? p.title ?? _plain(p.st));
  }

  /* ================= 收 ================= */

  Future<void> _take(PushActDo p) async {
    // 编号不像样，回也没法回。当作收到，不然背夹会一直重发。
    if (!cardIdOk(p.actId)) return;
    await _disk.tried;
    // 停了，或者存盘还读不出来：别回「收到」，背夹会再发。也不能等读出来再办，那时他可能早不等了。
    if (!_live || !_disk.done) throw StateError('这会儿办不了');
    if (_recs[p.actId] case final old?) {
      // 背夹没收到回话又问一遍：正在办的接着办，办完的把结果再报一次。
      old
        ..at = _now
        ..sent = false;
      _kick();
      return;
    }
    var q = tidyDo(p);
    // 背夹没对过时的时候 at 是 0，看不出隔了多久，照常办。
    if (q != null && q.at >= kTimeMin && _now - q.at > kPressFresh.inSeconds) {
      q = q.copyWith(confirmed: false);
    }
    await _begin(
      q ?? PushActDo(actId: p.actId, run: p.run, confirmed: false, at: p.at),
      phone: false,
      garbled: q == null,
    );
  }

  /// 正在办的同一件事：连按两下、背夹和手机上各按一下。叫车、取消只看动作，一次只有一辆车。
  ActRec? _same(PushActDo q) {
    String chips(PushActDo x) => (x.chips ?? const <String>[]).join('\n');
    for (final r in _recs.values) {
      final o = r.req;
      if (r.over || r.lead != null || o.run != q.run) continue;
      if (q.run == ERun.rideOrder || q.run == ERun.rideCancel) return r;
      // 同一场日程，从卡上按和从日程里按是一回事。
      final about = o.ref == q.ref && (q.ref != null || o.cardId == q.cardId);
      if (about && o.arg == q.arg && chips(o) == chips(q)) return r;
    }
    return null;
  }

  /// 先记下来再办。存不住就不办：不能办了却没有任何地方记得办过。
  Future<ActRec> _begin(PushActDo q, {required bool phone, bool garbled = false}) async {
    final r = ActRec(q, phone: phone, at: _now)..lead = garbled ? null : _same(q);
    _recs[r.id] = r;
    if (q.run == ERun.dingJoin && !phone) k.trace(TraceName.joinRecv, s: r.id);
    for (final old in [..._recs.values]) {
      if (_recs.length <= kActsKept) break;
      if (old.over) _recs.remove(old.id);
    }
    try {
      await _save();
    } on Object {
      // 照样回「收到」：背夹再发几遍也一样存不住，不如告诉他为什么。
      await _set(r, _failed(r, const BrainError('手机存不下东西了，这件事没有办。清出一点空间再试。', code: 'store')));
      return r;
    }
    if (garbled) {
      await _set(r, _cannot(r));
    } else if (r.lead case final lead?) {
      if (!r.over) await _set(r, _mirror(r, lead.put));
    } else if (kAskFirst.contains(q.run) && !q.confirmed) {
      await _set(r, _ask(r));
    } else {
      _mind();
      _watch(r);
      // 先让背夹知道收到了，再去办（docs/08 第 3 节：先回背夹要等的，再做慢的）。
      _kick();
      unawaited(_work(r));
    }
    return r;
  }

  /* ================= 办 ================= */

  Future<void> _work(ActRec r) async {
    final a = _Job(this, r);
    try {
      final fn = await _find(r.req.run);
      if (fn == null) return await _set(r, _cannot(r));
      await fn(a);
      // 一句都没报就办完了，算办好。报过「正在办」就走的，后面还会报；一直没有，由 [_watch] 收尾。
      if (!a.spoke) await _set(r, r.say(EActSt.success));
    } on BrainError catch (e) {
      // 结果已经报过，后面的收尾出错不改结果。
      if (!r.over) await _set(r, e.maybeDone ? _unsure(r, e.code) : _failed(r, e));
    } on Object {
      if (!r.over) {
        await _set(
          r,
          kAskFirst.contains(r.req.run)
              ? _unsure(r, 'app')
              : _failed(r, const BrainError('手机上出了点问题。再按一次；还不行，把 App 关掉重开。', code: 'app')),
        );
      }
    }
  }

  FutureOr<ActFn?> _find(ERun run) {
    // 背夹比 App 新，有了这里不认识的动作。
    if (run == ERun.none) return null;
    return _fns[run] ?? _own[run] ?? _wait(run);
  }

  Future<ActFn?> _wait(ERun run) async {
    for (var t = Duration.zero; t < _kModuleWait; t += _kModuleLook) {
      await Future<void>.delayed(_kModuleLook);
      if (_fns[run] case final fn?) return fn;
    }
    return null;
  }

  /// 记下最新进度：先存盘，再报给背夹，再叫醒等着的人。
  Future<void> _set(ActRec r, ActPutReq put) async {
    final was = r.put.st;
    // 说过结果就不退回「正在办」：背夹那边已经收场了。结果可以改，比如「不确定」后来查清了。
    if (actOver(was) && !actOver(put.st)) return;
    final p = tidyPut(put);
    r
      ..put = p
      ..sent = false;
    r.over ? _finished(r, was) : _watch(r);

    final tail = [
      for (final f in _recs.values)
        if (identical(f.lead, r)) _set(f, _mirror(f, p)),
    ];
    // 清空、解绑过的不记也不报，只把等着的人叫醒。
    if (identical(_recs[r.id], r)) {
      _mind();
      await _keep();
      _calm();
      _kick();
    }
    await Future.wait(tail);
    if (r.over && !r.done.isCompleted) r.done.complete();
  }

  static ActPutReq _mirror(ActRec r, ActPutReq p) => r.say(
    p.st,
    title: p.title,
    text: p.text,
    yes: p.yes,
    no: p.no,
    err: p.err,
    step: p.step,
    steps: p.steps,
  );

  /// 有结果了。[was] 是报这一次之前的状态。
  void _finished(ActRec r, EActSt was) {
    r.quiet?.cancel();
    final id = r.req.cardId, st = r.put.st;
    if (id == null || st == was || actDone(was)) return;
    if (!actDone(st)) {
      if (st == EActSt.failed || st == EActSt.unknown) {
        k.trace(TraceName.cardDone, ok: false, s: r.put.err ?? ServiceErr.unknown.name);
      }
      return;
    }
    k.trace(TraceName.cardDone, s: id);
    // 在手机上办完了，背夹上那张就不用再问了。背夹自己按的，它自己会收。
    final c = r.phone && !_kOnlyOpens.contains(r.req.run) ? k.cards.get(id) : null;
    if (c != null && (r.req.run == c.yesRun || r.req.run == c.noRun)) {
      unawaited(k.cards.del(id, why: kDoneOnPhone));
    }
  }

  /// 太久没动静就收场，不让背夹和页面一直转圈。真办完了再报，照样算数。
  void _watch(ActRec r) {
    r.quiet?.cancel();
    if (r.lead != null || !_live) return;
    r.quiet = Timer(kQuietMax, () {
      unawaited(
        _set(
          r,
          kAskFirst.contains(r.req.run)
              ? _unsure(r, ServiceErr.timeout.name)
              : _failed(r, BrainError('等了一分钟还没有结果。看看手机有没有网，再按一次。', code: ServiceErr.timeout.name)),
        ),
      );
    });
  }

  /// 背夹在等结果时，别让系统把连接省掉。
  void _mind() {
    final on = _recs.values.any((r) => !r.over && !r.phone);
    if (on != _busy) k.clip.busy('act', _busy = on);
  }

  /* ================= 上次没办完的 ================= */

  /// 办到一半 App 没了。只查，不重办：查得到按查到的报，查不到就说不确定。
  Future<void> _settle(ActRec r) async {
    // 还没来得及问那句「要叫这辆车吗」就没了：什么都没办，接着问。
    if (kAskFirst.contains(r.req.run) && !r.req.confirmed) return _set(r, _ask(r));
    if (!kAskFirst.contains(r.req.run)) {
      return _set(r, _failed(r, const BrainError('刚才 App 被系统关掉了。再按一次就行。', code: 'killed')));
    }
    for (var i = 0; i < _kLooks; i++) {
      await Future<void>.delayed(_kLookEvery);
      if (!_live || !identical(_recs[r.id], r)) return;
      final p = await _found(r, first: i == 0);
      if (p != null) return _set(r, p);
    }
    await _set(r, _unsure(r, 'killed'));
  }

  /// 查到办成了才有；看不出来是 null。只看「有」，不看「没有」：当前没有单，也可能是那边还没查完。
  Future<ActPutReq?> _found(ActRec r, {required bool first}) async {
    switch (r.req.run) {
      case ERun.rideOrder:
        if (!_kRiding.contains(k.ride.current?.st)) return null;
        return r.say(EActSt.submitted, title: '已经叫车了', text: '车到哪了，看手机上的「今天」。');
      case ERun.rideCancel:
        if (k.ride.current?.st != ERideSt.cancelled) return null;
        return r.say(EActSt.success, title: '这辆车取消了');
      case final run:
        final id = r.req.ref ?? r.req.arg ?? '';
        if (first) {
          try {
            await k.agenda.refresh(force: true).timeout(_kLookEvery * _kLooks);
          } on Object {
            // 拉不到就看手上这份。
          }
        }
        final want = run == ERun.dingAccept ? Reply.accepted : Reply.declined;
        if (k.agenda.byId(id)?.raw.myReply != want) return null;
        return r.say(EActSt.success, title: run == ERun.dingAccept ? '已回复「参加」' : '已回复「不参加」');
    }
  }

  /* ================= 报给背夹 ================= */

  /// 下一件要报的，新的先报：背夹多半正等着它。
  ActRec? _next() {
    if (!_live || !k.clip.ready.value || _retry != null) return null;
    for (final r in _recs.values.toList().reversed) {
      if (r.sent) continue;
      // 手机上点的要再确认，是页面自己问，背夹上别跳出来；太旧的不补。
      final skip = r.phone && r.put.st == EActSt.needConfirm;
      if (skip || _now - r.at > kActStale.inSeconds) {
        r.sent = true;
        continue;
      }
      return r;
    }
    return null;
  }

  void _kick() => unawaited(_pump());

  Future<void> _pump() async {
    if (_pumping) return;
    _pumping = true;
    var unsaved = false;
    try {
      while (true) {
        if (_next() case final r?) {
          await _send(r);
          unsaved = true;
        } else if (unsaved) {
          unsaved = false;
          await _keep();
        } else {
          return;
        }
      }
    } finally {
      // 看完「没有要报的了」到这里不能有 await，不然夹在中间来的那条没人报。
      _pumping = false;
    }
  }

  Future<void> _send(ActRec r) async {
    final p = r.put;
    String? why;
    try {
      await k.clip.call(p);
    } on BrainError catch (e) {
      why = e.code ?? ClipErr.internal;
    }
    if (why == null) _fails = 0;
    // 再发多少次也一样的错、背夹已经不记得这件事了：不再发。发的路上又有新进度的，接着报新的。
    final enough = why == null || kClipRefused.contains(why) || why == ClipErr.notFound;
    if (enough) {
      if (identical(r.put, p)) r.sent = true;
    } else if (_live && k.clip.ready.value && _retry == null) {
      _retry = Timer(kClipBackoff[_fails.clamp(0, kClipBackoff.length - 1)], () {
        _retry = null;
        _kick();
      });
      _fails++;
    }
    if (r.req.run == ERun.dingJoin && actOver(p.st) && why != BrainError.noClip.code) {
      k.trace(TraceName.joinPut, ok: why == null, s: why ?? r.id);
    }
  }

  /* ================= 写给人看的 ================= */

  /// 办的人没写话时，手机页面上说什么。背夹自己有一份一样的（pn_act.c 的 plain）。
  static String _plain(EActSt st) => switch (st) {
    EActSt.handedOff => '已在手机上打开',
    EActSt.submitted => '已经提交，等结果',
    EActSt.success => '办好了',
    EActSt.needPhone => '去手机上点一下',
    EActSt.needConfirm => '要你再确认一次',
    EActSt.failed => '没办成，再按一次试试',
    EActSt.unknown || EActSt.accepted || EActSt.running => '还不知道办成没有，去手机上看看',
  };

  static ActPutReq _ask(ActRec r) {
    final (title, text, yes, no) = switch (r.req.run) {
      ERun.rideOrder => ('要叫这辆车吗', '按了「确认叫车」才下单，车费以滴滴为准。', '确认叫车', '先不叫'),
      ERun.rideCancel => ('要取消这辆车吗', '司机已经接单的，滴滴可能会收取消费。', '确认取消', '先不取消'),
      ERun.dingAccept => ('要回复「参加」吗', '回复以后，会议发起人看得到。', '回复参加', '先不回'),
      _ => ('要回复「不参加」吗', '回复以后，会议发起人看得到。', '回复不参加', '先不回'),
    };
    return r.say(
      EActSt.needConfirm,
      title: title,
      text: text,
      // 按钮上只能带一个 arg，背夹再发来时 ref 和 arg 都填它（pn_act.c 的 tap），所以放编号。
      yes: ClipButton(label: yes, run: r.req.run, arg: r.req.ref ?? r.req.arg),
      no: ClipButton(label: no),
    );
  }

  static ActPutReq _failed(ActRec r, BrainError e) => r.say(
    EActSt.failed,
    title: '没办成',
    text: e.text,
    // 没填账号、授权过期的，直接带他去填。
    yes: e.fix == Fix.configure
        ? ClipButton(label: '去手机上填', run: ERun.openPhone, arg: 'setup:${e.arg ?? ''}')
        : null,
    err: e.code,
  );

  static ActPutReq _cannot(ActRec r) =>
      _failed(r, BrainError('这件事现在办不了。把 App 和背夹都更新到最新再试。', code: ServiceErr.unsupported.name));

  static ActPutReq _unsure(ActRec r, String? code) {
    final (title, text) = switch (r.req.run) {
      ERun.rideOrder => ('不确定叫到车没有', '去手机滴滴里看看有没有这一单，别急着再叫。'),
      ERun.rideCancel => ('不确定取消了没有', '去手机滴滴里看看这一单还在不在。'),
      ERun.dingAccept || ERun.dingDecline => ('不确定回复了没有', '去手机钉钉的日历里看一眼，再决定要不要重来。'),
      _ => ('不确定办成没有', '先在手机上看一眼，别急着再按。'),
    };
    return r.say(
      EActSt.unknown,
      title: title,
      text: text,
      yes: r.req.run == ERun.rideOrder || r.req.run == ERun.rideCancel
          ? const ClipButton(label: '打开滴滴', run: ERun.rideOpen)
          : null,
      err: code,
    );
  }
}

/// 交给办事模块的那一件。
final class _Job implements Act {
  _Job(this._m, this._r);
  final ActModule _m;
  final ActRec _r;

  /// 报过进度没有。
  bool spoke = false;

  @override
  PushActDo get req => _r.req;

  @override
  bool get fromPhone => _r.phone;

  @override
  Future<void> put(
    EActSt st, {
    String? title,
    String? text,
    int? step,
    List<String>? steps,
    ClipButton? yes,
    ClipButton? no,
    String? err,
  }) {
    spoke = true;
    _r.at = _m._now;
    // 只说走到第几步时，上一句话留着。有结果了就不留：「正在下单」挂在结果上会看错。
    final same = title == null && text == null && !actOver(st);
    return _m._set(
      _r,
      _r.say(
        st,
        title: same ? _r.put.title : title,
        text: same ? _r.put.text : text,
        step: step,
        steps: steps,
        yes: yes,
        no: no,
        err: err,
      ),
    );
  }
}

/// 自检、埋点、断在哪一步、诊断报告。
///
/// 对别的模块是 [TracePort]；对界面是 [DiagApi]，从 [DiagModule.api] 拿。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'chains.dart';
import 'report.dart';
import 'run.dart';
import 'selftest.dart';
import 'trace_log.dart';
import 'watched.dart';

/// 多久看一眼要不要落盘、有没有被冻住。
const Duration kDiagTick = Duration(minutes: 1);

/// 攒够这么多条就落盘，不等下一次。和背夹一批的条数一样。
const int kFlushEvery = 30;

/// 出了失败的，等这么久（把同一阵子的一起写）就落盘：App 随时可能被杀，失败的最不该丢。
const Duration kFlushSoon = Duration(seconds: 2);

/// 诊断页开着时，多久去背夹取一次记录。
const Duration kWatchEvery = Duration(seconds: 5);

/// 一次拿几条、连着最多拿几页。背夹一条约 80 字节，一页约 2.5 KB。
const int kPullLimit = 30;
const int kPullPages = 80;

/// 超过这么久没走一格，才算被系统冻住过。背夹至少 10 分钟来一批记录，正常不会睡这么久。待样机定。
const Duration kFrozenAfter = Duration(minutes: 10);

/// 用户同意后，埋点一天发一次；没发成隔一小时再试。
const Duration kAutoSendEvery = Duration(hours: 24);
const Duration kAutoSendRetry = Duration(hours: 1);

/// 诊断报告发到云端的哪里；云端替这个账号打的点从哪拿（cloud/docs/接口.md 第 6 节）。
const String kDiagUploadPath = '/v1/diag';
const String kCloudTracePath = '/v1/trace';

/// 云端的点最多多久拿一次。它只管签发、代查、名片网页这几步，不用像背夹那样盯着。
const Duration kCloudTraceEvery = Duration(minutes: 1);

/// 云端留 7 天；时间比这还早、或者在明天以后的，不可信。
const Duration _cloudKeep = Duration(days: 8);

/// 协议规定一次最多点名 24 项。
const int kIdsPerRun = 24;

/// 一项等多久没结果就去问：平时用时的三倍，再加蓝牙重发的时间。
const int _dogTimes = 3;
const int _dogSlackMs = 20000;

/// 等不到下文时先这么说。后来又有了、收齐了，这句就收回。
const String _late = '背夹没把结果说完，下面是已经测到的。';

const String _file = 'diag.json';

class DiagModule extends BrainModule implements TracePort {
  DiagModule(super.k);

  /// 给界面的那一面。单独拿出来，是因为 [DiagApi] 的 start、stop 是「开始自检、停下自检」，
  /// 和模块自己的启动、停止重名，意思却不一样。
  late final DiagApi api = _Api(this);

  late final TraceLog _log = TraceLog(k.store, k.now);
  late final WatchedLive<List<ChainView>> _chains = WatchedLive(_buildChains, onWatch: _watch, now: k.now);
  final Cell<DiagView> _view = Cell(const DiagView());

  SelfTestRun? _run;
  CrashGetRsp? _crash;
  DateTime? _sentAt;
  DateTime? _sendTried;
  DateTime? _cloudTried;

  /// 上次发给客服的编号。
  String _ticket = '';

  /// 正在等 diag_start 的应答。这时先到的结果攒着，等知道编号再收。
  bool _starting = false;
  final List<ClipPush> _early = [];

  /// 背夹这次开机的时刻，给没对过时的记录换算用。
  int? _bootMs;

  DateTime? _lastTick;
  Future<void>? _pulling;
  Timer? _tick, _soon, _dog, _poll, _saveLater;
  final List<StreamSubscription<Object?>> _subs = [];

  @override
  Future<void> start() async {
    k.clip
      ..on<PushEvtBatch>(_onBatch)
      ..on<PushDiagItem>(_onItem)
      ..on<PushDiagDone>(_onDone)
      ..on<PushState>((p) async => _seeState(p))
      ..onReady(90, (_) => _onConnected());
    await _log.load();
    final j = await k.store.json(_file) ?? const <String, dynamic>{};
    _run ??= SelfTestRun.fromJson(j['run']);
    final crash = j['crash'], sent = j['sent'];
    if (crash is Map<String, dynamic>) _crash ??= CrashGetRsp.fromJson(crash);
    if (sent is num) _sentAt = DateTime.fromMillisecondsSinceEpoch(sent.toInt());
    if (j['ticket'] case final String v) _ticket = v;

    if (_log.front) {
      // 上次写盘时还在前台，却没有正常退出的记号：是崩了或被强行结束。
      call(TraceName.appCrash, a: (k.now().millisecondsSinceEpoch - _log.savedAt) ~/ 1000);
    }
    _log.front = k.host.opener.foreground;
    _lastTick = k.now();
    _subs
      ..add(k.host.opener.foregroundChanges.listen(_onFront))
      ..add(k.clip.ready.changes.listen((_) => _onLink()));
    _tick = Timer.periodic(kDiagTick, (_) => _onTick());
    await _log.flush(); // 「在前台」要落了盘，下次才认得出是崩了
    _show();
  }

  @override
  Future<void> stop() async {
    for (final t in [_tick, _soon, _dog, _poll, _saveLater]) {
      t?.cancel();
    }
    for (final s in _subs) {
      await s.cancel();
    }
    _subs.clear();
    _chains.dispose();
    _log.front = false;
    await _log.flush();
    await _save();
  }

  @override
  Future<void> unbound() async {
    _dog?.cancel();
    _run = null;
    _crash = null;
    _bootMs = null;
    await _log.dropClip();
    await _save();
    _show();
    _chains.touch();
  }

  @override
  Future<void> wipe() async {
    for (final t in [_soon, _dog, _saveLater]) {
      t?.cancel();
    }
    _soon = _dog = _saveLater = null;
    _run = null;
    _crash = null;
    _sentAt = _cloudTried = null;
    _ticket = '';
    _log.clear();
    _show();
    _chains.touch();
  }

  /* ================= 埋点 ================= */

  /// 编号长这样才收：一到三个小写字母打头、带一个减号（docs/07 第 16 节）。标题、人名、号码都不会是这个样子。
  static final RegExp _ref = RegExp(r'^[a-z]{1,3}[0-9]{0,6}-[0-9a-z-]{1,40}$');

  /// 失败原因的名字：BrainError.code 的写法。
  static final RegExp _why = RegExp(r'^[a-z][A-Za-z_]{1,31}$');
  static final RegExp _stepName = RegExp(r'^[a-z][a-z0-9_.]{0,31}$');

  @override
  void call(String step, {bool ok = true, ELayer? layer, int? a, int? b, int? c, String? s}) {
    if (!_stepName.hasMatch(step)) return;
    final keep = s != null && (_ref.hasMatch(s) || (!ok && _why.hasMatch(s)));
    _log.add(
      TraceEvt(
        t: k.now().millisecondsSinceEpoch,
        up: 0,
        n: step,
        layer: layer ?? (ok ? null : traceStep(step)?.layer),
        ok: ok,
        a: a,
        b: b,
        c: c,
        s: keep ? s : null,
      ),
    );
    if (!ok) {
      _soon ??= Timer(kFlushSoon, () {
        _soon = null;
        unawaited(_log.flush());
      });
    } else if (_log.unsaved >= kFlushEvery) {
      unawaited(_log.flush());
    }
    _chains.touch();
  }

  Future<void> _onBatch(PushEvtBatch p) async {
    if (p.from > _log.cursor) {
      // 中间漏了一截。这一批先不收，从断的地方按顺序重新拿，先后才不会乱；背夹那边都还留着。
      unawaited(_pull());
      return;
    }
    _log.addClip(p.from, p.items);
    _seen();
    await _log.flush();
    _chains.touch();
  }

  /// 背夹到现在为止的记录都拿到了。
  void _seen() {
    final now = k.now().millisecondsSinceEpoch, boot = _bootMs;
    _log.fwSeen = now;
    if (boot != null) _log.anchor(boot, now - boot);
  }

  /// 从上次拿到的地方接着拿，拿完为止。没连着、断了都不要紧，下次接着。正在拿就等那一次。
  Future<void> _pull() => _pulling ??= _doPull().whenComplete(() {
    _pulling = null;
    _chains.touch();
  });

  Future<void> _doPull() async {
    if (!k.clip.ready.value) return;
    try {
      for (var i = 0; i < kPullPages; i++) {
        final since = _log.cursor;
        final r = await k.clip.call(EvtPullReq(since: since, limit: kPullLimit));
        if (r.next < since) {
          // 背夹的记录从头来过：恢复过出厂，或者换了主板。
          _log.cursor = 0;
          continue;
        }
        _log
          ..lost += r.lost
          ..addClip(r.next - r.items.length, r.items);
        if (r.items.length < kPullLimit) {
          _seen();
          break;
        }
      }
    } on BrainError {
      // 拿到哪算哪，已经收下的不会重拿。
    }
    if (_log.unsaved > 0) await _log.flush();
  }

  /// 云端替这个账号打的点也放到同一条时间线上。没云端、没拿到都不要紧：那几步本来就是可有可无的。
  Future<void> _pullCloud() async {
    final now = k.now(), last = _cloudTried, gen = _log.gen;
    if (!k.cloud.on || (last != null && now.difference(last).abs() < kCloudTraceEvery)) return;
    _cloudTried = now;
    final Object? items;
    try {
      items = (await k.cloud.get(kCloudTracePath, query: {'since': '${_log.cloudSeen}'}))['trace'];
    } on BrainError {
      return;
    }
    if (items is! List || gen != _log.gen) return;
    final from = now.subtract(_cloudKeep).millisecondsSinceEpoch;
    final to = now.add(const Duration(days: 1)).millisecondsSinceEpoch;
    var seen = _log.cloudSeen;
    for (final i in items) {
      if (i is! Map<String, dynamic>) continue;
      final e = TraceEvt.fromJson(i), bad = e.ok == false;
      if (traceStep(e.n)?.who != TraceWho.cloud || e.t < from || e.t > to || e.t <= _log.cloudSeen) continue;
      final s = e.s, keep = s != null && (_ref.hasMatch(s) || (bad && _why.hasMatch(s)));
      _log.add(
        TraceEvt(t: e.t, up: 0, n: e.n, layer: e.layer, ok: !bad, a: e.a, b: e.b, c: e.c, s: keep ? s : null),
      );
      seen = max(seen, e.t);
    }
    if (seen == _log.cloudSeen) return;
    _log.cloudSeen = seen;
    await _log.flush();
    _chains.touch();
  }

  void _seeState(PushState? s) {
    if (s == null) return;
    _bootMs = k.now().millisecondsSinceEpoch - s.upS * 1000;
    final r = _run;
    if (r != null && r.running && r.boot != 0 && r.boot != s.bootId) _onRestart(r);
  }

  void _onFront(bool front) {
    _checkFrozen();
    _log.front = front;
    unawaited(_log.flush());
  }

  void _onTick() {
    _checkFrozen();
    if (_log.unsaved > 0) unawaited(_log.flush());
    unawaited(_autoSend());
  }

  /// 钟跳了一大截 = 这段时间 App 没在跑。iPhone 上后台本来就会停，不算异常。
  void _checkFrozen() {
    final now = k.now(), gap = now.difference(_lastTick ?? now);
    _lastTick = now;
    if (gap > kFrozenAfter && k.host.platform != 'ios') call(TraceName.appFrozen, a: gap.inSeconds);
  }

  List<ChainView> _buildChains() {
    final now = k.now(), evts = _log.timeline();
    final all = [
      oddView(evts, now: now),
      for (final c in kTraceChains)
        chainView(
          diagnoseChain(c.id, evts, now: now.millisecondsSinceEpoch, fwUpTo: _log.fwSeen),
          now: now,
          pulled: _log.fwSeen > 0,
        ),
    ];
    // 有事的排前面，一眼看到。
    const order = [Level.bad, Level.warn, Level.busy, Level.ok, Level.plain];
    return [for (final l in order) ...all.where((c) => c.level == l)];
  }

  void _watch(bool on) {
    _poll?.cancel();
    _poll = null;
    if (!on) return;
    unawaited(_pull());
    unawaited(_pullCloud());
    _poll = Timer.periodic(kWatchEvery, (_) {
      unawaited(_pullCloud());
      // 没连着也要重算：等太久没下文的，这时候要变成「断了」。
      k.clip.ready.value ? unawaited(_pull()) : _chains.touch();
    });
  }

  Future<List<TraceEvt>> _events(int limit) async {
    await Future.wait([_pull(), _pullCloud()]);
    return _log.recent(limit);
  }

  /* ================= 自检 ================= */

  Future<void> _begin(EDiagSuite? suite, List<String> ids) async {
    if (_starting || (_run?.running ?? false)) throw const BrainError('正在自检。等它跑完，或者先点「停」。', code: 'busy');
    final want = {
      for (final i in ids)
        if (diagDef(i) != null) i,
    }.toList()..sort((a, b) => diagOrder(a) - diagOrder(b));
    if (suite == null && want.isEmpty) throw const BrainError('没有选要测的项。', code: 'bad_field');
    final now = want.take(kIdsPerRun).toList();
    _starting = true;
    _early.clear();
    try {
      final r = await k.clip.call(suite != null ? DiagStartReq(suite: suite) : DiagStartReq(ids: now));
      _run = SelfTestRun(
        id: r.run,
        suite: suite,
        ids: now,
        rest: want.skip(kIdsPerRun).toList(),
        n: r.n,
        boot: k.clip.state?.bootId ?? 0,
        at: k.now(),
      );
    } finally {
      _starting = false;
    }
    await _save();
    _arm();
    _show();
    for (final p in _early.toList()) {
      p is PushDiagItem ? await _onItem(p) : await _onDone(p as PushDiagDone);
    }
    _early.clear();
  }

  Future<void> _onItem(PushDiagItem p) async {
    if (_starting) return _early.add(p);
    var r = _run;
    if (r == null || r.id != p.run) {
      // 在背夹屏上或用 USB 开始的，也跟着显示。
      r = _run = SelfTestRun(id: p.run, n: p.n, boot: k.clip.state?.bootId ?? 0, at: k.now());
    } else if (r.note == _late) {
      // 说早了，只是那一项特别慢：接着收。
      r
        ..running = true
        ..gap = false
        ..note = '';
    }
    r.put(p.item);
    if (p.n > r.n) r.n = p.n;
    _saveLater ??= Timer(kFlushSoon, () {
      _saveLater = null;
      unawaited(_save());
    });
    _arm();
    _show();
  }

  Future<void> _onDone(PushDiagDone p) async {
    if (_starting) return _early.add(p);
    var r = _run;
    if (r == null || r.id != p.run) {
      r = _run = SelfTestRun(id: p.run, n: 0, boot: k.clip.state?.bootId ?? 0, at: k.now());
    }
    final n = p.pass + p.fail + p.absent + p.skip + p.human;
    if (n > r.n) r.n = n;
    // 结果是一项一项推的，没有确认，可能漏了几项。
    if (r.items.length < n) r.gap = true;
    final rest = r.rest;
    await _finish(r);
    if (rest.isNotEmpty) unawaited(_beginRest(r, rest));
  }

  /// 点名的超过 24 项：接着跑剩下的，前面的结果留着。
  Future<void> _beginRest(SelfTestRun before, List<String> rest) async {
    try {
      await _begin(null, rest);
      before.items.forEach((id, i) => _run!.items.putIfAbsent(id, () => i));
      _run!.n += before.items.length;
      _show();
    } on BrainError catch (e) {
      before.note = '还有 ${rest.length} 项没测成：${e.text}';
      _show();
    }
  }

  Future<void> _finish(SelfTestRun r, {String note = ''}) async {
    _dog?.cancel();
    r
      ..running = false
      ..rest = const []
      ..cur = null;
    if (note.isNotEmpty) r.note = note;
    _whole(r);
    await _save();
    _show();
    if (r.gap) unawaited(_fill(r));
  }

  /// 从背夹存着的结果里把漏掉的补齐。不是这一次的不要。
  Future<void> _fill(SelfTestRun r) async {
    try {
      final (at, items) = await _readLast();
      if (_run != r || (at > 0 && at < toSec(r.at) - 60)) return;
      for (final i in items) {
        // 用户在手机上答过的，以手机为准。
        if (i.st != EDiagSt.human || !r.items.containsKey(i.id)) r.put(i);
      }
      r
        ..gap = false
        ..cur = null;
      _whole(r);
      await _save();
      _show();
    } on BrainError {
      // 没补成：gap 还在，下次连上再补。
    }
  }

  static void _whole(SelfTestRun r) {
    if (r.note == _late && r.items.length >= r.n) r.note = '';
  }

  Future<(int, List<DiagItem>)> _readLast() async {
    final out = <DiagItem>[];
    var at = 0;
    for (var more = true; more && out.length <= kDiagItems.length;) {
      final r = await k.clip.call(DiagLastReq(from: out.length));
      at = r.at;
      out.addAll(r.items);
      more = r.more && r.items.isNotEmpty;
    }
    return (at, out);
  }

  void _arm() {
    _dog?.cancel();
    final r = _run;
    // 等人回答的时候不催。
    if (r == null || !r.running || r.items.values.any((i) => i.st == EDiagSt.human)) return;
    _dog = Timer(Duration(milliseconds: (r.current?.ms ?? 0) * _dogTimes + _dogSlackMs), () {
      // 断着的不算没下文，连回来会重新数。
      if (_run != r || !r.running || !k.clip.ready.value) return;
      r.gap = true;
      unawaited(_finish(r, note: _late));
    });
  }

  void _onRestart(SelfTestRun r) {
    final cur = r.current;
    if (cur != null && kDiagReboots.contains(cur.id)) return _arm();
    r.gap = true;
    unawaited(_finish(r, note: cur == null ? '测到一半背夹重启了。' : '测到「${cur.name}」时背夹自己重启了，多半就是这一项引起的。'));
  }

  Future<void> _onConnected() async {
    _seeState(k.clip.state);
    await _pull();
    final r = _run;
    if (r == null) return;
    if (r.running) _arm();
    if (r.gap && !r.running) await _fill(r);
  }

  void _onLink() {
    _show();
    _chains.touch();
  }

  Future<void> _halt() async {
    final r = _run;
    if (r == null || !r.running) return;
    try {
      await k.clip.call(const DiagStopReq());
    } on BrainError {
      // 没连着也要让用户停得下来；背夹那边跑完就自己停。
    }
    if (_run == r && r.running) await _finish(r, note: '没测完就停了。');
  }

  Future<void> _answer(String id, bool ok) async {
    final r = _run, i = r?.items[id];
    if (r == null || i == null || i.st != EDiagSt.human) return;
    try {
      await k.clip.call(DiagHumanReq(id: id, ok: ok));
    } on BrainError catch (e) {
      // 背夹已经忘了这一次（重启过），看到没看到仍然算数，记在手机上。
      if (e.code != ClipErr.notFound) rethrow;
    }
    r.put(i.copyWith(st: ok ? EDiagSt.pass : EDiagSt.fail));
    await _save();
    _arm();
    _show();
  }

  Future<void> _loadLast() async {
    if (_run?.running ?? false) return;
    final (at, items) = await _readLast();
    if (items.isEmpty) throw const BrainError('背夹上还没有自检结果。点「开始自检」跑一次。', code: ClipErr.notFound);
    final old = _run, same = old != null && (toSec(old.at) - at).abs() < 600;
    final r = SelfTestRun(
      id: 0,
      suite: same ? old.suite : null,
      n: items.length,
      boot: 0,
      at: at > 0 ? fromSec(at) : k.now(),
      running: false,
    );
    items.forEach(r.put);
    _run = r;
    await _save();
    _show();
  }

  void _show() {
    final r = _run;
    if (r == null) {
      _view.value = DiagView(sent: _ticket);
      return;
    }
    final rows = diagRows(r.items);
    final ask = rows.where((x) => x.item.st == EDiagSt.human).firstOrNull;
    final String text;
    final Level level;
    if (r.running) {
      level = k.clip.ready.value ? Level.busy : Level.warn;
      text = !k.clip.ready.value
          ? '背夹断开了。让它靠近手机，连回来会接着收结果。'
          : ask != null
          ? '等你看一眼：${ask.title}。'
          : progressText(r.current);
    } else {
      final v = judgeSelfTest(r.items.values);
      text = '${r.note}${v.text}';
      level = r.note.isNotEmpty && v.level == Level.ok ? Level.warn : v.level;
    }
    _view.value = DiagView(
      running: r.running,
      suite: r.suite,
      done: r.items.length,
      total: r.n,
      rows: rows,
      ask: ask,
      verdict: text,
      level: level,
      at: r.at,
      sent: _ticket,
    );
  }

  Future<void> _save() async {
    _saveLater?.cancel();
    _saveLater = null;
    try {
      await k.store.putJson(_file, {
        'v': 1,
        if (_run != null) 'run': _run!.toJson(),
        if (_crash != null) 'crash': _crash!.toJson(),
        if (_sentAt != null) 'sent': _sentAt!.millisecondsSinceEpoch,
        if (_ticket.isNotEmpty) 'ticket': _ticket,
      });
    } on Object {
      // 手机存不下时，界面上的结果照样能看。
    }
  }

  /* ================= 死机摘要、报告 ================= */

  Future<CrashGetRsp> _getCrash() async {
    if (!k.clip.ready.value && _crash != null) return _crash!;
    final r = await k.clip.call(const CrashGetReq());
    _crash = CrashGetRsp(
      found: r.found,
      why: r.why == null ? null : cut(r.why!, 96),
      task: r.task == null ? null : cut(r.task!, 24),
      pc: r.pc == null ? null : cut(r.pc!, 16),
      ver: r.ver == null ? null : cut(r.ver!, 24),
      at: r.at,
      size: r.size,
    );
    await _save();
    return _crash!;
  }

  /// 先把背夹那边的记录和死机摘要取来；没连着就用上次的。
  Future<ReportInput> _gather() async {
    await Future.wait([_pull(), _pullCloud()]);
    if (k.clip.ready.value) {
      try {
        await _getCrash();
      } on BrainError {
        // 用上次的。
      }
    }
    final r = _run;
    return ReportInput(
      now: k.now(),
      host: k.host,
      connected: k.clip.ready.value,
      state: k.clip.state,
      evts: _log.timeline(),
      log: _log,
      chains: _buildChains(),
      items: r?.items ?? const {},
      suite: r?.suite,
      testedAt: r?.at,
      crash: _crash,
      services: {for (final s in ServiceId.values) s: k.hub.stateOf(s)},
    );
  }

  Future<String> _report() async {
    final i = await _gather(), t = i.now;
    String two(int v) => v.toString().padLeft(2, '0');
    return k.store.export(
      '诊断报告_${t.year}${two(t.month)}${two(t.day)}-${two(t.hour)}${two(t.minute)}.json',
      utf8.encode(const JsonEncoder.withIndent(' ').convert(buildReport(i))),
    );
  }

  Future<void> _upload() async {
    if (!k.cloud.on) {
      throw const BrainError('现在没有云端，发不过去。点「导出报告」，把文件发给客服。', code: 'no_cloud');
    }
    final r = await k.cloud.post(kDiagUploadPath, buildReport(await _gather())), id = r['id'];
    if (id is! String || !_ticketOk.hasMatch(id)) return;
    _ticket = id;
    await _save();
    _show();
  }

  static final RegExp _ticketOk = RegExp(r'^[0-9A-Za-z-]{1,40}$');

  /// 用户在设置里同意过才发，一天一次，只发埋点。
  Future<void> _autoSend() async {
    if (!k.prefs.value.sendTrace || !k.cloud.on) return;
    final now = k.now();
    bool within(DateTime? t, Duration d) => t != null && now.difference(t).abs() < d;
    if (within(_sentAt, kAutoSendEvery) || within(_sendTried, kAutoSendRetry)) return;
    _sendTried = now;
    try {
      await k.cloud.post(kDiagUploadPath, buildTraceReport(await _gather()));
      _sentAt = now;
      await _save();
    } on BrainError {
      // 一小时后再试。
    }
  }
}

class _Api implements DiagApi {
  _Api(this._m);
  final DiagModule _m;
  @override
  Live<DiagView> get view => _m._view;
  @override
  Live<List<ChainView>> get chains => _m._chains;
  @override
  Future<void> start(EDiagSuite suite) => _m._begin(suite, const []);
  @override
  Future<void> startItems(List<String> ids) => _m._begin(null, ids);
  @override
  Future<void> stop() => _m._halt();
  @override
  Future<void> answer(String id, bool ok) => _m._answer(id, ok);
  @override
  Future<void> loadLast() => _m._loadLast();
  @override
  Future<List<TraceEvt>> events({int limit = 200}) => _m._events(limit);
  @override
  Future<CrashGetRsp> crash() => _m._getCrash();
  @override
  Future<String> report() => _m._report();
  @override
  Future<void> upload() => _m._upload();
}

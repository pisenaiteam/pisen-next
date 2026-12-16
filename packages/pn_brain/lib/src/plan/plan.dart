/// 日程：把钉钉和手机日历拉下来并成一份，存在手机上，再同步到背夹；各业务在上面写「助理做到哪了」。
///
/// - 两个来源各拉各的，一个不通不影响另一个；没拉成就接着用上次的，并写明是几点的。
/// - 背夹上的内容只从这里出：先拿「背夹现在的版本号」和「上次发成功的版本号」比，对得上发增量，对不上发全量。
/// - 存盘在 plan.json，重启后先显示上次的，再去拉新的。
library;

import 'dart:async';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../ids.dart';
import '../join/join_book.dart' show Stand, Way;
import '../join/join_text.dart' show resultLine;
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'first_read.dart';
import 'rules.dart';
import 'source.dart';
import 'sync.dart';

const String _kFile = 'plan.json';
const int _kVer = 1;

/// App 开着时多久拉一次。
const Duration kPullEvery = Duration(minutes: 5);

/// 用户下拉、背夹叫我们拉：刚拉成不到这么久就不再拉，连着来几次只算一次。
const Duration kPullGap = Duration(seconds: 15);

/// 切回 App、重新连上、会前这些自动触发的，离上次至少隔这么久。在几个 App 之间切来切去很常见。
const Duration kPullFresh = Duration(minutes: 1);

/// 会前多久再拉一次，趁入会卡弹出来（默认会前 5 分钟）之前发现改期和取消。
const Duration kPullBefore = Duration(minutes: 10);

/// 一个来源最多等多久。服务自己会重试一次（10 秒 × 2），再长就是卡住了。
const Duration _kPullMax = Duration(seconds: 45);

/// 攒多久再发给背夹。几个模块常常同时改同一批日程的提示，合成一次发。
const Duration kSendMerge = Duration(seconds: 1);

/// 连着却没发成功，隔多久再发。几次都不行就不试了，等日程变了或者重新连上。待样机定。
const _kResend = [Duration(seconds: 10), Duration(minutes: 1), Duration(minutes: 5)];

/// 背夹的版本号不可信（上次发到一半断了）：下次发全量。
const int _kRevUnknown = -1;
const int _kRevMax = 0xffffffff;

/// 日程没了以后，写在上面的提示、收过谁的名片再留几天：来源一时拉不到又回来时还接得上。
const Duration _kNoteKeep = Duration(days: 2);

/// 按界面要更新的时刻定闹钟，但最多睡这么久：手机的钟可能被人拨过。
const Duration _kEdgeMax = Duration(hours: 1);

/// 一场会最多记多少个收过名片的人。
const int _kMetMax = 30;

/// 写在一条日程上的东西。
class _Note {
  String hint = '';
  ClipAction? act;
  List<String> met = [];

  /// 日程几点结束，用来判断还要不要留。
  int end = 0;

  bool get empty => hint.isEmpty && act == null && met.isEmpty;
  Map<String, dynamic> json() => {
    if (hint.isNotEmpty) 'hint': hint,
    if (act != null) 'act': act!.toJson(),
    if (met.isNotEmpty) 'met': met,
    'end': end,
  };
}

/// 拉一个来源的结果。[n] 是几条，[err] 同 [CalSource.err]。
typedef _Got = ({CalSource s, int ms, int n, String? err});

class PlanModule extends BrainModule implements AgendaApi, AgendaPort {
  PlanModule(super.k);

  final _ding = CalSource(kDing, '钉钉日历', 1);
  final _phone = CalSource(kPhone, '手机日历', 2);
  late final _srcs = [_ding, _phone];
  final _busy = <CalSource, Future<_Got>>{};

  final _events = Cell<List<DayEvent>>(const []);
  final _sources = Cell<List<SourceView>>(const []);

  /// 外部的哪一次 → 背夹上的编号。
  final _ids = <String, String>{};
  final _notes = <String, _Note>{};
  final _tracks = <String, List<TrackItem>>{};

  /// 背夹上现在是哪一版，每条日程当时的内容摘要。null = 从没发成功过。
  ({int rev, Map<String, String> items})? _sent;

  /// 这次连上后背夹报的版本号。null = 没连着，或者还没轮到日程。
  int? _clipRev;
  int _lastRev = 0;

  /// 这次连上后发过的「在跟进」，没发过是 null。
  String? _sentTracks;

  /// 埋点已经打到「日程拉到了」，还没打「发给背夹」。这时哪怕没有变化也发一批空的让背夹应一声，
  /// 不然诊断页会一直说「日程没送到背夹」。
  bool _mustSend = false;

  bool _live = false;
  bool _wired = false;
  late final _disk = FirstRead(k.store, _kFile);

  /// 存盘读出来之前别的模块就来写提示、记名片的，排在这里，读出来了再记，不然会和盘上的对不起来。
  final _early = <void Function()>[];

  /// 停一次、清一次就加一：之前还没回来的网络请求，回来以后不算数。
  int _gen = 0;
  bool _dirty = false;
  bool _dropped = false;
  String _sig = '';
  bool _dingOk = false;

  final _subs = <StreamSubscription<void>>[];
  Timer? _tick, _edge, _soon, _again;
  int _resent = 0;
  Future<void> _line = Future.value();
  Future<void>? _saving;

  @override
  Live<List<DayEvent>> get events => _events;
  @override
  Live<List<SourceView>> get sources => _sources;

  /* ================= 开、停 ================= */

  @override
  Future<void> start() async {
    if (_live) return;
    _live = true;
    // 先听着背夹再读盘：暂时读不出来的话，背夹可能先连上了，它报的版本号每次连上只给一回。
    _wire();
    _subs.add(
      k.clip.ready.changes.listen((_) {
        // 看现在的值：断了马上又连上时，这条「断了」可能比新连接的对账来得还晚。
        if (!k.clip.ready.value) _clipRev = _sentTracks = null;
      }),
    );
    await _disk.start((j) {
      _load(j);
      _begin();
      final early = [..._early];
      _early.clear();
      for (final write in early) {
        write();
      }
      _sendSoon();
      unawaited(_auto());
    });
  }

  /// 存盘读出来了，开工。
  void _begin() {
    _subs
      ..add(k.prefs.changes.listen((_) => _onSwitch()))
      ..add(
        k.hub.changes.listen((id) {
          if (id == ServiceId.dingtalk) _onDing();
        }),
      )
      ..add(
        k.host.opener.foregroundChanges.listen((on) {
          if (!on) return;
          // 在后台时定时器会停，先把过了点的收掉，再去拉。
          _changed();
          unawaited(_auto());
        }),
      );
    _tick = Timer.periodic(kPullEvery, (_) {
      if (k.host.opener.foreground) unawaited(_auto());
    });
    _look();
  }

  /// 从头看一遍哪些来源能用、手里有哪些日程。
  void _look() {
    _dingOk = _dingUsable();
    _checkSources();
    _rebuild();
  }

  @override
  Future<void> stop() async {
    _live = false;
    _disk.stop();
    _drop();
    _tick?.cancel();
    _tick = null;
    for (final s in _subs) {
      unawaited(s.cancel());
    }
    _subs.clear();
    await _saving;
  }

  /// 手里没办完的都不要了。背夹的版本号也当不知道，下次连上再对。
  void _drop() {
    _gen++;
    for (final t in [_edge, _soon, _again]) {
      t?.cancel();
    }
    _edge = _soon = _again = null;
    _busy.clear();
    _clipRev = _sentTracks = null;
  }

  /// 换一台背夹，它上面什么都没有。日程本身留着。
  @override
  Future<void> unbound() async {
    _sent = null;
    _clipRev = _sentTracks = null;
    await _save();
  }

  /// 清完和刚装好时一样接着能用。日历不马上再拉：等下次切回 App、到点或用户下拉。
  @override
  Future<void> wipe() async {
    _drop();
    for (final s in _srcs) {
      s.forget();
    }
    _ids.clear();
    _notes.clear();
    _early.clear();
    _tracks.clear();
    _sent = null;
    _lastRev = 0;
    _mustSend = _dropped = false;
    _sig = '';
    _events.value = const [];
    _sources.value = const [];
    k.tracks.value = const [];
    if (!_live) return;
    _disk.blank() ? _begin() : _look();
    // 清之前排着的那次写盘等它写完，免得晚于 store.wipe() 又冒出一个文件来。
    await _saving;
  }

  /// 背夹那边的登记没有「取消」，只登记一次。
  void _wire() {
    if (_wired) return;
    _wired = true;
    k.clip
      ..on<PushPoke>((p) async {
        // 不等它拉完：同一条推送还有别的模块在听。
        if (_live && p.why == EPokeWhy.calRefresh) unawaited(_auto(gap: kPullGap));
      })
      ..onReady(_kReadyOrder, (revs) async {
        if (!_live) return;
        _clipRev = revs.cal;
        _again?.cancel();
        _resent = 0;
        // 先把手上有的补给背夹，再去拉新的；拉新的要等网络，不能挡着后面的模块。
        await _flush();
        unawaited(_auto());
      });
  }

  /// docs/08 第 3 节：日程排在 40。
  static const int _kReadyOrder = 40;

  /* ================= 来源开着没有 ================= */

  bool _wanted(CalSource s) => s.isPhone ? k.prefs.value.usePhoneCal : k.prefs.value.useDingtalk;

  /// 对一遍哪些来源能用。不能用了就把它的日程清掉：断开钉钉以后，日程不该还留在手机和背夹上。
  void _checkSources() {
    for (final s in _srcs) {
      final on = _wanted(s) && (s.isPhone || k.hub.calendar != null);
      if (!on) {
        s.forget();
      } else if (!s.on) {
        s.retryNow();
      }
      s.on = on;
    }
  }

  /// 偏好里的开关、钉钉连没连，变了就对一遍。
  void _onSwitch() {
    String on() => _srcs.map((s) => s.on).join();
    final before = on();
    _checkSources();
    if (before == on()) return;
    _changed();
    unawaited(_auto());
  }

  bool _dingUsable() =>
      k.hub.calendar != null && k.hub.stateOf(ServiceId.dingtalk).phase != ServicePhase.needAuth;

  /// 服务每用一次都会报「状态变了」，所以只在「刚重新授权好」的那一下去拉，不然自己拉会引出下一次拉。
  void _onDing() {
    final back = _dingUsable() && !_dingOk;
    _dingOk = _dingUsable();
    if (back) _ding.retryNow();
    _onSwitch();
    if (back) unawaited(_auto());
  }

  /* ================= 拉 ================= */

  /// 自动触发的。
  Future<void> _auto({Duration gap = kPullFresh}) => _pull(gap: gap, patient: true);

  @override
  Future<void> refresh({bool force = false}) async {
    if (!_live) return;
    await _disk.tried;
    if (!_disk.done) {
      throw const BrainError('手机重启后还没解锁过，日程先读不出来。解锁一次，过几秒再刷新。', fix: Fix.retry, code: 'locked');
    }
    if (!_srcs.any((s) => s.on)) {
      throw const BrainError(
        '还没有日历。去「连接与授权」连上钉钉，或者允许读手机日历，日程才会出现。',
        fix: Fix.configure,
        arg: 'dingtalk',
        code: 'no_source',
      );
    }
    await _pull(force: force, gap: kPullGap, patient: false);
    // 有一个拉到就算更新了，没拉到的那个在来源那一行写着。
    final on = _srcs.where((s) => s.on).toList();
    if (on.isNotEmpty && on.every((s) => s.err != null)) throw on.first.problem(k.now());
  }

  Future<void> _pull({bool force = false, required Duration gap, required bool patient}) async {
    if (!_live) return;
    final now = k.now();
    final due = [
      for (final s in _srcs)
        if (s.due(now, force: force, gap: gap, patient: patient)) s,
    ];
    if (due.isEmpty) return;
    final g = _gen, before = _mark();
    // 已经在拉的就等那一次，埋点也由先去拉的那个人打。
    final mine = {
      for (final s in due)
        if (!_busy.containsKey(s)) s,
    };
    final all = [for (final s in due) _busy[s] ??= _once(s)];
    _showSources(now);
    final got = await Future.wait(all);
    if (g != _gen) return;
    if (mine.isNotEmpty && before != _mark()) {
      _traceChain([
        for (final r in got)
          if (mine.contains(r.s)) r,
      ]);
    }
    await _save();
    _sendSoon();
  }

  Future<_Got> _once(CalSource s) {
    final g = _gen;
    return _pullOne(s).whenComplete(() {
      if (g == _gen) _busy.remove(s);
    });
  }

  /// 日程内容加上两个来源的好坏：有一样变了才记一条埋点。每 5 分钟一次的「没有变化」不记，免得把别的记录挤掉。
  String _mark() => '$_sig|${_ding.err}|${_phone.err}';

  Future<_Got> _pullOne(CalSource s) async {
    final g = _gen, t0 = k.now(), w = planWindow(t0);
    List<CalEvent>? list;
    String? err;
    try {
      final from = s.isPhone ? k.host.calendar.list(w.$1, w.$2) : k.hub.calendar!.list(w.$1, w.$2);
      list = await from.timeout(_kPullMax);
      if (list == null) err = kDenied;
    } on ServiceException catch (e) {
      err = e.kind.name;
    } on TimeoutException {
      err = ServiceErr.timeout.name;
    } on Object {
      // 系统日历会抛平台自己的错。原文可能带日程内容，不记。
      err = ServiceErr.unknown.name;
    }
    final now = k.now();
    final got = (s: s, ms: now.difference(t0).inMilliseconds, n: list?.length ?? 0, err: err);
    // 停了、清了、或者拉的时候用户把它关了：结果不要。
    if (g != _gen || !s.on) return got;
    if (err != null) {
      if (s.isPhone && err == kDenied) s.forget();
      s.failed(err, now);
    } else {
      final rows = cleanRows(list!, s.id, w);
      carryIds(_ids, was: s.rows, wasWindow: s.window ?? w, now: rows, window: w);
      s.gotRows(rows, w, now);
    }
    _changed();
    return got;
  }

  void _traceChain(List<_Got> all) {
    // 用户没给权限的手机日历不算一个来源，不然每次都记成「有一个日历没拉到」。
    final got = all.where((r) => !r.s.locked).toList();
    if (got.isEmpty) return;
    final bad = got.where((r) => r.err != null).toList();
    k.trace(TraceName.calPull, a: got.length);
    for (final r in got) {
      k.trace(TraceName.calOne, ok: r.err == null, a: r.ms, b: r.s.no, c: r.n, s: r.err);
    }
    final none = bad.length == got.length;
    k.trace(
      TraceName.calGot,
      ok: !none,
      a: _events.value.length,
      b: bad.length,
      s: none ? bad.first.err : null,
    );
    _mustSend = !none;
    if (!none && !k.clip.ready.value) k.trace(TraceName.calSend, ok: false, s: BrainError.noClip.code);
  }

  /* ================= 账本 → 界面 ================= */

  /// 内容可能变了：重算一遍，存盘，等一会儿发给背夹。
  void _changed() {
    _rebuild();
    unawaited(_save());
    _sendSoon();
  }

  /// 一口气改几十条提示时只重算一遍。
  void _changedSoon() {
    if (_dirty) return;
    _dirty = true;
    scheduleMicrotask(() {
      _dirty = false;
      if (_live) _changed();
    });
  }

  void _rebuild() {
    final now = k.now(), w = planWindow(now);
    List<Row> rows(CalSource s) => [
      for (final r in s.rows)
        if (r.e.end.isAfter(w.$1)) r,
    ];
    final merged = mergeRows(rows(_ding), rows(_phone));
    final ids = assignIds(_ids, merged);
    final known = {
      for (final s in _srcs)
        for (final r in s.rows) r.key,
    };
    _ids.removeWhere((key, _) => !known.contains(key));
    final live = ids.values.toSet();
    _notes.removeWhere(
      (id, n) => n.empty || (!live.contains(id) && fromSec(n.end).add(_kNoteKeep).isBefore(now)),
    );

    final days = [for (final m in merged) _day(ids[m]!, m.e, now)];
    _dropped = pickForClip(days, w, now).dropped;
    final sig = [
      for (final d in days)
        '${d.id} ${eventJson(d.raw)} ${d.hint} ${d.canJoin} ${d.canRide} ${_notes[d.id]?.json()}',
    ].join('\n');
    if (sig != _sig) {
      _sig = sig;
      _events.value = days;
    }
    _showSources(now);
    _armEdge(days, now);
  }

  DayEvent _day(String id, CalEvent e, DateTime now) {
    final open = now.isBefore(e.end);
    return DayEvent(
      id,
      e,
      hint: e.cancelled
          ? '已取消，不再提醒'
          : e.myReply == Reply.declined
          ? '你回复了不参加，不再提醒'
          : _notes[id]?.hint ?? '',
      canJoin: open && joinable(e),
      canRide: open && rideable(e),
    );
  }

  void _showSources(DateTime now) {
    final note = _dropped ? ' · 日程太多，背夹上只放最近 ${Lim.eventsMax} 条，其余在手机上看' : '';
    final first = _srcs.where((s) => s.on && s.at != null).firstOrNull;
    final ding = k.hub.stateOf(ServiceId.dingtalk).phase != ServicePhase.off;
    final all = [
      for (final s in _srcs)
        s.view(
          now,
          wanted: _wanted(s),
          busy: _busy.containsKey(s),
          dingOn: ding,
          note: s == first ? note : '',
        ),
    ];
    String sig(List<SourceView> l) =>
        l.map((v) => '${v.level.name} ${v.text} ${v.fix.name} ${v.at}').join('\n');
    if (sig(all) != sig(_sources.value)) _sources.value = all;
  }

  /// 到点要变的：会开完了（「入会」「叫车」收掉）、过了零点（昨天的昨天不要了）、快开会了（再拉一次）。
  void _armEdge(List<DayEvent> days, DateTime now) {
    var at = DateTime(now.year, now.month, now.day + 1);
    for (final d in days) {
      for (final t in [d.raw.end, if (!d.raw.allDay) d.raw.start.subtract(kPullBefore)]) {
        if (t.isAfter(now) && t.isBefore(at)) at = t;
      }
    }
    final wait = at.difference(now);
    _edge?.cancel();
    _edge = Timer(wait < _kEdgeMax ? wait : _kEdgeMax, () {
      _rebuild();
      final t = k.now();
      final soon = _events.value.any((d) {
        final left = d.raw.start.difference(t);
        return !d.raw.allDay && !d.raw.cancelled && !left.isNegative && left <= kPullBefore;
      });
      if (soon) unawaited(_auto());
      _sendSoon();
    });
  }

  /* ================= 别的模块用的 ================= */

  @override
  DayEvent? byId(String id) => _events.value.where((d) => d.id == id).firstOrNull;

  /// 有几场都对得上时，取开始时间最近的；一样近的取有入会链接的。
  @override
  DayEvent? around(DateTime t, {Duration slack = const Duration(minutes: 10)}) {
    Duration gap(DayEvent d) => d.raw.start.difference(t).abs();
    final hit = [
      for (final d in _events.value)
        if (!d.raw.allDay && !d.raw.cancelled && d.raw.myReply != Reply.declined)
          if ((!d.raw.start.isAfter(t) && d.raw.end.isAfter(t)) || gap(d) <= slack) d,
    ];
    if (hit.isEmpty) return null;
    return hit.reduce((a, b) {
      final c = gap(a).compareTo(gap(b));
      return c < 0 || (c == 0 && (a.raw.joinUrl != null || b.raw.joinUrl == null)) ? a : b;
    });
  }

  _Note _note(String id) => (_notes[id] ??= _Note())..end = toSec(byId(id)?.raw.end ?? k.now());

  @override
  void hint(String id, String? text, {ClipAction? act}) {
    if (!_live) return;
    if (!_disk.done) return _early.add(() => hint(id, text, act: act));
    final n = _note(id), t = tidy(text ?? '', _kHintChars), a = text == null ? null : act;
    if (n.hint == t && '${n.act?.toJson()}' == '${a?.toJson()}') return;
    n
      ..hint = t
      ..act = a;
    _changedSoon();
  }

  /// 一行提示最多几个字。背夹那边限 160 字节，手机上一行也放不下更多。
  static const int _kHintChars = 60;
  static const int _kNameChars = 20;

  @override
  void met(String id, String name) {
    final who = tidy(name, _kNameChars);
    if (!_live || who.isEmpty) return;
    if (!_disk.done) return _early.add(() => met(id, who));
    final n = _note(id);
    if (n.met.contains(who) || n.met.length >= _kMetMax) return;
    n.met.add(who);
    _changedSoon();
  }

  @override
  void track(String owner, List<TrackItem> items) {
    if (!_live) return;
    items.isEmpty ? _tracks.remove(owner) : _tracks[owner] = List.of(items);
    final now = mergeTracks(_tracks);
    if (_tracksKey(now) != _tracksKey(k.tracks.value)) k.tracks.value = now;
    unawaited(_save());
    _sendSoon();
  }

  static String _tracksKey(List<TrackItem> l) => l.map((t) => '${t.toJson()}').join('\n');

  DayEvent _need(String id) =>
      byId(id) ?? (throw const BrainError('这条日程已经不在了。下拉刷新，看看最新的。', fix: Fix.retry, code: 'gone'));

  @override
  Future<void> reply(String id, Reply r) async {
    final e = _need(id).raw;
    if (e.source != kDing) {
      throw const BrainError('手机日历里的日程不能在这里回复，去手机日历里改。', code: 'not_ding');
    }
    if (e.cancelled) throw const BrainError('这场会已经取消了，不用回复。', code: 'event_cancelled');
    if (e.myReply == r) return;
    final cal = k.hub.calendar;
    if (cal == null) {
      throw const BrainError(
        '还没连上钉钉，回复发不出去。去「连接与授权」连一下。',
        fix: Fix.configure,
        arg: 'dingtalk',
        code: 'notConfigured',
      );
    }
    final g = _gen;
    try {
      await k.svc(TraceName.joinReply, () => cal.reply(e.id, r), s: id);
    } on BrainError catch (err) {
      if (!err.maybeDone) rethrow;
      // 不知道对方收到没有：去看一眼钉钉里现在是什么，不重发。
      if (!await _repliedAs(e, r)) {
        throw BrainError('不知道回复发出去没有。去钉钉里看一眼，别重复点。', code: err.code, maybeDone: true);
      }
      k.trace(TraceName.joinReply, s: id);
    }
    if (g != _gen) return;
    _ding.rows = [
      for (final x in _ding.rows) x.e.id == e.id && x.e.start == e.start ? Row(withReply(x.e, r)) : x,
    ];
    _rebuild();
    await _save();
    _sendSoon();
  }

  Future<bool> _repliedAs(CalEvent e, Reply r) async {
    await _pull(force: true, gap: kPullGap, patient: false);
    return _ding.err == null &&
        _ding.rows.any((x) => x.e.id == e.id && x.e.start == e.start && x.e.myReply == r);
  }

  @override
  Future<void> join(String id) async {
    final e = _need(id).raw;
    if (e.cancelled) throw const BrainError('这场会已经取消了。', code: 'event_cancelled');
    if (e.joinUrl == null) throw const BrainError('这条日程里没有入会链接。去日历里看看在哪儿开。', code: 'no_link');
    final r = await k.acts.run(ERun.dingJoin, ref: id);
    if (r.st == EActSt.failed) {
      throw BrainError(r.text.isEmpty ? '没打开会议，再点一次试试。' : r.text, fix: Fix.retry, code: 'join');
    }
    if (r.st != EActSt.handedOff) return;
    // 主页对话里留一句（docs/08 第 5 节第 6 条）。没留成不耽误进会。
    final said = resultLine(e, Stand.opened, Way.open, '', k.now());
    unawaited(k.talk.say(said.text, head: said.title).catchError((Object _) {}));
  }

  @override
  Future<void> ride(String id) async {
    final e = _need(id).raw;
    if (e.cancelled) throw const BrainError('这条日程已经取消了。', code: 'event_cancelled');
    if (!isRealPlace(e.place)) {
      throw BrainError(
        e.place.isEmpty ? '这条日程没写地点，算不了车费。在日历里补上地点再试。' : '日程里写的「${fit(e.place, 48)}」不是能打车去的地方。在日历里写上具体地点再试。',
        code: 'no_place',
      );
    }
    await k.ride.estimate(eventId: id);
  }

  /* ================= 发给背夹 ================= */

  void _sendSoon() {
    if (!_live) return;
    _soon ??= Timer(kSendMerge, () {
      _soon = null;
      unawaited(_flush());
    });
  }

  /// 一次只发一轮，排着队来。
  Future<void> _flush() => _line = _line.then((_) async {
    // 盘上的没读出来时手里是空的，发过去会把背夹上的日程全清掉。
    if (!_live || !_disk.done || !k.clip.ready.value || _clipRev == null) return;
    try {
      await _sendEvents();
      await _sendTracks();
      _resent = 0;
    } on Object {
      // 为什么没发成在 _sendEvents 里记过了。连着就过会儿再发，没连着等下次连上。
      _resend();
    }
  });

  Future<void> _sendEvents() async {
    // 一个来源都还没拉到过（刚装好、刚重装），不知道背夹上的还对不对，先别动它。
    final on = _srcs.where((s) => s.on && !s.locked);
    if (on.isNotEmpty && on.every((s) => s.at == null)) return;

    final now = k.now(), w = planWindow(now);
    final pick = pickForClip(_events.value, w, now);
    final want = [
      for (final d in pick.keep) clipEvent(d, act: _notes[d.id]?.act, met: _notes[d.id]?.met ?? const []),
    ];
    final hashes = {for (final e in want) e.id: clipHash(e)};
    final old = _sent;
    final delta = old != null && old.rev == _clipRev;
    if (!delta && _clipRev == 0 && want.isEmpty && !_mustSend) return;
    final up = delta
        ? [
            for (final e in want)
              if (old.items[e.id] != hashes[e.id]) e,
          ]
        : want;
    final del = delta
        ? [
            for (final id in old.items.keys)
              if (!hashes.containsKey(id)) id,
          ]
        : const <String>[];
    if (delta && up.isEmpty && del.isEmpty && !_mustSend) return;

    final rev = _nextRev(), g = _gen;
    final parts = calBatches(rev: rev, full: !delta, up: up, del: del, from: pick.from, to: pick.to);
    try {
      for (final p in parts) {
        await k.clip.call(p);
        if (g != _gen) return;
      }
    } on Object catch (e) {
      // 背夹收到第几批不知道，下次整份重发。
      if (_clipRev != null) _clipRev = _kRevUnknown;
      k.trace(TraceName.calSend, ok: false, s: e is BrainError ? e.code : 'internal');
      rethrow;
    }
    _sent = (rev: rev, items: hashes);
    // 发的时候断线又连上的，以新连接报的为准。
    if (_clipRev != null) _clipRev = rev;
    _mustSend = false;
    k.trace(TraceName.calSend, a: parts.length);
    await _save();
  }

  /// 版本号用时间：重装 App、换手机以后从头数，也不会比背夹上的旧号小。
  int _nextRev() {
    final floor = [_sent?.rev ?? 0, _clipRev ?? 0, _lastRev].reduce(max) + 1;
    final r = max(floor, toSec(k.now()));
    return _lastRev = r > _kRevMax ? 1 : r;
  }

  /// 背夹不报「在跟进」的版本，每次连上都发一遍。
  Future<void> _sendTracks() async {
    final items = k.tracks.value, key = _tracksKey(items);
    if (key == _sentTracks) return;
    await k.clip.call(TrackPutReq(items: items));
    _sentTracks = key;
  }

  void _resend() {
    if (!_live || !k.clip.ready.value || _resent == _kResend.length) return;
    _again?.cancel();
    _again = Timer(_kResend[_resent++], () => unawaited(_flush()));
  }

  /* ================= 存盘 ================= */

  /// 一口气改几处时只写一次。写失败不拦业务：内存里是对的，下次变了还会再写。
  Future<void> _save() => _saving ??= Future.microtask(() async {
    _saving = null;
    if (!_disk.done) return;
    final sent = _sent;
    try {
      await k.store.putJson(_kFile, {
        'v': _kVer,
        'src': {for (final s in _srcs) s.id: s.json()},
        'ids': _ids,
        'notes': {
          for (final MapEntry(key: id, value: n) in _notes.entries)
            if (!n.empty) id: n.json(),
        },
        if (sent != null) 'sent': {'rev': sent.rev, 'items': sent.items},
        if (_mustSend) 'open': true,
      });
    } on Object {
      return;
    }
  });

  /// 「在跟进」不存：它跟着各模块自己的存盘走，各模块一启动就会重新报。存了反而会留下早就办完的。
  void _load(Map<String, dynamic>? j) {
    if (j == null || j['v'] != _kVer) return;
    Map<String, dynamic> map(Object? v) => v is Map<String, dynamic> ? v : const {};
    Map<String, String> words(Object? v) => {
      for (final MapEntry(:key, :value) in map(v).entries)
        if (value is String) key: value,
    };
    final now = k.now();
    for (final s in _srcs) {
      s.load(map(j['src'])[s.id], now);
    }
    _ids.addAll(words(j['ids']));
    for (final MapEntry(key: id, :value) in map(j['notes']).entries) {
      final n = map(value), end = n['end'], met = n['met'];
      // 停掉又打开的，手里的比盘上的新。
      _notes.putIfAbsent(
        id,
        () => _Note()
          ..hint = n['hint'] is String ? n['hint'] as String : ''
          ..act = _tryParse(n['act'], ClipAction.fromJson)
          ..met = [if (met is List) ...met.whereType<String>()]
          ..end = end is int ? end : 0,
      );
    }
    final sent = map(j['sent']), rev = sent['rev'];
    if (rev is int) _sent = (rev: rev, items: words(sent['items']));
    _mustSend = j['open'] == true;
  }
}

T? _tryParse<T>(Object? j, T Function(Map<String, dynamic>) f) {
  if (j is! Map<String, dynamic>) return null;
  try {
    return f(j);
  } on Object {
    return null;
  }
}

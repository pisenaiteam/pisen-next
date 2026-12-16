/// 入会：到点叫他、替他打开会议、替他回复「参加」「不参加」。
///
/// - 该不该叫他、几点叫，每次都从「日程 + 设置 + 这场会走到哪了」重新算一遍（[JoinModule._plan]）。日程变了、到点了、
///   回到前台，都只是再算一遍，所以断线、重启、改期、取消不用各写一套。
/// - 钮上写了的才做。「入会」只打开会议软件；替他回复是对外答应的事，要有他刚按过的确认。
/// - 打开以后只说「已在钉钉打开」。在参会名单里查到他了，才改成「已入会」。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CalEvent, Reply;

import '../api.dart';
import '../cards/cards.dart' show kDoneOnPhone;
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import '../plan/book.dart' show kDing;
import '../plan/first_read.dart';
import '../plan/rules.dart';
import 'join_book.dart';
import 'join_text.dart';

/// 设置里没写提前几分钟叫他时用的（docs/08 第 4 节）。
const int kJoinBeforeMin = 5;

/// 提前太多就不是「该入会了」。背夹的设置页最多也只给到这么多，防着存坏的数。
const int _kBeforeMax = 60;

/// 提前几天把卡送到背夹。App 没在跑、手机不在身边时，背夹靠自己的钟弹，所以至少要跨得过一个周末。待样机定。
const Duration kJoinAhead = Duration(days: 3);

/// 按下去超过这么久才传到的不办：背夹 9 秒没人应、最多 15 秒没有下文，就写「手机没回应，去手机上看看」了
/// （docs/07 第 5 节、docs/06 的 JOIN-06），这时突然跳出一个会议，他会吓一跳。
const Duration kJoinStale = Duration(seconds: 15);

/// 差得比这还多的是两边的钟没对上，不是来晚了。
const Duration _kClockOff = Duration(hours: 12);

/// 打开以后，隔多久看一次他进没进会（调研 02 第 4.2.3 节）。
const List<Duration> kRosterLooks = [Duration(seconds: 10), Duration(seconds: 30), Duration(seconds: 60)];

/// 查一次最多等多久（docs/05 的 join.in）。
const Duration _kLookMax = Duration(seconds: 60);

/// 回到前台时，这么久以内刚查过的不再查。在几个 App 之间切来切去很常见，别一直去敲钉钉的门。待样机定。
const Duration _kLookGap = Duration(seconds: 20);

/// 弹卡前多久先看一眼：已经在会里的就不叫了（docs/08 第 4 节「我还没进会」）。留够查一次的时间。
const Duration _kPeekLead = Duration(seconds: 30);

/// 「先回复再打开」最多等回复多久。他急着进会，再久就先打开，免得背夹 15 秒没动静。
const Duration _kReplyWait = Duration(seconds: 8);

/// 在背夹上按完，背夹自己会收那张卡，「拍板了」的回执紧跟着就到。等过了这一会儿再去动卡：
/// 早了会把它刚拍的板盖掉，或者一边收一边又送。待样机定。
const Duration _kAckWait = Duration(seconds: 3);

/// 刚被背夹叫醒时，日程可能还在读盘，等它一下。
const Duration _kAgendaWait = Duration(seconds: 3);

/// 按要变的时刻定闹钟，但最多睡这么久：手机的钟可能被人拨过。
const Duration _kSleepMax = Duration(hours: 1);

const BrainError _kLate = BrainError('按下去过了好一会儿，手机才收到，就没替你办。还要办的话再按一次。', code: 'late');
const BrainError _kGone = BrainError('这场会已经不在日程里了。在手机上刷新一下日程，看看最新的。', fix: Fix.retry, code: 'gone');

final class JoinModule extends BrainModule implements CardOwner {
  JoinModule(super.k);

  final _book = JoinBook();

  /// 正在办的，和它办的是哪一场。办到一半日程会变（回复完「参加」就变了），卡和提示等办完再一起改。
  final _doing = <Act, String>{};

  /// 打开会议的动作，按日程编号。查到他进会了，往这上面改结果。App 重启后就没有了。
  final _acts = <String, Act>{};

  /// 打开以后看他进没进会的闹钟。
  final _looks = <String, List<Timer>>{};
  final _asking = <String>{};
  final _asked = <String, DateTime>{};

  final _subs = <StreamSubscription<void>>[];
  Timer? _tick;
  bool _live = false;
  bool _wired = false;
  late final _disk = FirstRead(k.store, kJoinFile);

  /// 日程拿到过没有。刚启动时是空的，不能当成「会都没了」去撤卡。
  bool _known = false;

  /// 最后一次交给存盘的是什么，没变就不写。
  String _saved = _kNothing;
  static final String _kNothing = jsonEncode(JoinBook().toJson());
  Future<void> _writing = Future.value();

  /* ================= 开、停 ================= */

  @override
  Future<void> start() async {
    if (_live) return;
    _live = true;
    await _disk.start((j) {
      _book.load(j);
      _saved = jsonEncode(_book.toJson());
      _begin();
      if (k.agenda.events.value.isNotEmpty) _onDays();
    });
  }

  /// 上次的账读出来了，开工。没读出来以前不叫他也不替他办：说过「不加入」的会看不见，又去问一遍。
  void _begin() {
    _wire();
    _subs
      ..add(k.agenda.events.changes.listen((_) => _onDays()))
      ..add(k.clip.settings.changes.listen((_) => _plan()))
      ..add(
        k.host.opener.foregroundChanges.listen((on) {
          if (!on) return;
          // 在后台时定时器会停，先把过了点的补上。多半是刚从会议软件回来，顺便看一眼进没进去。
          _plan();
          _lookAll(gap: _kLookGap);
          // 也可能是点了那条通知进来的，会议软件这就要打开，过一会儿再看。
          _book.seats.values.where((s) => s.at == Stand.tap).forEach((s) => _watch(s.ev));
        }),
      );
  }

  @override
  Future<void> stop() async {
    _live = false;
    _disk.stop();
    _calm();
    for (final s in _subs) {
      unawaited(s.cancel());
    }
    _subs.clear();
    await _writing;
  }

  void _calm() {
    _tick?.cancel();
    for (final id in [..._looks.keys]) {
      _unwatch(id);
    }
  }

  /// 新绑的背夹不认识以前那些动作，不再往上改。手机上办过什么照旧记着。
  @override
  Future<void> unbound() async {
    _acts.clear();
    for (final s in _book.seats.values) {
      s.onClip = false;
    }
    await _keep();
  }

  /// 清完和刚装好时一样接着能用。
  @override
  Future<void> wipe() async {
    _calm();
    _book.seats.clear();
    _doing.clear();
    _acts.clear();
    _asking.clear();
    _asked.clear();
    _known = false;
    _saved = _kNothing;
    if (_live && _disk.blank()) _begin();
    // 正在写的那次等它写完，免得晚于 store.wipe() 又冒出一个文件来。
    await _writing;
  }

  /// 这几样登记没有「取消」，只登记一次。登记成卡的主人以后，上次没听到的按键马上会送来，所以排在读完存盘之后。
  void _wire() {
    if (_wired) return;
    _wired = true;
    k.acts
      ..on(ERun.dingJoin, _do)
      ..on(ERun.dingAccept, _do)
      ..on(ERun.dingDecline, _do);
    k.clip.on<PushPoke>((p) async {
      // 不等查完：同一条推送还有别的模块在听。
      if (p.why == EPokeWhy.meetingCheck) _lookAll(act: p.actId == '' ? null : p.actId);
    });
    k.cards.own(ECardKind.join, this);
  }

  /* ================= 该不该叫他 ================= */

  bool get _on => k.clip.settings.value.pushJoin ?? true;

  DateTime _showAt(CalEvent e) => e.start.subtract(
    Duration(minutes: (k.clip.settings.value.joinBeforeMin ?? kJoinBeforeMin).clamp(0, _kBeforeMax)),
  );

  /// 翻到这一场会的账，没有就开一本。
  Seat _seat(DayEvent d) => _book.seat(d.id, d.raw.start, show: _showAt(d.raw), now: k.now());

  /// 日程有了、变了。
  void _onDays() {
    final first = !_known;
    _known = true;
    _plan();
    // 上次打开过、还不知道进没进会的，重启以后接着看。
    if (first) _lookAll();
  }

  /// 全部重新算一遍。随时可以多叫几次：没变化的卡、没变化的提示，收的那边自己会略过。
  void _plan() {
    if (!_live || !_known) return;
    final now = k.now(), all = k.agenda.events.value;
    DateTime? next;
    for (final d in all) {
      for (final t in _one(d, now)) {
        if (t.isAfter(now) && (next == null || t.isBefore(next))) next = t;
      }
    }
    final ids = {for (final d in all) d.id};
    for (final s in _book.seats.values) {
      if (ids.contains(s.ev)) continue;
      _takeBack(s, now);
      k.today.del(joinCardId(s.ev));
    }
    _book
      ..seats.removeWhere((id, s) => !ids.contains(id) && s.at == Stand.wait)
      ..tidy(now);
    _tick?.cancel();
    if (next != null || _book.seats.isNotEmpty) {
      final wait = next?.difference(now) ?? _kSleepMax;
      _tick = Timer(wait < _kSleepMax ? wait : _kSleepMax, _plan);
    }
    unawaited(_keep());
  }

  /// 一场会：背夹上该不该有卡、「今天」放哪一张、日程上写哪一句。返回接下来哪几个时刻要再算。
  List<DateTime> _one(DayEvent d, DateTime now) {
    final e = d.raw, ask = _on ? askOf(e) : null, id = joinCardId(d.id);
    final show = _showAt(e), gone = joinGone(e), ahead = show.subtract(kJoinAhead);
    final soon = ask != null && now.isBefore(gone) && !now.isBefore(ahead);
    final wakes = [ahead, show, e.start, gone, e.end];
    if (_doing.containsValue(d.id)) return wakes;
    // 还远着、又没办过什么的，不用开账。
    final s = soon || _book.seats.containsKey(d.id) ? _seat(d) : null;

    final since = s == null ? Duration.zero : now.difference(s.when);
    if (s != null && s.onClip && !since.isNegative && since < _kAckWait) {
      wakes.add(s.when.add(_kAckWait));
    } else if (soon && s!.asks(show)) {
      s.till = gone;
      // 拍过一次板的从头来，按默认那种问。
      if (s.at == Stand.wait) s.way = stillWay(e, s.way);
      unawaited(k.cards.put(_card(d, ask, s, s.at == Stand.wait ? s.way : Way.open)));
    } else if (s != null) {
      _takeBack(s, now);
      if (!soon && s.at == Stand.wait) _book.seats.remove(d.id);
    }

    final live = soon && s!.at == Stand.wait && !now.isBefore(show);
    // 零点刚过就开的会，昨天夜里就在叫他了。「今天」里昨天的卡一过零点就收，所以到时候重新放一张，算今天的。
    final today = DateTime(now.year, now.month, now.day);
    if (live) wakes.add(DateTime(now.year, now.month, now.day + 1));
    final card = live
        ? askToday(d, ask, show.isBefore(today) ? today : show)
        : (s == null || e.cancelled ? null : doneToday(d, s, now));
    if (card != null && JoinBook.dayOf(card.at) == JoinBook.dayOf(now)) {
      k.today.put(card, onAction: (key) => _tap(d.id, key));
    } else {
      k.today.del(id);
    }

    final due = ask != null && (s == null || s.at == Stand.wait || s.again(show));
    final hint = joinHint(e, s, due: due, ask: ask, show: show, now: now);
    if (hint != d.hint && (isJoinHint(d.hint) || (d.hint.isEmpty && hint != null))) k.agenda.hint(d.id, hint);

    final peeks = [
      if (soon && s!.at == Stand.wait && _canAsk(e)) ...[show.subtract(_kPeekLead), e.start],
    ];
    final last = _asked[d.id];
    if (peeks.any((t) => !now.isBefore(t) && (last == null || last.isBefore(t)))) unawaited(_look(d.id));
    return [...wakes, ...peeks];
  }

  PushCard _card(DayEvent d, Ask ask, Seat s, Way way) =>
      joinCard(d, ask, way, _showAt(d.raw).add(Duration(seconds: s.nth)));

  /// 背夹上那张不该在了。过了点的不用收，背夹自己会放进「错过的」。
  void _takeBack(Seat s, DateTime now) {
    final till = s.till;
    if (till == null) return;
    s.till = null;
    if (now.isBefore(till)) {
      unawaited(k.cards.del(joinCardId(s.ev), why: s.byHand ? kDoneOnPhone : ''));
    } else if (s.at == Stand.wait) {
      s.settle(Stand.missed, till);
    }
  }

  /* ================= 卡上按了什么 ================= */

  @override
  Future<void> onKey(PushCard c, PushCardAck a) async {
    // 按「办」的不在这里记：真正去办的是另外那条 act_do，办得怎么样由它说。两条谁先到都一样。
    final to = switch (a.key) {
      ECardKey.no => Stand.no,
      ECardKey.yes when c.yesRun == null => Stand.seen,
      _ => null,
    };
    final d = k.agenda.byId(c.ref ?? ''), s = d == null ? _book.seats[c.ref] : _seat(d);
    if (to == null || s == null) return;
    // 当天不再提，算的是他按的那天；断线时按的可能隔了一夜才送到。
    if (!s.byHand) s.settle(to, a.at > 0 ? fromSec(a.at) : k.now());
    // 没存住就抛出去，cards 会再送一次。
    await _save();
    _plan();
  }

  @override
  Future<CardEdit> onEdit(PushCard c, {String? chip, String? words}) async {
    final d = k.agenda.byId(c.ref ?? ''), e = d?.raw, ask = e == null ? null : askOf(e);
    if (d == null || e == null || ask == null) return const CardEdit(null, kWayGone);
    if (ask == Ask.tell) return const CardEdit(null, kWayNoLink);
    final Way? want;
    if (chip == null) {
      want = parseWay(words ?? '');
    } else {
      // 照他眼前那张来翻：同一下重复送到，翻出来还是同一样。
      final on = c.chips?.any((x) => x.key == kChipAcceptOnly && (x.sel ?? false)) ?? false;
      want = chip == kChipAcceptOnly ? (on ? Way.open : Way.accept) : null;
    }
    if (want == null) return const CardEdit(null, kWayUnknown);
    if (want.replies && e.source != kDing) return const CardEdit(null, kWayNotDing);
    if (stillWay(e, want) != want) return const CardEdit(null, kWayAccepted);
    final s = _seat(d);
    // 改的工夫里在手机上办掉了。
    if (!s.asks(_showAt(e))) return const CardEdit(null, kWayDone);
    // 他又重新拿主意了，上一次没办成的不再算，「今天」的卡也跟着换回来。等 cards 先收下改好的这张，免得背夹连收两遍。
    if (s.at != Stand.wait) Timer.run(_plan);
    s.restart(want);
    await _keep();
    return CardEdit(_card(d, ask, s, want), waySay(want, meetingApp(e.joinUrl!)));
  }

  /* ================= 「今天」的卡上按了什么 ================= */

  Future<void> _tap(String ev, String key) async {
    final d = k.agenda.byId(ev);
    if (d == null) throw _kGone;
    switch (key) {
      case 'join':
        if (await _fromPage(d, ERun.dingJoin) == EActSt.handedOff) _note(d, Stand.opened, Way.open);
      case 'accept':
        // 钮上写明了只回复「参加」，按下去就算他确认过。
        final st = await _fromPage(d, ERun.dingAccept, chips: const [kChipAcceptOnly], confirmed: true);
        if (st == EActSt.success) _note(d, Stand.replied, Way.accept);
      case 'no' || 'know':
        _seat(d).settle(key == 'no' ? Stand.no : Stand.seen, k.now());
        await _keep();
        _plan();
    }
  }

  Future<EActSt> _fromPage(
    DayEvent d,
    ERun run, {
    List<String> chips = const [],
    bool confirmed = false,
  }) async {
    final c = k.cards.get(joinCardId(d.id));
    final r = await k.acts.run(
      run,
      // 背夹上那张正问着他的，带上卡号，办完一起收掉。还没到点的不带：提前办的，到点还要再问。
      cardId: c != null && c.showAt <= toSec(k.now()) ? c.id : null,
      ref: d.id,
      chips: chips,
      confirmed: confirmed,
    );
    if (r.st == EActSt.failed || r.st == EActSt.unknown) throw BrainError(r.text, code: 'join');
    return r.st;
  }

  /// 主页对话里留一句结果（docs/08 第 5 节第 6 条），背夹和手机都看得到。说话办的不写，语音那边自己会答。
  void _note(DayEvent d, Stand at, Way way, [String note = '']) {
    final s = resultLine(d.raw, at, way, note, k.now());
    unawaited(k.talk.say(s.text, head: s.title).catchError((Object _) {}));
  }

  /* ================= 去办 ================= */

  Future<void> _do(Act a) async {
    final d = await _eventOf(a.req);
    if (d == null) throw _kGone;
    _doing[a] = d.id;
    try {
      await _go(a, d);
    } finally {
      if (_doing.remove(a) != null) _plan();
    }
  }

  Future<void> _go(Act a, DayEvent d) async {
    final q = a.req, e = d.raw, way = _wayOf(q, _book.seats[d.id]);
    if (e.cancelled) throw const BrainError('这场会已经取消了，不用进。', code: 'event_cancelled');
    if (way.opens && e.joinUrl == null) {
      throw const BrainError('这场会没有入会链接。去日历里看看在哪儿开。', code: 'no_link');
    }
    if (_late(a)) throw await _failed(a, d, way, _kLate);
    if (way.replies && !q.confirmed) {
      final w = askReply(e, way);
      return a.put(
        EActSt.needConfirm,
        title: w.title,
        text: w.text,
        yes: ClipButton(label: way.label, run: way.run, arg: d.id),
        no: const ClipButton(label: '先不回'),
      );
    }
    return way.opens ? _open(a, d, way) : _answer(a, d, way);
  }

  Future<DayEvent?> _eventOf(PushActDo q) async {
    DayEvent? find() =>
        [q.ref, q.arg].nonNulls.map(k.agenda.byId).nonNulls.firstOrNull ??
        k.agenda.events.value.where((d) => joinCardId(d.id) == q.cardId).firstOrNull;
    final d = find();
    if (d != null || _known) return d;
    await k.agenda.events.changes.first.timeout(_kAgendaWait, onTimeout: () => const []);
    return find();
  }

  /// 按下去时钮上写的是什么，就办什么。
  static Way _wayOf(PushActDo q, Seat? s) {
    if (q.run == ERun.dingDecline) return Way.decline;
    // 点了「只回复」的，哪怕动作写的还是入会，也不打开。
    if (q.chips?.contains(kChipAcceptOnly) ?? false) return Way.accept;
    if (q.run == ERun.dingJoin) return Way.open;
    return q.cardId != null && s?.way == Way.both ? Way.both : Way.accept;
  }

  bool _late(Act a) {
    if (a.fromPhone || a.req.at <= 0) return false;
    final d = k.now().difference(fromSec(a.req.at));
    return d > kJoinStale && d < _kClockOff;
  }

  /// 打开会议软件。[Way.both] 先回复「参加」。
  Future<void> _open(Act a, DayEvent d, Way way) async {
    final e = d.raw, url = e.joinUrl!, app = meetingApp(url);
    final steps = joinSteps(app, reply: way.replies), at = steps.length - 2;
    Future<void> say(EActSt st, Say w, int step) =>
        a.put(st, title: w.title, text: w.text, step: step, steps: steps);

    var note = '';
    if (way.replies) {
      await say(EActSt.running, replyingSay(e, yes: true), 0);
      note = replyNote(await _accept(d.id));
    }
    await say(EActSt.running, openingSay(app), at);
    // 「一键入会」这条链只记背夹上按出来的。
    void mark(bool ok, String? s) {
      if (a.fromPhone || a.req.run != ERun.dingJoin) return;
      k.trace(TraceName.joinOpen, ok: ok, a: isDingLink(url) ? 1 : 2, s: s);
    }

    final tip = noteSay(e, app);
    final EActSt st;
    try {
      st = await k.acts.openOnPhone(url, title: tip.title, text: tip.text);
    } on BrainError catch (err) {
      mark(false, err.code);
      throw await _failed(
        a,
        d,
        way,
        BrainError('$note${err.text}', fix: err.fix, arg: err.arg, code: err.code),
      );
    }
    mark(true, a.req.actId);
    final shown = st == EActSt.handedOff;
    // 先存盘再报：会议软件一打开，这个 App 就退到后台了，随时可能被停住。
    await _settle(a, d, shown ? Stand.opened : Stand.tap, way, why: note);
    await say(st, shown ? openedSay(app, note) : tapSay(note), shown ? at + 1 : at);
    if (_canAsk(e)) _watch(d.id);
  }

  /// 「参加并入会」里回复那一半。没回复成也照样打开会议。返回没成的原因，成了是 null。
  Future<String?> _accept(String ev) async {
    try {
      await k.agenda.reply(ev, Reply.accepted).timeout(_kReplyWait);
      return null;
    } on BrainError catch (e) {
      return e.text;
    } on TimeoutException {
      return '钉钉一直没回音，过会儿去看一眼。';
    }
  }

  /// 只回复，不打开。回复发出去没有说不准的，agenda 会先查一遍，查不清就抛出来，这里不重发。
  Future<void> _answer(Act a, DayEvent d, Way way) async {
    final e = d.raw, yes = way != Way.decline, doing = replyingSay(e, yes: yes);
    // 只有一步也写明。不写的话，背夹会照入会那样摆出三步，看着像还要打开会议（固件 pn_act.c 的 fill_steps）。
    final steps = [way.label];
    await a.put(EActSt.running, title: doing.title, text: doing.text, step: 0, steps: steps);
    try {
      await k.agenda.reply(d.id, yes ? Reply.accepted : Reply.declined);
    } on BrainError catch (err) {
      throw await _failed(a, d, way, err);
    }
    await _settle(a, d, yes ? Stand.replied : Stand.refused, way);
    final done = repliedSay(e, yes: yes);
    await a.put(EActSt.success, title: done.title, text: done.text, step: 1, steps: steps);
  }

  /// 办完一步，记下来。办的工夫里手机上的数据被清空了，就什么都不留。
  Future<void> _settle(Act a, DayEvent d, Stand to, Way way, {String why = '', bool say = true}) async {
    if (_doing.remove(a) == null) return;
    if (!a.fromPhone && say) _note(d, to, way, why);
    final fresh = k.agenda.byId(d.id) ?? d, s = _seat(fresh);
    // 前面已经进会、回复过的，后来某一下没成，不把办成的盖掉。
    if (to == Stand.failed && s.byHand) return _plan();
    s
      ..settle(to, k.now(), by: way, why: why)
      ..act = a.req.actId
      ..onClip = !a.fromPhone
      ..card = a.req.cardId ?? '';
    _acts[d.id] = a;
    if (s.onClip && s.again(_showAt(fresh.raw))) s.nth++;
    await _keep();
    _plan();
  }

  /// 没办成。[err] 原样还回去，由 act 写到背夹上；「今天」的卡上也留一份。
  Future<BrainError> _failed(Act a, DayEvent d, Way way, BrainError err) async {
    // 要去填账号的，结果上带着按钮，那一句由背夹连按钮一起写进对话（固件 pn_act.c 的 to_talk）。
    final say = err.fix != Fix.configure;
    await _settle(a, d, err.maybeDone ? Stand.unsure : Stand.failed, way, why: err.text, say: say);
    return err;
  }

  /* ================= 他进会了没有 ================= */

  /// 名单只有钉钉自己的会查得到，还要连了「视频会议」那一项。
  bool _canAsk(CalEvent e) => e.source == kDing && k.hub.meeting != null;

  void _watch(String ev) {
    _unwatch(ev);
    _looks[ev] = [for (final t in kRosterLooks) Timer(t, () => unawaited(_look(ev)))];
  }

  void _unwatch(String ev) {
    for (final t in _looks.remove(ev) ?? const <Timer>[]) {
      t.cancel();
    }
  }

  /// 打开了、还不知道进没进去的，都看一眼。[act] 给了就只看那一个动作的；[gap] 以内刚看过的先不看。
  void _lookAll({String? act, Duration gap = Duration.zero}) {
    for (final s in _book.seats.values) {
      if (s.act.isEmpty || (act ?? s.act) != s.act) continue;
      final ago = k.now().difference(_asked[s.ev] ?? fromSec(0));
      if (s.pending && (ago.isNegative || ago >= gap)) unawaited(_look(s.ev));
      // 早就查到了，背夹还来问：那一句没送到。
      if (act != null && s.at == Stand.inside) unawaited(_tellInside(s));
    }
  }

  /// 查一次。查不到就当不知道：写着的「已在钉钉打开」没有说错，不用改。
  Future<void> _look(String ev) async {
    final d = k.agenda.byId(ev), was = _book.seats[ev], now = k.now();
    if (d == null || was == null || !_canAsk(d.raw) || !now.isBefore(d.raw.end) || !_asking.add(ev)) return;
    _asked[ev] = now;
    final chain = was.onClip && was.way == Way.open, start = was.start;
    bool? yes;
    try {
      yes = await k.svc(
        TraceName.joinIn,
        () => k.hub.meeting!.amIn(d.raw).timeout(_kLookMax),
        s: was.act.isEmpty ? null : was.act,
        ok: (r) => r == null || !chain ? null : (a: null, b: r ? 1 : 0, c: null),
      );
    } on Object {
      // 见上。
    }
    _asking.remove(ev);
    final s = _book.seats[ev];
    // 查的工夫里改了期、清空了，或者他已经另外拍了板，这个回答就不作数。
    if (yes != true || s == null || s.start != start || !(s.pending || s.at == Stand.wait)) return;
    s.settle(Stand.inside, k.now());
    _unwatch(ev);
    await _keep();
    _plan();
    if (s.act.isNotEmpty) await _tellInside(s);
  }

  Future<void> _tellInside(Seat s) async {
    final e = k.agenda.byId(s.ev)?.raw, url = e?.joinUrl;
    if (e == null || url == null) return;
    final app = meetingApp(url), w = insideSay(e, app), steps = joinSteps(app, reply: s.way.replies);
    final a = _acts[s.ev];
    if (a != null && a.req.actId == s.act) {
      return a.put(EActSt.success, title: w.title, text: w.text, step: steps.length, steps: steps);
    }
    // App 重启过，那个动作已经不在手上了，直接告诉背夹。
    if (!s.onClip) return;
    try {
      await k.clip.call(
        ActPutReq(
          actId: s.act,
          cardId: s.card.isEmpty ? null : s.card,
          run: s.way.run,
          st: EActSt.success,
          title: w.title,
          text: w.text,
          step: steps.length,
          steps: steps,
        ),
      );
    } on BrainError {
      // 没连着就算了，背夹上写的「已在钉钉打开」没有说错。
    }
  }

  /* ================= 存盘 ================= */

  /// 没变就不写。没存住会抛。
  Future<void> _save() async {
    final j = _book.toJson(), text = jsonEncode(j);
    if (text == _saved) return;
    _saved = text;
    final w = k.store.putJson(kJoinFile, j);
    _writing = w.catchError((Object _) {});
    try {
      await w;
    } on Object {
      // 盘上还是旧的，下次不管变没变都再写一遍。
      if (_saved == text) _saved = '';
      rethrow;
    }
  }

  /// 没存住也接着办：内存里是对的，下次变了会整份重写。
  Future<void> _keep() async {
    try {
      await _save();
    } on Object {
      // 见上。
    }
  }
}

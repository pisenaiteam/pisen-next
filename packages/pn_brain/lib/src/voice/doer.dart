/// 听懂以后真正去办的地方。能办什么全写死在这里，大模型只能从里面挑。
///
/// 花钱和对外承诺的（叫车、取消已经叫上的车、回复参加）只走到「等你确认」，由用户在背夹或手机上按下那颗按钮，
/// 才会变成一次带 confirmed 的 act_do。这里一处也不直接下单。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show Reply;

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'entry.dart';
import 'follow.dart';
import 'intent.dart';
import 'limits.dart';
import 'match.dart';
import 'rules.dart';
import 'when.dart';

/// 没听懂时教他怎么说（docs/08 §6 定的原话）。
const kCanSay = '可以说：打车、比价、亮出名片、问日程、记个待办。';

const kUnclear = Answer.fail('没听清', kCanSay, err: 'unclear');

/// 不管哪里出了错，背夹都得等到一句话。
const kBroke = Answer.fail('手机上出了点问题', '再说一遍。还不行，把 App 关掉重开。', err: 'app');

/// 念清单时最多念几条，再多两行也放不下（调研 01：结果卡正文只显示两行，全文在手机上）。
const _kList = 4;

/// 叫车、入会、回复之前，离开始还有多久算「现在」。调研 01：提前 5 分钟就能加入。
const _kJoinSoon = Duration(minutes: 5);

/// 说「进会」时，开始时间在这以内的直接开，再晚的先问一声。待样机定。
const _kJoinAhead = Duration(minutes: 15);

/// 「下一场」：开了不到这么久的还算，人可能正迟到。待样机定。
const _kJustBegan = Duration(minutes: 15);

/// 一次只有一辆车，这几颗按钮说的都是它。
const _car = {ERun.rideOrder, ERun.rideOpen, ERun.rideCancel};

ClipButton _toPhone(String label, String arg) => ClipButton(label: label, run: ERun.openPhone, arg: arg);

/// 别的模块、外部服务没办成，换成给用户看的一张卡。
Answer failOf(BrainError e, {String kicker = ''}) {
  final at = e.text.indexOf(RegExp('[。！？]'));
  final short = at > 0 && at <= 20;
  return Answer.fail(
    // 「说的是哪一条？」的问号留着，去掉就不像在问了。
    short ? e.text.substring(0, e.text[at] == '？' ? at + 1 : at) : '没办成',
    (short ? e.text.substring(at + 1) : e.text).trim(),
    kicker: kicker,
    buttons: [if (e.fix == Fix.configure && (e.arg ?? '').isNotEmpty) _toPhone('去手机上填', 'setup:${e.arg}')],
    err: e.code ?? '',
    unsure: e.maybeDone,
  );
}

class Doer {
  Doer(this.k, this.book);
  final Kernel k;
  final TalkBook book;

  /// 一句话里的几件事：先按说的先后办掉不用确认的，要确认的留到最后一起问。
  Future<Answer> run(Entry e, List<Intent> list, Scene s) async {
    bool asks(Intent i) => i is CallRide || i is DropRide || i is ReplyMeet;
    final out = <Answer>[];
    for (final (n, i) in [...list.where((i) => !asks(i)), ...list.where(asks)].indexed) {
      Answer a;
      try {
        a = await _one(e, n, i, s);
      } on BrainError catch (err) {
        a = failOf(err);
      } on Object {
        // 一件出错不耽误别的，前面办好的也还能撤。
        a = kBroke;
      }
      out.add(a);
    }
    return _merge(out);
  }

  Future<Answer> _one(Entry e, int n, Intent i, Scene s) async => switch (i) {
    AskAgenda(:final span, :final eventId) => span == null ? _next(s, eventId) : _agenda(span, s),
    AskTodos(:final span) => _todos(span, s),
    AddTodo() => _add(e, n, i, s),
    ChangeTodo() => _change(e, i, s),
    FinishTodo(:final which) => _finish(e, which, s),
    CallRide() => _ride(e, n, i, s),
    DropRide() => _dropRide(),
    AskRide() => _whereCar(),
    AskPrice() => _price(e, i, s),
    ShowBadge() => _badge(e),
    StartRec() => _startRec(e, s),
    StopRec() => _stopRec(),
    JoinMeet(:final eventId) => _join(eventId, s),
    ReplyMeet(:final yes, :final eventId) => _reply(yes, eventId, s),
    SaveMemo(:final text) => memo(e, text),
    CallBack(:final who) => _callBack(who, s),
    SmallTalk(:final text) => _talk(text),
    Help() => const Answer(head: '可以这样说', body: '打车、比价、亮出名片、问日程、记个待办。'),
    Nothing() => _never(e),
    Agree() => _agree(e, s),
    Unclear() => kUnclear,
  };

  /* ---------------- 「算了」「好的」 ---------------- */

  /// 眼前正等着他按确认的那一条。
  Entry? get _asking => book.all.where((x) => x.st == TalkSt.needConfirm).firstOrNull;

  /// 「算了」：等着确认的那件不办了。
  Future<Answer> _never(Entry e) async {
    final ask = _asking;
    if (ask == null) return const Answer(head: '好', body: '有事再按住说。');
    // 问的就是「取消这趟车？」，再说一声「取消」是催着办，不是算了。
    final word = tidy(e.heard).replaceAll(RegExp('[了啦]'), '');
    if (ask.buttons.any((b) => b.run != null && b.label.contains(word))) return _nudge(_again(ask));
    // 估过价还没叫的，连那份价格一起收掉：背夹叫车那一屏上还亮着「确认叫车」。
    final car = ask.buttons.any((b) => b.run == ERun.rideOrder || b.run == ERun.rideOpen);
    if (car && k.ride.current?.st == ERideSt.estimate) return _dropRide();
    book.giveUp(ask);
    return const Answer(head: '好，先不办了', body: '有事再按住说。');
  }

  /// 「好的」「确认」：花钱和对外承诺的，嘴上说了不算（docs/08 §6），得按按钮。
  /// 把那颗按钮再递到他眼前，不然他会以为已经办了。
  Answer _agree(Entry e, Scene s) {
    if (_asking case final ask?) return _nudge(_again(ask));
    final r = s.ride;
    if (r?.st == ERideSt.estimate) return _nudge(_rideAsk(r!));
    return Answer(head: '好', body: '${e.heard.contains('确') ? '现在没有等你确认的。' : ''}有事再按住说。');
  }

  /// 同一件事换一张新的来问，旧的那张作废。
  Answer _again(Entry ask) {
    final a = Answer(
      kicker: ask.kicker,
      head: ask.head,
      body: ask.body,
      st: TalkSt.needConfirm,
      buttons: ask.buttons,
      also: ask.also,
    );
    book.giveUp(ask);
    return a;
  }

  Answer _nudge(Answer a) {
    final names = [
      for (final b in a.buttons)
        if (b.run != null) '「${b.label}」',
    ];
    final nudge = '还没办，要按一下${names.join('或')}。';
    return Answer(
      kicker: a.kicker,
      head: a.head,
      // 连说两次「好的」，这句话只留一遍。
      body: '$nudge${a.body.replaceFirst(nudge, '')}',
      st: a.st,
      buttons: a.buttons,
      also: a.also,
    );
  }

  /// 换了车型又估一次价、先说参加又说不参加：上一张等着按的作废。
  /// 不然手机上留着两颗「确认」，说的是同一件事，价钱还不一样。
  void onlyLatest(Entry e) => _giveUp(
    (a) => e.buttons.any(
      (b) => b.run != null && (a.arg == b.arg || _car.contains(a.run) && _car.contains(b.run)),
    ),
    but: e,
  );

  void _giveUp(bool Function(ClipButton b) about, {Entry? but}) {
    for (final x in book.all) {
      if (x == but || x.st != TalkSt.needConfirm) continue;
      if (x.buttons.any((b) => b.run != null && about(b))) book.giveUp(x);
    }
  }

  /// 上一句在说什么。和眼前开着哪一屏一样，记在这一条上：再办一次、App 重启以后，接的还是当时那一句。
  void lookBack(Entry e) {
    if (e.page == kPricePage) e.topic = kFlights;
    final last = book.before(e);
    if (last == null) return;
    if (e.topic.isEmpty && const {kAgenda, kTodos, kFlights}.contains(last.kicker)) e.topic = last.kicker;
    // 刚估完价、正等着他按的：「晚十分钟再叫」说的就是这辆车。
    if (last.st == TalkSt.needConfirm) {
      e.actId ??= last.buttons.where((b) => _car.contains(b.run)).firstOrNull?.arg;
    }
  }

  /// 动手之前先把怎么撤存好：原来什么样，改完就看不到了；App 在这时被杀，重启后也照着它查办没办成。
  Future<Undo> _before(Entry e, Undo u) async {
    e.undo = [...e.undo, u];
    await book.save();
    return u;
  }

  /* ---------------- 问 ---------------- */

  /// 回复过不参加的会不算他的日程。
  Iterable<DayEvent> _going(Scene s) => s.events.where((e) => e.raw.myReply != Reply.declined);

  /// 下一件，或者 [id] 那一场。
  Answer _next(Scene s, [String? id]) {
    final now = s.now;
    final ahead = _going(s).where((e) => !e.raw.allDay && e.raw.end.isAfter(now)).toList();
    final e =
        s.events.where((e) => e.id == id).firstOrNull ??
        ahead.where((e) => e.raw.start.isAfter(now.subtract(_kJustBegan))).firstOrNull ??
        ahead.firstOrNull;
    if (e == null) {
      return _noCalendar() ?? const Answer(kicker: kAgenda, head: '后面没有日程了', record: ERecKind.chat);
    }
    final r = e.raw, wait = r.start.difference(now);
    final soon = wait <= _kJoinSoon;
    return Answer(
      kicker: kAgenda,
      head:
          '${!r.allDay && fmtDay(r.start, now) == '今天' ? fmtClock(r.start) : fmtWhen(r.start, now, allDay: r.allDay)} · ${r.title}',
      body: [
        if (r.allDay)
          '全天。'
        else if (wait <= Duration.zero)
          '已经开始 ${fmtSpan(-wait)}了。'
        else
          '还有 ${fmtSpan(wait)}。',
        if (soon && e.canJoin) '现在就能加入。' else if (e.hint.isNotEmpty) ended(e.hint),
        if (r.place.isNotEmpty) '地点：${ended(r.place)}',
      ].join(),
      buttons: [if (soon && e.canJoin) ClipButton(label: '加入会议', run: ERun.dingJoin, arg: e.id)],
      link: _toPhone('看日程', 'event:${e.id}'),
      record: ERecKind.chat,
    );
  }

  Answer _agenda(Span span, Scene s) {
    final now = s.now, name = span.name;
    final all = _going(
      s,
    ).where((e) => e.raw.start.isBefore(span.to) && e.raw.end.isAfter(span.from)).toList();
    final left = all.where((e) => e.raw.end.isAfter(now)).toList();
    if (left.isEmpty) {
      return (all.isEmpty ? _noCalendar() : null) ??
          Answer(kicker: kAgenda, head: all.isEmpty ? '$name没有日程' : '$name的都结束了', record: ERecKind.chat);
    }
    final oneDay = span.to.difference(span.from) <= const Duration(days: 1);
    String at(DayEvent e) => e.raw.allDay
        ? (oneDay ? '全天' : fmtDay(e.raw.start, now))
        : (oneDay ? fmtClock(e.raw.start) : fmtWhen(e.raw.start, now));
    if (left.length == 1) {
      final e = left.single;
      return Answer(
        kicker: kAgenda,
        head: '${at(e)} · ${e.raw.title}',
        body: '$name就这一件。${e.raw.place.isEmpty ? '' : '地点：${ended(e.raw.place)}'}',
        link: _toPhone('看日程', 'event:${e.id}'),
        record: ERecKind.chat,
      );
    }
    return Answer(
      kicker: kAgenda,
      head: '$name${all.length > left.length ? '还' : ''}有 ${left.length} 件',
      body: _few([for (final e in left) '${at(e)} ${e.raw.title}']),
      record: ERecKind.chat,
    );
  }

  Answer? _noCalendar() => k.agenda.events.value.isNotEmpty || k.hub.calendar != null
      ? null
      : Answer(
          kicker: kAgenda,
          head: '日程是空的',
          body: '在手机上连好钉钉或手机日历，就能问「明天有什么会」。',
          buttons: [_toPhone('去手机上连', 'setup:dingtalk')],
        );

  Answer _todos(Span? span, Scene s) {
    final now = s.now;
    DateTime? due(Todo t) => fromSecOrNull(t.due);
    final hit = [
      for (final t in s.todos)
        if (span == null ||
            // 今天要做的里面，也算上过了期还没做的。
            (due(t)?.isBefore(span.to) ?? false) && (!due(t)!.isBefore(span.from) || !span.from.isAfter(now)))
          t,
    ];
    final name = span?.name ?? '';
    if (hit.isEmpty) {
      return Answer(kicker: kTodos, head: name.isEmpty ? '没有要做的了' : '$name没有待办', record: ERecKind.chat);
    }
    String one(Todo t) {
      final d = due(t);
      return d == null ? t.title : '${t.title}（${fmtWhen(d, now, allDay: t.allDay == true)}）';
    }

    return Answer(
      kicker: kTodos,
      head: '$name还有 ${hit.length} 件没做',
      body: _few([for (final t in hit) one(t)]),
      link: hit.length == 1 ? _toPhone('看待办', 'todo:${hit.single.id}') : null,
      record: ERecKind.chat,
    );
  }

  Answer _talk(String text) {
    // 第一句短就当标题，大字看一眼就够。
    final at = text.indexOf(RegExp('[。！？!?]'));
    final short = at > 0 && at < 16 ? text.substring(0, at) : '';
    return Answer(
      kicker: '回答',
      head: short,
      body: short.isEmpty ? text : text.substring(at + 1).trim(),
      record: ERecKind.chat,
    );
  }

  /* ---------------- 待办 ---------------- */

  Future<Answer> _add(Entry e, int n, AddTodo i, Scene s) =>
      _newTodo(e, n, i.title, i.time, s, important: i.important);

  Future<Answer> _newTodo(
    Entry e,
    int n,
    String title,
    When? w,
    Scene s, {
    bool important = false,
    String why = '',
  }) async {
    // 编号从这句话的编号算出来：同一句话重来一次，还是同一条待办。
    final id = shortId('td', '${e.id}/$n');
    final undo = await _before(e, Undo(UndoKind.dropTodo, id: id));
    final gone = _gone(w, s.now), when = gone ? null : w;
    final t = await k.todos.add(
      TodoDraft(
        cut(title, Lim.titleMax),
        due: when?.at,
        allDay: when?.allDay ?? false,
        remindAt: when?.remindAt,
        important: important,
        repeat: when?.repeat ?? ERepeat.none,
      ),
      id: id,
      src: const TodoSrc(type: ESrcType.voice),
    );
    return Answer(
      kicker: '已加待办',
      head: t.title,
      body: gone ? '说的是${w!.say(s.now)}，已经过了。先记成没有时间的。' : '$why${_timeText(w, t.id, s.now)}',
      link: _toPhone('看待办', 'todo:${t.id}'),
      undo: [undo],
      todoId: t.id,
    );
  }

  /// 没连手机时说的，连上后才办：当时的「半小时后」这会儿已经过了。
  bool _gone(When? w, DateTime now) {
    final at = w?.at;
    if (at == null) return false;
    return at.isBefore(
      w!.allDay ? DateTime(now.year, now.month, now.day) : now.subtract(const Duration(minutes: 1)),
    );
  }

  /// 「听懂成了什么时间」一定要说出来，听错了才发现得了。
  String _timeText(When? w, String id, DateTime now) {
    if (w == null) return '没说时间，先放在「随时」。';
    if (w.at == null) return '${w.note}。先记成没有时间的。';
    final early = w.remindAt;
    final when = w.allDay && w.repeat == ERepeat.none
        ? _dayText(w.say(now), id, now)
        : early == null
        ? '${w.say(now)} 提醒你。'
        : '${w.say(now)}，${fmtWhen(early, now)} 提醒你。';
    return w.note.isEmpty ? when : '$when${ended(w.note)}';
  }

  /// 只说了哪天：待办模块挑了几点提醒，以它存下来的为准。今天那个点已经过了就不响，得让他知道。
  String _dayText(String day, String id, DateTime now) {
    final ring = fromSecOrNull(k.todos.byId(id)?.remindAt);
    if (ring == null) return '记在$day。没说几点，到时候不响；要响就再说个钟点。';
    return '记在$day，${fmtDay(ring, now) == day ? fmtClock(ring) : fmtWhen(ring, now)} 提醒你。';
  }

  /// 说的是哪一条。找不着、好几条都像，抛错让他说清楚，不替他挑。
  Todo _which(Which w, Entry e, Scene s) {
    if (w.isHere) {
      final just = book.all
          .where((x) => x != e && x.touched.isNotEmpty && e.at.difference(x.at).abs() <= kJustNow)
          .firstOrNull;
      final t = k.todos.byId(s.todoId ?? '') ?? k.todos.byId(just?.touched ?? '');
      if (t != null && t.state != ETodoState.deleted) return t;
      throw const BrainError('说的是哪一条？说全一点，比如「把交报告改到明天九点」。', code: 'which_todo');
    }
    final hit = alike(w.words, s.todos, (t) => t.title);
    if (hit.length == 1) return hit.single;
    if (hit.length > 1) {
      throw BrainError(
        '有 ${hit.length} 条都像。${_few([for (final t in hit) t.title])}。说全一点是哪一条。',
        code: 'which_todo',
      );
    }
    if (alike(w.words, s.events, (d) => d.raw.title).isNotEmpty || RegExp('会议?\$').hasMatch(w.words)) {
      throw const BrainError('日程在这里改不了。去钉钉或手机日历里改，改完会自动同步过来。', code: 'is_event');
    }
    throw BrainError('没找到这条待办。没做完的里面没有像「${cut(w.words, 60)}」的。', code: 'no_todo');
  }

  Future<Answer> _change(Entry e, ChangeTodo i, Scene s) async {
    final now = s.now, to = i.time;
    if (to != null && to.at == null) return Answer.fail('时间没听准', '${to.note}。', err: 'bad_time');
    if (_gone(to, now)) return Answer.fail('说的时间已经过了', '${to!.say(now)} 已经过了。再说一个以后的时间。', err: 'bad_time');
    final Todo t;
    try {
      t = _which(i.which, e, s);
    } on BrainError catch (err) {
      // 「十分钟后再提醒我」，眼前没有待办也没有刚加的：到点响一下就是他要的。
      if (err.code != 'which_todo' || !i.which.isHere || !i.later || to == null) rethrow;
      return _newTodo(e, 0, '到点提醒', to, s);
    }
    final old = draftOf(t), due = old.due;
    // 「改到五点」没说哪天：记在明天的就是明天五点，不是今天的。
    final w = to?.on(due != null && due.isAfter(now) ? due : now, now);
    final undo = await _before(e, Undo(UndoKind.restoreTodo, id: t.id, data: t.toJson()));
    Answer done(String kicker, String title, String body) => Answer(
      kicker: kicker,
      head: title,
      body: body,
      link: _toPhone('看待办', 'todo:${t.id}'),
      undo: [undo],
      todoId: t.id,
    );

    if (i.title.isNotEmpty) {
      final title = cut(i.title, Lim.titleMax);
      await k.todos.edit(t.id, _with(old, title: title));
      return done('改好了', title, due == null ? '' : '${fmtWhen(due, now, allDay: old.allDay)}，时间没变。');
    }

    final timed = due != null && !old.allDay;
    final DateTime said;
    var allDay = w?.allDay ?? false;
    if (i.by case final by?) {
      // 「推迟一小时」从原来的时间算，已经过了就从现在算。只有日子的推几天还是只有日子，推几小时从早上九点算。
      allDay = old.allDay && by.inMinutes % Duration.minutesPerDay == 0;
      final was = (by.isNegative ? null : fromSecOrNull(t.snoozeUntil)) ?? due ?? now;
      final from = old.allDay && !allDay ? DateTime(was.year, was.month, was.day, 9) : was;
      said = (from.isBefore(now) && !allDay ? now : from).add(by);
      if (by.isNegative && (due == null || _gone(When(at: said, allDay: allDay), now))) {
        return Answer.fail(
          due == null ? '这条没有时间，提前不了' : '再提前就过了',
          due == null ? '可以说「改到明天九点」。' : '现在记的是${fmtWhen(due, now, allDay: old.allDay)}。再说一个以后的时间。',
          err: 'bad_time',
        );
      }
    } else if (w?.at case final at?) {
      said = at;
    } else {
      return Answer.fail('没听出要改成什么', '可以说「改到明天九点」「推迟一小时」。', err: 'bad_change');
    }
    var at = said;
    if (allDay && timed) {
      // 原来三点的，「改到明天」是明天三点。
      at = DateTime(at.year, at.month, at.day, due.hour, due.minute);
      allDay = false;
    }
    if (i.later && timed && !allDay) {
      await k.todos.later(t.id, at);
    } else {
      final repeat = w == null || w.repeat == ERepeat.none ? old.repeat : w.repeat;
      await k.todos.edit(t.id, _with(old, due: at, allDay: allDay, remindAt: w?.remindAt, repeat: repeat));
    }
    final text = '${w?.about ?? false ? '大概' : ''}${fmtWhen(at, now, allDay: allDay)}';
    final note = w == null || w.note.isEmpty ? '' : ended(w.note);
    return done(
      i.later ? '已推迟' : '改好了',
      t.title,
      '${allDay ? _dayText(text, t.id, now) : '$text 提醒你。'}$note',
    );
  }

  TodoDraft _with(
    TodoDraft d, {
    String? title,
    DateTime? due,
    bool? allDay,
    DateTime? remindAt,
    ERepeat? repeat,
  }) => TodoDraft(
    title ?? d.title,
    note: d.note,
    due: due ?? d.due,
    allDay: allDay ?? d.allDay,
    // 换了时间，原来「提前十分钟」算出来的那个时刻就不作数了。
    remindAt: due == null ? d.remindAt : remindAt,
    important: d.important,
    repeat: repeat ?? d.repeat,
  );

  Future<Answer> _finish(Entry e, Which which, Scene s) async {
    final t = _which(which, e, s);
    final undo = await _before(e, Undo(UndoKind.reopenTodo, id: t.id));
    await k.todos.setDone(t.id, true);
    return Answer(kicker: '已完成', head: t.title, undo: [undo], todoId: t.id);
  }

  /* ---------------- 车、机票 ---------------- */

  Future<Answer> _ride(Entry e, int n, CallRide i, Scene s) async {
    final cur = k.ride.current;
    // 「改成专车」「晚十分钟再叫」：地方还是眼前那一单的。眼前没有车，光说「叫车」不沿用上一趟的地方。
    final same = i.dest.isEmpty && i.eventId == null;
    final old = same && i.product.isNotEmpty && cur?.st == ERideSt.estimate ? cur : s.ride;
    final dest = same ? old?.dest ?? '' : i.dest;
    final event = i.eventId ?? (same ? old?.eventId : null);
    final at = i.time?.at;
    // 说了时间却没听准：不能当成现在就叫。
    if (i.time?.bad != null) {
      return Answer.fail('没听准几点叫车', '${i.time!.note}。要现在就叫，说「叫个车去机场」这样就行。', err: 'bad_time');
    }
    if (at != null && (i.later || i.time!.allDay || at.isAfter(s.now.add(kRideNow)))) {
      // 眼前那份价格先收掉，到时候还要重新估。
      if (i.later && cur?.st == ERideSt.estimate) await _dropRide();
      // 滴滴没有预约，到点再叫（调研 01 §9.1 第 16 条）。
      final place = dest.isNotEmpty ? dest : k.agenda.byId(event ?? '')?.raw.place ?? '';
      return _newTodo(e, n, place.isEmpty ? '叫车' : '叫车去$place', i.time, s, why: '滴滴不能提前叫，到时候我提醒你。');
    }
    if (k.hub.ride == null) {
      return Answer.fail(
        '还没接上滴滴',
        '去手机上填一下，就能说句话叫车。',
        buttons: [_toPhone('去手机上填', 'setup:didi')],
        err: 'notConfigured',
      );
    }
    // 换了地方，选过的专车还是专车。
    final product = i.product.isNotEmpty ? i.product : s.ride?.product;
    final said = await k.ride.estimate(
      eventId: event ?? (dest.isEmpty ? s.eventId : null),
      dest: dest.isEmpty ? null : dest,
      product: product,
    );
    final r = k.ride.current;
    // 没估出新的来：同名的地方有好几处、要去手机上挑。这时叫车模块手里还是上一次那份价格，拿出来就叫去错的地方了。
    if (r == null || r.st != ERideSt.estimate || r.actId == cur?.actId) return _said('打车', said);
    return _rideAsk(r);
  }

  /// 估好价了，等他按。
  Answer _rideAsk(RideInfo r) {
    final pickup = r.pickup ?? '', dest = r.dest ?? '', sec = r.routeS ?? 0;
    return Answer(
      kicker: '打车 · 等你确认',
      head: [r.product ?? '滴滴', r.priceText ?? ''].where((x) => x.isNotEmpty).join(' · '),
      body: [
        if (dest.isNotEmpty) '去$dest',
        if (sec > 0) '路上约 ${fmtSpan(Duration(seconds: sec))}',
        if (pickup.isNotEmpty) '上车点：$pickup',
      ].join(' · '),
      st: TalkSt.needConfirm,
      buttons: [
        // 开了「在背夹上直接叫车」才能下单，不然只能把人送到手机滴滴里去按（docs/02 的 ride.direct）。
        r.direct == true
            ? ClipButton(label: '确认叫车', run: ERun.rideOrder, arg: r.actId)
            : ClipButton(label: '去手机滴滴确认', run: ERun.rideOpen, arg: r.actId),
        const ClipButton(label: '先不叫'),
      ],
    );
  }

  /// 「车到哪了」：手上这份可能是半分钟前的，先去滴滴看一眼。
  Future<Answer> _whereCar() async {
    final was = k.ride.current;
    const none = Answer(kicker: '打车', head: '现在没有在叫的车');
    if (was == null) return none;
    // 「多少钱」：价钱就在这张上，顺手也能按。
    if (was.st == ERideSt.estimate) return _rideAsk(was);
    if (!kPlaced.contains(was.st) && was.st != ERideSt.trip && was.st != ERideSt.phone) return none;
    final look = await k.acts.run(ERun.rideCheck, ref: was.actId, arg: was.actId);
    final r = k.ride.current ?? was, eta = r.etaMin;
    final ok = look.st != EActSt.failed;
    return Answer(
      kicker: '打车',
      head: switch (r.st) {
        ERideSt.submit => '正在下单',
        ERideSt.match => '正在找司机',
        ERideSt.called => eta == null ? '司机在路上' : '司机 $eta 分钟到',
        ERideSt.arrived => '司机到了',
        ERideSt.trip => '已经上车了',
        ERideSt.pay => '已经到了',
        ERideSt.phone => '等你在滴滴里点「呼叫」',
        ERideSt.unknown => '不确定叫到车没有',
        _ => '滴滴里没有这一单了',
      },
      body: ok ? look.text : '这是刚才看到的。${look.text}',
    );
  }

  /// 「改成专车」：刚估过价、还没下单，说的就是那一单。平常这么说听不出在改什么，所以不放进规则表。
  List<Intent>? otherCar(String heard) {
    if (k.ride.current?.st != ERideSt.estimate) return null;
    final m = RegExp('^(?:改成?|换成?|改坐|还是|要)(?:一?[个辆])?(快车|专车)\$').firstMatch(tidy(heard));
    return m == null ? null : [CallRide(product: m[1]!)];
  }

  Future<Answer> _dropRide() async {
    final r = k.ride.current;
    if (r == null || r.st == ERideSt.none || r.st == ERideSt.cancelled) {
      return const Answer(kicker: '打车', head: '现在没有在叫的车');
    }
    Answer sure() {
      final now = k.ride.current ?? r, fee = now.cancelFee ?? '';
      return Answer(
        kicker: '打车 · 等你确认',
        head: '取消这趟车？',
        body: fee.isNotEmpty
            ? '司机已经接单。${ended(fee)}'
            : now.st == ERideSt.match
            ? '还没有司机接单，取消以后不会再找。'
            : '司机接单以后再取消，可能要付钱。',
        st: TalkSt.needConfirm,
        buttons: [
          ClipButton(label: '确认取消', run: ERun.rideCancel, arg: now.actId),
          const ClipButton(label: '先不取消'),
        ],
      );
    }

    if (kPlaced.contains(r.st)) return sure();
    // 只是估过价，没有单子要取消，收掉就行；已经上车的，叫车模块会说明白。都不花钱，所以直接算确认过：
    // 不带的话 act 模块会反问「要取消这辆车吗」，那是问已经叫上的车。
    final done = await k.acts.run(ERun.rideCancel, ref: r.actId, arg: r.actId, confirmed: true);
    switch (done.st) {
      // 就这几秒里在别处下了单，还是要问。
      case EActSt.needConfirm:
        return sure();
      case EActSt.failed:
        return _said('打车', done.text, ok: false);
      case EActSt.unknown:
        return Answer.fail('说不准取消了没有', done.text, kicker: '打车', err: 'act_unknown', unsure: true);
      default:
        _giveUp((b) => _car.contains(b.run));
        return Answer(kicker: '打车', head: '好，先不叫了', body: done.text);
    }
  }

  Future<Answer> _price(Entry e, AskPrice i, Scene s) async {
    if (k.hub.flights.isEmpty) {
      return Answer.fail(
        '还没接上比价',
        '去手机上填一下，就能说句话比机票。',
        buttons: [_toPhone('去手机上填', 'setup:tuniu')],
        err: 'notConfigured',
      );
    }
    final here = i.eventId ?? (i.to.isEmpty ? s.eventId : null);
    // 「后天的呢」「只看直飞」：没说到的照上一次问的来。眼前换了一场日程的，说的是这一场，不接上一次。
    final prev = i.more ? e.flight ?? book.before(e)?.flight : null;
    final last = here == null || here == prev?.eventId ? prev : null;
    final event = here ?? (i.to.isEmpty ? last?.eventId : null);
    final asked = e.flight = Asked(
      to: i.to.isEmpty && event == null ? last?.to ?? '' : i.to,
      eventId: event,
      day: i.day ?? last?.day,
      direct: i.direct ?? last?.direct,
    );
    final String said;
    try {
      // 去哪、哪天都没有也照问：比价模块会接着背夹上开着的那份，或者挑最近一场要出远门的日程；都没有，它会说怎么问。
      said = await k.price.query(
        eventId: event,
        to: asked.to.isEmpty ? null : asked.to,
        day: asked.day,
        directOnly: asked.direct,
      );
    } on BrainError catch (err) {
      return failOf(err, kicker: kFlights);
    }
    // 出发城市带不过去，比价模块按他人在哪、常住哪算。他说的不是常住的那个，就得提醒他看一眼。
    final from = i.from, usual = from.isEmpty || k.prefs.value.homeCity.startsWith(from);
    return _said(kFlights, usual ? said : '${ended(said)}出发城市我是按你人在哪算的，看一眼是不是从$from走。');
  }

  /// 叫车、比价模块给的是一整句话：第一小句当标题。
  Answer _said(String kicker, String text, {bool ok = true}) {
    final at = text.indexOf(RegExp('[。，]')), short = at > 0 && at <= 24;
    final head = short ? text.substring(0, at) : text, body = short ? text.substring(at + 1).trim() : '';
    return ok
        ? Answer(kicker: kicker, head: head, body: body)
        : Answer.fail(head, body, kicker: kicker, err: 'act_failed');
  }

  /* ---------------- 名片、录音、闪记 ---------------- */

  Answer _badge(Entry e) {
    if (k.clip.state != null && k.clip.state!.revs.badge == 0) {
      return Answer.fail('还没有名片', '先在 App 里做一张名片。', buttons: [_toPhone('去手机上做', 'badge')], err: 'no_badge');
    }
    const body = '对方用手机扫码或碰一碰背夹，就能打开你的名片。';
    if (e.fromClip) {
      return const Answer(
        kicker: '名片',
        head: '名片亮出来了',
        body: body,
        auto: ClipAction(type: EActionType.badge),
      );
    }
    // 协议里没有「让背夹翻到名片页」，手机上问的就在手机上打开。
    return Answer(
      kicker: '名片',
      head: '名片在手机上打开',
      body: '要亮在背夹上，按一下背夹的右键。',
      buttons: [_toPhone('打开名片', 'badge')],
    );
  }

  Future<Answer> _startRec(Entry e, Scene s) async {
    if (k.records.live != null) return const Answer(kicker: '录音', head: '已经在录了', body: '要停就按一下背夹的左键。');
    final event = k.agenda.around(s.now);
    await k.records.start(title: event?.raw.title, eventId: event?.id);
    final undo = await _before(e, Undo(UndoKind.stopRec, id: k.records.live?.id ?? ''));
    return Answer(
      kicker: '录音',
      head: '开始录音了',
      body: '${event == null ? '' : '${event.raw.title}。'}要停就按一下背夹的左键。',
      undo: [undo],
    );
  }

  Future<Answer> _stopRec() async {
    if (k.records.live == null) return const Answer(kicker: '录音', head: '现在没在录');
    await k.records.stop();
    return const Answer(kicker: '录音', head: '录音停了', body: '正在整理，好了在「记录」里看。');
  }

  /// 存一条闪记。背夹照 ai_put.record 自己也会加一条，rec 模块会把两份合成一条，编号用这里的。
  Future<Answer> memo(Entry e, String text) async {
    final undo = await _before(e, Undo(UndoKind.dropMemo, id: _keepId(e, ERecKind.memo)));
    final head = _short(text);
    await k.records.save(_rec(e, ERecKind.memo, head, text), body: text);
    return Answer(kicker: '记好了', head: head, body: text, undo: [undo], record: ERecKind.memo);
  }

  /// 问过的话也在「记录」里留一条：标题是问的，正文是答的（H03）。
  Future<void> keepChat(Entry e) async {
    // 和背夹自己存的那份一样的截法：rec 模块靠「开头一样」认出是同一条（pn_ai_card.c 的 pn_ai_keep）。
    final answer = [cut(e.head, 96), e.body].where((x) => x.isNotEmpty).join('。');
    _keepId(e, ERecKind.chat);
    await k.records.save(_rec(e, ERecKind.chat, e.heard, answer), body: answer);
  }

  RecItem _rec(Entry e, ERecKind kind, String title, String line) => RecItem(
    id: e.keepId,
    kind: kind,
    title: cut(title, Lim.titleMax),
    start: toSec(e.at),
    clock: true,
    durMs: e.ms,
    state: ERecState.ready,
    audio: EAudioWhere.none,
    line: cut(line, Lim.lineMax),
  );

  /// 记录的编号有固定写法（docs/07 §16），带时间，列表按它排得出先后。只起一次，存在条目里。
  String _keepId(Entry e, ERecKind kind) {
    String two(int v) => '$v'.padLeft(2, '0');
    final t = e.at;
    if (e.keepId.isEmpty) {
      e.keepId =
          '${kind == ERecKind.memo ? 'm' : 'c'}${two(t.year % 100)}${two(t.month)}${two(t.day)}'
          '-${two(t.hour)}${two(t.minute)}-${hexEncode(randomBytes(2))}';
    }
    return e.keepId;
  }

  /* ---------------- 会、电话 ---------------- */

  /// 没说是哪场：眼前那场，再是正在开的，再是下一场。
  DayEvent? _meeting(String? id, Scene s, bool Function(DayEvent e) ok) {
    final want = id ?? s.eventId;
    final there = s.events.where((e) => e.id == want && ok(e)).firstOrNull;
    if (there != null || id != null) return there;
    final ahead = s.events.where((e) => !e.raw.allDay && e.raw.end.isAfter(s.now) && ok(e)).toList();
    return ahead.where((e) => !e.raw.start.isAfter(s.now.add(_kJoinAhead))).lastOrNull ?? ahead.firstOrNull;
  }

  Future<Answer> _join(String? id, Scene s) async {
    final e = _meeting(id, s, (e) => e.canJoin);
    if (e == null) {
      if (k.hub.calendar == null) return _noDing('连上以后才知道要进哪场会。');
      final named = s.events.where((x) => x.id == id).firstOrNull;
      return Answer.fail(
        named == null ? '没有能进的会' : '这场会没有线上入口',
        named == null
            ? '日程里接下来的都没有线上入口。'
            : '${named.raw.title}${named.raw.place.isEmpty ? '' : '在${named.raw.place}'}。',
        err: 'no_meeting',
      );
    }
    final wait = e.raw.start.difference(s.now);
    if (wait > _kJoinAhead) {
      return Answer(
        kicker: '会议',
        head: '${fmtWhen(e.raw.start, s.now)} 才开始',
        body: '${e.raw.title}，还有 ${fmtSpan(wait)}。',
        buttons: [ClipButton(label: '现在就进', run: ERun.dingJoin, arg: e.id)],
      );
    }
    final r = await k.acts.run(ERun.dingJoin, ref: e.id, arg: e.id);
    return switch (r.st) {
      EActSt.failed || EActSt.unknown => Answer.fail('会议没打开', r.text, err: 'act_failed'),
      EActSt.needPhone => Answer(kicker: '会议', head: '去手机上点一下', body: '手机上有一条通知，点开就进「${e.raw.title}」。'),
      // 只能说打开了：进没进去，手机上的钉钉说了算。
      _ => Answer(kicker: '会议', head: '已在手机上打开', body: e.raw.title),
    };
  }

  Answer _noDing(String why) =>
      Answer.fail('还没连上钉钉', why, buttons: [_toPhone('去手机上连', 'setup:dingtalk')], err: 'notConfigured');

  Answer _reply(bool yes, String? id, Scene s) {
    final word = yes ? '参加' : '不参加';
    final e =
        s.events.where((e) => e.id == (id ?? s.eventId)).firstOrNull ??
        _meeting(null, s, (e) => e.raw.source == 'dingtalk' && e.raw.myReply == Reply.none);
    if (k.hub.calendar == null) return _noDing('连上以后才能替你回复。');
    if (e == null) return const Answer.fail('没有要回复的会', '接下来的日程里没有等你回复的。', err: 'no_meeting');
    if (e.raw.source != 'dingtalk') {
      return Answer.fail('这场不能在这里回复', '${e.raw.title}不是钉钉里的日程，去手机日历里改。', err: 'not_ding');
    }
    if (e.raw.myReply == (yes ? Reply.accepted : Reply.declined)) {
      return Answer(kicker: '会议', head: '已经回复过$word了', body: e.raw.title);
    }
    return Answer(
      kicker: '会议 · 等你确认',
      head: '回复「$word」？',
      body: '${fmtWhen(e.raw.start, s.now)} · ${e.raw.title}。发起人会看到。',
      st: TalkSt.needConfirm,
      buttons: [
        ClipButton(label: '确认$word', run: yes ? ERun.dingAccept : ERun.dingDecline, arg: e.id),
        const ClipButton(label: '先不回复'),
      ],
    );
  }

  Future<Answer> _callBack(String who, Scene s) async {
    // 通话记录在 call 模块手里，这里够得着的是眼前那通，和「回电」的待办。
    final todo = s.todos.where((t) => t.action?.type == EActionType.callback);
    final named = who.isEmpty ? todo.lastOrNull : alike(who, todo, (t) => t.title).firstOrNull;
    final ref = (who.isEmpty ? s.callId : null) ?? named?.id;
    if (ref == null) {
      return const Answer.fail('没找到要回的电话', '在背夹的「电话」里点开那通，再按回拨。', err: 'no_call');
    }
    return switch (await k.calls.callback(ref)) {
      EActSt.failed => const Answer.fail('拨号盘没打开', '在手机上自己拨一下。', err: 'act_failed'),
      EActSt.needPhone => const Answer(kicker: '回电', head: '去手机上点一下', body: '手机上有一条通知，点开就是拨号盘。'),
      _ => const Answer(kicker: '回电', head: '拨号盘打开了', body: '在手机上按拨出。'),
    };
  }

  /* ---------------- 对着一张卡说话 ---------------- */

  /// 按着说「换专车」「晚 10 分钟」，改眼前这张卡。没改成返回 null 卡，由调用的人看看是不是在说别的事。
  Future<({Answer? ok, String why})> editCard(Entry e, String cardId) async {
    final old = k.cards.get(cardId);
    final r = await k.cards.edit(cardId, e.heard);
    final card = r.card;
    if (card == null) return (ok: null, why: r.text);
    final back = old == null ? '' : _wayBack(old, card);
    final a = _said('改好了', r.text);
    return (
      ok: Answer(
        kicker: a.kicker,
        head: a.head,
        body: a.body,
        undo: [if (back.isNotEmpty) Undo(UndoKind.sayToCard, id: cardId, say: back)],
      ),
      why: '',
    );
  }

  /// 怎么说能改回去。卡片的主人自己还记着条件（车型、几点提醒），只把旧卡放回去，下次估价用的还是新条件，
  /// 所以要对它反着再说一遍。说不出反话的改动（换了地方）就不给「撤销」，免得点了没用。
  String _wayBack(PushCard old, PushCard now) {
    final was = {for (final c in old.chips ?? const <CardChip>[]) c.key: c.sel ?? false};
    final turned = [
      for (final c in now.chips ?? const <CardChip>[])
        if (was[c.key] != null && was[c.key] != (c.sel ?? false)) c.key,
    ];
    if (turned.length == 1) {
      // 这几个词的含义见 docs/02 第 13 节。
      return switch (turned.single) {
        'lux' => was['lux']! ? '换专车' : '换快车',
        'direct' => was['direct']! ? '只看直飞' : '不限直飞',
        _ => '',
      };
    }
    final moved = turned.isEmpty && old.showAt != now.showAt && fromSec(old.showAt).isAfter(k.now());
    return moved ? '${fmtClock(fromSec(old.showAt))} 再提醒我' : '';
  }

  /* ---------------- 撤销 ---------------- */

  /// 撤一步，返回怎么样了。撤不掉抛 [BrainError]。
  Future<String> undo(Undo u) async {
    switch (u.kind) {
      case UndoKind.dropTodo:
        await k.todos.remove(u.id);
        return '待办删掉了。';
      case UndoKind.reopenTodo:
        await k.todos.setDone(u.id, false);
        return '又放回没做完的里面了。';
      case UndoKind.restoreTodo:
        final was = Todo.fromJson(u.data), snooze = fromSecOrNull(was.snoozeUntil);
        await k.todos.edit(u.id, draftOf(was));
        if (snooze != null && snooze.isAfter(k.now())) await k.todos.later(u.id, snooze);
        return '改回原来的样子了。';
      case UndoKind.dropMemo:
        await k.records.remove(u.id);
        return '闪记删掉了。';
      case UndoKind.stopRec:
        final live = k.records.live;
        if (live == null || (u.id.isNotEmpty && live.id != u.id)) return '录音已经停了。';
        try {
          await k.records.stop();
        } on BrainError catch (e) {
          // 不到 3 秒的背夹自己就不留，正好。
          if (e.code != 'too_short') rethrow;
          return '录音停了，没有留下。';
        }
        try {
          await k.records.remove(live.id);
        } on BrainError {
          // 刚停还没收好，删不掉就留着，几秒的录音不碍事。
          return '录音停了，刚录的几秒在「记录」里。';
        }
        return '录音停了，刚录的几秒也删掉了。';
      case UndoKind.sayToCard:
        final r = await k.cards.edit(u.id, u.say);
        if (r.card == null) throw BrainError('没改回去。直接说要改成什么，比如「${u.say}」。', code: 'undo_card');
        return '改回原来的条件了。';
    }
  }

  /// App 在动手的时候被杀了，这一步到底做了没有。重来一次会变成两份的才要查。
  bool landed(Undo u) => switch (u.kind) {
    UndoKind.dropTodo => k.todos.byId(u.id) != null,
    UndoKind.reopenTodo => k.todos.byId(u.id)?.state == ETodoState.done,
    UndoKind.restoreTodo => switch (k.todos.byId(u.id)) {
      null => false,
      final t => jsonEncode(t.toJson()) != jsonEncode(u.data),
    },
    UndoKind.dropMemo || UndoKind.stopRec || UndoKind.sayToCard => false,
  };

  /// 过了能撤的时间，告诉他去哪改。
  String undoLate(Entry e) => switch (e.undo.lastOrNull?.kind) {
    UndoKind.dropTodo || UndoKind.reopenTodo || UndoKind.restoreTodo => '10 秒内才能撤。去「待办」里改。',
    UndoKind.dropMemo => '10 秒内才能撤。去「记录」里删。',
    UndoKind.stopRec => '10 秒内才能撤。要停录音，按一下左键。',
    UndoKind.sayToCard => '10 秒内才能撤。按着再说一遍要改成什么。',
    null => '这件事没有东西要撤。',
  };

  /* ---------------- 合成一张卡 ---------------- */

  Answer _merge(List<Answer> all) {
    if (all.length == 1) return all.single;
    // 问的话要的是内容，不能只说一句「办好了」。
    bool told(Answer a) => a.st == TalkSt.done && a.record == ERecKind.chat;
    String line(Answer a) => switch (a.st) {
      TalkSt.failed => '没办成：${a.head}',
      // 一张卡放不下第三件要确认的。
      TalkSt.needConfirm => '还没办：${a.head}再单独说一遍',
      _ when told(a) => [a.head, a.body].where((x) => x.isNotEmpty).join('：').replaceFirst(RegExp(r'。$'), ''),
      _ => a.kicker.isEmpty ? a.head : '${a.kicker}：${a.head}',
    };
    final asks = all.where((a) => a.st == TalkSt.needConfirm).take(2).toList();
    final rest = all.where((a) => !asks.contains(a)).toList();
    final bad = rest.where((a) => a.st == TalkSt.failed).length, good = rest.length - bad;
    // 这张卡以谁为主：一件要确认的；没有就是头一个回答。别的接在正文后面。
    final one = asks.length == 1 ? asks.single : (asks.isEmpty ? rest.where(told).firstOrNull : null);
    final tail = rest.where((a) => a != one).map(line).join('；');
    return Answer(
      kicker: one?.kicker ?? (asks.isEmpty ? '' : '等你确认'),
      head:
          one?.head ??
          (asks.isNotEmpty
              ? '两件事等你确认'
              : bad == 0
              ? '办好了 $good 件'
              : good == 0
              ? '这几件都没办成'
              : '办好了 $good 件，$bad 件没成'),
      body: [
        if (one != null && one.body.isNotEmpty) ended(one.body),
        if (asks.length == 2) '${asks.map((a) => a.head).join('；')}。',
        if (tail.isNotEmpty) '$tail。',
      ].join(),
      st: asks.isNotEmpty
          ? TalkSt.needConfirm
          : good == 0
          ? TalkSt.failed
          : TalkSt.done,
      buttons: [
        for (final a in asks) a.buttons.first,
        if (asks.length == 1) one!.buttons.last else if (asks.isNotEmpty) const ClipButton(label: '都先不办'),
      ],
      link: rest.map((a) => a.link).nonNulls.firstOrNull,
      undo: [for (final a in all) ...a.undo],
      todoId: rest.map((a) => a.todoId).where((x) => x.isNotEmpty).lastOrNull ?? '',
      also: asks.isEmpty ? '' : tail,
      // 闪记手机上已经单独存好了。背夹照这张卡再存一份的话，标题会变成「办好了 2 件」。
      record: rest.any((a) => a.record == ERecKind.chat) ? ERecKind.chat : null,
      auto: asks.isEmpty ? rest.map((a) => a.auto).nonNulls.firstOrNull : null,
      err: good == 0 && asks.isEmpty ? rest.first.err : '',
    );
  }
}

/// 一条待办现在的样子，改之前存下来，撤销时照着改回去。
TodoDraft draftOf(Todo t) => TodoDraft(
  t.title,
  note: t.note ?? '',
  due: fromSecOrNull(t.due),
  allDay: t.allDay == true,
  remindAt: fromSecOrNull(t.remindAt),
  important: (t.pri ?? 0) > 0,
  repeat: t.repeat ?? ERepeat.none,
);

String _few(List<String> all) =>
    '${all.take(_kList).join('；')}${all.length > _kList ? ' 等 ${all.length} 件' : ''}';

/// 闪记的标题：第一小句，最多 16 个字。
String _short(String text) {
  final first = text.split(RegExp('[，,。；;！!？?]')).first.trim();
  final s = first.isEmpty ? text : first;
  final chars = s.runes;
  return chars.length <= 16 ? s : '${String.fromCharCodes(chars.take(15))}…';
}

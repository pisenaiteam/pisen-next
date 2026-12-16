/// 演示的「说过的话」：认得十来种说法，办得成的真的去办（加待办、估价、比价、录音）。
/// 回答的样子照原型 data.js 的 AI_SAMPLES。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import '../voice/when.dart';
import 'agenda.dart';
import 'world.dart';

/// 想多久（调研 01：说完到出结果 1–3 秒，取快的一头）。
const int _kThinkMs = 900;

/// 说「帮我入会」时只认这么久以内开始的，别把明天的会打开了。
const Duration _kJoinSoon = Duration(hours: 1);

/// 记错了能撤多久，和待办一样。
const Duration _kUndo = Duration(seconds: 10);

const int _kMax = 200;
const int _kSayBytes = 240;

/// 一次问答的结果。
final class _Answer {
  const _Answer(
    this.kicker,
    this.head,
    this.body, {
    this.st = TalkSt.done,
    this.buttons = const [],
    this.on = const [],
    this.undo,
  });
  final String kicker;
  final String head;
  final String body;
  final TalkSt st;
  final List<ClipButton> buttons;

  /// 第几颗按钮做什么，返回办完以后的样子。
  final List<Future<_Answer> Function()> on;
  final Future<void> Function()? undo;
}

final class DemoTalk implements TalkApi {
  DemoTalk(this.w) {
    if (w.seeded) entries.value = _seed();
  }

  final DemoWorld w;
  int _n = 0;

  /// 还能按、还能撤的那几条。
  final _live = <String, _Answer>{};

  @override
  final Cell<List<TalkEntry>> entries = Cell(const []);

  List<TalkEntry> _seed() {
    final p = w.plan;
    final now = p.now;
    final next = _nextAnswer();
    final bom = p.soon(16);
    TalkEntry one(
      String id,
      DateTime at,
      String heard,
      String kicker,
      String head,
      String body, {
      TalkSt st = TalkSt.done,
      bool phone = false,
      bool again = false,
    }) => TalkEntry(
      id: 'rq-$id',
      at: at,
      heard: heard,
      kicker: kicker,
      head: head,
      body: body,
      st: st,
      onPhone: phone,
      canAgain: again,
    );
    DateTime ago(int minutes) => now.subtract(Duration(minutes: minutes));
    return [
      one('08', ago(4), '下一场会是什么时候', next.kicker, next.head, next.body),
      one(
        '07',
        ago(25),
        '帮我看看${p.tripDay}去上海的机票',
        '比价',
        '东航 06:30 · ¥620',
        '3 个方案里最合适：直飞，08:35 到虹桥，赶得上 10:00。方案在「今天」里。',
      ),
      one(
        '06',
        ago(63),
        '记个待办，物料清单${fmtDay(bom, now)}下班前要确认',
        '待办',
        '记到待办了',
        '确认物料清单 · ${fmtWhen(bom, now)}',
      ),
      one('05', ago(71), '', '没听清', '没听清', '可以说：打车、比价、亮出名片、问日程、记个待办。', st: TalkSt.failed),
      one('04', p.ago(11, 5), '亮出我的名片', '名片', '名片亮出来了', '对方用手机扫码或碰一碰背夹，就能打开你的名片。'),
      one('03', p.ago(9, 40), '删掉刚才那条待办', '待办', '已经撤回', '没有删，那条待办还在。', st: TalkSt.undone),
      one(
        '02',
        p.supply.add(const Duration(hours: 2, minutes: 12)),
        '供应链周会说了什么',
        '记录',
        '电池和磁吸环降价，起订量要 5000',
        '外壳的磨砂工序多排两天，不影响装机。下周三前要把三家外壳供应商的报价放在一起看。云帆包装那边，先问能不能按 3000 起订，再谈付款周期。',
        phone: true,
      ),
      one('01', p.at(-1, 8, 55), '记个待办，给妈妈挑生日礼物', '待办', '记到待办了', '给妈妈挑生日礼物 · 没说时间，排在最后', phone: true),
      one(
        '00',
        p.at(-2, 19, 30),
        '帮我叫个车去晚饭的地方',
        '打车',
        '没叫成',
        '手机那会儿没网，没有下单。',
        st: TalkSt.failed,
        again: true,
      ),
    ]..sort((a, b) => b.at.compareTo(a.at));
  }

  TalkEntry? _find(String id) => entries.value.where((e) => e.id == id).firstOrNull;
  TalkEntry _get(String id) => _find(id) ?? (throw const BrainError('这一条已经删掉了。', code: 'gone'));

  void _put(TalkEntry e) {
    final old = entries.value;
    if (old.any((x) => x.id == e.id)) {
      entries.value = [for (final x in old) x.id == e.id ? e : x];
      return;
    }
    // 挤掉的那条，它的按钮也不留。
    for (final x in old.skip(_kMax - 1)) {
      _live.remove(x.id);
    }
    entries.value = [e, ...old.take(_kMax - 1)];
  }

  @override
  Future<String> ask(String text) async {
    final said = cut(text, _kSayBytes);
    if (said.isEmpty) throw const BrainError('先写一句想问的，或者想让它办的事。', code: 'empty');
    if (!w.connect.filled(ServiceId.bailian)) {
      throw const BrainError(
        '还没接上对话服务。去「连接与授权」填上百炼的 key 就能用。',
        fix: Fix.configure,
        arg: 'bailian',
        code: 'no_key',
      );
    }
    final id = 'rq-new${++_n}';
    _think(TalkEntry(id: id, at: w.now(), heard: said, onPhone: true));
    return id;
  }

  /// [e] 哪一句。重来的还在原来的地方、还是原来的时间，不然「新的在前」就乱了。
  void _think(TalkEntry e) {
    _live.remove(e.id);
    _put(_with(e, kicker: '正在想', st: TalkSt.thinking));
    w.after(ms(_kThinkMs), () => unawaited(_finish(e.id, e.heard)));
  }

  /// 同一句话换个样子：什么时候说的、说了什么、在哪说的不变。
  static TalkEntry _with(
    TalkEntry e, {
    required String kicker,
    required TalkSt st,
    String head = '',
    String body = '',
    List<ClipButton> buttons = const [],
    bool canUndo = false,
  }) => TalkEntry(
    id: e.id,
    at: e.at,
    heard: e.heard,
    kicker: kicker,
    head: head,
    body: body,
    st: st,
    buttons: buttons,
    canUndo: canUndo,
    canAgain: st == TalkSt.failed,
    onPhone: e.onPhone,
  );

  Future<void> _finish(String id, String said) async {
    // 想的时候被删掉、或者连同别的一起清空了，就不替他办了。
    if (_find(id) == null) return;
    _Answer a;
    try {
      a = w.online ? await _answer(said) : throw kNoNet;
    } on BrainError catch (e) {
      a = _Answer('没办成', '没办成', e.text, st: TalkSt.failed);
    }
    _show(id, a);
  }

  void _show(String id, _Answer a) {
    final e = _find(id);
    // 办的时候被删掉了。
    if (e == null) return;
    TalkEntry look({required bool canUndo}) => _with(
      e,
      kicker: a.kicker,
      head: a.head,
      body: a.body,
      st: a.st,
      buttons: a.buttons,
      canUndo: canUndo,
    );
    _put(look(canUndo: a.undo != null));
    // 没有按钮、也没什么可撤的，不用记着。
    if (a.on.isEmpty && a.undo == null) return;
    _live[id] = a;
    if (a.undo == null) return;
    w.after(_kUndo, () {
      // 删掉、撤过、重来过的，就不是当初那个结果了。
      if (_find(id) == null || !identical(_live[id], a)) return;
      _live.remove(id);
      _put(look(canUndo: false));
    });
  }

  /* ---------------- 认几种说法 ---------------- */

  static final RegExp _remind = RegExp(r'^(.*[\d一二两三四五六七八九十]\s*点.*?)(?:提醒我|叫我|记得)\s*(.+)');
  static final RegExp _note = RegExp(r'^(?:帮我)?(?:记个?|加个?|添个?)\s*(?:一?条|一?个)?待办[，,：:\s]*(.+)');
  static final RegExp _memo = RegExp(r'^(?:帮我)?记(?:一下|个闪记)[，,：:\s]*(.+)');

  /* 「要不要叫车」「叫不叫车」是在问，不是说不叫。 */
  static final RegExp _noRide = RegExp('取消.*车|(别|(?<!要)不要|(?<!用)不用|(?<!想)不想|(?<![打叫])不)再?[打叫].{0,2}车');
  static final RegExp _noRec = RegExp('(停|别|结束|(?<!要)不要|(?<!用)不用).{0,2}录|(?<!录)不录');

  /// 要去哪：「叫个车去机场」「我要去机场，叫个车」。
  static const String _place = '([^，,。.！!？?]+?)';
  static final RegExp _to = RegExp(
    '车.{0,4}?[去到回]$_place[吧了呀啊]*(?:[，,。.！!？?]|\$)|(?:去|到(?!点|时))$_place[，,]?(?:帮我|给我|再)?[打叫].{0,2}车',
  );
  static final RegExp _dinner = RegExp('[饭吃餐]|鹿港');

  /// 数字两边的空格，时间那边不认（「明天 9 点」）。
  static final RegExp _gap = RegExp(r'(?<=[一-鿿])\s+(?=\d)|(?<=\d)\s+(?=[一-鿿])');

  Future<_Answer> _answer(String said) async {
    final r = _remind.firstMatch(said);
    if (r != null) return _todo(r.group(2)!, _when(r.group(1)!));
    final n = _note.firstMatch(said);
    if (n != null) {
      final what = n.group(1)!, t = _when(what);
      return _todo(t == null || t.rest.isEmpty ? what : t.rest, t);
    }
    final m = _memo.firstMatch(said);
    if (m != null) return _memoAnswer(m.group(1)!);
    bool has(String re) => RegExp(re).hasMatch(said);
    if (_noRide.hasMatch(said)) return _dropRide();
    if (has('打车|叫.{0,2}车|打个车')) {
      final to = _to.firstMatch(said);
      return _ride(to?.group(1) ?? to?.group(2) ?? '');
    }
    if (has('机票|航班|比价|多少钱')) {
      final best = await w.today.price();
      return _Answer('比价', best, '最合适的是这个，别的方案也在「今天」里，等你挑。');
    }
    if (has('名片')) {
      w.clip.needClip();
      return const _Answer('名片', '名片亮出来了', '对方用手机扫码或碰一碰背夹，就能打开你的名片。');
    }
    if (_noRec.hasMatch(said)) {
      await w.records.stop();
      return const _Answer('听记', '停下来了', '录好了，正在整理，好了会在「记录」里。');
    }
    if (has('录音|听记|录一下')) {
      await w.records.start();
      return const _Answer('听记', '开始录了', '按背夹左键或在「记录」里停。');
    }
    if (has('入会|进会|加入会议')) return _join();
    if (has('待办|没做|要做')) return _Answer('待办', '待办', w.todos.brief());
    if (has('日程|会|安排|几点')) return _nextAnswer();
    return const _Answer('演示', '演示里只认得几句', '试试：下一场会是什么时候 / 明天 9 点提醒我带样机 / 叫个车去晚饭的地方 / 看看去上海的机票 / 开始录音。');
  }

  /// 话里说的时间。怎么听和真的一样，不另写一份。
  When? _when(String words) => parseWhen(words.replaceAll(_gap, ''), w.now());

  Future<_Answer> _todo(String what, When? t) async {
    final title = what.replaceFirst(RegExp(r'[。！!.]+$'), '');
    final id = w.todos.addFrom(
      TodoDraft(
        title,
        due: t?.at,
        allDay: t?.allDay ?? false,
        remindAt: t?.remindAt,
        repeat: t?.repeat ?? ERepeat.none,
      ),
      src: const TodoSrc(type: ESrcType.voice),
    );
    final at = t == null ? '没说时间，排在最后' : (t.at == null ? '${t.note}，先记成没有时间的' : t.say(w.now()));
    return _Answer('待办', '记到待办了', '$title · $at', undo: () => w.todos.remove(id));
  }

  Future<_Answer> _memoAnswer(String text) async {
    final id = w.records.addMemo(text);
    return _Answer('闪记', '记下了', text, undo: () async => w.records.removeMemo(id));
  }

  /// 演示只认得晚饭那一处。说了别的地方就照实说，不拿去吃饭的价糊弄他。
  Future<_Answer> _ride(String to) async {
    if (to.isNotEmpty && !_dinner.hasMatch(to)) {
      throw BrainError('演示里只会叫去「鹿港小镇」的车，去「$to」的没有叫。试试说「叫个车去晚饭的地方」。', code: 'demo');
    }
    await w.today.estimate();
    return _quote('去鹿港小镇 · $kRideMin 分钟 · 上车点：公司南门');
  }

  _Answer _quote(String body) {
    final direct = w.connect.canOrder, fare = w.today.fare;
    return _Answer(
      '打车',
      '${w.today.car} · 约 ¥$fare',
      body,
      st: TalkSt.needConfirm,
      buttons: [
        direct
            ? const ClipButton(label: '确认叫车', run: ERun.rideOrder)
            : const ClipButton(label: '去手机滴滴确认', run: ERun.rideOpen),
        const ClipButton(label: '先不叫'),
      ],
      on: [
        () async {
          // 过了几分钟、或者在「今天」里换过车型，价格就不是这一条上写的了：给新的，再问一次。
          if (w.today.fare != fare) return _quote('价格和刚才不一样了，要你再确认一次。');
          // 说完以后他可能改过「允许直接叫车」。写着「去滴滴确认」的只打开滴滴，不替他下单。
          await (direct ? w.today.order() : w.today.toDidi());
          return w.today.ride == ERideSt.phone
              ? const _Answer('打车', '等你在滴滴里点「呼叫」', '目的地已经填好，点了「呼叫」才会叫车。')
              : const _Answer('打车', '正在叫车', '有司机接单，「今天」和背夹上都会告诉你。');
        },
        () async {
          // 在「今天」里已经叫上了，这一条是旧的。
          if (w.today.riding) return const _Answer('打车', '这一条没有叫车', '「今天」里叫着的那辆照常来。');
          await w.today.dropRide();
          return const _Answer('打车', '没有叫车', '要用车就再说一次。');
        },
      ],
    );
  }

  Future<_Answer> _dropRide() async {
    switch (w.today.ride) {
      case ERideSt.none || ERideSt.cancelled || ERideSt.pay:
        return const _Answer('打车', '现在没有叫车', '要用车就说「打车去」加上地名。');
      case ERideSt.estimate || ERideSt.expired || ERideSt.phone:
        await w.today.dropRide();
        return const _Answer('打车', '没有叫车', '要用车就再说一次。');
      default:
        w.today.checkCancel();
        return _askCancel(w.today.orders);
    }
  }

  /// 取消叫车可能要付钱，嘴上说了不算，要他按一下（docs/08 第 6 节）。[order] 是哪一趟。
  _Answer _askCancel(int order) => _Answer(
    '打车',
    '取消这趟车？',
    w.today.cancelFee,
    st: TalkSt.needConfirm,
    buttons: const [
      ClipButton(label: '确认取消', run: ERun.rideCancel),
      ClipButton(label: '先不取消'),
    ],
    on: [
      () async {
        if (w.today.orders != order || !w.today.riding) {
          return const _Answer('打车', '那趟车已经不在叫了', '没有动别的车。要取消后来叫的，再说一次。');
        }
        await w.today.cancelRide();
        return const _Answer('打车', '车取消了', '没有替你再叫。要用车就再说一次。');
      },
      () async => const _Answer('打车', '没有取消', '车照常来，司机到哪了在「今天」里看。'),
    ],
  );

  Future<_Answer> _join() async {
    final e = w.agenda.events.value
        .where((e) => e.canJoin && e.raw.start.difference(w.now()) < _kJoinSoon)
        .firstOrNull;
    if (e == null) return const _Answer('入会', '一小时内没有要进的会', '会前 5 分钟会提醒你，到时候点一下就进。');
    return _Answer(
      '入会',
      '${fmtClock(e.raw.start)} · ${e.raw.title}',
      '要现在在手机上打开钉钉会议吗？',
      st: TalkSt.needConfirm,
      buttons: const [
        ClipButton(label: '打开会议', run: ERun.dingJoin),
        ClipButton(label: '先不用'),
      ],
      on: [
        () async {
          await w.agenda.join(e.id);
          return const _Answer('入会', '已在钉钉打开', '进没进会，以钉钉里为准。');
        },
        () async => const _Answer('入会', '没有打开', '会前 5 分钟还会提醒你。'),
      ],
    );
  }

  _Answer _nextAnswer() {
    final e = w.agenda.next;
    if (e == null) return const _Answer('日程', '后面没有安排了', '接上钉钉或手机日历，就能看到新的日程。');
    final now = w.now();
    final left = e.start.difference(now);
    final near = left < const Duration(hours: 12);
    final who = e.organizer.isEmpty ? '' : '${e.organizer}发起，';
    final where = e.joinUrl != null ? '钉钉会议' : (e.place.isEmpty ? '没写地点' : e.place);
    return _Answer(
      '日程',
      '${near ? fmtClock(e.start) : fmtWhen(e.start, now)} · ${e.title}',
      '$where，$who${near ? '还有 ${fmtSpan(left)}。' : '${e.people} 个人。'}',
    );
  }

  /* ---------------- 按钮 ---------------- */

  @override
  Future<void> press(String id, int button) async {
    _get(id);
    final a = _live[id];
    if (a == null || button < 0 || button >= a.on.length) {
      throw const BrainError('这一步已经过期了，再说一次就好。', code: 'stale');
    }
    // 先拿走，连点两下只办一次；没办成再放回来，还能再点。
    _live.remove(id);
    try {
      _show(id, await a.on[button]());
    } on BrainError {
      if (_find(id) != null) _live[id] = a;
      rethrow;
    }
  }

  @override
  Future<void> undo(String id) async {
    final e = _get(id);
    final f = _live[id]?.undo;
    if (f == null) throw const BrainError('过了 10 秒，撤不回了。可以到待办或记录里删掉它。', code: 'too_late');
    _live.remove(id);
    try {
      await f();
    } on BrainError {
      // 已经在别处删掉了，结果一样。
    }
    _put(_with(e, kicker: e.kicker, head: '已经撤回', body: e.body, st: TalkSt.undone));
  }

  @override
  Future<void> again(String id) async {
    final e = _get(id);
    if (e.heard.isEmpty) throw const BrainError('那次没听到内容，没法重来。直接再说一次。', code: 'nothing');
    if (e.st == TalkSt.thinking) return;
    if (!e.canAgain) throw const BrainError('这句话不能再办一次，直接再说一遍。', code: 'no_again');
    _think(e);
  }

  @override
  Future<void> remove(String id) async {
    _live.remove(id);
    entries.value = [
      for (final e in entries.value)
        if (e.id != id) e,
    ];
  }

  void wipe() {
    _live.clear();
    entries.value = const [];
  }
}

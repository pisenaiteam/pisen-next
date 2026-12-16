/// 把话里说的时间听成日期时间。纯函数：同样的话、同样的「现在」，永远是同样的结果。
///
/// 听法（调研 03 §2.8 定的，加上它没写到的）：
/// - 1–6 点默认下午，除非说了凌晨、早上；话里有「起床」「早饭」按早上。
/// - 7–11 点没说早晚：说了哪天就按上午；没说哪天取最近的将来（早上过了就是今晚，今晚也过了就是明早）。
/// - 没说哪天、今天的钟点又过了，按明天算，并在 [When.note] 里解释。明说「今天」却已经过了，不接受。
/// - 「周五」是最近的下一个周五。今天就是周五的先按今天记，note 里教他怎么改成下周五：
///   背夹上没法给两个选项让人挑，记错一天能一句话改回来，比什么都不记强。
/// - 「下午」「晚上」没有钟点，取 15:00、20:00，标「大概」。
/// - 「下周」「月底」「三天后」只有日子（allDay）。
/// - 过去的、超过一年的、农历的、说不准哪天的：[When.at] 为空，[When.bad] 写明原因，不猜。
/// - 「明天三点开会，四点面试」：后一件只说了几点，跟着前一件的日子（或「每天」），排在它后面。
library;

import 'package:pn_protocol/pn_protocol.dart' show ERepeat;

import '../fmt.dart';

enum WhenBad { past, tooFar, lunar, unclear }

/// 从一句话里听出来的时间。
class When {
  const When({
    this.at,
    this.allDay = false,
    this.about = false,
    this.remindAt,
    this.repeat = ERepeat.none,
    this.bad,
    this.note = '',
    this.rest = '',
    this.many = false,
    this.said = '',
    this.noDay = false,
  });

  /// 空 = 提到了时间但没听准，原因在 [bad]。
  final DateTime? at;

  /// 只说了日子，没说几点。
  final bool allDay;

  /// 「下午」「待会儿」这类大概的时间。
  final bool about;

  /// 「提前十分钟提醒我」算出来的提醒时刻。没说就是空的。
  final DateTime? remindAt;
  final ERepeat repeat;
  final WhenBad? bad;

  /// 为什么这么算、为什么没听准，能直接给用户看。没什么好解释就是空的。
  final String note;

  /// 去掉时间以后剩下的话。
  final String rest;

  /// 还有第二个时间没用上，听哪个都可能错。
  final bool many;

  /// 原话。
  final String said;

  /// 只说了几点，没说哪天：[at] 的日子是按「现在」猜的。
  final bool noDay;

  /// 只说了几点的，换成 [d] 那天的几点。说了哪天的不动。
  When on(DateTime d, DateTime now) =>
      noDay ? parseWhen(said, now, after: When(at: DateTime(d.year, d.month, d.day))) ?? this : this;

  /// 「听懂成了什么」：今天 15:00、大概明天 20:00、每个工作日 09:00。没听准是空的。
  String say(DateTime now) {
    final t = at;
    if (t == null) return '';
    final clock = allDay ? '' : ' ${fmtClock(t)}';
    final s = switch (repeat) {
      ERepeat.none => fmtWhen(t, now, allDay: allDay),
      ERepeat.daily => '每天$clock',
      ERepeat.workday => '每个工作日$clock',
      ERepeat.weekly => '每${fmtWeekday(t)}$clock',
      ERepeat.monthly => '每月 ${t.day} 号$clock',
    };
    // 「从下周一起每天」：第一次比平常晚，要说明白从哪天开始。
    final wait = DateTime(t.year, t.month, t.day).difference(DateTime(now.year, now.month, now.day)).inDays;
    final soon = switch (repeat) {
      ERepeat.daily => 1,
      ERepeat.workday => 3,
      ERepeat.weekly => 7,
      _ => 31,
    };
    final since = repeat != ERepeat.none && wait > soon ? '从${fmtDay(t, now)}起，' : '';
    return '$since${about ? '大概' : ''}$s';
  }
}

/// 话里没提时间返回 null。
/// [after]：同一句话里前一件事的时间。这一件只说了几点的，就是同一天（或一样天天重复）、排在它后面。
/// [ride]：在说叫车，「去深圳湾一号」的「一号」是门牌。「去北京 15 号的机票」才是日子。
When? parseWhen(String text, DateTime now, {When? after, bool ride = false}) {
  final w = _Reader(text, now, ride: ride).read();
  if (after?.at == null || w == null || !w.noDay) return w;
  final same = _Reader(text, now, after: after, ride: ride).read();
  return same?.at == null ? w : same;
}

/// 问的是哪一段时间：[to] 不含在内，[name] 是「明天下午」，[rest] 是去掉时间剩下的话。
typedef Span = ({DateTime from, DateTime to, String name, String rest});

/// 问句问的是哪一段：「明天有什么会」「周五下午」「下周」。没提返回 null。
Span? spanAsked(String text, DateTime now) => _Reader(text, now, asking: true).span();

/// 一天里的一段：从几点到几点、没说钟点时取几点。
enum _Part {
  dawn('凌晨', 0, 6, 5),
  morning('早上', 5, 12, 9),
  noon('中午', 11, 14, 12),
  afternoon('下午', 12, 18, 15),
  dusk('傍晚', 17, 20, 18),
  night('晚上', 18, 24, 20);

  const _Part(this.name, this.from, this.to, this.at);
  final String name;
  final int from, to, at;
}

const _n = r'(?:\d{1,3}|[零〇一二两三四五六七八九十百]{1,5})';

/// 「下周一起吃饭」的「一」不是周一。
const _wd = '(?:一(?![起样定直些下])|[二三四五六日天])';

/// 时间后面跟着的尾巴。「前台」「前面」「前天」的「前」不是。
final _tail = RegExp('^(?:之前|以前|前(?![台面方端往去年天后])|左右|上下|的时候|那会儿?)?');

final _lunar = RegExp(
  r'农历|阴历|旧历|正月|腊月|冬月|大年(?:初|三十|夜)|除夕|(?<![年月当起最])初[一二三四五六七八九十]'
  r'|(?:春节|元宵|端午|七夕|中秋|重阳|清明)节?(?=前|后|当天|那天|之前|之后|以前|以后|早上|上午|中午|下午|晚上|的时候|期间|那会|提醒|叫我|记得|别忘)',
);

/// 整个农历日子，从话里拿掉，剩下的才是要办的事：「农历八月十五提醒我买月饼」→「提醒我买月饼」。
final _lunarDay = RegExp(
  '(?:今年|明年|后年)?的?(?:(?:农历|阴历|旧历)的?(?:$_n月|正月|腊月|冬月)?(?:初?$_n)?[号日]?|(?:正月|腊月|冬月)(?:初?$_n)?'
  '|大年(?:初$_n|三十|夜)|除夕夜?|初$_n|(?:春节|元宵|端午|七夕|中秋|重阳|清明)节?)(?:当天|那天)?',
);

/// 公历的节日每年同一天。「国庆期间」「五一前」说的是一段，归 [_unclear]。
final _feast = RegExp(
  '(元旦|五一|劳动节|六一|儿童节|国庆|圣诞)节?(?:当天|那天)?(?=[，, ]?(?:早上|上午|中午|下午|晚上|提醒|叫我|记得|别忘|去|回|要|$_n点)|的?(?:机票|航班)|\$)',
);
const _feastDays = {
  '元旦': (1, 1), '五一': (5, 1), '劳动节': (5, 1), '六一': (6, 1), '儿童节': (6, 1), '国庆': (10, 1), '圣诞': (12, 25), //
};

/// 每年日子不同，或者说的是一整段，猜哪天都不对。
final _unclear = RegExp(
  r'(?:元旦|五一|劳动节|六一|儿童节|国庆|圣诞|过年)节?(?=前|后|当天|那天|之前|之后|以前|以后|早上|上午|中午|下午|晚上|的时候|期间|放假|提醒|叫我|记得|别忘)'
  '|年[前后](?=[把要得去交])|明年(?!$_n月)|下个?季度|季度[末底]',
);

final _early = RegExp('提前(半|$_n)个?(半)?个?(小时|钟头|分钟|刻钟|天)');

final _daily = RegExp('每一?天|每日|(?<![去到回])天天');
final _workday = RegExp('每个?工作日(?:每天|都)?|(?<!下一?个?|[0-9一二两三四五六七八九十]个)工作日(?:每天|都)?|每?周一(?:到|至)周?五(?:每天|都)?');
final _weekly = RegExp(
  '每个?(?:周|星期|礼拜)($_wd)((?:[、和跟,，]?(?:周|星期|礼拜)$_wd|[、和跟,，]?(?:一(?![起样定直些下次会个])|[二三四五六](?![点号月时个件条天次份楼人方分])))+)?',
);
final _weeklyBare = RegExp('每个?(?:周|星期|礼拜)(?!$_wd|末)');
final _monthly = RegExp('每个?月的?($_n)[号日]');
final _monthlyBare = RegExp('每个?月(?!$_n[号日]|底|末|的?最后一天)');
final _oddRepeat = RegExp(
  '每年|隔天|每隔$_n?个?(?:天|周|小时|分钟|月|星期)|每[两三四五六七八九十]个?(?:天|周|小时|分钟|月|星期)|每个?小时|每个?周末|每个?季度',
);
final _monthEnds = RegExp('每个?(月(?:[底末]|的?最后一天))');
const _oneOnly = '这种重复还不会记，先按一次记的';

final _after = RegExp(
  '(再过|再等|过|等)?(?:大概|大约|差不多)?'
  '(?:(半)个?|($_n)(?:(个)(半)?个?)?)(小时|钟头|分钟|刻钟|天|周|星期|礼拜|月|年)(半)?(?:[零又]?($_n)分钟?)?'
  '(之后|以后|过后|后(?![天年])|之内|以内|内)?',
);

/// 「待会儿」半小时，「晚点」一小时：没有标准答案，所以都标「大概」。待样机定。
final _soon = RegExp(r'再?(?:过|等|待)一?会儿?(?![议场谈计员])|(?:^一会儿?|等一?下)(?=[，, ]?再?(?:提醒|叫|喊|通知|告诉|去|要))');
final _later = RegExp(r'稍后|晚(?:一?点儿?|些(?:时候)?)(?=[，, ]?(?:再?(?:提醒|叫|喊|通知|告诉|跟)|再[说走去弄办打做来]))|回头(?=提醒|叫|喊|跟)');

final _dayPart = RegExp('(今|明)(早|晨|晚|夜)(?:上|间|里)?(?![饭餐])');
final _relDay = RegExp('大后天|后天|明天|明日|明儿个?|今天|今日|今儿个?');
final _pastDay = RegExp(
  '(?:大前天|前天|昨天|昨日|昨晚|(?<![早晚])上上?个?(?:周|星期|礼拜)(?:$_wd|(?!$_wd))|上个?月(?:$_n[号日]|[底末初])?|去年)(?!的)',
);
final _ymd = RegExp('(?:(20\\d\\d|[二两][零〇][零〇一二三四五六七八九]{2})年|(今年|明年))?($_n)月份?($_n)[号日]');
final _iso = RegExp(r'(20\d\d)-(\d{1,2})-(\d{1,2})');
final _monthDay = RegExp('(这个?月|本月|下下个?月|下个?月)的?($_n)[号日]');

/// 「5 号楼」「3 号线」「2 号会议室」不是日子，「解放路 15 号」「1088 号」也不是。
final _dayNo = RegExp(
  '(?<![\\d路街巷弄湾厦府苑庄寨]|大道)($_n)(?:号(?!线|楼|门(?!诊)|厅|馆|机(?!票)|桌|院|出口|店|车厢|码头|球|电池|房|仓|位|柜|窗|板|工位|人|会议室|航站)|日(?![游常程报志记期用子本]))',
);
final _door = RegExp('[去到回][^\x00，,。、 ]+\$');
final _week = RegExp('(?<!(?<![早晚])上个?)(这个?|本|下下个?|下个?)?(?:周|星期|礼拜)($_wd)(?![报刊记])');
final _weekend = RegExp('(?<!(?<![早晚])上个?)(这个?|本|下个?)?周末');
final _weekBare = RegExp('(下下个?|下个?|这个?|本)(?:周|星期|礼拜)(?:之内|以内|内)?(?![会报刊期末]|$_wd)');
final _monthEdge = RegExp('(?<!(?<![早晚])上个?)(?:(下个?|这个?|本)|($_n))?月(?:([底末初]|的?最后一天)|中(?![秋标午])旬?)');
final _nextMonth = RegExp('下个?月(?![底末初中]|的?最后一天)');
final _yearEnd = RegExp('年底|年末');
final _nextWork = RegExp('下一?个?工作日');

final _partOnly = RegExp(
  '凌晨|半夜|午夜|深夜|大清早|一大早|清早|清晨|早晨|早上(?!好)|上午(?!好)|中午(?![饭好])|正午|午后|下午(?![茶好])|傍晚'
  '|晚上(?!好)|晚间|夜里|夜晚|下班(?:之前|以前|前|之后|以后|后|的时候|时|(?=[，, ]?(?:提醒|叫我|喊我|记得|别忘|顺路|去|买|打卡)))|睡觉?前|[早晚](?=(?!一点)$_n[点时]|\\d{1,2}:)',
);
final _clock = RegExp(
  '($_n)(?:点钟|点整|点|时(?![候间常不代机段速]))(?:(半)|([一三])刻|零?($_n)(?![零〇一二两三四五六七八九十百\\d个天件条页位人次])分?(?!钟)|过($_n)分(?!钟))?(?:钟|整|过(?=[，, ]?(?:提醒|叫|喊)))?'
  '(?!意见|建议|要求|事项|注意|想法|内容|问题|说明|原因|希望|感想|时间|反馈|东西|水|子|心|儿|都|也|不|点)',
);
final _hhmm = RegExp(r'(?<!\d)([01]?\d|2[0-4]):([0-5]\d)(?!\d)');
final _short = RegExp('差(?:(一)刻|($_n)分)钟?($_n)点');
final _rangeTo = RegExp(r'^(?:到|至|-|~|～|—)');

/// 「从明天开始」「下周一起」。「一起吃饭」「早起」不是。
final _since = RegExp('开始|[日号天末初底]起(?![床来飞])|周一起(?=\x00)');
final _startFrom = RegExp('[从自](?:\x00+|现在)(?:一?起(?![床来飞])|开始)?');
final _startAt = RegExp('\x00+(?:起(?![床来飞])|开始)');
final _of = RegExp('\x00的(?:话(?=[，, ]))?');
final _roughHour = RegExp(r'^[一二两三四五六七八九]{2}$');
final _tellMe = RegExp(r'(?:提醒|叫|喊|通知|告诉)我$');

final _wakeUp = RegExp('起床|早饭|早餐|早起|晨跑|晨会|晨练');
final _rise = RegExp('起床|早起|晨跑|晨练');
final _evening = RegExp('晚饭|晚餐|夜宵|睡觉|关灯');
final _lunch = RegExp('吃饭|午饭|午餐|午休|午觉');

final class _Reader {
  _Reader(this.src, this.now, {this.asking = false, this.ride = false, When? after})
    : today = DateTime(now.year, now.month, now.day),
      after = after?.at,
      w = _half(src) {
    if (after?.at case final t?) {
      repeat = after!.repeat;
      onDay = repeat == ERepeat.monthly ? t.day : t.weekday;
      if (repeat == ERepeat.none) day = DateTime(t.year, t.month, t.day);
    }
  }

  /// 原话。
  final String src;
  final DateTime now;
  final DateTime today;

  /// 问句：「明天的会几点」里的「明天」就是要问的那天。陈述句里「准备明天的会议」的「明天」是在说哪个会，
  /// 拿它当到期时间、再从标题里挖掉，剩下「准备的会议」就不成话了。
  final bool asking;

  /// 见 [parseWhen]。
  final bool ride;
  final DateTime? after;

  /// 用来找的那一份：全角换成半角，用掉的地方抹成 \x00。长度和 [src] 一样，位置对得上。
  String w;

  DateTime? day;

  /// 只说「周五」而今天正好周五。
  bool sameWeekday = false;
  _Part? part;
  int? partHour;
  int? hour;
  int minute = 0;
  bool about = false;
  ERepeat repeat = ERepeat.none;
  int? onDay;
  WhenBad? bad;
  String note = '';
  String end = '';

  static String _half(String s) => String.fromCharCodes([
    for (final c in s.codeUnits) c >= 0xFF10 && c <= 0xFF19 ? c - 0xFEE0 : (c == 0xFF1A ? 0x3A : c),
  ]);

  static int _num(String s) {
    final d = int.tryParse(s);
    if (d != null) return d;
    const v = {
      '零': 0,
      '〇': 0,
      '一': 1,
      '二': 2,
      '两': 2,
      '三': 3,
      '四': 4,
      '五': 5,
      '六': 6,
      '七': 7,
      '八': 8,
      '九': 9,
    };
    var sum = 0, cur = 0;
    for (final c in s.split('')) {
      if (c == '十' || c == '百') {
        sum += (cur == 0 ? 1 : cur) * (c == '十' ? 10 : 100);
        cur = 0;
      } else {
        cur = v[c]!;
      }
    }
    return sum + cur;
  }

  void _blank(int from, int to) => w = w.replaceRange(from, to, '\x00' * (to - from));

  RegExpMatch? _take(RegExp re, {bool Function(RegExpMatch m)? ok, bool tail = true}) {
    for (final m in re.allMatches(w)) {
      if (ok != null && !ok(m)) continue;
      _blank(m.start, m.end);
      if (tail) _tailAfter(m.end);
      return m;
    }
    return null;
  }

  void _tailAfter(int at) {
    final t = _tail.firstMatch(w.substring(at))!;
    if (t[0] == '左右' || t[0] == '上下') about = true;
    _blank(at, at + t.end);
  }

  When? read() {
    if (_lunar.hasMatch(w)) {
      _take(_lunarDay);
      _dayWords();
      _clockWords();
      return When(bad: WhenBad.lunar, note: '农历的日子我还不会算，说公历几月几号我才记得准', rest: _rest());
    }
    final ahead = _earlyWords();
    _repeatWords();
    final exact = _afterWords();
    if (exact == null) {
      _dayWords();
      _clockWords();
      // 「明早叫我起床」没说几点：按七点。跟别的「早上」一样记成九点，他就迟到了。
      final anyTime = day != null || part != null || repeat != ERepeat.none;
      if (hour == null && anyTime && (part ?? _Part.morning) == _Part.morning && _rise.hasMatch(src)) {
        part = _Part.morning;
        partHour = 7;
      }
    }
    final noDay = exact == null && day == null && repeat == ERepeat.none && bad == null;
    final said =
        exact != null || day != null || part != null || hour != null || repeat != ERepeat.none || bad != null;
    if (!said) {
      if (note.isEmpty) return null;
      return When(bad: WhenBad.unclear, note: '这种重复还不会记，说个具体的日子我能先记一次', rest: src.trim());
    }
    final at = exact ?? (bad != null ? null : (repeat == ERepeat.none ? _once() : _firstOfRepeat()));
    final allDay = at != null && exact == null && hour == null && partHour == null;
    final many = exact == null ? _timeLeft() : false;
    if (at == null && bad == null) return null;
    final rest = _rest();
    final limit = DateTime(now.year + 1, now.month, now.day, 23, 59);
    if (at != null && at.isAfter(limit)) {
      return When(bad: WhenBad.tooFar, note: '超过一年了，先不记时间', rest: rest, many: many);
    }
    return When(
      at: at,
      allDay: allDay,
      about: about,
      remindAt: at == null || ahead == null ? null : _remind(at, allDay, ahead),
      repeat: repeat,
      bad: bad,
      note: note,
      rest: rest,
      many: many,
      said: src,
      noDay: noDay,
    );
  }

  Span? span() {
    final week = _take(_weekBare);
    if (week != null) {
      final pre = week[1]!;
      final plus = pre.startsWith('下下') ? 2 : (pre.startsWith('下') ? 1 : 0);
      final mon = _plus(1 - today.weekday + plus * 7);
      return _spanOf(mon, 7, const ['这周', '下周', '下下周'][plus]);
    }
    final weekend = _weekend.hasMatch(w);
    _afterWords();
    _dayWords();
    if (bad != null) return null;
    if (weekend) return _spanOf(day!, day!.weekday == DateTime.sunday ? 1 : 2, '周末');
    final m = _take(_partOnly);
    if (m != null) _setPart(_partOf(m[0]!));
    final p = part;
    if (day == null && p == null) return null;
    final d = day ?? today;
    if (p == null) return _spanOf(d, 1, fmtDay(d, now));
    return (
      from: _on(d, p.from * 60),
      to: _on(d, p.to * 60),
      name: '${fmtDay(d, now)}$_partName',
      rest: _rest(),
    );
  }

  /// 他说「上午」就回「上午」，不改成「早上」。
  String get _partName => part == _Part.morning && src.contains('上午') ? '上午' : part!.name;

  Span _spanOf(DateTime d, int days, String name) =>
      (from: d, to: DateTime(d.year, d.month, d.day + days), name: name, rest: _rest());

  Duration? _earlyWords() {
    final m = _take(_early, tail: false);
    if (m == null) return null;
    final unit = switch (m[3]!) {
      '天' => const Duration(days: 1),
      '分钟' => const Duration(minutes: 1),
      '刻钟' => const Duration(minutes: 15),
      _ => const Duration(hours: 1),
    };
    return m[1] == '半' ? unit ~/ 2 : unit * _num(m[1]!) + (m[2] == null ? Duration.zero : unit ~/ 2);
  }

  DateTime? _remind(DateTime at, bool allDay, Duration ahead) {
    final t = allDay
        ? DateTime(at.year, at.month, at.day - (ahead.inDays == 0 ? 1 : ahead.inDays), _Part.morning.at)
        : at.subtract(ahead);
    return t.isAfter(now) ? t : null;
  }

  void _repeatWords() {
    RegExpMatch? m;
    if ((m = _take(_weekly)) != null && m![2] == null) {
      repeat = ERepeat.weekly;
      onDay = _weekdayNo(m[1]!);
    } else if (m != null) {
      // 「每周一三五」：待办的重复只有每天、工作日、每周一次、每月一次。
      note = '一周好几天的重复还不会记，先按最近的一次记的';
      final all = [for (final c in RegExp('[一二三四五六日天]').allMatches(m[0]!)) _nextWeekday(_weekdayNo(c[0]!))];
      day = all.reduce((a, b) => b.isBefore(a) ? b : a);
    } else if (_take(_workday) != null) {
      repeat = ERepeat.workday;
    } else if (_take(_daily) != null) {
      repeat = ERepeat.daily;
    } else if ((m = _take(_monthly)) != null) {
      final n = _num(m![1]!);
      if (n < 1 || n > 31) return _fail(WhenBad.unclear, '没有 $n 号这一天');
      repeat = ERepeat.monthly;
      onDay = n;
    } else if ((m = _take(_monthEnds)) != null) {
      // 「每月底」：把「月底」放回去，后面照样认得出是哪天。
      w = w.replaceRange(m!.end - m[1]!.length, m.end, m[1]!);
      note = _oneOnly;
    } else if (_take(_oddRepeat) != null) {
      note = _oneOnly;
    } else if (_take(_weeklyBare) != null) {
      repeat = ERepeat.weekly;
      onDay = 1;
      note = '没说周几，按每周一记的';
    } else if (_take(_monthlyBare) != null) {
      repeat = ERepeat.monthly;
      onDay = 1;
      note = '没说几号，按每月 1 号记的';
    }
  }

  /// 「半小时后」这类。分钟、小时能算出准确时刻，直接返回；天、周、月只定日子。
  DateTime? _afterWords() {
    DateTime near(Duration d) {
      // 取整到最近的一分钟：屏上只显示到分。
      final t = now.add(d + const Duration(seconds: 30));
      return DateTime(t.year, t.month, t.day, t.hour, t.minute);
    }

    if (_take(_soon) != null) {
      about = true;
      return near(const Duration(minutes: 30));
    }
    if (_take(_later) != null) {
      about = true;
      return near(const Duration(hours: 1));
    }
    final m = _take(
      _after,
      // 没有「过」也没有「后」的是在说多长：「开两小时的会」。「三月后」是三月份以后，要「三个月后」才算。
      ok: (m) =>
          (m[1] != null || m[9] != null) &&
          !(m[6] == '月' && m[4] == null && m[2] == null) &&
          !(m[2] != null && m[6] == '天'),
    );
    if (m == null) return null;
    final half = m[2] != null;
    final n = half ? 0 : _num(m[3]!);
    final plusHalf = m[5] != null || m[7] != null;
    switch (m[6]!) {
      case '小时' || '钟头':
        return near(
          Duration(minutes: n * 60 + (half || plusHalf ? 30 : 0) + (m[8] == null ? 0 : _num(m[8]!))),
        );
      case '分钟':
        return near(Duration(minutes: n));
      case '刻钟':
        return near(Duration(minutes: n * 15));
      case '天':
        day = DateTime(today.year, today.month, today.day + n);
        if (m[1] != null && m[9] == null) about = true; // 「过两天」
      case '月':
        day = half || plusHalf
            ? DateTime(today.year, today.month + n, today.day + 15)
            : DateTime(today.year, today.month + n, today.day);
      case '年':
        day = DateTime(today.year + n, today.month + (half || plusHalf ? 6 : 0), today.day);
      default:
        day = DateTime(today.year, today.month, today.day + n * 7);
    }
    return null;
  }

  void _dayWords() {
    // 「每天」用不着日子，除非说了从哪天开始。
    if (day != null || repeat != ERepeat.none && !_since.hasMatch(w)) return;
    // 「把明天的报告写完」：后面跟着「的」、又没有钟点，是在说哪一个，不是在说什么时候。
    final noClock = !asking && !_clock.hasMatch(w) && !_hhmm.hasMatch(w) && !_partOnly.hasMatch(w);
    bool isTime(RegExpMatch m) => !noClock || m.end >= w.length || w[m.end] != '的';

    RegExpMatch? m;
    if ((m = _take(_dayPart)) != null) {
      day = m![1] == '今' ? today : _plus(1);
      _setPart(m[2] == '早' || m[2] == '晨' ? _Part.morning : _Part.night);
    } else if ((m = _take(_iso)) != null) {
      _date(int.parse(m![1]!), int.parse(m[2]!), int.parse(m[3]!));
    } else if ((m = _take(_ymd)) != null) {
      final y = m![1] == null ? null : int.tryParse(m[1]!) ?? 2000 + _num(m[1]![2]) * 10 + _num(m[1]![3]);
      _date(y ?? (m[2] == '明年' ? now.year + 1 : (m[2] == '今年' ? now.year : null)), _num(m[3]!), _num(m[4]!));
    } else if ((m = _take(_monthDay)) != null) {
      final plus = m![1]!.startsWith('下下') ? 2 : (m[1]!.startsWith('下') ? 1 : 0);
      _date(now.month + plus > 12 ? now.year + 1 : now.year, (now.month + plus - 1) % 12 + 1, _num(m[2]!));
    } else if ((m = _take(_nextWork)) != null) {
      day = _plus(today.weekday >= DateTime.friday ? 8 - today.weekday : 1);
    } else if ((m = _take(_relDay, ok: isTime)) != null) {
      final d = switch (m![0]![0]) {
        '大' => 3,
        '后' => 2,
        '明' => 1,
        _ => 0,
      };
      day = _plus(d);
    } else if ((m = _take(_week, ok: isTime)) != null) {
      final x = _weekdayNo(m![2]!);
      final pre = m[1] ?? '';
      if (pre.isEmpty) {
        day = _nextWeekday(x);
        sameWeekday = day == today;
      } else {
        day = _plus(x - today.weekday + (pre.startsWith('下下') ? 14 : (pre.startsWith('下') ? 7 : 0)));
      }
    } else if ((m = _take(_weekend, ok: isTime)) != null) {
      final next = m![1]?.startsWith('下') ?? false;
      day = _plus(
        (today.weekday == DateTime.sunday && !next ? 0 : DateTime.saturday - today.weekday) + (next ? 7 : 0),
      );
    } else if ((m = _take(_weekBare, ok: isTime)) != null) {
      final pre = m![1]!;
      if (pre.startsWith('下')) {
        day = _plus(8 - today.weekday + (pre.startsWith('下下') ? 7 : 0));
      } else {
        // 「这周交」：到周五为止；周末说的就到周日。
        day = _plus((today.weekday <= DateTime.friday ? DateTime.friday : DateTime.sunday) - today.weekday);
        about = true;
      }
    } else if ((m = _take(_monthEdge, ok: isTime)) != null) {
      final next = m![1]?.startsWith('下') ?? false;
      final named = m[2] == null ? null : _num(m[2]!);
      if (named != null && (named < 1 || named > 12)) return _fail(WhenBad.unclear, '没有 $named 月');
      DateTime inMonth(int mo) => switch (m![3]) {
        '初' => DateTime(now.year, mo),
        null => DateTime(now.year, mo, 15),
        // 下个月的第 0 天就是这个月的最后一天。
        _ => DateTime(now.year, mo + 1, 0),
      };
      final t = inMonth(named ?? now.month + (next ? 1 : 0));
      // 过了就往后推：「月初」说的是下个月初，「三月底」说的是明年三月。
      day = !t.isBefore(today)
          ? t
          : (named == null ? inMonth(now.month + 1) : DateTime(t.year + 1, t.month, t.day));
    } else if ((m = _take(_nextMonth, ok: isTime)) != null) {
      day = DateTime(now.year, now.month + 1);
      about = true;
    } else if ((m = _take(_yearEnd, ok: isTime)) != null) {
      day = DateTime(now.year, 12, 31);
    } else if ((m = _take(_dayNo, ok: (m) => !ride || !_door.hasMatch(w.substring(0, m.start)))) != null) {
      _dayOfMonth(_num(m![1]!));
    } else if ((m = _take(_feast)) != null) {
      final (mo, d) = _feastDays[m![1]]!;
      _date(null, mo, d);
    } else if (_unclear.hasMatch(w)) {
      _fail(WhenBad.unclear, '没听准是哪天，说几月几号更准');
    } else if (_take(_pastDay) != null) {
      _fail(WhenBad.past, '说的是以前的时间');
    }
  }

  static _Part _partOf(String s) => switch (s) {
    '凌晨' => _Part.dawn,
    '半夜' || '午夜' || '深夜' || '夜里' || '夜晚' || '晚间' || '晚上' || '晚' => _Part.night,
    '中午' || '正午' => _Part.noon,
    '下午' || '午后' => _Part.afternoon,
    '傍晚' => _Part.dusk,
    _ when s.startsWith('下班') => _Part.dusk,
    _ when s.startsWith('睡') => _Part.night,
    _ => _Part.morning,
  };

  void _clockWords() {
    final m = _take(_partOnly);
    if (m != null) {
      _setPart(_partOf(m[0]!));
      if (m[0]!.startsWith('睡')) partHour = 22;
    }
    final from = _readClock();
    if (from == null) return;
    // 「三点到五点开会」：到点提醒按开头那个，结束时间留在标题里。
    final r = _rangeTo.firstMatch(w.substring(from));
    if (r == null) return;
    final h0 = hour, m0 = minute, p0 = part, ph0 = partHour;
    final keep = w;
    _blank(from, from + r.end);
    final p1 = _take(_partOnly, ok: (x) => x.start == from + r.end);
    if (p1 != null) part = _partOf(p1[0]!);
    hour = null;
    if (_readClock() == null) {
      w = keep;
    } else {
      final a = _minutes(h0!, m0, p0).first;
      // 「十点到十一点半」「两点到四点」：结束一定在开始之后，差半天就补上。
      var b = _minutes(hour!, minute, part).first;
      if (b <= a) b += 12 * 60;
      if (b > a && b < a + 12 * 60) end = '${_two(b ~/ 60 % 24)}:${_two(b % 60)}';
    }
    hour = h0;
    minute = m0;
    part = p0;
    partHour = ph0;
  }

  static String _two(int v) => v.toString().padLeft(2, '0');

  /// 读一个钟点，返回它在话里结束的位置。
  int? _readClock() {
    var m = _take(_short);
    if (m != null) {
      final less = m[1] != null ? 15 : _num(m[2]!);
      final h = _num(m[3]!);
      if (h > 24 || less >= 60) return null;
      hour = h == 0 ? 23 : h - 1;
      minute = 60 - less;
      return m.end;
    }
    m = _take(_hhmm);
    if (m != null) {
      hour = int.parse(m[1]!);
      minute = int.parse(m[2]!);
      return m.end;
    }
    m = _take(_clock, ok: _isClock);
    if (m == null) return null;
    // 「三四点」：取前一个，标「大概」。
    final rough = _roughHour.hasMatch(m[1]!);
    if (rough) about = true;
    hour = _num(rough ? m[1]![0] : m[1]!);
    minute = m[2] != null ? 30 : (m[3] != null ? _num(m[3]!) * 15 : _num(m[4] ?? m[5] ?? '零'));
    return m.end;
  }

  /// 「一点」多半是「早一点」「快一点」「有一点」。只有前面是时间、介词、标点或开头才当钟点。
  bool _isClock(RegExpMatch m) {
    if (_num(m[1]!) > 24 || _num(m[4] ?? m[5] ?? '零') > 59) return false;
    if (m[0] != '一点' || m.start == 0) return true;
    return '\x00 ，,。、在到于至约定是成'.contains(w[m.start - 1]) || _tellMe.hasMatch(w.substring(0, m.start));
  }

  /// 除了「明天的会议」这种在说哪一个的，还有没有别的时间。
  bool _timeLeft() =>
      [_relDay, _week].any((re) => re.allMatches(w).any((m) => m.end >= w.length || w[m.end] != '的')) ||
      _hhmm.hasMatch(w) ||
      _ymd.hasMatch(w) ||
      _clock.allMatches(w).any(_isClock);

  void _setPart(_Part p) {
    part = p;
    partHour = p.at;
  }

  void _fail(WhenBad b, String why) {
    bad = b;
    note = why;
    day = null;
  }

  DateTime _plus(int days) => DateTime(today.year, today.month, today.day + days);
  static int _weekdayNo(String c) => '一二三四五六日'.indexOf(c == '天' ? '日' : c) + 1;
  DateTime _nextWeekday(int x) => _plus((x - today.weekday + 7) % 7);

  /// [y] 为空：今年的过了就是明年的。
  void _date(int? y, int mo, int d) {
    var t = DateTime(y ?? now.year, mo, d);
    if (mo < 1 || mo > 12 || t.month != mo || t.day != d) return _fail(WhenBad.unclear, '没有 $mo 月 $d 号这一天');
    if (y == null && t.isBefore(today)) t = DateTime(now.year + 1, mo, d);
    day = t;
  }

  void _dayOfMonth(int d) {
    if (d < 1 || d > 31) return _fail(WhenBad.unclear, '没有 $d 号这一天');
    // 这个月的过了、或者这个月没有 31 号，就往后找第一个有这一天的月份。
    for (var i = d < now.day ? 1 : 0; ; i++) {
      final t = DateTime(now.year, now.month + i, d);
      if (t.day != d) continue;
      day = t;
      return;
    }
  }

  /// 钟点离那天零点多少分钟，可以超过 1440（第二天）。有几种可能的按先后都给。
  List<int> _minutes(int h, int m, _Part? p) {
    int at(int hh) => hh * 60 + m;
    if (h >= 13) return [at(h)];
    if (h == 0) return [p == _Part.night ? at(24) : at(0)];
    return switch (p) {
      _Part.dawn => [at(h % 12)],
      _Part.morning => [at(h)],
      _Part.noon => [at(h < 10 ? h + 12 : h)],
      _Part.afternoon || _Part.dusk => [at(h == 12 ? 12 : h + 12)],
      // 晚上十二点、晚上一点都过了零点，算第二天；已经在后半夜说的，先看当天的。
      _Part.night =>
        h == 12 ? [at(24)] : (h < 5 ? [if (day == null || day == today) at(h), at(h + 24)] : [at(h + 12)]),
      null when h == 12 => [at(12), if (!_lunch.hasMatch(src)) at(24)],
      null when _wakeUp.hasMatch(src) => [at(h)],
      null when h <= 6 || _evening.hasMatch(src) => [at(h + 12)],
      null => [at(h), at(h + 12)],
    };
  }

  /// 「晚上七点吃饭，八点看电影」的八点也是晚上：有几种可能的，取排在前一件后面的。
  List<int> _following(List<int> all) {
    final t = after;
    final ok = t == null
        ? all
        : [
            for (final m in all)
              if (m > t.hour * 60 + t.minute) m,
          ];
    return ok.isEmpty ? all : ok;
  }

  DateTime _on(DateTime d, int minutes) => DateTime(d.year, d.month, d.day, 0, minutes);

  DateTime? _once() {
    final d = day ?? today;
    final h = hour;
    if (h != null) {
      final picks = [for (final m in _following(_minutes(h, minute, part))) _on(d, m)];
      if (d != today) return picks.first.isAfter(now) ? picks.first : _past();
      for (final t in picks) {
        if (!t.isAfter(now)) continue;
        if (t != picks.first) {
          // 今天周四、十点过了，说「周四十点开会」：是下周四上午，不是今晚。
          if (sameWeekday) break;
          _why('${fmtClock(picks.first)} 已经过了，按 ${fmtClock(t)} 算的');
        }
        if (sameWeekday) _askWhichWeek();
        return t;
      }
      if (sameWeekday) return _on(_plus(7), _minutes(h, minute, part).first);
      if (day != null) return _past();
      _why('今天 ${fmtClock(picks.first)} 已经过了，按明天算的');
      return _on(_plus(1), _minutes(h, minute, part).first);
    }
    final p = partHour;
    if (p != null) {
      about = true;
      final t = DateTime(d.year, d.month, d.day, p);
      if (t.isAfter(now)) {
        if (sameWeekday) _askWhichWeek();
        return t;
      }
      if (d != today) return _past();
      final close = DateTime(d.year, d.month, d.day, part!.to);
      if (now.isBefore(close)) {
        // 下午四点说「下午提醒我」：三点过了，但下午还没过，往后放一小时，不出这个时段。
        final t1 = now.add(const Duration(hours: 1));
        final later = DateTime(t1.year, t1.month, t1.day, t1.hour, t1.minute);
        return later.isAfter(close) && close.difference(now) > const Duration(minutes: 10) ? close : later;
      }
      if (sameWeekday) return _on(_plus(7), p * 60);
      if (day != null) return _past();
      _why('今天$_partName已经过了，按明天算的');
      return _on(_plus(1), p * 60);
    }
    if (d.isBefore(today)) return _past();
    if (sameWeekday) _askWhichWeek();
    return d;
  }

  void _askWhichWeek() {
    final wd = fmtWeekday(today);
    _why('今天就是$wd，按今天记的。要是下$wd，说「改到下$wd」');
  }

  /// 只留第一条解释：「这种重复还不会记」比「今天九点过了」要紧。
  void _why(String s) => note = note.isEmpty ? s : note;

  DateTime? _past() {
    _fail(WhenBad.past, '这个时间已经过了');
    return null;
  }

  DateTime _firstOfRepeat() {
    final int? minutes;
    if (hour != null) {
      minutes = _following(_minutes(hour!, minute, part)).first;
    } else if (partHour != null) {
      about = true;
      minutes = partHour! * 60;
    } else if (repeat == ERepeat.daily || repeat == ERepeat.workday) {
      note = '没说几点，按早上九点记的';
      partHour = _Part.morning.at;
      minutes = partHour! * 60;
    } else {
      minutes = null;
    }
    bool fits(DateTime d) => switch (repeat) {
      ERepeat.workday => d.weekday <= DateTime.friday,
      ERepeat.weekly => d.weekday == onDay,
      ERepeat.monthly => d.day == onDay,
      _ => true,
    };
    final from = day ?? today;
    // 31 号最多隔一个月就有，62 天内一定找得到。
    for (var i = 0; ; i++) {
      final d = DateTime(from.year, from.month, from.day + i);
      if (!fits(d)) continue;
      if (minutes == null) return d;
      final t = _on(d, minutes);
      if (t.isAfter(now)) return t;
    }
  }

  String _rest() {
    // 「在明天下午三点提醒我」「大概三点左右」：紧挨着时间的介词跟着时间一起去掉。
    w = w.replaceAllMapped(RegExp('(?:大概|大约|差不多|在|于|等到|到)(?=\x00)'), (m) {
      if (m[0]!.startsWith('大') || m[0] == '差不多') about = true;
      return '\x00' * m[0]!.length;
    });
    // 「从明天开始每天背单词」剩下「背单词」，「约明天三点的会议室」剩下「约会议室」。
    for (final re in [_startFrom, if (repeat != ERepeat.none) _startAt, _of]) {
      w = w.replaceAllMapped(re, (m) => '\x00' * m[0]!.length);
    }
    final b = StringBuffer();
    for (var i = 0; i < src.length; i++) {
      if (w.codeUnitAt(i) != 0) b.writeCharCode(src.codeUnitAt(i));
    }
    final s = b
        .toString()
        .replaceAll(RegExp(r'\s*[，,、；;]\s*(?=[，,、。；;])'), '')
        .replaceAll(RegExp(r'^[\s，,。、；;：:！!？?]+|[\s，,。、；;：:！!]+$'), '');
    return end.isEmpty || s.isEmpty ? s : '$s（到 $end）';
  }
}

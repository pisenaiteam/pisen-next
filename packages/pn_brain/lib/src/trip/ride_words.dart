/// 对着叫车卡说的一句话 → 改什么。只认几种说法，认不出就说认不出，不猜。
library;

/// [at] 是「6 点半」这种钟点；[shift] 是「晚 20 分钟」，负的是提前。
typedef RideEdit = ({bool? lux, DateTime? at, Duration? shift, String? dest});

const _digits = {'零': 0, '一': 1, '二': 2, '两': 2, '三': 3, '四': 4, '五': 5, '六': 6, '七': 7, '八': 8, '九': 9};

/// 「十五」「二十」「8」→ 数。只到九十九，说时间够用。
int? _num(String? s) {
  if (s == null || s.isEmpty) return null;
  final n = int.tryParse(s);
  if (n != null) return n;
  final i = s.indexOf('十');
  if (i < 0) return s.length == 1 ? _digits[s] : null;
  final tens = i == 0 ? 1 : _digits[s.substring(0, i)];
  final ones = i == s.length - 1 ? 0 : _digits[s.substring(i + 1)];
  return tens == null || ones == null ? null : tens * 10 + ones;
}

const _n = '(?:\\d{1,3}|[零一二两三四五六七八九十]{1,3})';
final _lux = RegExp('专车|舒适|豪华|好一点的车|好点的车');
final _eco = RegExp('快车|经济|便宜|普通');
final _shiftMin = RegExp('(晚|过|推迟|再等|等|迟|早|提前)\\s*($_n|半)\\s*个?(半)?(分钟|小时|刻钟|刻)');

/// 「晚点再说」「等会儿」没说几分钟，按十分钟算，和卡上那颗「10 分钟后再提醒」一样。
const Duration _kABit = Duration(minutes: 10);
final _bit = RegExp('(晚|迟|早)一?点(?!半|钟|\\s*(?:\\d|[零一二三四五六七八九十]))|[等过]一?会');

/// 「好一点」「快一点」是比较，不是一点钟。
final _more = RegExp('([好快慢大小贵近远早晚迟新高]|便宜|舒服|宽敞|干净|安静)(?:一|有)?点(?!半|钟)');
final _clock = RegExp('(凌晨|早上|早晨|上午|中午|下午|傍晚|晚上|今晚)?\\s*($_n)\\s*(?:点|[:：])\\s*(半|一刻|三刻|$_n)?');
final _dest = RegExp(r'(?:改去|改到|目的地(?:改成|改为|换成|是)|换成去|去|到)\s*([^，。,.!！?？]{2,30})$');

RideEdit parseRideWords(String words, DateTime now) {
  final s = String.fromCharCodes(words.trim().runes.take(60));
  final bool? lux = _lux.hasMatch(s) ? true : (_eco.hasMatch(s) ? false : null);

  Duration? shift;
  final m = _shiftMin.firstMatch(s);
  if (m != null) {
    final unit = switch (m[4]) {
      '小时' => 60,
      '分钟' => 1,
      _ => 15,
    };
    final n = m[2] == '半' ? 0 : _num(m[2]);
    if (n != null) {
      final min = n * unit + (m[2] == '半' || m[3] != null ? unit ~/ 2 : 0);
      shift = Duration(minutes: m[1] == '早' || m[1] == '提前' ? -min : min);
    }
  }

  final bit = shift == null ? _bit.firstMatch(s) : null;
  if (bit != null) shift = bit[1] == '早' ? -_kABit : _kABit;

  DateTime? at;
  final c = shift == null ? _clock.firstMatch(s.replaceAllMapped(_more, (m) => m[1]!)) : null;
  if (c != null) {
    var h = _num(c[2]);
    final min = switch (c[3]) {
      null => 0,
      '半' => 30,
      '一刻' => 15,
      '三刻' => 45,
      final t => _num(t) ?? 0,
    };
    if (h != null && h < 24 && min < 60) {
      if (const {'下午', '傍晚', '晚上', '今晚'}.contains(c[1]) && h < 12) h += 12;
      if (c[1] == '中午' && h < 3) h += 12;
      at = DateTime(now.year, now.month, now.day, h, min);
      // 下午说「6 点半」是指晚上六点半；只有没说上午下午时才这样猜。
      if (c[1] == null && h < 12 && at.isBefore(now)) at = at.add(const Duration(hours: 12));
      if (at.isBefore(now)) at = DateTime(now.year, now.month, now.day + 1, h, min);
    }
  }

  // 「改到 7 点」「等到六点」里的「到」后面是钟点，不是地方。
  final d = at == null && shift == null ? _dest.firstMatch(s)?.group(1)?.trim() : null;
  return (lux: lux, at: at, shift: shift, dest: d);
}

/// 一句话里说到了哪些数。核对大模型写的话用：它写出来的每个数，原话里都得有，写错一个数比漏掉一句话更坑人。
library;

const _digit = {
  '零': 0, '〇': 0, '一': 1, '二': 2, '两': 2, '三': 3, '四': 4, //
  '五': 5, '六': 6, '七': 7, '八': 8, '九': 9,
};
const _unit = {'十': 10, '百': 100, '千': 1000};
const _big = {'万': 10000, '亿': 100000000};

final _run = RegExp(r'\d+|[零〇一二两三四五六七八九十百千万亿]+');
final _hasUnit = RegExp('[十百千万亿]');

/// 汉字数换成数：「二〇二六」2026，「一百二十五」125，「两千五」按口语是 2500，「三十万」300000。
int zhValue(String s) {
  if (!_hasUnit.hasMatch(s)) return _int(s.split('').map((c) => _digit[c]).join());
  var all = 0, part = 0, one = 0, last = 1;
  for (final c in s.split('')) {
    if (_digit[c] case final d?) {
      one = d;
      // 「两千零五」的五就是五。
      if (d == 0) last = 1;
    } else if (_unit[c] case final u?) {
      part += (one == 0 ? 1 : one) * u;
      one = 0;
      last = u;
    } else {
      // 「一亿两千万」：亿管前面全部，万只管刚说的两千。
      final b = _big[c]!, n = part + one, head = c == '亿' ? all + n : n;
      all = (head == 0 ? 1 : head) * b + (c == '亿' ? 0 : all);
      part = one = 0;
      last = b;
    }
  }
  // 「两千五」「三万五」：最后那个五是五百、五千。
  return all + part + (last >= 100 ? one * last ~/ 10 : one);
}

/// 「三十万」也会写成「30 万」，所以万、亿前后的数也各算一个。
Set<int> _forms(String run) => RegExp(r'^\d').hasMatch(run)
    ? {_int(run)}
    : {
        zhValue(run),
        for (final p in run.split(RegExp('[万亿]')))
          if (p.isNotEmpty) zhValue(p),
      };

/// 太长的（电话、单号）只认末 15 位，够分辨，也不会溢出。
int _int(String s) => int.parse(s.length > 15 ? s.substring(s.length - 15) : s);

Iterable<String> _runs(String s) =>
    _run.allMatches(s.replaceAll(RegExp(r'(?<=\d)[,，](?=\d{3})'), '')).map((m) => m[0]!);

/// 原话里有哪些数，连同常见的别种写法：「三点半」也会写成 15:30，「一个半」写成 1.5。
Set<int> numbersSaid(String s) {
  final out = <int>{0};
  for (final r in _runs(s)) {
    out.addAll(_forms(r));
    for (final c in r.split('')) {
      if (_digit[c] case final d?) out.add(d);
    }
  }
  if (RegExp('[点:：]').hasMatch(s)) {
    out.addAll([
      for (final n in out)
        if (n > 0 && n < 12) n + 12,
    ]);
  }
  if (s.contains('半')) out.addAll(const {5, 30, 50});
  if (s.contains('刻')) out.addAll(const {15, 45});
  return out;
}

/// 这些是话，不是数。
const _idioms = {'万一', '千万', '一一', '百万'};

/// [text] 里写的数，是不是都在 [said] 里。单个的「一」「两」多半不是数（一起、一致、两边），不看。
bool numbersOk(String text, String said) {
  final have = numbersSaid(said);
  for (final r in _runs(text)) {
    final zh = _digit.containsKey(r[0]) || _hasUnit.hasMatch(r[0]);
    if (zh && (_idioms.contains(r) || r.length < (_hasUnit.hasMatch(r) ? 2 : 3))) continue;
    if (!_forms(r).any(have.contains)) return false;
  }
  return true;
}

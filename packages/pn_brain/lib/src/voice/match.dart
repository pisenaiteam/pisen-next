/// 人说的叫法和清单里的名字对不上号时，找最像的那一条：「报告那条」→「交产品评审报告」。
library;

/// 低于这个就当没找到。两三个字的叫法对上一半就够像了，再低会张冠李戴。待样机定。
const _enough = 0.6;

/// 分数差在这以内算一样像，都给出来让人挑。
const _tie = 0.1;

final _noise = RegExp(r'[\s，,。.、！!？?：:「」“”"（）()·-]|那[条个件]|这[条个件]|待办|提醒|事情|任务|一下|[的了吧把]');

String _core(String s) => s.toLowerCase().replaceAll(_noise, '');

double likeness(String words, String name) {
  final a = _core(words), b = _core(name);
  if (a.isEmpty || b.isEmpty) return 0;
  if (a == b) return 1.2;
  if (a.length >= 2 && b.contains(a) || b.length >= 2 && a.contains(b)) return 1;
  final pool = b.split('');
  final same = a.split('').where(pool.remove).length / a.length;
  Set<String> pairs(String s) => {for (var i = 0; i + 1 < s.length; i++) s.substring(i, i + 2)};
  final pa = pairs(a);
  final near = pa.isEmpty ? 0.0 : pa.intersection(pairs(b)).length / pa.length;
  return (same + near) / 2;
}

/// 最像 [words] 的那几条，一条都不够像就是空的。
List<T> alike<T>(String words, Iterable<T> all, String Function(T) name) {
  final scored = [for (final x in all) (x, likeness(words, name(x)))];
  if (scored.isEmpty) return const [];
  final top = scored.map((e) => e.$2).reduce((a, b) => a > b ? a : b);
  if (top < _enough) return const [];
  return [
    for (final (x, v) in scored)
      if (v >= top - _tie && v >= _enough) x,
  ];
}

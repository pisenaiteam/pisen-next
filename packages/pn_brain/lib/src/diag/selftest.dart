/// 自检结果怎么说给人听。全是纯函数，规则只来自 `protocol/selftest.json` 生成的表。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../live.dart';

/// 一次自检的结论。
class SelfTestVerdict {
  const SelfTestVerdict(this.text, {this.level = Level.plain, this.roots = const []});
  final String text;
  final Level level;

  /// 最上游的那几项，重的在前。它们好了，跟着没过的才谈得上。
  final List<String> roots;
}

final Map<String, int> _order = {for (var i = 0; i < kDiagItems.length; i++) kDiagItems[i].id: i};
final Map<String, Set<String>> _up = {};

/// [id] 靠哪些项，包括间接的。
Set<String> upstreamOf(String id) => _up[id] ??= {
  for (final n in diagDef(id)?.needs ?? const <String>[]) ...{n, ...upstreamOf(n)},
};

/// 表里有的按表的先后，没有的（背夹比 App 新）放最后。
int diagOrder(String id) => _order[id] ?? kDiagItems.length;

/// 表里哪几项会让背夹自己重启或断电。测到它们时断开是正常的。
const Set<String> kDiagReboots = {'pwr.restart', 'pwr.kill', 'age.reboot'};

ELayer layerOf(DiagItem i) {
  final l = i.layer;
  return l == null || l == ELayer.none ? diagDef(i.id)?.layer ?? ELayer.none : l;
}

/// 轻重：零件和程序坏了在前，连接和网络其次，差设置、等人处理的最后。
int _weight(ELayer l) => switch (l) {
  ELayer.hardware => 0,
  ELayer.firmware => 1,
  ELayer.link || ELayer.app => 2,
  ELayer.network || ELayer.cloud || ELayer.none => 3,
  ELayer.config || ELayer.user => 4,
};

/// 每一层：多半怎么了、下一步做什么。
String _blame(ELayer l) => switch (l) {
  ELayer.hardware => '多半是硬件坏了，把这份结果交给维修。',
  ELayer.firmware => '多半是背夹程序的问题，不是零件坏。重启背夹再测一次，还不行就升级固件。',
  ELayer.link => '多半是蓝牙没连好，不是零件坏。让手机靠近背夹再测；还不行，关掉手机蓝牙再打开。',
  ELayer.app => '多半是手机 App 的问题，不是背夹坏。把 App 切到前台再测一次。',
  ELayer.network => '多半是网络的问题，不是背夹坏。换手机热点试一次：热点能用，就是路由器的事。',
  ELayer.cloud => '多半是第三方服务的问题，不是背夹坏。过一会儿再试。',
  ELayer.config => '是还差一步设置，不是坏了。',
  ELayer.user => '不是坏了，要你处理一下。',
  ELayer.none => '',
};

String _groupOf(String id) => kDiagGroups[diagDef(id)?.group] ?? '其他';
String _nameOf(String id) => diagDef(id)?.name ?? id;

/// 每一项连累了几项：靠着它的里面，没过和没测的。
Map<String, int> _hurtBy(Iterable<DiagItem> items) {
  final out = <String, int>{};
  for (final i in items) {
    if (i.st != EDiagSt.fail && i.st != EDiagSt.skip) continue;
    for (final u in upstreamOf(i.id)) {
      out[u] = (out[u] ?? 0) + 1;
    }
  }
  return out;
}

/// 门限没定、又没连累别人的，不急，也不说它坏了。
bool _weak(DiagItem i, Map<String, int> hurt) =>
    diagDef(i.id)?.basis == DiagBasis.tbd && !hurt.containsKey(i.id);

/// 从一批结果里找出最上游的那几项：自己没过、靠着的都没有没过的。重的在前。
List<DiagItem> diagRoots(Iterable<DiagItem> items) {
  final bad = {
    for (final i in items)
      if (i.st == EDiagSt.fail) i.id,
  };
  final hurt = _hurtBy(items);
  int weak(DiagItem i) => _weak(i, hurt) ? 1 : 0;
  return [
    for (final i in items)
      if (bad.contains(i.id) && !upstreamOf(i.id).any(bad.contains)) i,
  ]..sort((a, b) {
    final w = weak(a) - weak(b);
    if (w != 0) return w;
    final l = _weight(layerOf(a)) - _weight(layerOf(b));
    return l != 0 ? l : diagOrder(a.id) - diagOrder(b.id);
  });
}

/// 一句人话结论：哪里有问题、多半算谁的、下一步做什么。
SelfTestVerdict judgeSelfTest(Iterable<DiagItem> items) {
  final n = {for (final s in EDiagSt.values) s: items.where((i) => i.st == s).length};
  final absent = [
    for (final i in items)
      if (i.st == EDiagSt.absent) i.id,
  ]..sort((a, b) => diagOrder(a) - diagOrder(b));
  final roots = diagRoots(items);
  final out = StringBuffer();
  var level = Level.ok;

  if (roots.isEmpty) {
    final pass = n[EDiagSt.pass]!, human = n[EDiagSt.human]!, skip = n[EDiagSt.skip]!;
    if (pass + human + absent.length == 0) return const SelfTestVerdict('没有测到结果。');
    if (human > 0) level = Level.plain;
    out.write(human > 0 ? '测过的都正常，还有 $human 项要你看一眼。' : '没发现问题，$pass 项都通过了。');
    if (skip > 0) out.write('有 $skip 项这次没测。');
  } else {
    final top = roots.first, def = diagDef(top.id), layer = layerOf(top);
    final group = _groupOf(top.id);
    final same = roots.where((i) => _groupOf(i.id) == group).length;
    final hurt = _hurtBy(items);
    final tbd = def?.basis == DiagBasis.tbd, weak = _weak(top, hurt);
    out.write('$group：「${_nameOf(top.id)}」${same > 1 ? '等 $same 项' : ''}没通过。');
    // 门限没定的不能说成坏了；但连累了别的项的，是真的没反应，照样直说。
    out.write(weak ? '它的门限还没定，没过不等于坏了，用着正常就先不管。' : _blame(layer));
    if (tbd && !weak) out.write('它的门限还没定，数值只差一点的不算坏。');
    out.write(def == null ? 'App 还不认识这一项，更新 App 后再看。' : '${weak ? '要是真有毛病：' : '原因：'}${def.why}');
    // 这两层的「怎么查」是写给用户的；别的层是写给维修和工程师的，放在单项的说明里。
    if (def != null && (layer == ELayer.config || layer == ELayer.user)) out.write('怎么办：${def.fix}');
    if (hurt.containsKey(top.id)) out.write('它没过，后面 ${hurt[top.id]} 项也跟着没过或没测，先解决它。');
    final others = {for (final i in roots) _groupOf(i.id)}..remove(group);
    if (others.isNotEmpty) out.write('另外没通过的还有：${others.join('、')}。');
    if (n[EDiagSt.human]! > 0) out.write('还有 ${n[EDiagSt.human]} 项要你看一眼。');
    level = roots.any((i) => !_weak(i, hurt) && _weight(layerOf(i)) <= 1) ? Level.bad : Level.warn;
  }
  if (absent.isNotEmpty) out.write('没装的不算坏：${{for (final id in absent) _groupOf(id)}.join('、')}。');
  return SelfTestVerdict('$out', level: level, roots: [for (final r in roots) r.id]);
}

/// 结果列表，按表的先后。[items] 里缺的层、上下限、单位、问题从表里补上。
List<DiagRow> diagRows(Map<String, DiagItem> items) {
  final ids = items.keys.toList()..sort((a, b) => diagOrder(a) - diagOrder(b));
  return [
    for (final id in ids)
      DiagRow(_filled(items[id]!), title: _nameOf(id), group: _groupOf(id), why: _why(items[id]!, items)),
  ];
}

DiagItem _filled(DiagItem i) {
  final d = diagDef(i.id);
  return DiagItem(
    id: i.id,
    st: i.st,
    val: i.val,
    lo: i.lo ?? d?.lo,
    hi: i.hi ?? d?.hi,
    unit: i.unit ?? d?.unit,
    ms: i.ms,
    layer: layerOf(i),
    why: i.why,
    ask: i.ask ?? (d == null || d.askText.isEmpty ? null : d.askText),
    extra: i.extra,
  );
}

String _why(DiagItem i, Map<String, DiagItem> all) {
  final d = diagDef(i.id);
  if (d == null) return i.st == EDiagSt.fail ? 'App 还不认识这一项，更新 App 后再看。' : '';
  String? blockedBy(bool Function(EDiagSt s) test) {
    final ups = upstreamOf(i.id).where((u) => all[u] != null && test(all[u]!.st)).toList();
    if (ups.isEmpty) return null;
    ups.sort((a, b) => diagOrder(a) - diagOrder(b));
    return ups.first;
  }

  switch (i.st) {
    case EDiagSt.fail:
      final up = blockedBy((s) => s == EDiagSt.fail);
      return [
        if (up != null) '先看「${_nameOf(up)}」：它没过，这一项也会跟着没过。',
        if (d.basis == DiagBasis.tbd) '门限还没定，没过不等于坏了。',
        d.why,
        '怎么查：${d.fix}',
      ].join('\n');
    case EDiagSt.absent:
      return '没装，不算坏。';
    case EDiagSt.skip:
      final up = blockedBy((s) => s == EDiagSt.fail || s == EDiagSt.absent);
      if (up != null) return '「${_nameOf(up)}」没过或没装，这一项没法测。';
      return d.absent.contains('跳过') ? '这次没测：${d.absent}。' : '这次没测。';
    case EDiagSt.human:
      return d.askText;
    case EDiagSt.none || EDiagSt.pass || EDiagSt.running:
      return '';
  }
}

/// 按套件或点名的单项，接下来该测的是哪一项。[done] 是已经有结果的。
DiagDef? nextItem(EDiagSuite? suite, List<String> ids, Set<String> done) {
  for (final d in kDiagItems) {
    if (done.contains(d.id)) continue;
    if (suite != null ? d.suites.contains(suite) : ids.contains(d.id)) return d;
  }
  return null;
}

/// 正在测的时候给用户的一句话：在测什么、要不要他动手。
String progressText(DiagDef? cur) {
  if (cur == null) return '正在自检。';
  final ask = cur.by != DiagBy.human && cur.askText.isNotEmpty ? cur.askText : '';
  return ask.isEmpty ? '正在测：${cur.name}。' : '正在测：${cur.name}。$ask。';
}

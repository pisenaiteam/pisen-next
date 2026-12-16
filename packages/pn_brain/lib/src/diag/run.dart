/// 一次自检的进度和结果。边测边存盘：App 被系统杀掉再打开，还看得到测到哪、接着收。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../ids.dart';
import 'selftest.dart';

class SelfTestRun {
  SelfTestRun({
    required this.id,
    this.suite,
    this.ids = const [],
    this.rest = const [],
    required this.n,
    required this.boot,
    required this.at,
    this.running = true,
    this.note = '',
    Map<String, DiagItem>? items,
  }) : items = items ?? {};

  /// 读坏了、不像样都返回 null。
  static SelfTestRun? fromJson(Object? v) {
    if (v is! Map<String, dynamic> || v['items'] is! List) return null;
    int i(Object? x) => x is num ? x.toInt() : 0;
    List<String> strs(Object? x) => x is List ? x.whereType<String>().toList() : const [];
    final suite = v['suite'];
    return SelfTestRun(
      id: i(v['id']),
      suite: suite is String ? EDiagSuite.parse(suite) : null,
      ids: strs(v['ids']),
      rest: strs(v['rest']),
      n: i(v['n']),
      boot: i(v['boot']),
      at: DateTime.fromMillisecondsSinceEpoch(i(v['at'])),
      running: v['running'] == true,
      note: v['note'] is String ? v['note'] as String : '',
      items: {
        for (final x in v['items'] as List)
          if (x is Map<String, dynamic>) DiagItem.fromJson(x).id: DiagItem.fromJson(x),
      },
    );
  }

  /// 背夹给的编号。只是把上次结果读回来的填 0。
  final int id;

  /// null = 点名跑的单项，或者是在背夹屏上、用 USB 开始的。
  final EDiagSuite? suite;
  final List<String> ids;

  /// 一次最多点 24 项，多出来的等这一批跑完接着跑。
  List<String> rest;
  int n;

  /// 开始时背夹是第几次开机。变了 = 测的中途重启过。
  final int boot;
  final DateTime at;
  bool running;

  /// 没跑完的原因，接在结论前面。
  String note;

  /// 编号 → 结果，只放有结果的。
  final Map<String, DiagItem> items;

  /// 背夹说正在测的那一项。
  String? cur;

  /// 最后几项还没拿到，等连上再补。
  bool gap = false;

  /// 现在在测哪一项：背夹说了就信它，没说按表的先后推。
  DiagDef? get current => cur != null ? diagDef(cur!) : nextItem(suite, ids, items.keys.toSet());

  void put(DiagItem i) {
    if (i.id.isEmpty || i.st == EDiagSt.none) return;
    if (i.st == EDiagSt.running) {
      cur = i.id;
      return;
    }
    if (cur == i.id) cur = null;
    // 老化会一轮一轮地重跑，找的就是偶尔坏一次的：坏过的不许被后面一轮的通过盖掉。
    if (items[i.id]?.st == EDiagSt.fail && i.st == EDiagSt.pass) return;
    items[i.id] = _clean(i);
    if (items.length > n) n = items.length;
  }

  /// 背夹给的字都截到协议写的长度，免得撑爆界面和存盘。
  static DiagItem _clean(DiagItem i) => DiagItem(
    id: cut(i.id, 32),
    st: i.st,
    val: i.val,
    lo: i.lo,
    hi: i.hi,
    unit: i.unit == null ? null : cut(i.unit!, 12),
    ms: i.ms,
    layer: i.layer,
    why: i.why == null ? null : cut(i.why!, 160),
    ask: i.ask == null ? null : cut(i.ask!, 120),
    extra: i.extra == null ? null : cut(i.extra!, 240),
  );

  Map<String, dynamic> toJson() => {
    'id': id,
    if (suite != null) 'suite': suite!.wire,
    if (ids.isNotEmpty) 'ids': ids,
    if (rest.isNotEmpty) 'rest': rest,
    'n': n,
    'boot': boot,
    'at': at.millisecondsSinceEpoch,
    'running': running,
    if (note.isNotEmpty) 'note': note,
    'items': [for (final i in items.values) i.toJson()],
  };
}

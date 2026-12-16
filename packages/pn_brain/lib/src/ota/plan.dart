/// 一次升级走到哪了。每走一步先存盘：App 被系统杀掉、背夹断开，回来都从这里接着走。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../ids.dart';

enum OtaStage {
  /// 把缺的几块下到手机上。
  get,

  /// 传给背夹、让它核对。
  send,

  /// 都核对过了，等时机叫背夹重启换新。
  apply,

  /// 叫过了，等它回来对版本。
  settle,
}

class OtaPlan {
  OtaPlan({
    required this.run,
    required this.at,
    required this.touched,
    this.stage = OtaStage.get,
    List<EOtaTarget>? round,
    Set<EOtaTarget>? sent,
    Map<EOtaTarget, int>? tries,
    this.boot = 0,
    this.appliedAt = 0,
    this.resDirty = false,
    this.forgot = 0,
  }) : round = round ?? [],
       sent = sent ?? {},
       tries = tries ?? {};

  static OtaPlan? fromJson(Object? v) {
    if (v is! Map<String, dynamic>) return null;
    int i(Object? x) => x is int ? x : 0;
    EOtaTarget? t(Object? x) => EOtaTarget.values.where((e) => e.wire == x).firstOrNull;
    List<EOtaTarget> list(Object? x) => x is List ? [for (final e in x) ?t(e)] : [];
    final tries = v['tries'];
    final stage = OtaStage.values.where((s) => s.name == v['stage']).firstOrNull;
    if (stage == null || v['run'] is! String) return null;
    return OtaPlan(
      run: v['run'] as String,
      at: i(v['at']),
      touched: i(v['touched']),
      stage: stage,
      round: list(v['round']),
      sent: list(v['sent']).toSet(),
      tries: {
        if (tries is Map)
          for (final e in tries.entries) ?t(e.key): i(e.value),
      },
      boot: i(v['boot']),
      appliedAt: i(v['applied']),
      resDirty: v['res_dirty'] == true,
      forgot: i(v['forgot']),
    );
  }

  /// 这一轮的埋点编号。每装一轮算一次新的升级，诊断页才不会把两轮混着看。
  String run;

  /// 这一轮从什么时候开始，Unix 毫秒。
  int at;

  /// 上一次有进展的时候。
  int touched;
  OtaStage stage;

  /// 这一轮装哪几块。空 = 还没定。
  List<EOtaTarget> round;

  /// 这一轮里背夹已经核对过的。背夹中途重启也不重传：内容还在它的暂存区里。
  final Set<EOtaTarget> sent;

  /// 每一块叫背夹装过几次。
  final Map<EOtaTarget, int> tries;

  /// 叫它重启时是第几次开机。变了 = 真的重启过。
  int boot;
  int appliedAt;

  /// 字库写了一半：这时停下来，背夹屏上会缺字。
  bool resDirty;

  /// 背夹重启后忘了核对到哪、要重新交的次数。
  int forgot;

  void newRound(List<EOtaTarget> r, int now) {
    round = r;
    sent.clear();
    at = now;
    run = newId('ot');
  }

  Map<String, dynamic> toJson() => {
    'run': run,
    'at': at,
    'touched': touched,
    'stage': stage.name,
    'round': [for (final t in round) t.wire],
    'sent': [for (final t in sent) t.wire],
    'tries': {for (final e in tries.entries) e.key.wire: e.value},
    'boot': boot,
    'applied': appliedAt,
    if (resDirty) 'res_dirty': true,
    if (forgot > 0) 'forgot': forgot,
  };
}

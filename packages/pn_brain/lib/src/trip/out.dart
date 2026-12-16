/// 办一件事的结果，和把进度报给背夹的那一圈。叫车、比价共用。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../kernel.dart';
import '../live.dart';
import 'util.dart';

/// 正在办的时候隔多久报一声。背夹 15 秒没听到新进展，就当没收到结果（pn_ride.c 的 ORDER_WAIT_MS）。
const Duration _kBeat = Duration(seconds: 10);

/// 办一件事的结果，照着写进 act_put。
final class Out {
  const Out(this.st, this.title, this.text, {this.yes, this.no, this.err});
  final EActSt st;
  final String title;
  final String text;
  final ClipButton? yes;
  final ClipButton? no;
  final String? err;
}

/// 先报「正在办」，办完报结果。抛 [BrainError] 就是没办成；说不准办没办成的报「不确定」。
Future<void> perform(Act a, String title, Future<Out> Function() work) async {
  await a.put(EActSt.running, title: title);
  final beat = Timer.periodic(_kBeat, (_) => aside(a.put(EActSt.running, title: title)));
  Out r;
  try {
    r = await work();
  } on BrainError catch (e) {
    r = Out(
      e.maybeDone ? EActSt.unknown : EActSt.failed,
      '没办成',
      dot(e.text),
      // 没填账号、授权过期的，直接带他去填。和 act 模块兜底时给的是同一颗按钮。
      yes: e.fix == Fix.configure
          ? ClipButton(label: '去手机上填', run: ERun.openPhone, arg: 'setup:${e.arg ?? ''}')
          : null,
      err: e.code,
    );
  } finally {
    beat.cancel();
  }
  await a.put(r.st, title: r.title, text: r.text, yes: r.yes, no: r.no, err: r.err);
}

/// 背夹推来的东西分给谁、什么时候回「收到」。
///
/// 规矩：
/// - 登记的人全部正常办完才回「收到」；有一个抛错就不回，背夹会重发，所以处理要可以重复。
/// - 没人登记的照样回，不然背夹一直重发，还会堵住它的发件箱。
/// - 同一种推送按到的顺序办，不同种的互不等待。
/// - 身份还没确认完就到的先留着，确认了再分；确认不了就不回。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../kernel.dart';
import 'consts.dart';

typedef _Reg = ({bool Function(ClipPush p) match, Future<void> Function(ClipPush p) fn});

/// 登记表，整个 App 一份。
class PushDesk {
  PushDesk(this._trace);
  final TracePort Function() _trace;
  final List<_Reg> _regs = [];

  /// 已经说过「没人要」的推送类型，同一种只记一次。
  final Set<String> _unheard = {};

  void on<T extends ClipPush>(Future<void> Function(T p) fn) =>
      _regs.add((match: (p) => p is T, fn: (p) => fn(p as T)));

  /// [own]：link 自己已经处理过，没有别人要也不算没人要。
  Future<void> give(ClipPush p, {required bool own}) async {
    final to = [
      for (final r in _regs)
        if (r.match(p)) r.fn,
    ];
    if (to.isEmpty) {
      if (!own && _unheard.add(p.type)) _trace()(kUnheard, s: p.type);
      return;
    }
    // 一个出错，其余的照样办完；最后再把错抛出去，这一条就不回「收到」。
    await Future.wait([for (final f in to) Future.sync(() => f(p))]);
  }
}

/// 一条连接上的推送。连接断了就作废，没轮到的不再办：没回过「收到」，背夹自己会留着或另外问用户。
class PushLane {
  PushLane(this._desk, this._own) {
    _gate.future.ignore();
  }
  final PushDesk _desk;

  /// link 自己先处理。返回 true = 这一种归 link 管。
  final Future<bool> Function(ClipPush p) _own;

  final Completer<void> _gate = Completer();
  final Map<String, Future<void>> _tail = {};
  bool _shut = false;

  /// 身份确认了，开始分。
  void open() {
    if (!_gate.isCompleted) _gate.complete();
  }

  void shut() {
    _shut = true;
    if (!_gate.isCompleted) _gate.completeError(const LinkClosed('closed'));
  }

  Future<void> add(ClipPush p) {
    final job = (_tail[p.type] ?? Future<void>.value()).then((_) => _one(p));
    _tail[p.type] = job.then((_) {}, onError: (Object _) {});
    return job;
  }

  Future<void> _one(ClipPush p) async {
    await _gate.future;
    if (_shut) throw const LinkClosed('closed');
    final own = await _own(p);
    await _desk.give(p, own: own).timeout(kPushLimit);
  }
}

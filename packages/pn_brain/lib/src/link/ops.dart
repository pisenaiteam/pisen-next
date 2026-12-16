/// 慢操作：背夹先回一个编号，办完再推 op_done。
library;

import 'dart:async';
import 'dart:collection';

import 'package:pn_protocol/pn_protocol.dart';

import '../live.dart';
import 'consts.dart';
import 'errors.dart';

class OpBox {
  final Map<int, Completer<PushOpDone>> _wait = {};

  /// 结果比等它的人先到：小操作常常应答刚回来、结果就跟着到了。
  final LinkedHashMap<int, PushOpDone> _early = LinkedHashMap();

  void done(PushOpDone p) {
    if (_wait.remove(p.opId) case final Completer<PushOpDone> c) return c.complete(p);
    _early[p.opId] = p;
    if (_early.length > kOpDoneKeep) _early.remove(_early.keys.first);
  }

  Future<String> wait(int opId, Duration timeout) async {
    final PushOpDone p;
    if (_early.remove(opId) case final PushOpDone e) {
      p = e;
    } else {
      final c = _wait[opId] = Completer();
      p = await c.future.timeout(
        timeout,
        onTimeout: () {
          _wait.remove(opId);
          throw brainOf(const ClipError(ClipErrKind.timeout, ClipErr.timeout, op: 'op_done'));
        },
      );
    }
    final text = p.text ?? '';
    if (p.ok) return text;
    final e = brainOf(ClipError.refused(p.op, p.err ?? ClipErr.internal));
    throw text.isEmpty ? e : BrainError(sentence(text), fix: e.fix, code: e.code);
  }

  /// 断线了。这条推送背夹不会补发，编号重启后又从头数，所以等着的都算说不准，留着的不能再用。
  void lost() {
    final e = brainOf(const ClipError.closed());
    for (final c in _wait.values.toList()) {
      c.completeError(e);
    }
    _wait.clear();
    _early.clear();
  }
}

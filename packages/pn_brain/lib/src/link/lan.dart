/// 局域网直连（docs/02 第 8 节）。大文件走这里快十倍；开不起来就当没有，照旧走蓝牙。
///
/// 有它在，背夹的文件和说话声全往它这边送，哪怕蓝牙已经断过、换了新会话。所以新会话开始之前，
/// 上一条蓝牙连接留下的局域网必须关掉，不然新会话什么都收不到。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import 'consts.dart';
import 'core.dart';
import 'line.dart';

class LanLine {
  LanLine(this._core, this._line);
  final LinkCore _core;
  final Line _line;

  ClipClient? _c;
  Future<ClipClient?>? _opening;
  Timer? _idle;
  int _users = 0;

  /// 已经通了才有。蓝牙断了它还能撑 30 秒，把手上的文件传完。
  ClipClient? get client => _c?.isUp ?? false ? _c : null;

  bool get _worth {
    final f = _core.lanFailedMs;
    return _line.caps.contains('lan') &&
        _core.wifiUp &&
        _line.client.isUp &&
        (f == null || _core.ms() - f >= kLanCool.inMilliseconds);
  }

  /// 能开就开，已经开着就用现成的；开不了返回 null。[kb] 是打算传多少，只进埋点。
  Future<ClipClient?> open(int kb) async {
    if (client case final ClipClient c) return c;
    if (!_worth) return null;
    return _opening ??= _open(kb).whenComplete(() => _opening = null);
  }

  Future<ClipClient?> _open(int kb) async {
    _core.k.trace(TraceName.lanOpen, a: kb);
    try {
      final c = await _line.client.openLan(ttlS: kLanTtlS);
      _core.k.trace(TraceName.lanConn);
      _core.lanFailedMs = null;
      if (!_line.client.isUp) {
        unawaited(c.close());
        return null;
      }
      _c = c;
      unawaited(c.closed.then((_) => _idle?.cancel()));
      if (_users == 0) _leave();
      return c;
    } on ClipError catch (e) {
      _core.k.trace(TraceName.lanConn, ok: false, s: e.code);
      _core.lanFailedMs = _core.ms();
      return null;
    }
  }

  /// 有人在传文件，别关。
  void hold() {
    _users++;
    _idle?.cancel();
  }

  void release() {
    if (--_users == 0) _line.client.isUp ? _leave() : close();
  }

  void _leave() {
    _idle?.cancel();
    if (client == null) return;
    _idle = Timer(kLanIdle, () {
      // 正在办长活的，后面多半还有文件
      if (_users > 0) return;
      _core.busy.isEmpty ? _c?.close() : _leave();
    });
  }

  /// 蓝牙断了：没人在用就马上关；有人在传，留给它传完，最晚到下一个会话开始（背夹 30 秒后自己也会关）。
  void orphaned() => _users == 0 ? close() : _core.lanLeft = this;

  void close() {
    _idle?.cancel();
    unawaited(_c?.close());
  }
}

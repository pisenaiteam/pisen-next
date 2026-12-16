/// 一键连接：打开浏览器让用户授权，再接回来。怎么换令牌、存令牌是服务包的事。
library;

import 'dart:async';

import 'package:pn_services/pn_services.dart';

import '../kernel.dart';
import '../live.dart';
import 'advice.dart';
import 'loopback.dart';

/// 一次授权最多等多久。钉钉可能要连着点五次，中间还要登录、收验证码，给得宽一点。待真机定。
const Duration kAuthMax = Duration(minutes: 10);

/// 正在走的一次授权。
class AuthRun {
  AuthRun(this.id, this.at);
  final ServiceId id;

  /// 什么时候打开的浏览器。
  final DateTime at;
  late final Future<void> _done;
  Loopback? _back;

  /// 手机清空了，这一次的结果不能留。
  bool _void = false;
}

class Authorizer {
  Authorizer(this._k, this._save);
  final Kernel _k;

  /// 把 [open] 存盘。
  final Future<void> Function() _save;

  /// 浏览器正开着的那一次。系统这时候可能把 App 收走，存了盘，下次打开才知道要说什么。
  AuthRun? get open => _now;
  AuthRun? _now;

  /// 没连上抛 [BrainError]，写清楚为什么、下一步做什么。
  Future<void> run(DefaultServiceHub hub, ServiceId id) {
    if (_now case final now?) {
      // 连着点两下，或者退出去又进来点：还是原来那一次。
      if (now.id == id) return now._done;
      throw BrainError('正在连${serviceName(now.id)}。先在浏览器里点完，再来连这个。', code: 'busy');
    }
    final r = _now = AuthRun(id, _k.now());
    return r._done = _run(hub, r);
  }

  Future<void> _run(DefaultServiceHub hub, AuthRun r) async {
    final id = r.id;
    await _save();
    try {
      await _connect(hub, r).timeout(kAuthMax);
    } on ServiceException catch (e) {
      throw authFailed(id, e);
    } on BrainError {
      rethrow;
    } on Object catch (e) {
      final late = e is TimeoutException;
      throw BrainError(
        '${late ? '等了 ${kAuthMax.inMinutes} 分钟没等到结果' : '没连上'}。再点一次「连接」。',
        fix: Fix.retry,
        arg: id.name,
        code: late ? 'timeout' : '${e.runtimeType}',
      );
    } finally {
      await r._back?.close();
      if (identical(_now, r)) _now = null;
      await _save();
    }
  }

  Future<void> _connect(DefaultServiceHub hub, AuthRun r) async {
    try {
      await _open(hub, r);
    } finally {
      // 浏览器还开着，手机就清空了：迟到的令牌可能已经存下（最后敲门那一步没过，也是存过的），删掉。
      // 手机说不定马上要给别人了。
      if (r._void) await hub.disconnect(r.id);
    }
    if (r._void) {
      throw BrainError('手机上的数据刚清空过，这次连接不算。要用时再点一次「连接」。', arg: r.id.name, code: 'wiped');
    }
  }

  Future<void> _open(DefaultServiceHub hub, AuthRun r) async {
    try {
      await hub.connect(r.id);
    } on ServiceException catch (e) {
      // 注册就没通过，多半是不收 pisennext:// 这种回跳地址，换成本机网址再来一次。
      // 这时浏览器还没打开过，用户看不出重来了。
      if (!'${e.code}'.startsWith('register:')) rethrow;
      final back = r._back = await Loopback.open();
      await hub.connect(r.id, redirect: back.uri);
    }
  }

  /// 手机清空了：正开着的那一次不算，可以马上重新连。
  void forget() {
    _now?._void = true;
    _now = null;
  }

  Future<void> close() async => _now?._back?.close();
}

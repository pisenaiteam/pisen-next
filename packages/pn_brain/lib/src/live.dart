/// 大脑给界面的两样基本东西：会变的值，和能直接念给用户听的错误。
library;

import 'dart:async';

/// 一个会变的值。先读 [value]，再听 [changes]；[changes] 只给变化，不重放当前值，可以多人听。
abstract interface class Live<T> {
  T get value;
  Stream<T> get changes;
}

/// [Live] 的唯一实现。模块自己拿着 [Cell]，对外只给 [Live]。
final class Cell<T> implements Live<T> {
  Cell(this._value);
  T _value;
  final _c = StreamController<T>.broadcast(sync: false);

  @override
  T get value => _value;
  set value(T v) {
    if (identical(_value, v) || _value == v) return;
    _value = v;
    if (!_c.isClosed) _c.add(v);
  }

  @override
  Stream<T> get changes => _c.stream;

  Future<void> close() => _c.close();
}

/// 一行状态用什么颜色。
enum Level { plain, busy, ok, warn, bad }

/// 出错时，旁边那颗按钮该做什么。
enum Fix {
  none,

  /// 连上背夹再试。
  connect,
  retry,

  /// 打开别的 App 或网页，地址在 [BrainError.arg]。
  open,

  /// 去「连接与授权」填这一项，[BrainError.arg] 是 ServiceId 的名字。
  configure,

  /// 去给权限，[BrainError.arg] 是 bluetooth、location、calendar、camera、notifications、phone 之一。
  permission,

  /// 到背夹上按一下。
  onClip,

  /// 先升级。
  upgrade,
}

/// 命令没办成。[text] 是给用户看的大白话：出了什么事、下一步做什么。
class BrainError implements Exception {
  const BrainError(this.text, {this.fix = Fix.none, this.arg, this.code, this.maybeDone = false});
  final String text;
  final Fix fix;
  final String? arg;

  /// 只进日志，不上屏。
  final String? code;

  /// 写操作超时：对方可能已经办了，先查再说，不许直接重来。
  final bool maybeDone;

  static const BrainError noClip = BrainError('背夹没连上。把它靠近手机再试。', fix: Fix.connect, code: 'no_clip');

  @override
  String toString() => 'BrainError(${code ?? ''})';
}

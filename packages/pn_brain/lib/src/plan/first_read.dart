/// 启动时读自己那份存盘，读出来了才开工。日程和入会都用它。
library;

import 'dart:async';

import '../link/consts.dart' show kLoadAgain;
import '../store.dart';

/// 手机重启后还没解锁过、同时开的文件太多时，文件在、却读不出来（见 [Store.json]）。当成没有的话，接着一存就把原来的
/// 盖掉了，所以隔一会儿再读，读出来以前什么都不写。
class FirstRead {
  FirstRead(this._store, this._file);

  final Store _store;
  final String _file;

  void Function(Map<String, dynamic>? j)? _then;
  Timer? _again;

  /// 第几次开。停掉以前那次读到的不要。
  int _turn = 0;

  /// 读出来了，可以写了。
  bool done = false;

  /// 第一次读有了结果：读出来，或者这会儿读不出来。
  Future<void> tried = Future.value();

  /// 读出来就叫一次 [then]，没有这个文件给 null。这一次没读成也返回，后面隔 [kLoadAgain] 自己再来。
  Future<void> start(void Function(Map<String, dynamic>? j) then) {
    done = false;
    _then = then;
    return tried = _read(++_turn);
  }

  Future<void> _read(int turn) async {
    final Map<String, dynamic>? j;
    try {
      j = await _store.json(_file);
    } on Object {
      if (turn == _turn) _again = Timer(kLoadAgain, () => unawaited(_read(turn)));
      return;
    }
    if (turn != _turn) return;
    final then = _then!;
    _then = null;
    done = true;
    then(j);
  }

  void stop() {
    _turn++;
    _again?.cancel();
    _then = null;
  }

  /// 用户清空了手机数据：盘上那份马上要删，不再去读。返回 true = 还没读出来过，叫的人要自己接着开工。
  bool blank() {
    final waiting = _then != null;
    stop();
    done = true;
    return waiting;
  }
}

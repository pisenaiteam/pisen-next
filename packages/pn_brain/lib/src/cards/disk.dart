/// 一个模块自己的存盘文件：读出来以前，谁来都先等着。推送卡和办事都用它。
library;

import 'dart:async';

import '../plan/first_read.dart';
import '../store.dart';

/// 手机重启后还没解锁过时读不出来，隔几秒再读（见 [FirstRead]）。这期间不能当成没有：
/// 一写就把原来的盖掉，一对账就把背夹上的卡全撤了。
final class Disk {
  Disk(Store store, String file, this._load) : _file = FirstRead(store, file);
  final FirstRead _file;
  final void Function(Map<String, dynamic>? j) _load;
  final _read = Completer<void>();
  Future<void>? _tried;

  /// 试读过一次：读出来了，或者这会儿读不出来。启动时只等到这里，不挡着后面的模块。
  Future<void> get tried => _tried ??= _file.start((j) {
    _load(j);
    _read.complete();
  });

  /// 读出来了。要用存盘内容的都等它。
  Future<void> get loaded {
    unawaited(tried);
    return _read.future;
  }

  bool get done => _file.done;

  void stop() => _file.stop();

  /// 用户清空了数据：盘上那份马上要删，不读了，直接接着用。
  void blank() {
    _file.blank();
    _tried = Future.value();
    if (!_read.isCompleted) _read.complete();
  }
}

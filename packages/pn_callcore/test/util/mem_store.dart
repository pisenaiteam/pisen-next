import 'dart:async';

import 'package:pn_callcore/pn_callcore.dart';

/// 内存里的存储，能装作写失败、写得慢。
class MemStore implements CallBookStore {
  MemStore([this.text]);
  String? text;
  final List<String> broken = [];
  Object? readError;
  Object? writeError;

  /// 给了就等它完成才算写完。
  Completer<void>? gate;
  int writes = 0;

  @override
  Future<String?> read() async => readError == null ? text : throw readError!;

  @override
  Future<void> write(String json) async {
    writes++;
    await gate?.future;
    if (writeError != null) throw writeError!;
    text = json;
  }

  @override
  Future<void> keepBroken(String json) async => broken.add(json);
}

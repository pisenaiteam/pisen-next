import 'dart:io';

import 'package:test/test.dart';

/// 在 asan + ubsan 下编一遍 C 代码，跑 test/c 里的全部测试和模糊测试。动态库那份没开 asan，越界查不出来。
void main() {
  test(
    'C 侧测试',
    () async {
      final out = await Directory.systemTemp.createTemp('pn_callcore_c');
      addTearDown(() => out.delete(recursive: true));
      final r = await Process.run('/bin/sh', ['tool/c_test.sh', out.path]);
      expect(r.exitCode, 0, reason: '${r.stdout}\n${r.stderr}');
      final done = RegExp(r'：\d+ 项检查，0 项失败').allMatches(r.stdout as String).length;
      expect(done, Directory('test/c').listSync().where((f) => f.path.endsWith('.c')).length);
    },
    testOn: 'mac-os || linux',
    timeout: const Timeout(Duration(minutes: 15)),
  );
}

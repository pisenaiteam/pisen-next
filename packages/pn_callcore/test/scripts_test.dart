import 'dart:convert';
import 'dart:io';

import 'package:test/test.dart';

import 'util/player.dart';

/// 剧本都在 test/scripts：sim-* 是调研 05 §6.2 的 14 个模拟来电，old-* 是旧仓库 tools/callsec/dialog/sim.py 和
/// 旧 App demo_call_link.dart 的剧本（假模型的回答取自 2026-10-30 用真模型跑出来的记录）。
void main() {
  final files =
      Directory('test/scripts').listSync().whereType<File>().where((f) => f.path.endsWith('.json')).toList()
        ..sort((a, b) => a.path.compareTo(b.path));

  test('14 个模拟来电一个不少', () {
    expect(files.where((f) => f.uri.pathSegments.last.startsWith('sim-')).length, 14);
  });

  for (final f in files) {
    final s = jsonDecode(f.readAsStringSync()) as J;
    test('${f.uri.pathSegments.last.split('.').first} ${s['name']}', () => playScript(s));
  }
}

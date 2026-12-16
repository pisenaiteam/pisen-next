import 'dart:io';

import 'package:code_assets/code_assets.dart';
import 'package:hooks/hooks.dart';
import 'package:native_toolchain_c/native_toolchain_c.dart';

/// 把 src/ 下的 C 编成一个动态库。App（安卓、iOS、macOS）和云端（Linux）构建时自动跑，不用另外装东西，
/// 只要平台本来就有的 C 编译器（NDK、Xcode、clang）。
void main(List<String> args) async {
  await build(args, (input, output) async {
    if (!input.config.buildCodeAssets) return;
    final os = input.config.code.targetOS;
    final own = Directory.fromUri(
      input.packageRoot.resolve('src/'),
    ).listSync().whereType<File>().map((f) => f.uri.pathSegments.last);
    await CBuilder.library(
      name: 'pn_callcore',
      assetName: 'src/bindings.dart',
      std: 'c11',
      sources: [
        for (final f in own.toList()..sort())
          if (f.endsWith('.c')) 'src/$f',
        'src/third_party/cJSON/cJSON.c',
      ],
      includes: ['src', 'src/third_party/cJSON'],
      // cJSON 默认允许套 1000 层，外面来的内容用不着这么深，省得栈不够。
      defines: {'CJSON_NESTING_LIMIT': '32'},
      flags: ['-fvisibility=hidden'],
      libraries: [if (os == OS.android || os == OS.linux) 'm'],
    ).run(input: input, output: output);
  });
}

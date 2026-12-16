import 'dart:io';

import 'package:code_assets/code_assets.dart';
import 'package:test/test.dart';

import '../hook/build.dart' as hook;

/// 给别的平台各编一遍动态库：App 的整包构建又慢又少跑，C 代码在那边编不过要能早点知道。没装工具链的跳过。
void main() {
  final ndk = _ndk();
  final xcode =
      Platform.isMacOS && Process.runSync('xcrun', ['--sdk', 'iphoneos', '--show-sdk-path']).exitCode == 0;

  void build(String name, OS os, Architecture arch, {IOSSdk? sdk, CCompilerConfig? cc, Object? skip}) {
    test(
      name,
      () => testCodeBuildHook(
        mainMethod: hook.main,
        targetOS: os,
        targetArchitecture: arch,
        targetIOSSdk: sdk,
        targetIOSVersion: 13,
        targetAndroidNdkApi: 24,
        cCompiler: cc,
        check: (input, output) {
          final lib = File.fromUri(output.assets.code.single.file!);
          expect(lib.lengthSync(), greaterThan(100 << 10));
        },
      ),
      skip: skip,
      timeout: const Timeout(Duration(minutes: 10)),
    );
  }

  final noNdk = ndk == null ? '没装 NDK（设 ANDROID_NDK_HOME）' : false;
  final noXcode = xcode ? false : '没装 Xcode 的 iOS SDK';
  build('安卓 arm64', OS.android, Architecture.arm64, cc: ndk, skip: noNdk);
  build('安卓 arm 32 位', OS.android, Architecture.arm, cc: ndk, skip: noNdk);
  build('安卓 x64', OS.android, Architecture.x64, cc: ndk, skip: noNdk);
  build('iPhone', OS.iOS, Architecture.arm64, sdk: IOSSdk.iPhoneOS, skip: noXcode);
  build('iPhone 模拟器', OS.iOS, Architecture.arm64, sdk: IOSSdk.iPhoneSimulator, skip: noXcode);
}

CCompilerConfig? _ndk() {
  final env = Platform.environment, home = env['HOME'];
  final roots = [
    ?env['ANDROID_NDK_HOME'],
    for (final sdk in [
      ?env['ANDROID_HOME'],
      '$home/.cache/backclip-android/sdk',
      '$home/Library/Android/sdk',
      '$home/Android/Sdk',
    ])
      if (Directory('$sdk/ndk').existsSync())
        for (final d in Directory('$sdk/ndk').listSync().reversed) d.path,
  ];
  for (final r in roots) {
    final prebuilt = Directory('$r/toolchains/llvm/prebuilt');
    if (prebuilt.existsSync()) {
      final bin = '${prebuilt.listSync().whereType<Directory>().first.path}/bin';
      return CCompilerConfig(
        compiler: Uri.file('$bin/clang'),
        archiver: Uri.file('$bin/llvm-ar'),
        linker: Uri.file('$bin/ld.lld'),
      );
    }
  }
  return null;
}

/// 和原生代码的唯一一条通道。
///
/// 除蓝牙以外的手机能力都走这里，原生侧在：苹果 `apple/*.swift`（iOS、macOS 共用），
/// 安卓 `android/app/src/main/kotlin/com/pisen/next/*.kt`。方法名是「能力.动作」，
/// 没有的能力回 `unsupported`，不许假装成功。
library;

import 'dart:async';

import 'package:flutter/services.dart';

/// 原生能力失败。[code] 给程序看：denied 没授权、unsupported 这台手机没有、failed 其他。
class HostError implements Exception {
  const HostError(this.code, [this.detail = '']);
  final String code;
  final String detail;

  @override
  String toString() => 'HostError($code${detail.isEmpty ? '' : '：$detail'})';
}

class Native {
  Native();

  static const methods = MethodChannel('pisen_next/native');
  static const events = EventChannel('pisen_next/events');

  Stream<Map<String, Object?>>? _events;

  /// 原生侧主动报的事，一条一个 Map，`t` 是类型。
  Stream<Map<String, Object?>> on(String type) =>
      (_events ??= events
              .receiveBroadcastStream()
              .where((e) => e is Map)
              .map((e) => (e as Map).cast<String, Object?>())
              .asBroadcastStream())
          .where((e) => e['t'] == type);

  Future<T?> call<T>(String method, [Map<String, Object?> args = const {}]) async {
    try {
      return await methods.invokeMethod<T>(method, args);
    } on MissingPluginException {
      throw HostError('unsupported', method);
    } on PlatformException catch (e) {
      // message 由我们自己的原生代码写，不含内容和密钥。
      throw HostError(e.code, e.message ?? method);
    }
  }

  Future<Map<String, Object?>> map(String method, [Map<String, Object?> args = const {}]) async =>
      (await call<Map<Object?, Object?>>(method, args))?.cast<String, Object?>() ?? const {};
}

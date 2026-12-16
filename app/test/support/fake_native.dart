import 'dart:ui' show AppLifecycleState;

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/host/app_host.dart';
import 'package:pisen_next/host/native.dart';

/// 切前后台。走引擎真实的消息通道，中间状态由框架自己补齐。
Future<void> setLife(AppLifecycleState s) => TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
    .handlePlatformMessage('flutter/lifecycle', const StringCodec().encodeMessage('$s'), (_) {});

/// 假的原生侧：记下每次调用，按方法名给答案。
class FakeNative {
  FakeNative({String platform = 'ios', String dataDir = '/tmp/none'}) {
    replies['env'] = (_) => {
      'platform': platform,
      'dataDir': dataDir,
      'model': 'iPhone 15 Pro',
      'os': 'iOS 26.5',
      'version': '0.1.0 (1)',
      'bundle': 'com.pisen.next.dev',
      'woken': false,
    };
    // 默认全都没问过。蓝牙没授权时不会去碰蓝牙插件，测试里也就不需要假蓝牙。
    replies['perm.status'] = (a) => perms[a['p']] ?? 'ask';
    replies['perm.request'] = (a) => perms[a['p']! as String] = answer;
    replies['bg.state'] = (_) => {'running': false, 'battery': false, 'maker': 'Xiaomi'};
    final m = TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
    m.setMockMethodCallHandler(Native.methods, (c) async {
      final args =
          (c.arguments as Map<Object?, Object?>?)?.cast<String, Object?>() ?? const <String, Object?>{};
      calls.add((c.method, args));
      return replies[c.method]?.call(args);
    });
    m.setMockStreamHandler(
      Native.events,
      MockStreamHandler.inline(
        onListen: (_, sink) {
          _sink = sink;
        },
        onCancel: (_) {
          _sink = null;
        },
      ),
    );
    // 取景框：记下建了哪种原生视图。安卓要回一个画面编号，苹果不看返回值。
    m.setMockMethodCallHandler(SystemChannels.platform_views, (c) async {
      if (c.method == 'create') views.add((c.arguments as Map<Object?, Object?>)['viewType']! as String);
      return platform == 'android' ? 1 : null;
    });
    addTearDown(() {
      m.setMockMethodCallHandler(SystemChannels.platform_views, null);
      m.setMockMethodCallHandler(Native.methods, null);
      m.setMockStreamHandler(Native.events, null);
    });
  }

  final calls = <(String, Map<String, Object?>)>[];
  final replies = <String, Object? Function(Map<String, Object?>)>{};

  /// 建过的原生视图。
  final views = <String>[];

  /// 权限名 → granted / ask / blocked / none。
  final perms = <String, String>{};

  /// 用户在系统框里点了什么。
  String answer = 'granted';
  MockStreamHandlerEventSink? _sink;

  void emit(Map<String, Object?> e) => _sink!.success(e);
  Iterable<String> get names => calls.map((c) => c.$1);
  Map<String, Object?> last(String method) => calls.lastWhere((c) => c.$1 == method).$2;

  Future<AppHost> host() => AppHost.start();
}

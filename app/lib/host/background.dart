import 'native.dart';

/// 后台怎么活着。安卓：前台服务 + 开机自启 + 让用户放行厂商限制；
/// iPhone：系统的后台蓝牙和状态恢复，没有开关，只能看状态，下面几个动作叫了什么也不做。
class Background {
  Background(this._native);
  final Native _native;

  Future<BackgroundState> state() async {
    try {
      return BackgroundState(await _native.map('bg.state'));
    } on HostError {
      return BackgroundState(const {});
    }
  }

  /// 绑了背夹就开。安卓会常驻一条「背夹已连接」的通知；开着时手机重启也会自己起来。
  Future<void> start(String text) => _do('bg.start', {'text': text});

  Future<void> stop() => _do('bg.stop');

  /// 系统的「忽略电池优化」。
  Future<void> askBattery() => _do('bg.battery');

  Future<void> _do(String method, [Map<String, Object?> args = const {}]) async {
    try {
      await _native.call<void>(method, args);
    } on HostError catch (e) {
      if (e.code != 'unsupported') rethrow;
    }
  }

  /// 系统里这个 App 的详情页。各厂商的自启动、后台开关就在那页或它的下一级；
  /// 直达那些开关的页面都是厂商内部页，没有公开文档，版本一换就失效，所以不做。
  Future<void> openAppPage() => _native.call<void>('perm.settings', {'p': 'app'});
}

class BackgroundState {
  BackgroundState(this.raw);
  final Map<String, Object?> raw;

  /// 前台服务在跑（安卓），或允许后台刷新（苹果）。
  bool get running => raw['running'] == true;

  /// 已经被系统放行，不受省电限制。
  bool get batteryFree => raw['battery'] == true;

  /// 手机厂商，用来选引导文案。
  String get maker => raw['maker'] as String? ?? '';
}

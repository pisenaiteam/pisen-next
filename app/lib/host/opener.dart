import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:pn_brain/pn_brain.dart' show HostNotifier, HostOpener, NoteKind;

import 'native.dart';

/// 通知的 route 以它开头 = 点了以后直接打开后面的网址。
const String kOpenRoute = 'open:';

class NativeOpener implements HostOpener {
  NativeOpener(this._native, this._notifier) {
    final s = WidgetsBinding.instance.lifecycleState;
    // 安卓开机自启、iPhone 被蓝牙叫醒时没有界面，这时是 null 或 detached，都算后台。
    _front = s == AppLifecycleState.resumed || s == AppLifecycleState.inactive;
    AppLifecycleListener(onStateChange: _onState);
  }
  final Native _native;
  final HostNotifier _notifier;
  final _changes = StreamController<bool>.broadcast();
  late bool _front;

  void _onState(AppLifecycleState s) {
    final v = s == AppLifecycleState.resumed || s == AppLifecycleState.inactive;
    if (v == _front) return;
    _front = v;
    _changes.add(v);
  }

  @override
  bool get foreground => _front;

  @override
  Stream<bool> get foregroundChanges => _changes.stream;

  /// 在后台时两个系统都不让直接拉起别的 App，改成弹一条通知，用户点一下再打开，返回 false。
  @override
  Future<bool> open(Uri uri, {Uri? fallback}) async {
    if (!_front) {
      await _notifier.show(
        'open',
        NoteKind.confirm,
        '点一下继续',
        '打开「${appNameOf(uri)}」',
        route: '$kOpenRoute${fallback == null ? '' : '${Uri.encodeComponent('$fallback')} '}$uri',
      );
      return false;
    }
    return await _open(uri, appOnly: fallback != null) || (fallback != null && await _open(fallback));
  }

  /// 处理 [open] 发出去的通知被点开。
  Future<bool> openRoute(String route) async {
    final parts = route.substring(kOpenRoute.length).split(' ');
    final uri = Uri.parse(parts.last);
    final fallback = parts.length == 2 ? Uri.parse(Uri.decodeComponent(parts.first)) : null;
    return await _open(uri, appOnly: fallback != null) || (fallback != null && await _open(fallback));
  }

  /// [appOnly]：https 链接只交给装了的 App，没装返回 false，不落到浏览器。
  Future<bool> _open(Uri uri, {bool appOnly = false}) async {
    // 只放行能由用户看得见的协议。链接来自日历备注、第三方接口，不能拿它去触发 file:、intent: 之类。
    if (const {'file', 'content', 'intent', 'javascript', 'data'}.contains(uri.scheme) ||
        uri.scheme.isEmpty) {
      return false;
    }
    try {
      return await _native.call<bool>('open.url', {'url': '$uri', 'app': appOnly}) ?? false;
    } on HostError {
      return false;
    }
  }

  @override
  Future<void> copy(String text) => Clipboard.setData(ClipboardData(text: text));

  /// 在系统浏览器弹层里让用户授权（钉钉、途牛），返回带 code 的回跳地址；用户关掉返回 null。
  /// [scheme] 是回跳地址的协议名。安卓要在 AndroidManifest 里登记，现在只登记了 `pisennext`；苹果不用登记。
  @override
  Future<Uri?> authorize(Uri url, {String scheme = 'pisennext'}) async {
    final back = await _native.call<String>('open.auth', {'url': '$url', 'scheme': scheme});
    return back == null ? null : Uri.parse(back);
  }
}

/// 通知和提示里怎么称呼要打开的 App。认不出就说「网页」。
String appNameOf(Uri u) {
  const names = {
    'dingtalk': '钉钉',
    'didi': '滴滴出行',
    'xiaojukeji': '滴滴出行',
    'fliggy': '飞猪',
    'alitrip': '飞猪',
    'tuniu': '途牛',
    'ly.com': '同程旅行',
    'meeting.tencent': '腾讯会议',
    'feishu': '飞书',
    'amap': '高德地图',
    'autonavi': '高德地图',
  };
  final s = '${u.scheme}://${u.host}'.toLowerCase();
  for (final e in names.entries) {
    if (s.contains(e.key)) return e.value;
  }
  return u.scheme == 'tel' ? '电话' : '网页';
}

import 'package:pn_brain/pn_brain.dart' show Brain;
import 'package:flutter/widgets.dart';

import '../host/app_host.dart';
import '../host/opener.dart';
import 'routes.dart';

/// 跳转。不依赖 BuildContext，通知、背夹触发的跳转也走这里。
class AppNav {
  final key = GlobalKey<NavigatorState>();
  final tab = ValueNotifier<int>(0);

  /// [route] 是页签就切过去，不是就压一页。不认识的忽略。
  void go(String route) {
    final i = kTabs.indexOf(Uri.parse(route).path);
    if (i >= 0) {
      key.currentState?.popUntil((r) => r.isFirst);
      tab.value = i;
    } else if (pageOf(route) != null) {
      key.currentState?.pushNamed(route);
    }
  }

  /// 点开通知：要么去 App 的某一页，要么接着打开别的 App。
  Future<void> openNote(AppHost host, String route) async {
    if (route.startsWith(kOpenRoute)) {
      await host.opener.openRoute(route);
    } else {
      go(route);
    }
  }
}

/// 从页面里拿手机能力和跳转。
class AppScope extends InheritedWidget {
  const AppScope({super.key, this.brain, required this.host, required this.nav, required super.child});
  final AppHost host;
  final Brain? brain;
  final AppNav nav;

  static AppScope of(BuildContext context) => context.getInheritedWidgetOfExactType<AppScope>()!;

  @override
  bool updateShouldNotify(AppScope old) => old.brain != brain;
}

extension AppContext on BuildContext {
  AppHost get host => AppScope.of(this).host;
  AppNav get nav => AppScope.of(this).nav;
  void go(String route) => nav.go(route);
}

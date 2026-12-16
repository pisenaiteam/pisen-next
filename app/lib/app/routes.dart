/// 全部页面的路由表。页签是「今天、记录、设备」，其余都是二级页。
library;

import 'package:flutter/material.dart';

import '../debug/routes.dart';
import '../pages/device/routes.dart';
import '../pages/placeholder.dart';
import '../pages/workspace.dart';
import 'nav.dart';
import '../pages/records/routes.dart';
import '../pages/settings/routes.dart';
import '../pages/today/routes.dart';
import 'dev.dart';
import 'page_spec.dart';

/// 页签的顺序。
const List<String> kTabs = ['/today', '/records', '/device'];

final List<PageSpec> kPages = [
  ...todayPages,
  ...recordsPages,
  ...devicePages,
  ...settingsPages,
  if (kDevBuild) ...debugPages,
];

final Map<String, PageSpec> _byPath = {for (final p in kPages) p.path: p};

PageSpec? pageOf(String route) => _byPath[Uri.parse(route).path];

Widget buildPage(BuildContext context, String route) {
  final spec = pageOf(route);
  if (spec == null) return const UnknownPage();
  final brain = AppScope.of(context).brain;
  if (brain != null && WorkspacePage.paths.contains(spec.path)) {
    return WorkspacePage(brain: brain, spec: spec, args: Uri.parse(route).queryParameters);
  }
  return spec.build?.call(context, Uri.parse(route).queryParameters) ?? PlaceholderPage(spec);
}

/// 一律用系统自带的转场：苹果右滑返回，安卓预测返回。
Route<Object?> onGenerateRoute(RouteSettings s) =>
    MaterialPageRoute<Object?>(settings: s, builder: (c) => buildPage(c, s.name ?? ''));

import 'package:flutter/widgets.dart';

/// 一页的登记。每组页面在自己目录的 `routes.dart` 里列出来，别人替换占位页时只动自己那一组。
class PageSpec {
  const PageSpec(this.path, this.title, {required this.back, this.outline = const [], this.build});

  /// 「/device/add」。带参数写成「/records/minutes?id=12」，参数由 [build] 收到。
  final String path;
  final String title;

  /// 返回栏上的字，也就是从哪一页来。一级页为空串。
  final String back;

  /// 这一页必须有什么（出处：调研 02 §1.2、§1.9）。没做好之前，占位页把它列出来。
  final List<String> outline;

  /// 为空 = 还没做，显示占位页。
  final Widget Function(BuildContext context, Map<String, String> args)? build;
}

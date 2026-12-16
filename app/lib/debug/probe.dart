import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../design/design.dart';

/// 一页的试验记录：每次触发记一行「做了什么 → 得到什么（用时）」。
class ProbeLog extends ChangeNotifier {
  final lines = <String>[];
  bool _gone = false;

  void add(String text) {
    if (_gone) return;
    final t = DateTime.now();
    String two(int n) => '$n'.padLeft(2, '0');
    lines.insert(
      0,
      '${two(t.hour)}:${two(t.minute)}:${two(t.second)}.${'${t.millisecond}'.padLeft(3, '0')}  $text',
    );
    if (lines.length > 300) lines.removeLast();
    notifyListeners();
  }

  Future<T?> run<T>(String name, Future<T> Function() f) async {
    final w = Stopwatch()..start();
    try {
      final r = await f();
      add('$name → ${r ?? '没有结果'}（${w.elapsedMilliseconds} ms）');
      return r;
    } catch (e) {
      add('$name ✗ $e（${w.elapsedMilliseconds} ms）');
      return null;
    }
  }

  @override
  void dispose() {
    _gone = true;
    super.dispose();
  }
}

/// 号码只留后 4 位（docs/01 §3 第 8 条）。
String maskNumber(String? n) =>
    n == null || n.isEmpty ? '无' : '****${n.length > 4 ? n.substring(n.length - 4) : n}';

/// 调试页的骨架：上面是按钮，下面是记录。
abstract class ProbeState<W extends StatefulWidget> extends State<W> {
  final log = ProbeLog();
  final _subs = <StreamSubscription<Object?>>[];

  String get title;
  List<Widget> buttons(BuildContext context);

  /// 进页就开始听的事件。
  void listen<T>(Stream<T> s, String Function(T) text) =>
      _subs.add(s.listen((v) => log.add(text(v)), onError: (Object e) => log.add('出错：$e')));

  @override
  void dispose() {
    for (final s in _subs) {
      unawaited(s.cancel());
    }
    log.dispose();
    super.dispose();
  }

  PnButton button(String label, Future<Object?> Function() f) =>
      PnButton(label, onTap: () => unawaited(log.run(label, f)));

  @override
  Widget build(BuildContext context) => PnPage(
    title: title,
    back: '能力调试',
    children: [
      ...buttons(context),
      ListenableBuilder(
        listenable: log,
        builder: (context, _) => PnCard(
          eyebrow: '结果，新的在上面',
          children: [
            if (log.lines.isEmpty) Text('还没有', style: PnText.mono.copyWith(color: context.pn.sub)),
            for (final l in log.lines.take(80)) Text(l, style: PnText.mono.copyWith(color: context.pn.ink)),
            if (log.lines.isNotEmpty)
              PnButton(
                '复制全部',
                kind: PnButtonKind.link,
                onTap: () => Clipboard.setData(ClipboardData(text: log.lines.reversed.join('\n'))),
              ),
          ],
        ),
      ),
    ],
  );
}

import 'package:pn_brain/pn_brain.dart' show Brain;

import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter_localizations/flutter_localizations.dart';

import '../design/design.dart';
import '../host/app_host.dart';
import 'nav.dart';
import 'routes.dart';
import 'shell.dart';

class PisenApp extends StatefulWidget {
  const PisenApp({super.key, this.brain, required this.host});
  final AppHost host;
  final Brain? brain;

  @override
  State<PisenApp> createState() => _PisenAppState();
}

class _PisenAppState extends State<PisenApp> {
  final _nav = AppNav();
  StreamSubscription<String>? _taps;

  @override
  void initState() {
    super.initState();
    final host = widget.host;
    _taps = host.notifier.taps.listen((r) => unawaited(_nav.openNote(host, r)));
    WidgetsBinding.instance.addPostFrameCallback((_) async {
      final r = await host.notifier.launchRoute();
      if (r != null && mounted) await _nav.openNote(host, r);
    });
  }

  @override
  void dispose() {
    unawaited(_taps?.cancel());
    unawaited(widget.brain?.close());
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => AppScope(
    host: widget.host,
    brain: widget.brain,
    nav: _nav,
    child: MaterialApp(
      title: 'PISEN Next',
      debugShowCheckedModeBanner: false,
      navigatorKey: _nav.key,
      theme: pnTheme(Brightness.light),
      darkTheme: pnTheme(Brightness.dark),
      // 写明简体：不写的话，系统语言是日文、繁体时，同一个汉字会选到别的字形。
      locale: const Locale.fromSubtags(languageCode: 'zh', scriptCode: 'Hans', countryCode: 'CN'),
      supportedLocales: const [Locale.fromSubtags(languageCode: 'zh', scriptCode: 'Hans', countryCode: 'CN')],
      localizationsDelegates: GlobalMaterialLocalizations.delegates,
      home: const Shell(),
      onGenerateRoute: onGenerateRoute,
    ),
  );
}

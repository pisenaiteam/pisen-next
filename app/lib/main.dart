import 'package:pn_brain/pn_brain.dart';
import 'package:flutter/widgets.dart';

import 'app/app.dart';
import 'app/entry.dart';
import 'host/app_host.dart';

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  try {
    final consent = await Consent.load();
    if (await consent.accepted()) {
      await _start();
    } else {
      runApp(
        Welcome(
          accept: () async {
            await consent.accept();
            await _start();
          },
        ),
      );
    }
  } catch (_) {
    _failed();
  }
}

Future<void> _start() async {
  try {
    final host = await AppHost.start();
    final brain = await startBrain(host);
    runApp(PisenApp(host: host, brain: brain));
  } catch (_) {
    _failed();
  }
}

void _failed() => runApp(
  const Directionality(
    textDirection: TextDirection.ltr,
    child: Center(child: Text('本地数据未能打开。请检查可用空间后重新启动，保留现有数据。')),
  ),
);

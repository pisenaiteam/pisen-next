import 'dart:async';

import 'package:flutter/widgets.dart';

import 'app_host.dart';

/// 扫码的取景框。只认二维码，内容原样给 [onCode]，是不是我们的码由大脑的 `findByCode` 判断。
///
/// 先用 `ensurePerm(context, Perm.camera)` 问过再放它，它自己不弹授权。大小由外面定，画面会铺满。
/// 离开页面、退到后台时相机自己停；想让它停下来等结果，把它从页面上拿掉就行。
class CodeScanner extends StatefulWidget {
  const CodeScanner({super.key, required this.host, required this.onCode, this.onFail});
  final AppHost host;
  final ValueChanged<String> onCode;

  /// `denied` 没授权；`no_camera` 没有相机，或被别的 App 占着打不开。
  final ValueChanged<String>? onFail;

  @override
  State<CodeScanner> createState() => _CodeScannerState();
}

class _CodeScannerState extends State<CodeScanner> {
  static const _view = 'pisen_next/scan';
  late final StreamSubscription<Map<String, Object?>> _sub;
  String? _last;
  Timer? _forget;

  @override
  void initState() {
    super.initState();
    _sub = widget.host.native.on('scan').listen(_got);
  }

  void _got(Map<String, Object?> e) {
    if (e['why'] case final String why) {
      widget.onFail?.call(why);
      return;
    }
    // 对着一个码，相机一秒能认出好几次。同一个码隔 3 秒才再报。
    final text = e['text'] as String? ?? '';
    if (text.isEmpty || text == _last) return;
    _last = text;
    _forget?.cancel();
    _forget = Timer(const Duration(seconds: 3), () => _last = null);
    widget.onCode(text);
  }

  @override
  void dispose() {
    unawaited(_sub.cancel());
    _forget?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => Semantics(
    label: '相机画面，把背夹上的码放进来',
    child: switch (widget.host.platform) {
      'ios' => const UiKitView(viewType: _view),
      'macos' => const AppKitView(viewType: _view),
      _ => const AndroidView(viewType: _view),
    },
  );
}

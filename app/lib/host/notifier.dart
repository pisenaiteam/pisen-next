import 'package:pn_brain/pn_brain.dart' show HostNotifier, NoteKind;

import 'native.dart';

class NativeNotifier implements HostNotifier {
  NativeNotifier(this._native);
  final Native _native;

  /// 用户没允许通知时安静地什么也不做：事情本身在 App 的「今天」里还有一份。
  @override
  Future<void> show(String id, NoteKind kind, String title, String body, {String? route}) => _native
      .call<void>('note.show', {'id': id, 'kind': kind.name, 'title': title, 'body': body, 'route': route});

  @override
  Future<void> cancel(String id) => _native.call<void>('note.cancel', {'id': id});

  /// 用户点了通知，值是当时给的 route。
  Stream<String> get taps => _native.on('note.tap').map((e) => e['route']! as String);

  /// App 是被点通知打开的：那条通知的 route。只给一次。
  Future<String?> launchRoute() => _native.call<String>('note.launch');
}

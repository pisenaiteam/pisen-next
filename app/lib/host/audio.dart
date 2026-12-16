import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart' show HostAudio;

import 'native.dart';
import 'opus_caf.dart';

class NativeAudio implements HostAudio {
  NativeAudio(this._native, {required this.platform});
  final Native _native;
  final String platform;

  /// 开始放就返回；上一段没放完会被顶掉。格式不认时抛异常。
  @override
  Future<void> play(Uint8List data, {String mime = 'audio/ogg'}) async {
    // 苹果的播放器不认 Ogg 外壳，里面的 Opus 是认的，换个壳就行；安卓两种都认。
    final apple = platform != 'android';
    await _native.call<void>('audio.play', {
      'data': apple && mime.startsWith('audio/ogg') ? oggOpusToCaf(data) : data,
    });
  }

  @override
  Future<void> stop() => _native.call<void>('audio.stop');

  /// 放的时候每 200 毫秒一次；放完再给最后一次，等于总长。
  @override
  Stream<Duration> get position =>
      _native.on('audio').map((e) => Duration(milliseconds: e['ms'] as int? ?? 0));
}

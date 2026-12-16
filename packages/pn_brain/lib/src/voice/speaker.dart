/// 让背夹把一句话念出来。念不念、能不能念都在这里判断，别人只管叫。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import 'entry.dart';
import 'limits.dart';

class Speaker {
  Speaker(this.k);
  final Kernel k;

  /// 正在念的那一句。
  CancelToken? _now;

  /// 停下正在念的：又开口说话了，或者有新的一句要念。
  void hush() {
    _now?.cancel();
    _now = null;
  }

  /// 没开朗读、勿扰、夜间、录音、通话时都不出声（docs/07 §10、J15）。录音时出声会被录进去，通话时对方会听见。
  bool get _mute {
    final s = k.clip.settings.value, now = k.now(), m = now.hour * 60 + now.minute;
    final from = s.nightFrom ?? 0, to = s.nightTo ?? 0;
    // 夜间多半跨零点：22:00 到 7:00。
    final night = s.night == true && from != to && (from < to ? m >= from && m < to : m >= from || m < to);
    return s.sayReply != true ||
        s.dnd == true ||
        night ||
        k.clip.state?.rec != null ||
        k.records.live != null ||
        k.calls.busy;
  }

  /// 念完、念不成、不该念都正常返回：字已经在屏上了，没念出来不算没办成。
  Future<void> speak(String text) async {
    final words = sayable(text), tts = k.hub.tts;
    if (words.isEmpty || tts == null || !k.clip.ready.value || !k.clip.has('spk') || _mute) return;
    hush();
    final cancel = _now = CancelToken(), id = newId('sp');
    k.trace(TraceName.sayAsk, a: words.length, s: id);
    final voice = k.prefs.value.voice;
    final sound = StreamIterator(tts.speak(words, voice: voice.isEmpty ? null : voice, cancel: cancel));
    Stream<Uint8List> rest() async* {
      yield sound.current;
      while (!cancel.cancelled && await sound.moveNext()) {
        yield sound.current;
      }
    }

    try {
      final any = await k.svc(TraceName.sayTts, sound.moveNext, s: id);
      // 合成要一两秒，这中间可能开始录音、来了电话。
      if (!any || cancel.cancelled || _mute) return;
      await k.clip.play(EPlayKind.reply, rest(), text: cut(words, Lim.lineMax), cancel: cancel);
    } on Object {
      // 合成不了、背夹没放出来、念到一半断了：字在屏上，不耽误事。各自打过埋点了（say.begin 由 link 模块打）。
    } finally {
      if (identical(_now, cancel)) _now = null;
      unawaited(sound.cancel());
    }
  }
}

/// 一条结果念成什么。「已完成」「记好了」不念，就不知道办成了什么；「日程」「回答」只是归类，不念。
String aloud(Entry e) {
  final did = RegExp(r'^已|了$').hasMatch(e.kicker);
  // 闪记的标题就是正文的开头，念一遍就够。
  final twice = e.head.isNotEmpty && e.body.startsWith(e.head.replaceAll('…', ''));
  return [
    if (did) e.kicker,
    if (!twice) e.head,
    e.body,
    if (e.st == TalkSt.needConfirm) '等你确认',
  ].where((s) => s.isNotEmpty).map(ended).join();
}

/// 屏上的写法念出来别扭：「快车 · 约 ¥38」→「快车，约 38 元」。太长的念到最后一个整句。
String sayable(String text) {
  final t = text
      .replaceAllMapped(RegExp(r'[¥￥]\s*([\d.,]+)'), (m) => '${m[1]} 元')
      .replaceAll(RegExp(r'\s*·\s*'), '，')
      .replaceAll(RegExp('[「」『』“”]'), '')
      .trim();
  if (t.length <= kSpeakMax) return t;
  final short = t.substring(0, kSpeakMax);
  final end = short.lastIndexOf(RegExp('[。！？；，]'));
  return end > 0 ? short.substring(0, end + 1) : short;
}

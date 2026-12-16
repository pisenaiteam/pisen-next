/// 百炼走 WebSocket 的两项：边说边出字、朗读。
///
/// 接口出处：https://help.aliyun.com/zh/model-studio/ 下的
/// qwen-asr-message-client-events / -server-events、cosyvoice-client-events / -server-events、cosyvoice-voice-list。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart' show hexEncode, randomBytes;

import 'api.dart';
import 'bailian.dart';
import 'net.dart';
import 'opus_stream.dart';

/// 一次任务：run-task → 等 task-started → 往来 → finish-task → task-finished。
/// 一条连接只跑一个任务：出过错的连接不能再用，重新连也就几百毫秒。
class _Task {
  _Task._(this._api, this._model, this._ws) {
    _sub = _ws.listen(
      _onData,
      onError: (Object e) => _end(netFailure(ServiceId.bailian, netCode(e), sent: true)),
      // 对方没说完成就关了，是断在半路。自己关的时候已经结束过，再调一次没有影响。
      onDone: () => _end(netFailure(ServiceId.bailian, 'net:eof', sent: true)),
    );
  }

  static const _quiet = Duration(seconds: 15);

  static Future<_Task> open(BailianApi api, String model, Map<String, dynamic> payload) async {
    final base = api.base;
    final WebSocket ws;
    try {
      ws = await api.net.webSocket(
        ServiceId.bailian,
        payload['task'] as String,
        base.replace(scheme: base.scheme == 'https' ? 'wss' : 'ws', path: '/api-ws/v1/inference'),
        headers: api.auth,
      );
    } on NetException catch (e) {
      final m = RegExp(r'^http:(\d+)$').firstMatch(e.code ?? '');
      throw m == null ? e : api.fail(int.parse(m[1]!), '', model);
    }
    final t = _Task._(api, model, ws);
    t._send('run-task', {'task_group': 'audio', 'model': model, 'input': <String, dynamic>{}, ...payload});
    t._arm();
    await t._started.future;
    return t;
  }

  final BailianApi _api;
  final String _model;
  final WebSocket _ws;
  final String _id = _uuid();
  final _started = Completer<void>();
  final _out = StreamController<Object>();
  late final StreamSubscription<Object?> _sub;
  Timer? _timer;
  var _over = false;

  /// 二进制帧原样给（[Uint8List]），文字事件给 payload.output（Map）。正常结束就关，出错先给错误再关。
  Stream<Object> get events => _out.stream;

  void add(Uint8List bytes) {
    if (!_over) _ws.add(bytes);
  }

  void text(String s) => _send('continue-task', {
    'input': {'text': s},
  });

  /// 没有更多要送的了。之后 15 秒没有任何动静就算对方没回应。
  void finish() {
    _send('finish-task', {'input': <String, dynamic>{}});
    _arm();
  }

  void close() => _end(null);

  void _send(String action, Map<String, dynamic> payload) {
    if (_over) return;
    _ws.add(
      jsonEncode({
        'header': {'action': action, 'task_id': _id, 'streaming': 'duplex'},
        'payload': payload,
      }),
    );
  }

  void _arm() {
    _timer?.cancel();
    _timer = Timer(_quiet, () => _end(netFailure(ServiceId.bailian, 'net:timeout', sent: true)));
  }

  void _onData(Object? d) {
    if (_over) return;
    // 说话中途可以很久没有结果，只有在等开始、等收尾时才计时。
    if (_timer?.isActive ?? false) _arm();
    if (d is List<int>) return _out.add(d is Uint8List ? d : Uint8List.fromList(d));
    final m = tryJsonMap('$d');
    final h = m?['header'];
    if (h is! Map<String, dynamic>) return;
    switch (h['event']) {
      case 'task-started':
        _timer?.cancel();
        if (!_started.isCompleted) _started.complete();
      case 'task-finished':
        _end(null);
      case 'task-failed':
        _end(_api.fail(0, '${h['error_code'] ?? ''}', _model));
      default:
        final p = m!['payload'];
        final o = p is Map<String, dynamic> ? p['output'] : null;
        if (o is Map<String, dynamic>) _out.add(o);
    }
  }

  void _end(ServiceException? e) {
    if (_over) return;
    _over = true;
    _timer?.cancel();
    if (!_started.isCompleted) {
      _started.completeError(e ?? netFailure(ServiceId.bailian, 'net:eof', sent: true));
    } else if (e != null) {
      _out.addError(e);
    }
    unawaited(_sub.cancel());
    unawaited(_out.close());
    unawaited(_ws.close());
  }

  static String _uuid() {
    final b = randomBytes(16);
    b[6] = b[6] & 0x0F | 0x40;
    b[8] = b[8] & 0x3F | 0x80;
    final h = hexEncode(b);
    return '${h.substring(0, 8)}-${h.substring(8, 12)}-${h.substring(12, 16)}-${h.substring(16, 20)}-${h.substring(20)}';
  }
}

/* ---------------- 边说边出字 ---------------- */

/// 连接还没好时先攒着，好了一起发。[SttPartial.text] 给的是从头到现在的全文。
class BailianLive implements SttStream {
  BailianLive(this._api, List<String> hotwords) {
    _api.gate.onUse?.call();
    unawaited(_run(vocabularyOf(hotwords)));
  }

  final BailianApi _api;
  final _out = StreamController<SttPartial>();
  final _waiting = <Uint8List>[];
  final _ogg = OggOpusWriter();
  final _finished = <int, SttSentence>{};
  SttSentence? _current;
  _Task? _task;
  var _saidDone = false;
  var _over = false;

  @override
  Stream<SttPartial> get results => _out.stream;

  @override
  void add(Uint8List opusPacket) {
    if (_over || _saidDone || opusPacket.isEmpty) return;
    final t = _task;
    t == null ? _waiting.add(opusPacket) : t.add(_ogg.page(opusPacket));
  }

  @override
  Future<void> finish() async {
    if (_over || _saidDone) return;
    _saidDone = true;
    _task?.finish();
  }

  @override
  Future<void> cancel() async {
    _task?.close();
    _close();
  }

  Future<void> _run(Map<String, int> words) async {
    final model = _api.models.live;
    try {
      final t = await _Task.open(_api, model, {
        'task': 'asr',
        'function': 'recognition',
        'parameters': {
          // 这个接口的 opus 指的就是 Ogg 封装的 Opus。
          'format': 'opus',
          'sample_rate': 16000,
          'intermediate_result_enabled': true,
          if (words.isNotEmpty) 'vocabulary': words,
        },
      });
      if (_over) return t.close();
      _task = t;
      t.add(_ogg.head());
      for (final p in _waiting) {
        t.add(_ogg.page(p));
      }
      _waiting.clear();
      if (_saidDone) t.finish();
      await for (final e in t.events) {
        if (e is Map<String, dynamic>) _sentence(e['sentence']);
      }
      if (_over) return;
      _emit(last: true);
      _api.gate.onResult?.call(null);
    } on ServiceException catch (e) {
      if (_over) return;
      _api.gate.onResult?.call(e);
      _out.addError(e);
    }
    _close();
  }

  void _sentence(Object? s) {
    if (_over || s is! Map<String, dynamic> || s['heartbeat'] == true) return;
    final one = sentenceOf(s);
    if (s['sentence_end'] == true) {
      _finished[s['sentence_id'] as int? ?? _finished.length] = one;
      _current = null;
    } else {
      _current = one;
    }
    _emit();
  }

  void _emit({bool last = false}) {
    final all = [..._finished.values, ?_current];
    _out.add(
      SttPartial(
        all.map((s) => s.text).join().trim(),
        isFinal: last,
        beginMs: all.isEmpty ? 0 : all.first.beginMs,
        endMs: all.isEmpty ? 0 : all.last.endMs,
      ),
    );
  }

  void _close() {
    if (_over) return;
    _over = true;
    unawaited(_out.close());
  }
}

/* ---------------- 朗读 ---------------- */

/// 百炼直接给 16 kHz 的 Ogg Opus，拆出来就能往背夹送，不用转码。
/// 官方没写一帧多长，所以统一重新打包成 60 ms；拼不满的（最后一包）按实际长度给。
class BailianTts implements TextToSpeech {
  BailianTts(this.api, {this.voice = 'longxiaochun_v3', this.kbps = 24});
  final BailianApi api;

  /// 默认音色。
  final String voice;

  /// 背夹走蓝牙，24 kbps 说话已经够清楚；官方默认 32。
  final int kbps;

  /// 官方音色表里「语音助手」那一类，加两个标杆音色。说明照抄官方的「特质」。
  @override
  List<TtsVoice> get voices => const [
    TtsVoice('longxiaochun_v3', '龙小淳', desc: '知性积极女'),
    TtsVoice('longxiaoxia_v3', '龙小夏', desc: '沉稳权威女'),
    TtsVoice('longyumi_v3', 'YUMI', desc: '正经青年女'),
    TtsVoice('longanwen_v3', '龙安温', desc: '优雅知性女'),
    TtsVoice('longanli_v3', '龙安莉', desc: '利落从容女'),
    TtsVoice('longyingmu_v3', '龙应沐', desc: '优雅知性女'),
    TtsVoice('longanyun_v3', '龙安昀', desc: '居家暖男'),
    TtsVoice('longanlang_v3', '龙安朗', desc: '清爽利落男'),
    TtsVoice('longanyang', '龙安洋', desc: '阳光大男孩'),
    TtsVoice('longanhuan', '龙安欢', desc: '欢脱元气女'),
  ];

  @override
  Stream<Uint8List> speak(String text, {String? voice, double speed = 1.0, CancelToken? cancel}) {
    final parts = _split(text.trim());
    if (parts.isEmpty) return const Stream.empty();
    return api.gate.stream(() => _speak(parts, voice ?? this.voice, speed, cancel));
  }

  Stream<Uint8List> _speak(List<String> parts, String voice, double speed, CancelToken? cancel) =>
      produce(ServiceId.bailian, cancel, (emit, stop) async {
        final t = await _Task.open(api, api.models.speech, {
          'task': 'tts',
          'function': 'SpeechSynthesizer',
          'parameters': {
            'text_type': 'PlainText',
            'voice': voice,
            'format': 'opus',
            'sample_rate': 16000,
            'bit_rate': kbps,
            'rate': speed.clamp(0.5, 2.0),
          },
        });
        stop.onCancel(t.close);
        parts.forEach(t.text);
        t.finish();
        final reader = OggOpusReader(), packer = OpusRepacker();
        var heard = false;
        await for (final e in t.events) {
          if (stop.cancelled) return;
          if (e is! Uint8List) continue;
          for (final p in reader.add(e).expand(packer.add)) {
            heard = true;
            emit(p);
          }
        }
        if (stop.cancelled) return;
        packer.flush().forEach(emit);
        if (!heard) {
          throw const ServiceException(
            ServiceId.bailian,
            ServiceErr.upstream,
            '百炼没有念出来，过一会儿再试',
            code: 'no_audio',
          );
        }
      });

  /// 一次最多送 20000 个字，长的按句子切开。
  static List<String> _split(String text) {
    const most = 20000;
    final out = <String>[];
    var rest = text;
    while (rest.length > most) {
      final at = rest.lastIndexOf(RegExp('[。！？!?\n]'), most - 1);
      final n = at < most ~/ 2 ? most : at + 1;
      out.add(rest.substring(0, n));
      rest = rest.substring(n);
    }
    if (rest.isNotEmpty) out.add(rest);
    return out;
  }
}

/// 百炼：整句识别、整场转写。边说边出字和朗读走 WebSocket，在 bailian_live.dart。
///
/// 接口出处：https://help.aliyun.com/zh/model-studio/ 下的
/// qwen-audio-asr-http-api、qwen-audio-asr-filetrans-http-api、get-temporary-file-url、error-code。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

import 'api.dart';
import 'errors.dart';
import 'net.dart';

/// 用哪几个模型。官方换代时改这里。
class BailianModels {
  const BailianModels({
    this.sentence = 'qwen-audio-3.1-asr-flash',
    this.live = 'qwen-audio-3.1-asr-flash-message',
    this.file = 'qwen-audio-3.1-asr-flash-filetrans',
    this.speech = 'cosyvoice-v3-flash',
    this.opusFormat = 'opus',
  });
  final String sentence;
  final String live;
  final String file;
  final String speech;

  /// 整句识别里 Ogg Opus 的格式名。官方把 ogg 和 opus 都列为支持，没写我们这种该填哪个，没实测。
  final String opusFormat;
}

class BailianApi {
  /// [workspace] 是业务空间 ID：填了走新地址，不填走老地址。[base] 和 [uploadBase] 给测试用。
  BailianApi(
    this.gate, {
    required this.key,
    this.workspace = '',
    Uri? base,
    Uri? uploadBase,
    this.models = const BailianModels(),
  }) : base =
           base ??
           Uri.parse(
             workspace.isEmpty
                 ? 'https://dashscope.aliyuncs.com'
                 : 'https://$workspace.cn-beijing.maas.aliyuncs.com',
           ),
       // 官方文档里临时上传只给了老地址。
       uploadBase = uploadBase ?? Uri.parse('https://dashscope.aliyuncs.com');

  final ServiceGate gate;
  final String key;
  final String workspace;
  final Uri base;
  final Uri uploadBase;
  final BailianModels models;

  Net get net => gate.net;
  Map<String, String> get auth => {'authorization': 'Bearer $key'};

  ServiceException fail(int status, String code, String model) {
    final e = bailianError(status, code, model: model);
    // 业务空间 ID 填错，新地址也回「Key 不对」，所以两样一起提醒。
    if (e.kind == ServiceErr.auth && workspace.isNotEmpty) {
      return ServiceException(e.service, e.kind, '${e.userText}，业务空间 ID 也检查一下', code: e.code, next: e.next);
    }
    return e;
  }

  /// 不是 2xx 就翻译成大白话抛出去。
  Map<String, dynamic> check(NetReply r, String model) {
    final j = r.json ?? _sseJson(r.text);
    if (!r.ok) throw fail(r.status, j?['code'] is String ? j!['code'] as String : '', model);
    return j ?? (throw const FormatException('不是 JSON'));
  }

  /// 要了事件流时，出错的正文也可能写成事件流的样子。
  static Map<String, dynamic>? _sseJson(String text) => const LineSplitter()
      .convert(text)
      .where((l) => l.startsWith('data:'))
      .map((l) => tryJsonMap(l.substring(5)))
      .nonNulls
      .firstOrNull;
}

/// 热词：中日韩等文字每个最多 15 个字，纯英文最多 7 个词，一共最多 2000 个；超规格的会让整次请求失败，先剔掉。
Map<String, int> vocabularyOf(List<String> hotwords) {
  final out = <String, int>{};
  for (final raw in hotwords) {
    final w = raw.trim();
    if (w.isEmpty || out.length >= 2000) continue;
    final ascii = w.runes.every((c) => c < 128);
    final fits = ascii ? w.split(RegExp(r'\s+')).length <= 7 : w.runes.length <= 15;
    // 权重 1 到 5，官方建议从 4 起。
    if (fits) out[w] = 4;
  }
  return out;
}

const _noSpeech = {'SUCCESS_WITH_NO_VALID_FRAGMENT', 'ASR_RESPONSE_HAVE_NO_WORDS'};

class BailianStt implements SpeechToText {
  BailianStt(this.api, {this.live});
  final BailianApi api;

  /// 开一路边说边出字的识别。
  final SttStream Function(List<String> hotwords)? live;

  @override
  SttStream? openStream({List<String> hotwords = const []}) => live?.call(hotwords);

  @override
  Future<SttResult> recognize(
    Uint8List oggOpus, {
    List<String> hotwords = const [],
    CancelToken? cancel,
  }) async {
    final ms = oggDurationMs(oggOpus);
    if (ms > 5 * 60 * 1000) {
      throw const ServiceException(
        ServiceId.bailian,
        ServiceErr.badRequest,
        '这段录音超过 5 分钟，要分段识别',
        code: 'too_long',
      );
    }
    return api.gate.query(() => _recognize(oggOpus, ms, hotwords, cancel), cancel: cancel);
  }

  Future<SttResult> _recognize(Uint8List ogg, int ms, List<String> hotwords, CancelToken? cancel) async {
    final model = api.models.sentence;
    final words = vocabularyOf(hotwords);
    final res = await api.net.open(
      ServiceId.bailian,
      'asr',
      'POST',
      api.base.resolve('/api/v1/services/aigc/multimodal-generation/generation'),
      // 要事件流是为了拿到每一句的时间：一次性返回时只给最后一句的。
      headers: {...api.auth, 'content-type': 'application/json', 'x-dashscope-sse': 'enable'},
      body: utf8.encode(
        jsonEncode({
          'model': model,
          'input': {
            'messages': [
              {
                'role': 'user',
                'content': [
                  {
                    'type': 'input_audio',
                    'input_audio': {'data': 'data:audio/ogg;base64,${base64.encode(ogg)}'},
                  },
                ],
              },
            ],
          },
          'parameters': {
            'format': api.models.opusFormat,
            'sample_rate': '16000',
            if (words.isNotEmpty) 'vocabulary': words,
          },
        }),
      ),
      // 短句十几秒内必须有说法，长录音按时长放宽。
      timeout: Duration(milliseconds: 12000 + ms ~/ 4),
      idle: const Duration(seconds: 15),
      cancel: cancel,
    );
    if (!res.ok || !res.isSse) {
      final out = BytesBuilder(copy: false);
      await res.body.forEach(out.add);
      final r = NetReply(res.status, res.headers, out.takeBytes());
      if (_noSpeech.contains(r.json?['code'])) return SttResult('', audioMs: ms, engine: model);
      final t = _Sentences()..add(api.check(r, model));
      return t.result(ms, model);
    }
    final t = _Sentences();
    await for (final e in parseSse(res.body)) {
      final j = jsonDecode(e.data) as Map<String, dynamic>;
      final code = j['code'];
      if (code is String && code.isNotEmpty) {
        if (_noSpeech.contains(code)) break;
        throw api.fail(0, code, model);
      }
      t.add(j);
    }
    return t.result(ms, model);
  }
}

/// 录音有多长。不是 Ogg Opus、或者一个包都没有，直接拒掉，不花钱送出去。
int oggDurationMs(Uint8List ogg) {
  try {
    final d = demuxOggOpus(ogg);
    if (d.packets.isNotEmpty) return d.packets.fold<double>(0, (a, p) => a + opusPacketMs(p)).round();
  } on FormatException {
    // 落到下面一起报。
  }
  throw const ServiceException(ServiceId.bailian, ServiceErr.badRequest, '这段录音是坏的，识别不了', code: 'bad_audio');
}

/// 把陆续来的结果攒成全文和一句一句的时间。
class _Sentences {
  var _all = '';
  final _done = <int, SttSentence>{};

  void add(Map<String, dynamic> j) {
    final o = j['output'];
    if (o is! Map<String, dynamic>) return;
    if (o['text'] is String) _all = o['text'] as String;
    final s = o['sentence'];
    if (s is Map<String, dynamic> && s['sentence_end'] == true) {
      _done[s['sentence_id'] as int? ?? _done.length] = sentenceOf(s);
    }
  }

  SttResult result(int ms, String model) {
    final list = _done.values.toList()..sort((a, b) => a.beginMs.compareTo(b.beginMs));
    final text = _all.isNotEmpty ? _all : list.map((s) => s.text).join();
    return SttResult(text.trim(), sentences: list, audioMs: ms, engine: model);
  }
}

SttSentence sentenceOf(Map<String, dynamic> s) {
  final begin = (s['begin_time'] as num? ?? 0).round();
  return SttSentence(
    begin,
    (s['end_time'] as num? ?? begin).round(),
    s['text'] as String? ?? '',
    speaker: (s['speaker_id'] as num?)?.round(),
  );
}

/* ---------------- 整场转写 ---------------- */

/// 传到百炼的临时空间（48 小时自动删）→ 提交 → 轮询 → 取结果。
/// 官方写明临时空间不要用于生产，量大以后要换成自己的对象存储。
class BailianFileStt implements LongTranscriber {
  BailianFileStt(
    this.api, {
    this.every = const Duration(seconds: 3),
    this.maxWait = const Duration(hours: 1),
  });
  final BailianApi api;

  /// 多久问一次进度。
  final Duration every;
  final Duration maxWait;

  @override
  Future<SttResult> transcribe(
    Uint8List oggOpus, {
    int? speakers,
    void Function(String stage)? onStage,
    CancelToken? cancel,
  }) async {
    final ms = oggDurationMs(oggOpus);
    onStage?.call('上传录音');
    final url = await api.gate.query(() => _upload(oggOpus, cancel), cancel: cancel, count: false);
    // 重复提交会多转写一次、多花一次钱，所以不自动重试。
    final task = await api.gate.write(() => _submit(url, speakers, cancel));
    onStage?.call('正在转写');
    final result = await _wait(task, cancel);
    if (result == null) return SttResult('', audioMs: ms, engine: api.models.file);
    onStage?.call('取回结果');
    return _patient(() => _fetch(result, ms, cancel), cancel);
  }

  /// 任务已经在对方那里跑了，手机断网一阵不能整场重来：再提交一次要多花一次钱。
  Future<T> _patient<T>(Future<T> Function() f, CancelToken? cancel) async {
    for (var miss = 1; ; miss++) {
      try {
        return await api.gate.query(f, cancel: cancel, count: false);
      } on ServiceException catch (e) {
        if (!e.retriable || miss > 20) rethrow;
        await Future<void>.delayed(every);
      }
    }
  }

  Future<String> _upload(Uint8List ogg, CancelToken? cancel) async {
    final model = api.models.file;
    final r = await api.net.send(
      ServiceId.bailian,
      'upload/policy',
      'GET',
      api.uploadBase
          .resolve('/api/v1/uploads')
          .replace(queryParameters: {'action': 'getPolicy', 'model': model}),
      headers: api.auth,
      cancel: cancel,
    );
    final d = api.check(r, model)['data'] as Map<String, dynamic>;
    final path = '${d['upload_dir']}/${hexEncode(randomBytes(8))}.ogg';
    final mark = 'pn${hexEncode(randomBytes(12))}';
    final form = BytesBuilder();
    void part(String name, String value) =>
        form.add(utf8.encode('--$mark\r\nContent-Disposition: form-data; name="$name"\r\n\r\n$value\r\n'));
    part('OSSAccessKeyId', '${d['oss_access_key_id']}');
    part('Signature', '${d['signature']}');
    part('policy', '${d['policy']}');
    part('x-oss-object-acl', '${d['x_oss_object_acl']}');
    part('x-oss-forbid-overwrite', '${d['x_oss_forbid_overwrite']}');
    part('key', path);
    part('success_action_status', '200');
    // 文件必须是最后一项。
    form
      ..add(
        utf8.encode(
          '--$mark\r\nContent-Disposition: form-data; name="file"; filename="audio.ogg"\r\n'
          'Content-Type: application/octet-stream\r\n\r\n',
        ),
      )
      ..add(ogg)
      ..add(utf8.encode('\r\n--$mark--\r\n'));
    final up = await api.net.send(
      ServiceId.bailian,
      'upload/oss',
      'POST',
      Uri.parse('${d['upload_host']}'),
      headers: {'content-type': 'multipart/form-data; boundary=$mark'},
      body: form.takeBytes(),
      // 按每秒 50 KB 的慢网算。
      timeout: Duration(seconds: 30 + ogg.length ~/ 50000),
      cancel: cancel,
    );
    if (!up.ok) {
      throw ServiceException(
        ServiceId.bailian,
        ServiceErr.upstream,
        '录音没传上去，过一会儿再试',
        code: 'oss:${up.status}',
        retriable: true,
        next: 'retry',
      );
    }
    return 'oss://$path';
  }

  Future<String> _submit(String url, int? speakers, CancelToken? cancel) async {
    final model = api.models.file;
    final r = await api.net.send(
      ServiceId.bailian,
      'filetrans/submit',
      'POST',
      api.base.resolve('/api/v1/services/audio/asr/transcription'),
      headers: {
        ...api.auth,
        'content-type': 'application/json',
        'x-dashscope-async': 'enable',
        // oss:// 的临时地址要加这个头，不加就会去找公网文件。
        'x-dashscope-ossresourceresolve': 'enable',
      },
      body: utf8.encode(
        jsonEncode({
          'model': model,
          'input': {
            'file_urls': [url],
          },
          'parameters': {'diarization_enabled': true, 'speaker_count': ?speakers},
        }),
      ),
      cancel: cancel,
    );
    final o = api.check(r, model)['output'] as Map<String, dynamic>;
    return o['task_id'] as String;
  }

  /// 等到有结果，返回结果文件的地址；没有人说话返回 null。
  Future<String?> _wait(String task, CancelToken? cancel) async {
    final model = api.models.file;
    final until = DateTime.now().add(maxWait);
    while (DateTime.now().isBefore(until)) {
      await Future<void>.delayed(every);
      final o = await _patient(() async {
        final r = await api.net.send(
          ServiceId.bailian,
          'filetrans/poll',
          'GET',
          api.base.resolve('/api/v1/tasks/$task'),
          headers: api.auth,
          cancel: cancel,
        );
        return api.check(r, model)['output'] as Map<String, dynamic>;
      }, cancel);
      final results = o['results'];
      final first = results is List && results.isNotEmpty ? results.first as Map<String, dynamic> : null;
      final code = '${first?['code'] ?? o['code'] ?? ''}';
      if (_noSpeech.contains(code)) return null;
      switch (o['task_status']) {
        case 'PENDING' || 'RUNNING':
          continue;
        case 'SUCCEEDED' when first?['subtask_status'] == 'SUCCEEDED':
          return first!['transcription_url'] as String;
        default:
          throw code.isEmpty
              ? const ServiceException(
                  ServiceId.bailian,
                  ServiceErr.upstream,
                  '这段录音没转写成，过一会儿再试',
                  code: 'task_failed',
                )
              : api.fail(0, code, model);
      }
    }
    throw netFailure(ServiceId.bailian, 'net:timeout', sent: true);
  }

  Future<SttResult> _fetch(String url, int ms, CancelToken? cancel) async {
    // 结果在对象存储上，地址自带签名，不能再带我们的 key。
    final r = await api.net.send(
      ServiceId.bailian,
      'filetrans/result',
      'GET',
      Uri.parse(url),
      timeout: const Duration(seconds: 60),
      cancel: cancel,
    );
    if (!r.ok) throw netFailure(ServiceId.bailian, 'http:${r.status}', sent: true);
    final tracks = (r.json!['transcripts'] as List).cast<Map<String, dynamic>>();
    final list = [
      for (final t in tracks)
        for (final s in (t['sentences'] as List? ?? const []).cast<Map<String, dynamic>>()) sentenceOf(s),
    ]..sort((a, b) => a.beginMs.compareTo(b.beginMs));
    return SttResult(
      tracks.map((t) => t['text'] ?? '').join('\n').trim(),
      sentences: list,
      audioMs: ms,
      engine: api.models.file,
    );
  }
}

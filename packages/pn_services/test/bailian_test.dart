import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/bailian.dart';
import 'package:pn_services/src/bailian_live.dart';
import 'package:pn_services/src/net.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

const asr = 'POST /api/v1/services/aigc/multimodal-generation/generation';

/// 一段假录音：[n] 个 60 ms 的包。内容不重要，假服务器不听。
List<Uint8List> packets(int n) => [
  for (var i = 0; i < n; i++) Uint8List.fromList([11 << 3, i % 256, 1, 2, 3]),
];
Uint8List audio(int n) => muxOggOpus(packets(n));

/// 官方例子的样子：中间结果、每句结束、最后全文。
List<Map<String, dynamic>> spoken() => [
  {
    'request_id': 'r',
    'output': {
      'text': '明天',
      'sentence': {
        'sentence_id': 1,
        'begin_time': 100,
        'end_time': null,
        'text': '明天',
        'sentence_end': false,
      },
    },
  },
  {
    'request_id': 'r',
    'output': {
      'text': '明天下午三点开会。',
      'sentence': {
        'sentence_id': 1,
        'begin_time': 100,
        'end_time': 1900,
        'text': '明天下午三点开会。',
        'sentence_end': true,
      },
    },
    'usage': {'duration': 2},
  },
  {
    'request_id': 'r',
    'output': {
      'text': '明天下午三点开会。记得叫李雷。',
      'sentence': {
        'sentence_id': 2,
        'begin_time': 2000,
        'end_time': 3400,
        'text': '记得叫李雷。',
        'sentence_end': true,
      },
    },
    'usage': {'duration': 4},
  },
];

void main() {
  late FakeServer s;
  late Logs logs;
  late List<ServiceException?> results;
  late int uses;

  setUp(() async {
    s = await FakeServer.start();
    logs = Logs(['sk-hidden-key', '李雷', 'sig-hidden', 'policy-hidden']);
    results = [];
    uses = 0;
  });

  BailianApi api({String workspace = ''}) => BailianApi(
    ServiceGate(
      ServiceId.bailian,
      logs.net(),
      onUse: () => uses++,
      onResult: results.add,
      retryDelay: Duration.zero,
    ),
    key: 'sk-hidden-key',
    workspace: workspace,
    base: s.base,
    uploadBase: s.base,
  );

  test('新旧两种地址', () {
    final gate = ServiceGate(ServiceId.bailian, Net());
    expect('${BailianApi(gate, key: 'k').base}', 'https://dashscope.aliyuncs.com');
    expect(
      '${BailianApi(gate, key: 'k', workspace: 'ws-1').base}',
      'https://ws-1.cn-beijing.maas.aliyuncs.com',
    );
    expect('${BailianApi(gate, key: 'k', workspace: 'ws-1').uploadBase}', 'https://dashscope.aliyuncs.com');
  });

  group('整句识别', () {
    BailianStt stt() => BailianStt(api());

    test('请求字段照官方；事件流里攒出全文和每一句的时间', () async {
      s.on(asr, (c, r) => r.sse(spoken(), space: false));
      final ogg = audio(60);
      final r = await stt().recognize(
        ogg,
        hotwords: ['品胜', ' ', '这个热词实在是太长了超过十五个字不能要', 'a b c d e f g h', 'PISEN Next'],
      );
      expect(r.text, '明天下午三点开会。记得叫李雷。');
      expect(r.sentences.map((x) => (x.beginMs, x.endMs, x.text)), [
        (100, 1900, '明天下午三点开会。'),
        (2000, 3400, '记得叫李雷。'),
      ]);
      expect(r.audioMs, 3600);
      expect(r.engine, 'qwen-audio-3.1-asr-flash');
      final c = s.calls.single;
      expect(c.headers['authorization'], 'Bearer sk-hidden-key');
      expect(c.headers['x-dashscope-sse'], 'enable');
      expect(c.json['parameters'], {
        'format': 'opus',
        'sample_rate': '16000',
        'vocabulary': {'品胜': 4, 'PISEN Next': 4},
      });
      final part = ((c.json['input'] as Map)['messages'] as List).first as Map;
      final data = (((part['content'] as List).first as Map)['input_audio'] as Map)['data'] as String;
      expect(data, startsWith('data:audio/ogg;base64,'));
      expect(base64.decode(data.split(',').last), ogg);
      expect(
        [uses, results],
        [
          1,
          [null],
        ],
      );
    });

    test('对方不用事件流、直接回 JSON，也认', () async {
      s.on(asr, (c, r) => r.json(spoken().last));
      expect((await stt().recognize(audio(10))).text, '明天下午三点开会。记得叫李雷。');
    });

    test('没人说话：空文字，不算错', () async {
      s.on(asr, (c, r) => r.json({'code': 'ASR_RESPONSE_HAVE_NO_WORDS', 'message': 'x'}, 400));
      expect((await stt().recognize(audio(10))).text, '');
    });

    test('录音是坏的、太长的，不送出去', () async {
      await expectLater(
        stt().recognize(Uint8List.fromList([1, 2, 3])),
        fails(ServiceErr.badRequest, anything, 'bad_audio'),
      );
      await expectLater(stt().recognize(audio(5001)), fails(ServiceErr.badRequest, anything, 'too_long'));
      expect(s.calls, isEmpty);
    });

    test('每一条错误码：说法、种类、要不要重试', () async {
      const cases = [
        // HTTP 状态、错误码、种类、说法、请求次数
        (401, 'InvalidApiKey', ServiceErr.auth, '百炼的 Key 不对', 1),
        (401, '', ServiceErr.auth, '百炼的 Key 不对', 1),
        (403, 'AccessDenied', ServiceErr.denied, '这把 Key 没开通 qwen-audio-3.1-asr-flash 模型', 1),
        (403, 'Model.AccessDenied', ServiceErr.denied, '这把 Key 没开通 qwen-audio-3.1-asr-flash 模型', 1),
        (404, 'ModelNotFound', ServiceErr.denied, '这把 Key 没开通 qwen-audio-3.1-asr-flash 模型', 1),
        (400, 'Arrearage', ServiceErr.quota, '百炼账号欠费了，充值后恢复', 1),
        (403, 'AllocationQuota.FreeTierOnly', ServiceErr.quota, '百炼的免费额度用完了，去控制台开通付费', 1),
        (429, 'Throttling', ServiceErr.rateLimit, '太忙了，正在重试', 2),
        (429, 'Throttling.RateQuota', ServiceErr.rateLimit, '太忙了，正在重试', 2),
        (400, 'InvalidParameter', ServiceErr.badRequest, '百炼没接受这次的请求', 1),
        (400, 'DataInspectionFailed', ServiceErr.badRequest, '这段内容没通过百炼的安全检查', 1),
        (500, 'InternalError', ServiceErr.upstream, '百炼没回应，过一会儿再试', 2),
        (503, 'ModelUnavailable', ServiceErr.upstream, '百炼没回应，过一会儿再试', 2),
      ];
      for (final (status, code, kind, text, times) in cases) {
        s.calls.clear();
        s.on(asr, (c, r) => r.json({'code': code, 'message': '李雷', 'request_id': 'x'}, status));
        await expectLater(stt().recognize(audio(10)), fails(kind, text), reason: '$status $code');
        expect(s.calls.length, times, reason: '$status $code');
      }
    });

    test('出错的正文写成事件流、或者流到一半才报错，都认得出来', () async {
      s.on(asr, (c, r) {
        r.statusCode = 400;
        r.headers.set('content-type', 'text/event-stream');
        r.write('id:1\nevent:error\n:HTTP_STATUS/400\ndata:{"code":"Arrearage","message":"x"}\n\n');
      });
      await expectLater(stt().recognize(audio(10)), fails(ServiceErr.quota, '百炼账号欠费了，充值后恢复'));
      s.on(
        asr,
        (c, r) => r.sse([
          spoken().first,
          {'code': 'Arrearage', 'message': 'x'},
        ], space: false),
      );
      await expectLater(stt().recognize(audio(10)), fails(ServiceErr.quota, '百炼账号欠费了，充值后恢复'));
    });

    test('填了业务空间 ID 时，Key 不对要提醒两样一起检查', () async {
      s.on(asr, (c, r) => r.json({'code': 'InvalidApiKey'}, 401));
      await expectLater(
        BailianStt(api(workspace: 'ws-1')).recognize(audio(10)),
        fails(ServiceErr.auth, '百炼的 Key 不对，业务空间 ID 也检查一下'),
      );
    });

    test('断了重试一次就好；取消立刻停', () async {
      var n = 0;
      s.on(asr, (c, r) => n++ == 0 ? cutOff(r) : r.sse(spoken()));
      expect((await stt().recognize(audio(10))).text, isNotEmpty);
      expect(n, 2);
      s.on(asr, (c, r) => Future<void>.delayed(const Duration(seconds: 5)));
      final t = CancelToken();
      Timer(const Duration(milliseconds: 100), t.cancel);
      await expectLater(stt().recognize(audio(10), cancel: t), fails(ServiceErr.cancelled));
    });
  });

  group('整场转写', () {
    late List<String> polls;
    late Map<String, dynamic> finalTask;

    BailianFileStt long({Duration maxWait = const Duration(seconds: 20)}) =>
        BailianFileStt(api(), every: const Duration(milliseconds: 10), maxWait: maxWait);

    setUp(() {
      polls = ['PENDING', 'RUNNING'];
      finalTask = {
        'task_status': 'SUCCEEDED',
        'results': [
          {
            'subtask_status': 'SUCCEEDED',
            'transcription_url': '${s.url('/result.json')}?Signature=sig-hidden',
          },
        ],
      };
      s
        ..on('GET /api/v1/uploads', (c, r) {
          expect(c.uri.queryParameters, {
            'action': 'getPolicy',
            'model': 'qwen-audio-3.1-asr-flash-filetrans',
          });
          r.json({
            'data': {
              'upload_dir': 'dashscope-instant/abc',
              'oss_access_key_id': 'id-1',
              'signature': 'sig-hidden',
              'policy': 'policy-hidden',
              'x_oss_object_acl': 'private',
              'x_oss_forbid_overwrite': 'true',
              'upload_host': '${s.url('/oss')}',
            },
          });
        })
        ..on('POST /oss', (c, r) {})
        ..on('POST /api/v1/services/audio/asr/transcription', (c, r) {
          r.json({
            'output': {'task_id': 't-1', 'task_status': 'PENDING'},
          });
        })
        ..on('GET /api/v1/tasks/t-1', (c, r) {
          r.json({
            'output': polls.isEmpty ? finalTask : {'task_status': polls.removeAt(0)},
          });
        })
        ..on('GET /result.json', (c, r) {
          expect(c.headers.containsKey('authorization'), isFalse, reason: 'key 不能发给对象存储');
          r.json({
            'transcripts': [
              {
                'text': '先说进度。好的。',
                'sentences': [
                  {'begin_time': 0, 'end_time': 1500, 'text': '先说进度。', 'speaker_id': 0},
                  {'begin_time': 1600, 'end_time': 2200, 'text': '好的。', 'speaker_id': 1},
                ],
              },
            ],
          });
        });
    });

    test('上传、提交、轮询、取结果', () async {
      final stages = <String>[];
      final ogg = audio(50);
      final r = await long().transcribe(ogg, speakers: 2, onStage: stages.add);
      expect(stages, ['上传录音', '正在转写', '取回结果']);
      expect(r.text, '先说进度。好的。');
      expect(r.sentences.map((x) => (x.beginMs, x.endMs, x.speaker)), [(0, 1500, 0), (1600, 2200, 1)]);
      final up = s.to('POST /oss').single;
      expect(up.headers.containsKey('authorization'), isFalse);
      final names = RegExp(
        'form-data; name="([^"]+)"',
      ).allMatches(latin1.decode(up.body)).map((m) => m[1]).toList();
      expect(names, [
        'OSSAccessKeyId',
        'Signature',
        'policy',
        'x-oss-object-acl',
        'x-oss-forbid-overwrite',
        'key',
        'success_action_status',
        'file',
      ]);
      final sub = s.to('POST /api/v1/services/audio/asr/transcription').single;
      expect(sub.headers['x-dashscope-async'], 'enable');
      expect(sub.headers['x-dashscope-ossresourceresolve'], 'enable');
      expect(sub.json['parameters'], {'diarization_enabled': true, 'speaker_count': 2});
      expect(
        ((sub.json['input'] as Map)['file_urls'] as List).single,
        startsWith('oss://dashscope-instant/abc/'),
      );
      expect(uses, 1, reason: '上传、轮询、取结果不算次数');
    });

    test('问进度、取结果时断网一阵：接着等，不重新提交；一直不好才报错', () async {
      var down = 7;
      for (final route in const ['GET /api/v1/tasks/t-1', 'GET /result.json']) {
        final fine = s.handler(route);
        s.on(route, (c, r) => down-- > 0 ? cutOff(r) : fine(c, r));
      }
      expect((await long().transcribe(audio(10))).text, '先说进度。好的。');
      s.on('GET /result.json', (c, r) => r.statusCode = 503);
      await expectLater(long().transcribe(audio(10)), fails(ServiceErr.upstream, anything, 'http:503'));
      expect(s.to('POST /api/v1/services/audio/asr/transcription').length, 2, reason: '两场各提交一次');
      s.on('GET /api/v1/tasks/t-1', (c, r) => r.json({'code': 'InvalidApiKey'}, 401));
      await expectLater(long().transcribe(audio(10)), fails(ServiceErr.auth));
    });

    test('整段没人说话：空结果', () async {
      finalTask = {
        'task_status': 'FAILED',
        'results': [
          {'subtask_status': 'FAILED', 'code': 'SUCCESS_WITH_NO_VALID_FRAGMENT'},
        ],
      };
      expect((await long().transcribe(audio(10))).text, '');
    });

    test('转写失败、传不上去、一直没好', () async {
      finalTask = {
        'task_status': 'FAILED',
        'results': [
          {'subtask_status': 'FAILED', 'code': 'Arrearage'},
        ],
      };
      await expectLater(long().transcribe(audio(10)), fails(ServiceErr.quota, '百炼账号欠费了，充值后恢复'));
      finalTask = {'task_status': 'FAILED'};
      await expectLater(long().transcribe(audio(10)), fails(ServiceErr.upstream, '这段录音没转写成，过一会儿再试'));
      polls = List.filled(1000, 'RUNNING', growable: true);
      await expectLater(
        long(maxWait: const Duration(milliseconds: 150)).transcribe(audio(10)),
        fails(ServiceErr.timeout),
      );
      s.on('POST /oss', (c, r) => r.statusCode = 403);
      await expectLater(long().transcribe(audio(10)), fails(ServiceErr.upstream, '录音没传上去，过一会儿再试', 'oss:403'));
    });

    test('提交超时：不重复提交，标明可能已经提交了', () async {
      s.on('POST /api/v1/services/audio/asr/transcription', (c, r) => cutOff(r));
      await expectLater(long().transcribe(audio(10)), fails(ServiceErr.upstream, anything, anything, true));
      expect(s.to('POST /api/v1/services/audio/asr/transcription').length, 1);
    });
  });

  group('边说边出字', () {
    BailianStt stt() {
      final a = api();
      return BailianStt(a, live: (w) => BailianLive(a, w));
    }

    Map<String, dynamic> ev(
      String id,
      String event, [
      Map<String, dynamic> payload = const {},
      Map<String, dynamic> more = const {},
    ]) => {
      'header': {'task_id': id, 'event': event, ...more},
      'payload': payload,
    };
    Map<String, dynamic> sentence(int id, int b, int? e, String t, {bool end = false, bool beat = false}) => {
      'output': {
        'sentence': {
          'sentence_id': id,
          'begin_time': b,
          'end_time': e,
          'text': t,
          'sentence_end': end,
          if (beat) 'heartbeat': true,
        },
      },
    };

    test('没连好先攒着；送出去的是一份能拆开的 Ogg；最后给全文', () async {
      final heard = BytesBuilder();
      Map<String, dynamic>? run;
      s.onSocket = (ws, c) async {
        expect(c.uri.path, '/api-ws/v1/inference');
        expect(c.headers['authorization'], 'Bearer sk-hidden-key');
        await for (final d in ws) {
          if (d is List<int>) {
            expect(run, isNotNull);
            heard.add(d);
            continue;
          }
          final m = jsonDecode(d as String) as Map<String, dynamic>;
          final h = m['header'] as Map<String, dynamic>;
          final id = h['task_id'] as String;
          if (h['action'] == 'run-task') {
            await Future<void>.delayed(const Duration(milliseconds: 80));
            run = m['payload'] as Map<String, dynamic>;
            ws.add(jsonEncode(ev(id, 'task-started')));
            ws.add(jsonEncode(ev(id, 'result-generated', sentence(0, 0, null, '', beat: true))));
            ws.add(jsonEncode(ev(id, 'result-generated', sentence(1, 0, null, '明天'))));
          } else {
            expect(h['action'], 'finish-task');
            expect((m['payload'] as Map)['input'], isEmpty);
            ws.add(jsonEncode(ev(id, 'result-generated', sentence(1, 0, 900, '明天开会。', end: true))));
            ws.add(jsonEncode(ev(id, 'result-generated', sentence(2, 1000, null, '叫李'))));
            ws.add(jsonEncode(ev(id, 'result-generated', sentence(2, 1000, 1800, '叫李雷。', end: true))));
            ws.add(jsonEncode(ev(id, 'task-finished')));
          }
        }
      };
      final t = stt().openStream(hotwords: ['品胜'])!;
      final all = packets(30);
      all.take(20).forEach(t.add);
      Timer(const Duration(milliseconds: 250), () {
        all.skip(20).forEach(t.add);
        unawaited(t.finish());
        t.add(all.first); // 说完以后再来的不要
      });
      final got = await t.results.toList();
      expect(got.map((p) => (p.text, p.isFinal)), [
        ('明天', false),
        ('明天开会。', false),
        ('明天开会。叫李', false),
        ('明天开会。叫李雷。', false),
        ('明天开会。叫李雷。', true),
      ]);
      expect((got.last.beginMs, got.last.endMs), (0, 1800));
      expect(demuxOggOpus(heard.takeBytes()).packets, all);
      expect(run!['model'], 'qwen-audio-3.1-asr-flash-message');
      expect(
        [run!['task_group'], run!['task'], run!['function'], run!['input']],
        ['audio', 'asr', 'recognition', isEmpty],
      );
      expect(run!['parameters'], {
        'format': 'opus',
        'sample_rate': 16000,
        'intermediate_result_enabled': true,
        'vocabulary': {'品胜': 4},
      });
      expect(
        [uses, results],
        [
          1,
          [null],
        ],
      );
    });

    test('握手被拒、任务失败、中途断开', () async {
      s.rejectSocket = 401;
      await expectLater(stt().openStream()!.results.toList(), fails(ServiceErr.auth, '百炼的 Key 不对'));
      s.rejectSocket = 0;
      void answer(void Function(WebSocket ws, String id) f) => s.onSocket = (ws, c) => ws.listen((d) {
        if (d is String) f(ws, ((jsonDecode(d) as Map)['header'] as Map)['task_id'] as String);
      });
      answer(
        (ws, id) =>
            ws.add(jsonEncode(ev(id, 'task-failed', {}, {'error_code': 'Arrearage', 'error_message': '李雷'}))),
      );
      await expectLater(stt().openStream()!.results.toList(), fails(ServiceErr.quota, '百炼账号欠费了，充值后恢复'));
      answer((ws, id) {
        ws.add(jsonEncode(ev(id, 'task-started')));
        unawaited(ws.close());
      });
      await expectLater(
        stt().openStream()!.results.toList(),
        fails(ServiceErr.upstream, '百炼没回应，过一会儿再试', 'net:eof'),
      );
      expect(results.map((e) => e?.kind), [ServiceErr.auth, ServiceErr.quota, ServiceErr.upstream]);
    });

    test('取消：结果流结束，连接断开', () async {
      final closed = Completer<void>();
      s.onSocket = (ws, c) => ws.listen((d) {
        if (d is! String) return;
        final h = (jsonDecode(d) as Map)['header'] as Map;
        ws.add(jsonEncode(ev(h['task_id'] as String, 'task-started')));
      }, onDone: closed.complete);
      final t = stt().openStream()!;
      Timer(const Duration(milliseconds: 150), () => unawaited(t.cancel()));
      expect(await t.results.toList(), isEmpty);
      await closed.future.timeout(const Duration(seconds: 2));
      expect(results, isEmpty);
    });
  });

  group('朗读', () {
    BailianTts tts() => BailianTts(api());

    /// 假的朗读：把 20 ms 一帧的 Ogg 切成小块发出来。
    void speakWith(List<Uint8List> src, {void Function(Map<String, dynamic> m)? seen, bool cut = false}) {
      s.onSocket = (ws, c) => ws.listen((d) {
        final m = jsonDecode(d as String) as Map<String, dynamic>;
        seen?.call(m);
        final h = m['header'] as Map<String, dynamic>, id = h['task_id'];
        void say(String e) => ws.add(
          jsonEncode({
            'header': {'task_id': id, 'event': e},
            'payload': <String, dynamic>{},
          }),
        );
        if (h['action'] == 'run-task') say('task-started');
        if (h['action'] == 'finish-task') {
          if (src.isNotEmpty) {
            final ogg = muxOggOpus(src, frameMs: 20, packetsPerPage: 1);
            for (var i = 0; i < ogg.length; i += 37) {
              ws.add(ogg.sublist(i, i + 37 > ogg.length ? ogg.length : i + 37));
            }
          }
          cut ? unawaited(ws.close()) : say('task-finished');
        }
      });
    }

    final short = [
      for (var i = 0; i < 10; i++) Uint8List.fromList([9 << 3, i, i + 1]),
    ];

    test('拿到的是 60 ms 一个的裸包；参数照官方', () async {
      final sent = <Map<String, dynamic>>[];
      speakWith(short, seen: sent.add);
      final got = await tts().speak('你好', voice: 'longanyang', speed: 3).toList();
      expect(got.map(opusPacketMs), [60, 60, 60, 20]);
      expect(sent.map((m) => (m['header'] as Map)['action']), ['run-task', 'continue-task', 'finish-task']);
      final run = sent.first['payload'] as Map;
      expect(
        (run['model'], run['task'], run['function']),
        ('cosyvoice-v3-flash', 'tts', 'SpeechSynthesizer'),
      );
      expect(run['parameters'], {
        'text_type': 'PlainText',
        'voice': 'longanyang',
        'format': 'opus',
        'sample_rate': 16000,
        'bit_rate': 24,
        'rate': 2.0,
      });
      expect((sent[1]['payload'] as Map)['input'], {'text': '你好'});
      expect(
        [uses, results],
        [
          1,
          [null],
        ],
      );
    });

    test('空文字不发请求；特别长的切成几段', () async {
      expect(await tts().speak('  \n').toList(), isEmpty);
      expect(s.calls, isEmpty);
      final sent = <String>[];
      speakWith(
        short,
        seen: (m) {
          final t = ((m['payload'] as Map)['input'] as Map)['text'];
          if (t != null) sent.add(t as String);
        },
      );
      final text = '${'说' * 15000}。${'话' * 12000}';
      await tts().speak(text).toList();
      expect(sent.map((x) => x.length), [15001, 12000]);
      expect(sent.join(), text);
    });

    test('没有声音、念到一半断了、握手被拒', () async {
      speakWith([]);
      await expectLater(tts().speak('你好').toList(), fails(ServiceErr.upstream, '百炼没有念出来，过一会儿再试'));
      speakWith(short, cut: true);
      await expectLater(tts().speak('你好').toList(), fails(ServiceErr.upstream, '百炼没回应，过一会儿再试'));
      s.rejectSocket = 403;
      await expectLater(
        tts().speak('你好').toList(),
        fails(ServiceErr.denied, '这把 Key 没开通 cosyvoice-v3-flash 模型'),
      );
    });

    test('取消、或者听的人走了，连接都断开', () async {
      for (final byToken in [true, false]) {
        final closed = Completer<void>();
        s.onSocket = (ws, c) => ws.listen((d) {
          final h = (jsonDecode(d as String) as Map)['header'] as Map;
          if (h['action'] == 'run-task') {
            ws.add(
              jsonEncode({
                'header': {'task_id': h['task_id'], 'event': 'task-started'},
                'payload': <String, dynamic>{},
              }),
            );
          } else if (h['action'] == 'finish-task') {
            ws.add(muxOggOpus(packets(3)));
          }
        }, onDone: closed.complete);
        final t = CancelToken();
        final first = Completer<void>();
        Object? error;
        final sub = tts().speak('你好', cancel: t).listen((_) {
          if (!first.isCompleted) first.complete();
        }, onError: (Object e) => error = e);
        await first.future;
        byToken ? t.cancel() : await sub.cancel();
        await closed.future.timeout(const Duration(seconds: 2));
        if (byToken) expect((error as ServiceException).kind, ServiceErr.cancelled);
      }
    });

    test('音色表里的编号不重复，默认音色在表里', () {
      final t = tts();
      final ids = t.voices.map((v) => v.id).toList();
      expect(ids.toSet().length, ids.length);
      expect(ids, contains(t.voice));
    });
  });
}

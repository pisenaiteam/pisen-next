/// 真接口冒烟，默认跳过。要跑：
///
///     PN_LIVE=/绝对路径/配置.json dart test test/live -r expanded --timeout 120s
///
/// 配置文件就是 App「一次导入」用的那种（调研 02 §5.5），放在仓库外面，跑完删掉。
/// 只调只读接口：不下单、不取消、不回日程、不建待办、不往钉钉传录音；途牛和中转不做真实查询。
/// 输出里只有条数、时长、模型名，没有日程内容、地点和密钥。
library;

import 'dart:io';

import 'package:pn_protocol/pn_protocol.dart' show demuxOggOpus, opusPacketMs;
import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/test_audio.dart';
import 'package:test/test.dart';

import '../support/fake.dart' show MemVault;

void main() {
  final path = Platform.environment['PN_LIVE'] ?? '';
  void say(String s) => stdout.writeln('      $s');

  group('真接口', skip: path.isEmpty ? '要设 PN_LIVE=配置文件的路径才跑' : null, () {
    late DefaultServiceHub hub;

    setUpAll(() async {
      hub = await DefaultServiceHub.open(MemVault(), log: say);
      final r = await hub.importProvision(File(path).readAsBytesSync());
      say('填了 ${r.applied.map(serviceName).join('、')}');
      r.problems.forEach(say);
    });
    tearDownAll(() => hub.close());

    /// 没填的跳过，不算过。
    bool has(Object? service) {
      if (service == null) markTestSkipped('没填');
      return service != null;
    }

    for (final id in serviceFields.keys) {
      test('「测试」按钮：${serviceName(id)}', () async {
        if (!has(hub.stateOf(id).phase == ServicePhase.off ? null : id)) return;
        final steps = await hub.test(id).toList();
        for (final t in steps) {
          say('${t.ok ? '通过' : '没过'} ${t.name} ${t.ms}ms ${t.name == '谁的账号' ? '' : t.detail}');
        }
        expect(steps.every((t) => t.ok), isTrue);
      });
    }

    test('百炼：边说边出字', () async {
      if (!has(hub.stt)) return;
      final live = hub.stt!.openStream(hotwords: const ['天气'])!;
      final got = live.results.toList();
      for (final p in demuxOggOpus(testAudio()).packets) {
        live.add(p);
        await Future<void>.delayed(const Duration(milliseconds: 60));
      }
      await live.finish();
      final all = await got;
      say('${all.length} 次结果，最后是「${all.last.text}」');
      expect((all.last.isFinal, all.last.text), (true, contains('天气')));
    });

    test('百炼：朗读。看原始一帧多长，重新打包后是不是 60 ms', () async {
      if (!has(hub.tts)) return;
      final sw = Stopwatch()..start();
      int? first;
      final ms = <double>[];
      await for (final p in hub.tts!.speak('今天下午三点开会，地点在三楼。')) {
        first ??= sw.elapsedMilliseconds;
        ms.add(opusPacketMs(p));
      }
      say('第一包等了 $first ms，一共 ${ms.length} 包，各长 ${ms.toSet()} ms');
      expect(ms, isNotEmpty);
      expect(ms.take(ms.length - 1).toSet(), {60.0});
    });

    test('对话：一段一段出、只回 JSON、指定工具', () async {
      if (!has(hub.chat)) return;
      const ask = [ChatMessage(ChatRole.user, '明天下午三点和李雷开会，地点三楼。')];
      final parts = await hub.chat!.stream(const ChatRequest(ask)).toList();
      say('分 ${parts.length} 段');
      expect(parts.join(), isNotEmpty);
      final j = await hub.chat!.complete(
        const ChatRequest([
          ChatMessage(ChatRole.system, '把事情整理成 JSON：{"title":"","place":""}'),
          ...ask,
        ], json: true),
      );
      say('JSON ${j.text.length} 字，用的是 ${j.model}');
      final t = await hub.chat!.complete(
        const ChatRequest(
          ask,
          tools: [
            ToolSpec('add_event', '记一个日程', {
              'type': 'object',
              'properties': {
                'title': {'type': 'string'},
              },
              'required': ['title'],
            }),
          ],
          forceTool: 'add_event',
        ),
      );
      expect(t.toolCalls.single.name, 'add_event');
    });

    // 都是公共场所。滴滴的坐标按官方要求用它自己搜出来的。
    const station = Place('北京西站', 39.894890, 116.321592, city: '北京市');

    test('高德：搜地点、算路、认地方', () async {
      if (hub.stateOf(ServiceId.amap).phase == ServicePhase.off) return markTestSkipped('没填');
      final found = await hub.map!.search('首都国际机场', city: '北京');
      final road = await hub.map!.drive(station, found.first);
      final at = await hub.map!.here(39.8935, 116.3153);
      say('搜到 ${found.length} 个；${road.meters} 米 ${road.duration.inMinutes} 分钟；认出了城市 ${at.city}');
      expect(road.meters, inInclusiveRange(20000, 60000));
    });

    test('滴滴：搜地点、认地方、估价、生成链接、查当前订单。不下单', () async {
      final ride = hub.ride;
      if (!has(ride)) return;
      final from = (await ride!.search('北京西站', city: '北京市')).first;
      final to = (await ride.search('首都国际机场', city: '北京市')).first;
      say('认地方给了名字：${(await ride.nameOf(from)).name.isNotEmpty}');
      final quotes = await ride.quote(from, to);
      say(
        '${quotes.length} 种车，价格写成 ${quotes.map((q) => q.priceText).take(3).join(' / ')}；能直接叫车：${ride.canOrder}',
      );
      say('链接开头 ${(await ride.appLink(from, to)).scheme}');
      say('当前订单：${await ride.query() == null ? '没有' : '有一单'}');
      if (hub.map is RideService) {
        final road = await hub.map!.drive(from, to);
        say('滴滴算路：${road.meters} 米 ${road.duration.inMinutes} 分钟');
      }
      expect(quotes, isNotEmpty);
    });

    test('钉钉：七天的日程、没做完的待办', () async {
      final cal = hub.calendar, todos = hub.todos;
      if (!has(cal ?? todos)) return;
      final now = DateTime.now();
      if (cal != null) {
        final events = await cal.list(now, now.add(const Duration(days: 7)));
        say('${events.length} 场，有会议链接的 ${events.where((e) => e.joinUrl != null).length} 场');
      }
      if (todos != null) say('${(await todos.list()).length} 条待办');
    });
  });
}

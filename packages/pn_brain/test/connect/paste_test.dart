import 'package:pn_brain/src/connect/paste.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

/// 只填一项，看收拾成什么样。
String? one(ServiceId id, String field, String raw, {String? preset}) =>
    tidyAll(id, {field: raw, 'preset': ?preset}).values[field];

/// 只填一项，看挑出什么毛病。[shown] 是这一行现在填着的，[others] 是别的行。
Slip? slip(
  ServiceId id,
  String field,
  String raw, {
  String? preset,
  Map<String, String> shown = const {},
  Map<ServiceId, Map<String, String>> others = const {},
}) => tidyAll(id, {field: raw, 'preset': ?preset}, set: {...others, id: shown}).slips.firstOrNull;

void main() {
  group('Key 收拾干净', () {
    for (final (what, raw) in [
      ('原样', kBailianKey),
      ('前后空格和换行', '  $kBailianKey\n'),
      ('中间被邮件折行', '${kBailianKey.substring(0, 20)}\r\n  ${kBailianKey.substring(20)}'),
      ('双引号', '"$kBailianKey"'),
      ('单引号加逗号', "'$kBailianKey',"),
      ('中文引号', '“$kBailianKey”'),
      ('直角引号', '「$kBailianKey」'),
      ('反引号', '`$kBailianKey`'),
      ('Bearer 前缀', 'Bearer $kBailianKey'),
      ('小写的 bearer', 'bearer $kBailianKey'),
      ('整行请求头', 'Authorization: Bearer $kBailianKey'),
      ('curl 的 -H 引号', '"Authorization: Bearer $kBailianKey"'),
      ('环境变量', 'DASHSCOPE_API_KEY=$kBailianKey'),
      ('export 带引号', 'export DASHSCOPE_API_KEY="$kBailianKey"'),
      ('json 的一行', '  "api_key": "$kBailianKey",'),
      ('整段 json', '{"apiKey": "$kBailianKey"}'),
      ('中文冒号', '密钥：$kBailianKey'),
      ('英文名加冒号', 'API Key: $kBailianKey。'),
      ('零宽字符和字节序标记', '\ufeff${kBailianKey.substring(0, 9)}\u200b${kBailianKey.substring(9)}\u00a0'),
      ('全角字母数字', 'ｓｋ－０a1b2c3d4e5f60718293a4b5c6d79f2c'),
    ]) {
      test(what, () => expect(one(ServiceId.bailian, 'api_key', raw), kBailianKey));
    }

    test('Key 里本来就有的符号不动', () {
      const odd = 'tn_Ab-9.x/+y=zz==';
      expect(one(ServiceId.tuniu, 'api_key', odd), odd);
      // 名字里带 key 的 Key，不能被当成变量名切掉一截。
      expect(one(ServiceId.tuniu, 'api_key', 'mykey_0123456789'), 'mykey_0123456789');
    });

    test('滴滴、高德给的是整个地址：取出 key= 后面那一段', () {
      expect(one(ServiceId.didi, 'key', 'https://mcp.didichuxing.com/mcp-servers?key=$kDidiKey'), kDidiKey);
      const json =
          '{"mcpServers":{"didi":{"url":"https:\\/\\/mcp.didichuxing.com\\/mcp-servers?key=$kDidiKey"}}}';
      expect(one(ServiceId.didi, 'key', json), kDidiKey);
      expect(one(ServiceId.amap, 'key', 'https://mcp.amap.com/sse?key=$kAmapKey'), kAmapKey);
    });
  });

  group('地址收拾干净', () {
    test('没写 https:// 的补上，全角的换成半角', () {
      expect(
        one(ServiceId.llm, 'base_url', 'llm.example.com/v1', preset: 'custom'),
        'https://llm.example.com/v1',
      );
      expect(
        one(ServiceId.llm, 'base_url', 'https：／／llm.example.com/v1', preset: 'custom'),
        'https://llm.example.com/v1',
      );
    });

    test('贴的是整个接口地址，后面那截去掉', () {
      for (final tail in ['', '/', '/chat/completions', '/chat/completions/', '/models']) {
        expect(
          one(ServiceId.llm, 'base_url', 'https://llm.example.com/v1$tail', preset: 'custom'),
          'https://llm.example.com/v1',
        );
      }
      expect(
        one(ServiceId.relay, 'base_url', 'https://r.example.com/abcd/healthz'),
        'https://r.example.com/abcd',
      );
    });

    test('从整段 MCP 配置里把钉钉地址挑出来，问号后面的留着', () {
      const json = '{"mcpServers": {"日历": {"type": "streamable-http", "url": "$kDingUrl"}}}';
      expect(one(ServiceId.dingtalk, 'calendar_url', json), kDingUrl);
      expect(one(ServiceId.dingtalk, 'calendar_url', '复制这个地址：$kDingUrl，不要发给别人'), kDingUrl);
      // 从网页源码、JSON 里复制出来的「&」有另外两种写法，留着钉钉就认不出 key。
      for (final and in ['&', '&amp;', r'\u0026']) {
        expect(
          one(ServiceId.dingtalk, 'todo_url', 'https://mcp-gw.dingtalk.com/s/x?a=1${and}key=k'),
          'https://mcp-gw.dingtalk.com/s/x?a=1&key=k',
        );
      }
    });
  });

  test('空的、原样交回来的都不算填了', () {
    const shown = {'key': '····03bd', 'allow_order': 'true'};
    final r = tidyAll(
      ServiceId.didi,
      const {'key': '····03bd', 'allow_order': 'true'},
      set: {ServiceId.didi: shown},
    );
    expect(r.values, isEmpty);
    expect(r.slips, isEmpty);
    expect(tidyAll(ServiceId.didi, const {'key': '  ', 'x': '不认识的键'}).values, isEmpty);
    expect(tidyAll(ServiceId.didi, const {'key': ' "" '}).values, isEmpty);
  });

  test('后 4 位只改了一半：说要重贴，绝不能把残缺的存进去', () {
    final r = tidyAll(
      ServiceId.didi,
      const {'key': '····03bdxx'},
      set: const {
        ServiceId.didi: {'key': '····03bd'},
      },
    );
    expect(r.values, isEmpty);
    expect(r.slips.single.sure, isTrue);
    expect(r.slips.single.text, '只改后面几位不行，把整串重新贴一遍。');
  });

  test('把整页都贴进来：不收，也不会卡住', () {
    final r = tidyAll(ServiceId.bailian, {'api_key': 'a"' * 500000});
    expect(r.values, isEmpty);
    expect(r.slips.single.text, '这一段太长了，只复制要填的那一串再贴。');
  });

  group('贴错了地方', () {
    test('样子认得准的，肯定用不了', () {
      for (final (key, who) in [
        ('sk-ant-api03-${'a' * 40}', '这是 Claude 的 Key，不是百炼的。重新复制一次。'),
        ('AIza${'b' * 35}', '这是谷歌的 Key，不是百炼的。重新复制一次。'),
        ('LTAI${'C' * 20}', '这是阿里云的 AccessKey，不是百炼的。重新复制一次。'),
        ('sk-proj-${'d' * 40}', '这是 OpenAI 的 Key，不是百炼的。贴到「对话模型换一家」那一行，「用哪一家」选 OpenAI。'),
      ]) {
        final s = slip(ServiceId.bailian, 'api_key', key)!;
        expect(s.sure, isTrue, reason: key);
        expect(s.text, who);
      }
      expect(
        slip(ServiceId.llm, 'api_key', 'sk-proj-${'d' * 40}', preset: 'deepseek')!.text,
        '这是 OpenAI 的 Key，不是 DeepSeek 的。要用它，把「用哪一家」换成 OpenAI。',
      );
    });

    test('百炼 Coding Plan 的专用 Key：在这里一定报 401，说清楚要换哪种', () {
      final s = slip(ServiceId.bailian, 'api_key', 'sk-sp-${'a' * 32}')!;
      expect(s.sure, isTrue);
      expect(s.text, contains('Coding Plan'));
      expect(slip(ServiceId.llm, 'api_key', 'sk-sp-${'a' * 32}', preset: 'bailian')!.text, s.text);
    });

    test('DeepSeek 的 Key 贴进百炼：名字一起复制来的，认得出', () {
      final s = slip(ServiceId.bailian, 'api_key', 'DEEPSEEK_API_KEY=$kDeepseekKey')!;
      expect(s.text, '这是 DeepSeek 的 Key，不是百炼的。贴到「对话模型换一家」那一行，「用哪一家」选 DeepSeek。');
      expect(s.sure, isFalse, reason: '有人拿这个变量名装百炼的 Key，不能拦死');
    });

    test('DeepSeek 的 Key 贴进百炼：和另一行是同一把，认得出', () {
      final llm = {
        ServiceId.llm: {'preset': 'deepseek', 'api_key': masked(kDeepseekKey)},
      };
      final s = slip(ServiceId.bailian, 'api_key', kDeepseekKey, others: llm)!;
      expect(s.text, '这把 Key 和「对话模型换一家」（DeepSeek）里的那把是同一把。两家的 Key 不会一样，看看是哪边贴错了。');
      expect(s.sure, isFalse);
      expect(slip(ServiceId.bailian, 'api_key', kBailianKey, others: llm), isNull);
      // 太短的一位都不露，没法说是同一把。
      final short = {
        ServiceId.llm: {'preset': 'deepseek', 'api_key': masked('sk-1')},
      };
      expect(slip(ServiceId.bailian, 'api_key', 'sk-2', others: short), isNull);
    });

    test('上次选错了哪一家，这次改对、Key 还是那把：不拦', () {
      final was = {'preset': 'deepseek', 'api_key': masked(kBailianKey)};
      expect(slip(ServiceId.llm, 'api_key', kBailianKey, preset: 'kimi', shown: was), isNull);
    });

    test('两行本来就能用同一把的：不多嘴', () {
      final bailian = {
        ServiceId.bailian: {'api_key': masked(kBailianKey)},
      };
      expect(slip(ServiceId.llm, 'api_key', kBailianKey, preset: 'bailian', others: bailian), isNull);
      expect(slip(ServiceId.llm, 'api_key', kBailianKey, preset: 'custom', others: bailian), isNull);
      expect(slip(ServiceId.llm, 'api_key', kBailianKey, preset: 'kimi', others: bailian), isNotNull);
      for (final preset in ['bailian', 'custom']) {
        final llm = {
          ServiceId.llm: {'preset': preset, 'api_key': masked(kBailianKey)},
        };
        expect(slip(ServiceId.bailian, 'api_key', kBailianKey, others: llm), isNull, reason: preset);
      }
    });

    test('光一把 DeepSeek 的 Key，和百炼的长得一样，分不出来就不瞎说', () {
      expect(slip(ServiceId.bailian, 'api_key', kDeepseekKey), isNull);
      expect(slip(ServiceId.llm, 'api_key', kBailianKey, preset: 'deepseek'), isNull);
    });

    test('百炼和高德贴反了', () {
      expect(slip(ServiceId.bailian, 'api_key', kAmapKey)!.text, contains('高德的贴到「地图 · 高德」那一行'));
      expect(slip(ServiceId.amap, 'key', kBailianKey)!.text, contains('百炼的贴到「语音和对话 · 百炼」那一行'));
      expect(slip(ServiceId.amap, 'key', kBailianKey)!.sure, isFalse);
    });

    test('把别家的地址贴进 Key', () {
      expect(
        slip(ServiceId.amap, 'key', 'https://mcp.didichuxing.com/mcp-servers?key=$kDidiKey')!.text,
        '这是滴滴的地址，不是高德的。贴到「打车 · 滴滴」那一行。',
      );
      expect(slip(ServiceId.bailian, 'api_key', kDingUrl)!.text, contains('贴到「钉钉」那一行'));
      expect(
        slip(ServiceId.bailian, 'api_key', 'https://bailian.console.aliyun.com/?tab=api')!.text,
        '这是一个网址，不是 Key。重新复制一次。',
      );
    });

    test('Key 填进会原样显示的那几栏：一定要拦，不然就亮在界面上了', () {
      for (final (id, field, preset) in [
        (ServiceId.bailian, 'workspace_id', null),
        (ServiceId.llm, 'model', 'custom'),
        (ServiceId.llm, 'base_url', 'custom'),
        (ServiceId.relay, 'base_url', null),
      ]) {
        final s = slip(id, field, kBailianKey, preset: preset)!;
        expect(s.sure, isTrue, reason: field);
        expect(s.text, contains('这一栏不是填 Key 的'));
      }
      expect(
        slip(ServiceId.llm, 'base_url', 'https://llm.example.com/v1?key=abc', preset: 'custom')!.text,
        '地址里不要带问号后面那一段，Key 填到 Key 那一栏。',
      );
    });

    test('自定义的对话模型、中转服务：什么样的 Key 都收', () {
      expect(slip(ServiceId.llm, 'api_key', 'sk-ant-api03-xxxxxxxxxxxx', preset: 'custom'), isNull);
      expect(slip(ServiceId.llm, 'api_key', kBailianKey, shown: const {'preset': 'custom'}), isNull);
      expect(slip(ServiceId.relay, 'fliggy_key', 'sk-sp-whatever-0000'), isNull);
    });

    test('没见过的样子不拦死：各家随时会换写法', () {
      final s = slip(ServiceId.bailian, 'api_key', 'bl-2027-newstyle-0123456789')!;
      expect(s.sure, isFalse);
      expect(slip(ServiceId.amap, 'key', 'amap2027newstyle0123456789'), isNull);
      expect(slip(ServiceId.didi, 'key', kAmapKey), isNull);
    });
  });
}

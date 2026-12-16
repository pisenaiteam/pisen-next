import 'dart:convert';

import 'package:pn_brain/src/plan/rules.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

void main() {
  group('地点去不去得了', () {
    const yes = [
      '鹿港小镇',
      '星巴克',
      'Blue Bottle Coffee',
      'KFC',
      '上海 · 星河智能',
      '示例口腔（科技园店）',
      '学院南路 62 号',
      '深圳湾科技生态园 10 栋 3 楼会议室',
      'PISEN 大厦 3 楼会议室',
      '国际会议中心',
      '上海新国际博览中心 N3 馆',
      '虹桥机场 T2 航站楼',
      '线上；线下：南山区科技园',
      '3 号会议室、万象天地',
      '入会 https://meeting.tencent.com/dm/abc 或到 星河大厦',
      'Zoomlion 大厦',
      '腾讯滨海大厦',
      '和平饭店',
    ];
    const no = [
      '',
      '  ',
      '3 号会议室',
      '大会议室',
      '培训室',
      '样机间',
      '研发中心会议室',
      'Meeting Room 3',
      'Boardroom',
      'Conference Room A',
      '线上',
      '在线会议',
      '腾讯会议',
      '腾讯会议 123-456-789',
      '腾讯会议：123-456-789',
      '钉钉',
      '钉钉会议',
      'Zoom',
      'zoom meeting',
      'Microsoft Teams',
      'Google Meet',
      '电话会议',
      'https://meeting.tencent.com/dm/abcDEF',
      'meeting.tencent.com/dm/abcDEF',
      'www.example.com/room/1',
      'dingtalk://dingtalkclient/page/x',
      '301',
      'A-301',
      '3F',
      '12 楼',
      '3 号楼 502',
      'B座1203',
      'B1',
      '待定',
      'TBD',
      'n/a',
      '公司',
      '我们公司',
      '家',
      '同上',
      '3 号会议室、线上',
      '——',
      '🙂',
    ];
    for (final p in yes) {
      test('「$p」去得了', () => expect(isRealPlace(p), isTrue));
    }
    for (final p in no) {
      test('「$p」去不了', () => expect(isRealPlace(p), isFalse));
    }

    test('再长再怪的地点也很快判完', () {
      final sw = Stopwatch()..start();
      for (final s in ['a' * 200, '1a' * 100, 'a.' * 100, '${'A1-' * 66}!', '号楼' * 100, ' ' * 200]) {
        isRealPlace(s);
      }
      expect(sw.elapsedMilliseconds, lessThan(200));
    });
  });

  group('入会链接', () {
    Uri? safe(String s) => safeJoinUrl(Uri.tryParse(s));

    test('https 和会议软件自己的协议放行', () {
      expect('${safe('https://meeting.dingtalk.com/j/abc')}', 'https://meeting.dingtalk.com/j/abc');
      expect(safe('dingtalk://dingtalkclient/page/videoConf?code=1'), isNotNull);
      expect(safe('wemeet://page/inmeeting?meeting_code=1'), isNotNull);
      expect('${safe('http://meeting.tencent.com/dm/abc')}', 'https://meeting.tencent.com/dm/abc');
    });

    test('别的一律当没有', () {
      for (final s in [
        'javascript:alert(1)',
        'file:///etc/passwd',
        'intent://scan/#Intent;scheme=zxing;end',
        'tel:10086',
        'data:text/html,hi',
        'http://evil.example/j/1',
        'https://meeting.dingtalk.com@evil.example/j/1',
        'https:///j/1',
        '/j/1',
        'https://meeting.dingtalk.com/j/${'a' * 3000}',
      ]) {
        expect(safe(s), isNull, reason: s);
      }
      expect(safeJoinUrl(null), isNull);
    });

    test('认得出是哪家的', () {
      String app(String s) => meetingApp(Uri.parse(s));
      expect(app('https://meeting.dingtalk.com/j/abc'), '钉钉');
      expect(app('dingtalk://dingtalkclient/x'), '钉钉');
      expect(app('https://meeting.tencent.com/dm/a'), '腾讯会议');
      expect(app('https://vc.feishu.cn/j/1'), '飞书');
      expect(app('https://us02web.zoom.us/j/1'), 'Zoom');
      expect(app('https://teams.microsoft.com/l/meetup-join/x'), 'Teams');
      expect(app('https://example.org/meet'), '会议软件');
      // 域名只是长得像。
      expect(app('https://dingtalk.com.evil.example/j/1'), '会议软件');
      expect(isDingLink(Uri.parse('https://notdingtalk.com/j/1')), isFalse);
    });

    test('密码、来源不同还是同一间；会议号在问号后面的看问号后面', () {
      String? key(String s) => linkKey(Uri.parse(s));
      expect(key('https://zoom.us/j/1?pwd=a'), key('https://www.zoom.us/j/1/?pwd=b&from=mail'));
      expect(key('https://zoom.us/j/1'), isNot(key('https://zoom.us/j/2')));
      expect(key('https://a.webex.com/a/j.php?MTID=1'), isNot(key('https://a.webex.com/a/j.php?MTID=2')));
      expect(linkKey(null), isNull);
    });
  });

  test('标题只差标点、空格、大小写和「已取消」前缀的算一样', () {
    expect(titleKey('产品评审（线上）'), titleKey('产品评审 (线上)'));
    expect(titleKey('Weekly Sync'), titleKey('weekly-sync'));
    expect(titleKey('已取消：产品评审'), titleKey('产品评审'));
    expect(titleKey('Canceled: 1:1'), titleKey('1:1'));
    expect(titleKey('产品评审'), isNot(titleKey('产品评审 2')));
    expect(titleKey('🙂'), isNot(titleKey('🎉')));
  });

  test('种类', () {
    expect(eventKind('出差：上海', join: false, place: true), EEventKind.travel);
    expect(eventKind('产品评审', join: true, place: true), EEventKind.online);
    expect(eventKind('和 Alex 吃饭', join: false, place: true), EEventKind.place);
    expect(eventKind('写周报', join: false, place: false), EEventKind.other);
  });

  test('外面来的字：换行并成空格，看不见的字去掉，太长截断', () {
    expect(tidy(' 产品\n\n评审\t 会 ', 50), '产品 评审 会');
    expect(tidy('a\u202Egnp.exe\u202C', 50), 'agnp.exe');
    expect(tidy('产\u200B品\uFEFF', 50), '产品');
    expect(tidy('甲' * 30, 10), '${'甲' * 9}…');
    expect(tidy('\u0000\u0007', 10), '');
  });

  test('截到字节数以内，尾巴不丢，不截半个字', () {
    expect(fit('产品评审', 120), '产品评审');
    final t = fit('产品评审' * 20, 96, tail: ' 14:30 开始');
    expect(utf8.encode(t).length, lessThanOrEqualTo(96));
    expect(t, endsWith('… 14:30 开始'));
    expect(t, startsWith('产品评审'));
    final emoji = fit('👨‍👩‍👧' * 20, 40);
    expect(utf8.encode(emoji).length, lessThanOrEqualTo(40));
    expect(emoji, isNot(contains('\uFFFD')));
  });
}

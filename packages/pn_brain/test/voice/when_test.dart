/// 把话里说的时间听成日期时间。「现在」都是 2026-11-26 14:00，周四。
library;

import 'package:pn_brain/src/voice/when.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

String _two(int v) => '$v'.padLeft(2, '0');
String _at(DateTime t, {bool allDay = false}) =>
    '${_two(t.month)}-${_two(t.day)}${allDay ? '' : ' ${_two(t.hour)}:${_two(t.minute)}'}';

/// 11-27 15:00；大概的前面加 ~；只有日子的不写钟点；重复的后面加 /daily；没听准的是 !past。
String? hear(String text, [DateTime? now]) {
  final w = parseWhen(text, now ?? kNow);
  if (w == null) return null;
  if (w.at == null) return '!${w.bad!.name}';
  final year = w.at!.year == 2026 ? '' : '${w.at!.year}-';
  return '${w.about ? '~' : ''}$year${_at(w.at!, allDay: w.allDay)}'
      '${w.repeat == ERepeat.none ? '' : '/${w.repeat.name}'}';
}

void main() {
  group('说法 → 时间', () {
    const table = {
      // 今天、明天、后天
      '明天三点交报告': '11-27 15:00',
      '今天下午三点半开会': '11-26 15:30',
      '明早八点叫我': '11-27 08:00',
      '明天早上七点叫我起床': '11-27 07:00',
      '今晚八点看球': '11-26 20:00',
      '后天上午去银行': '~11-28 09:00',
      '大后天交稿': '11-29',
      '明天': '11-27',
      '24号交房租': '12-24',
      '12月5号出差': '12-05',
      '2027年1月3号体检': '2027-01-03',
      '二零二七年一月三号体检': '2027-01-03',
      '明年三月五号体检': '2027-03-05',
      '下个月5号还信用卡': '12-05',
      '2026-12-01 09:30 开会': '12-01 09:30',

      // 钟点：1–6 点默认下午，7–11 点看有没有过
      '三点开会': '11-26 15:00',
      '下午三点半开会': '11-26 15:30',
      '八点提醒我': '11-26 20:00',
      '九点提醒我': '11-26 21:00',
      '一点提醒我': '11-27 13:00',
      '十二点叫我吃饭': '11-27 12:00',
      '早八点开会': '11-27 08:00',
      '二十点三十分吃药': '11-26 20:30',
      '15:20 打电话': '11-26 15:20',
      '差一刻五点走': '11-26 16:45',
      '四点一刻走': '11-26 16:15',
      '三四点去取件': '~11-26 15:00',
      '大概三点左右去': '~11-26 15:00',
      '五点之前提醒我交表': '11-26 17:00',
      '明天早饭的时候八点提醒我': '11-27 08:00',

      // 一天里的一段
      '下午提醒我': '~11-26 15:00',
      '晚上提醒我': '~11-26 20:00',
      '今晚零点抢票': '11-27 00:00',
      '零点抢票': '11-27 00:00',
      '半夜两点起来看球': '11-27 02:00',
      '明晚一点看球': '11-28 01:00',
      '礼拜天下午打球': '~11-29 15:00',

      // 多久以后
      '半小时后叫我': '11-26 14:30',
      '十分钟后提醒我': '11-26 14:10',
      '一个半小时后提醒我': '11-26 15:30',
      '两小时后提醒我': '11-26 16:00',
      '过一会儿提醒我': '~11-26 14:30',
      '回头提醒我': '~11-26 15:00',
      '三天后提醒我': '11-29',
      '半个月后提醒我': '12-11',

      // 周、月、年
      '下周三开会': '12-02',
      '下下周三开会': '12-09',
      '下周一上午十点开会': '11-30 10:00',
      '周五给李娜发合同': '11-27',
      '周末去爬山': '11-28',
      '下周末去爬山': '12-05',
      '月底提醒我报销': '11-30',
      '年底交总结': '12-31',
      '下个月交总结': '~12-01',

      // 重复
      '每天早上八点提醒我吃药': '11-27 08:00/daily',
      '每个工作日早上九点半提醒我站会': '11-27 09:30/workday',
      '每周五下午五点提醒我写周报': '11-27 17:00/weekly',
      '每月5号交房租': '12-05/monthly',
      '每周提醒我交周报': '11-30/weekly',

      // 听不准的不猜
      '农历八月十五买月饼': '!lunar',
      '春节前订票': '!lunar',
      '初三拜年': '!lunar',
      '昨天的事': null,
      '上周三交的': '!past',
      '今天九点': '11-26 21:00',
      '今天上午九点开会': '!past',
      '国庆提醒我订票': '2027-10-01',
      '圣诞节提醒我买礼物': '12-25',
      '元旦那天早上八点爬山': '2027-01-01 08:00',
      '国庆放假提醒我买票': '!unclear',
      '五一前交报告': '!unclear',
      '三点过五分提醒我': '11-26 15:05',
      '这个月最后一天交房租': '11-30',
      '下个月最后一天交房租': '12-31',
      '每月最后一天交房租': '11-30',
      '等一下提醒我拿快递': '~11-26 14:30',
      '提醒我下班买菜': '~11-26 18:00',
      '明早叫我起床': '~11-27 07:00',
      '明天叫我早起': '~11-27 07:00',
      '每天叫我起床': '~11-27 07:00/daily',
      '明早交报告': '~11-27 09:00',

      '二月三十号交': '!unclear',

      // 不是时间的
      '早一点提醒我': null,
      '一点也不想去': null,
      '三点不行': null,
      '8号会议室': null,
      '北京西路1088号': null,
      '解放路18号拿快递': null,
      '买三个苹果': null,
      '开两小时的会': null,
      '记得带电脑': null,
    };
    for (final MapEntry(key: said, value: want) in table.entries) {
      test('「$said」→ ${want ?? '没说时间'}', () => expect(hear(said), want));
    }
  });

  group('拿不准的要说明白', () {
    String note(String said) => parseWhen(said, kNow)!.note;

    test('今天的钟点过了就按明天，并说一声', () {
      expect(hear('一点提醒我'), '11-27 13:00');
      expect(note('一点提醒我'), contains('按明天算的'));
    });
    test('早上的钟点过了就是今晚，也说一声', () => expect(note('八点提醒我'), '08:00 已经过了，按 20:00 算的'));
    test('今天就是周四，先按今天记，教他怎么改', () {
      expect(hear('周四三点开会'), '11-26 15:00');
      expect(note('周四三点开会'), '今天就是周四，按今天记的。要是下周四，说「改到下周四」');
    });
    test('今天周四、十点过了：是下周四上午，不是今晚', () => expect(hear('周四十点开会'), '12-03 10:00'));
    test('每天没说几点，按早上九点', () {
      expect(hear('每天喝水'), '11-27 09:00/daily');
      expect(note('每天喝水'), contains('按早上九点'));
    });
    test('一周好几天的重复还不会，先记最近一次', () {
      final w = parseWhen('每周一三五跑步', kNow)!;
      expect(w.repeat, ERepeat.none);
      expect(w.at, DateTime(2026, 11, 27));
      expect(w.note, contains('先按最近的一次记的'));
    });
    test('农历说清楚要公历', () => expect(note('农历八月十五买月饼'), contains('说公历几月几号')));
    test('一句话里有两个时间，不挑', () => expect(parseWhen('下午三点和四点各提醒我一次', kNow)!.many, isTrue));
    test('提前多久单独算出来', () {
      final w = parseWhen('明天三点开会提前十分钟提醒我', kNow)!;
      expect((w.at, w.remindAt), (DateTime(2026, 11, 27, 15), DateTime(2026, 11, 27, 14, 50)));
    });
    test('太远的不记时间', () => expect(hear('2030年1月1号交稿'), '!tooFar'));
  });

  group('「听懂成了什么」', () {
    String say(String said) => parseWhen(said, kNow)!.say(kNow);
    test('钟点', () => expect(say('明天三点'), '明天 15:00'));
    test('大概', () => expect(say('后天上午'), '大概后天 09:00'));
    test('一周以内的日子说周几', () => expect(say('下周三'), '周三'));
    test('再远的说几月几号', () => expect(say('下个月5号'), '12月5日'));
    test('每个工作日', () => expect(say('每个工作日早上九点半'), '每个工作日 09:30'));
    test('每周五', () => expect(say('每周五下午五点'), '每周五 17:00'));
    test('每月', () => expect(say('每月5号'), '每月 5 号'));
  });

  test('剩下的话就是要办的事', () {
    String rest(String said) => parseWhen(said, kNow)!.rest;
    expect(rest('明天下午三点提醒我交报告'), '提醒我交报告');
    expect(rest('提醒我明天下午三点半去虹桥机场接王总，带上合同和样品'), '提醒我去虹桥机场接王总，带上合同和样品');
    expect(rest('农历八月十五提醒我买月饼'), '提醒我买月饼');
    expect(rest('下午三点到五点开会'), contains('到 17:00'));
    expect(rest('准备明天下午三点的会议'), '准备会议');
    expect(rest('明天三点的话，提醒我交报告'), '提醒我交报告');
  });

  group('别的时候说', () {
    test('凌晨一点说「早上八点」是今天早上', () => expect(hear('早上八点叫我', DateTime(2026, 11, 27, 1)), '11-27 08:00'));
    test('凌晨一点说「两点」是一小时后', () => expect(hear('凌晨两点叫我', DateTime(2026, 11, 27, 1)), '11-27 02:00'));
    test('晚上十一点说「明天」是自然日的明天', () => expect(hear('明天九点开会', DateTime(2026, 11, 26, 23)), '11-27 09:00'));
    test('12 月 31 号说「明天」跨年', () => expect(hear('明天九点开会', DateTime(2026, 12, 31, 14)), '2027-01-01 09:00'));
    test('31 号说「下个月月底」是 2 月最后一天', () => expect(hear('下个月底交', DateTime(2027, 1, 31, 9)), '2027-02-28'));
    test('周日说「下周一」是明天', () => expect(hear('下周一开会', DateTime(2026, 11, 29, 14)), '11-30'));
  });

  group('跟着前一件的日子', () {
    String? follow(String first, String then) {
      final w = parseWhen(then, kNow, after: parseWhen(first, kNow));
      return '${_at(w!.at!, allDay: w.allDay)}${w.repeat == ERepeat.none ? '' : '/${w.repeat.name}'}';
    }

    const table = {
      ('明天三点开会', '四点面试'): '11-27 16:00',
      ('明天晚上七点吃饭', '八点看电影'): '11-27 20:00',
      ('明天上午十点开会', '三点面试'): '11-27 15:00',
      ('明天三点开会', '上午十点体检'): '11-27 10:00',
      ('明天交报告', '三点开会'): '11-27 15:00',
      ('每天早上八点吃药', '九点跑步'): '11-27 09:00/daily',
      ('每天晚上八点吃药', '九点跑步'): '11-26 21:00/daily',
      // 自己说了哪天、多久以后的，不跟。
      ('明天三点开会', '后天体检'): '11-28',
      ('明天三点开会', '半小时后关火'): '11-26 14:30',
      // 跟着算就过期了的，还按自己的听。
      ('三点开会', '一点吃饭'): '11-27 13:00',
    };
    for (final MapEntry(key: (first, then), value: want) in table.entries) {
      test('「$first，$then」→ $want', () => expect(follow(first, then), want));
    }

    test('「改到九点」换到原来那天：说了哪天的不动', () {
      final friday = DateTime(2026, 11, 27, 17);
      final w = parseWhen('九点', kNow)!;
      expect((w.at, w.note), (DateTime(2026, 11, 26, 21), '09:00 已经过了，按 21:00 算的'));
      expect((w.on(friday, kNow).at, w.on(friday, kNow).note), (DateTime(2026, 11, 27, 9), ''));
      expect(parseWhen('后天九点', kNow)!.on(friday, kNow).at, DateTime(2026, 11, 28, 9));
    });
  });

  test('叫车的话里「去…一号」是门牌，不是日子；别的话里还是日子', () {
    When? ride(String s) => parseWhen(s, kNow, ride: true);
    expect(ride('叫车去深圳湾一号'), isNull);
    expect(ride('叫车去陆家嘴1号'), isNull);
    final w = ride('明早八点叫车去陆家嘴1号')!;
    expect((w.at, w.rest), (DateTime(2026, 11, 27, 8), '叫车去陆家嘴1号'));
    expect(ride('15号打车去机场')!.at, DateTime(2026, 12, 15));
    expect(parseWhen('看看去北京15号的机票', kNow)!.at, DateTime(2026, 12, 15));
  });

  group('从哪天开始重复', () {
    test('第一次就从那天算，话里剩下的是要办的事', () {
      final w = parseWhen('从下周一起每天早上七点跑步', kNow)!;
      expect((w.at, w.repeat, w.rest), (DateTime(2026, 11, 30, 7), ERepeat.daily, '跑步'));
      expect(w.say(kNow), '从周一起，每天 07:00');
      expect(parseWhen('下个月一号开始每周五写周报', kNow)!.at, DateTime(2026, 12, 4));
    });
    test('「早起」「起床」不是从哪天起', () {
      expect(parseWhen('每天早上七点起床', kNow)!.rest, '起床');
      expect(parseWhen('每天早起', kNow)!.rest, '早起');
      expect(parseWhen('下周一起吃饭', kNow)!.rest, '一起吃饭');
    });
  });

  group('问的是哪一段', () {
    String? span(String said) {
      final s = spanAsked(said, kNow);
      return s == null ? null : '${_at(s.from)} → ${_at(s.to)} ${s.name}';
    }

    test('明天', () => expect(span('明天有什么会'), '11-27 00:00 → 11-28 00:00 明天'));
    test('明天下午', () => expect(span('明天下午有会吗'), '11-27 12:00 → 11-27 18:00 明天下午'));
    test('他说上午就回上午', () => expect(span('明天上午的会是几点'), endsWith('明天上午')));
    test('下周', () => expect(span('下周有什么安排'), '11-30 00:00 → 12-07 00:00 下周'));
    test('周末', () => expect(span('周末有事吗'), '11-28 00:00 → 11-30 00:00 周末'));
    test('没说就是没说', () => expect(span('有什么会'), isNull));
  });

  test('乱七八糟的话不会出错', () {
    const odd = [
      '',
      ' ',
      '点点点点',
      '99点99分',
      '0月0号',
      '13月40号',
      '零零零零点',
      '百百百天后',
      '每每每周周周',
      '99:99',
      '周周周',
      '后后天天',
      '\u0000￿\u{1F600}明天',
      '差差一刻点',
      '一百二十个小时后',
      '九千九百年后',
    ];
    for (final s in [...odd, '明天' * 500, '三点' * 300, '三' * 2000]) {
      final w = parseWhen(s, kNow);
      expect(w == null || (w.at == null) != (w.bad == null), isTrue, reason: s.length > 40 ? '长串' : s);
      spanAsked(s, kNow);
    }
  });
}

/// 认字的几张样例表：地点、城市、对着卡说的话、价差。都是纯函数，错一个字就会叫错车，所以一条条列出来。
library;

import 'package:pn_brain/src/trip/cities.dart';
import 'package:pn_brain/src/trip/places.dart';
import 'package:pn_brain/src/trip/ride_text.dart';
import 'package:pn_brain/src/trip/ride_words.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  test('日程里的地点 → 拿去搜的字；认不出去哪的是 null', () {
    const table = <String, String?>{
      '鹿港小镇': '鹿港小镇',
      '鹿港小镇（福田店）': '鹿港小镇（福田店）',
      '鹿港小镇(福田店) 2 号包间': '鹿港小镇（福田店）',
      '星巴克（万象城店）二楼靠窗': '星巴克（万象城店）',
      '科兴科学园（3 楼，到了打我电话）': '科兴科学园',
      '科兴科学园 B4 栋 1203 室': '科兴科学园 B4 栋',
      '腾讯滨海大厦 12F': '腾讯滨海大厦',
      '3 号会议室、鹿港小镇': '鹿港小镇',
      '深圳，鹿港小镇': '鹿港小镇',
      '鹿港小镇 https://meeting.tencent.com/dm/abc': '鹿港小镇',
      '深圳市南山区科技园路 1 号': '深圳市南山区科技园路 1 号',
      '公司': '公司',
      '家': '家',
      // 下面这些去不了，或者搜出来只会是随便哪一家。
      '': null,
      '深圳': null,
      '上海市': null,
      'B2 停车场': null,
      '3 号会议室': null,
      'A-301': null,
      '二楼会议室': null,
      '腾讯会议 123 456 789': null,
      'https://meeting.tencent.com/dm/abc': null,
      '线上': null,
      '待定': null,
      '酒店': null,
      '客户公司': null,
    };
    table.forEach((raw, want) => expect(placeWords(raw), want, reason: raw));
  });

  test('搜出来的几条认哪一条：认不准就给人挑，不猜', () {
    List<String> pick(String words, List<Place> all) {
      final r = pickPlace(words, all);
      return [if (r.one != null) '= ${r.one!.name}', for (final p in r.many) p.name];
    }

    const all = [luyang, sbA, sbB, sbC];
    expect(pick('鹿港小镇', all), ['= 鹿港小镇（福田店）']);
    expect(pick('星巴克', all), ['星巴克（科苑店）', '星巴克（海岸城店）', '星巴克（万象城店）']);
    expect(pick('星巴克（万象城店）', all), ['= 星巴克（万象城店）']);
    expect(pick('星巴克（海岸城）', all), ['= 星巴克（海岸城店）']);
    expect(pick('星巴克（没有的店）', all), hasLength(3), reason: '括号里的对不上，还是要问');
    expect(pick('海底捞', all), isEmpty, reason: '名字都对不上，不拿第一条凑');
    // 一个园区的几个门，隔得近，算一处。
    expect(
      pick('科技园', const [
        Place('科技园东门', 22.5400, 113.9500),
        Place('科技园西门', 22.5410, 113.9480),
        Place('科技园', 22.5405, 113.9490),
      ]),
      ['= 科技园'],
    );
    expect(pick('鹿港小镇', const [Place('鹿港小镇', 200, 114.1)]), isEmpty, reason: '坐标是坏的');
  });

  test('城市：写了哪几个、标题里说要去哪', () {
    expect(citiesIn('上海虹桥站'), ['上海']);
    expect(citiesIn('从深圳飞北京'), ['深圳', '北京']);
    for (final s in ['南京东路 300 号', '重庆小面', '上海会议室', '北京团队', '中山大学', '成都路 5 号']) {
      expect(citiesIn(s), isEmpty, reason: s);
    }
    expect(cityToGo('去上海出差'), '上海');
    expect(cityToGo('飞往北京'), '北京');
    expect(cityToGo('上海客户拜访'), '上海');
    expect(cityToGo('和上海对一下进度'), isNull);
    expect(cityToGo('去重庆小面吃饭'), isNull);
    expect(bareCity('深圳市'), '深圳');
    expect(cityNear(const Place('x', 22.7, 114.1)), '深圳');
    expect(cityNear(const Place('x', 35.0, 90.0)), '', reason: '荒郊野外，不硬猜');
  });

  test('对着卡说的话', () {
    final now = when('11-26 17:30');
    String say(String s) {
      final e = parseRideWords(s, now);
      return [
        if (e.lux != null) e.lux! ? '专车' : '快车',
        if (e.at != null) '${e.at!.day} 日 ${e.at!.hour}:${'${e.at!.minute}'.padLeft(2, '0')}',
        if (e.shift != null) '${e.shift!.inMinutes} 分',
        if (e.dest != null) '去 ${e.dest}',
      ].join(' ');
    }

    const table = {
      '换专车': '专车',
      '要好一点的车': '专车',
      '便宜点的就行': '快车',
      '便宜一点的': '快车',
      '快一点来': '',
      '晚点再说': '10 分',
      '过一会儿再提醒我': '10 分',
      '早一点提醒': '-10 分',
      '晚一点半': '27 日 1:30',
      '晚 10 分钟': '10 分',
      '推迟半小时': '30 分',
      '晚一个半小时再提醒': '90 分',
      '等一刻钟': '15 分',
      '提前二十分钟': '-20 分',
      '6 点半再提醒我': '26 日 18:30',
      '六点一刻走': '26 日 18:15',
      '晚上八点': '26 日 20:00',
      '18:45': '26 日 18:45',
      '明早的不算，5 点': '27 日 5:00',
      '改去虹桥站': '去 虹桥站',
      '目的地换成世界之窗': '去 世界之窗',
      '改到 7 点': '26 日 19:00',
      '今天天气怎么样': '',
      '': '',
      '99 点 99 分': '',
    };
    table.forEach((words, want) => expect(say(words), want, reason: words));
    expect(() => parseRideWords('去' * 5000, now), returnsNormally);
  });

  test('价差：两边都是一个数才算，是区间就只说变了', () {
    expect(priceDiff('约 ¥38', '约 ¥41'), '比刚才贵 ¥3');
    expect(priceDiff('约 ¥41.5', '约 ¥38'), '比刚才便宜 ¥3.5');
    expect(priceDiff('约 ¥38', '约 ¥38'), '价格没变');
    expect(priceDiff('¥38-45', '¥40-48'), '价格变了');
    expect(priceDiff('¥38-45', '¥38-45'), '价格没变');
    expect(priceDiff('面议', '约 ¥38'), '价格变了');
  });
}

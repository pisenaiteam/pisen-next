/// 汉字数怎么换成数，大模型写的数怎么和原话核对。
library;

import 'package:pn_brain/src/rec/numbers.dart';
import 'package:test/test.dart';

void main() {
  test('汉字数', () {
    const want = {
      '二〇二六': 2026,
      '十': 10,
      '十五': 15,
      '二十五': 25,
      '一百二十五': 125,
      '一百二': 120,
      '一百零二': 102,
      '两千五': 2500,
      '两千零五': 2005,
      '三十万': 300000,
      '三万五': 35000,
      '三万五千': 35000,
      '一亿两千万': 120000000,
      '三万亿': 3000000000000,
      '两亿三千五百万': 235000000,
      '万': 10000,
    };
    for (final e in want.entries) {
      expect(zhValue(e.key), e.value, reason: e.key);
    }
  });

  test('原话里有的数，换一种写法也认', () {
    for (final (text, said) in [
      ('预算 30 万', '预算先按三十万走'),
      ('预算 300000', '预算先按三十万走'),
      ('预算三十万', '预算先按 30 万走'),
      ('打样 4,500 块', '打样要四千五'),
      ('涨了 3.5 万', '比上次多了三万五'),
      ('留 20% 余量', '留百分之二十的余量'),
      ('15:30 开会', '下午三点半碰一下'),
      ('要 1.5 小时', '得一个半小时'),
      ('大家一致同意，万一不行再说', '都没意见，不行的话再看'),
      ('两边一起跟进', '你们和我们都看着'),
      ('2026 年底前', '二〇二六年底之前'),
    ]) {
      expect(numbersOk(text, said), isTrue, reason: '$text ← $said');
    }
  });

  test('原话里没有的数不认，哪怕原话里有别的数', () {
    for (final (text, said) in [
      ('预算 50 万', '预算先按三十万走'),
      ('预算五十万', '预算先按三十万走'),
      ('打样 5400 块', '看一下，打样费用是 4500 块，下周二给'),
      ('11 月 27 日交', '周五交'),
      ('来了 12 个人', '来了几个人'),
    ]) {
      expect(numbersOk(text, said), isFalse, reason: '$text ← $said');
    }
  });

  test('很长的数、空的也不出错', () {
    expect(numbersOk('单号 ${'9' * 40}', '单号 ${'9' * 40}'), isTrue);
    expect(numbersOk('九' * 60, '亿' * 60), isFalse);
    expect(numbersOk('', ''), isTrue);
    expect(numbersSaid(''), {0});
  });
}

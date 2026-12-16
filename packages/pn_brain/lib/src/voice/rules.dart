/// 一听就懂的话，不用问大模型：快，没网、没填对话服务也能用。
///
/// 只收把握大的说法，拿不准一律返回 null 交给大模型：多问一次模型只是慢两秒，听错了是替人办错事。
/// 花钱和对外承诺的，规则听懂了也一样要再确认，所以那几条可以放宽一点。
library;

import 'package:pn_protocol/pn_protocol.dart' show Todo;

import '../api.dart' show DayEvent;
import '../fmt.dart';
import '../ids.dart';
import 'intent.dart';
import 'match.dart';
import 'when.dart';

/// 一件事、一整句最多多长。再长的是在口述一段话，规则听不准，逐段去对也太慢（两千个字要好几秒，界面会卡住）。
const _oneMax = 120, _allMax = 240;

/// 一句话可能是好几件事：「叫车去虹桥，再提醒我带电脑」。有一件没把握就整句返回 null。
List<Intent>? byRule(String text, Scene s) {
  // 收拾以后就什么都不剩了，要先看。
  if (_agree.hasMatch(text.replaceAll(RegExp(r'[\s，,。.、！!~～？?]'), ''))) return const [Agree()];
  final t = tidy(text);
  if (_filler.hasMatch(t)) return const [Unclear()];
  if (t.length > _oneMax && _note.hasMatch(t)) return [SaveMemo(memoOf(t))];
  if (t.length > _allMax) return null;
  final out = <Intent>[];
  When? before;
  for (final part in _split(t, s)) {
    final i = _one(part, s, before);
    if (i == null) return null;
    out.add(i);
    // 「明天三点开会，四点面试」：后一件没说哪天，跟着前一件。
    final w = parseWhen(part, s.said, after: before);
    if (w?.at != null) before = w;
  }
  // 「算了，帮我叫个车」：前面那句不算一件事。
  if (out.length > 1) out.removeWhere((i) => i is Nothing);
  return out;
}

/* ---------------- 收拾一句话 ---------------- */

const _yes = '(?:好的?|好[呀啊吧嘞]|行|可以|没问题|对的?|是的|确[认定](?:叫车|取消|参加|不参加)?|就这[样个]|叫吧|ok)';
const _thanks = '(?:谢谢你?|谢了|多谢|辛苦你?了?|收到|知道了|明白了?|再见|拜拜)';
final _agree = RegExp('^[嗯哦噢啊]*(?:$_yes$_thanks?|$_thanks)[的了啊呀吧啦哈]*\$', caseSensitive: false);

final _filler = RegExp(r'^(?:[嗯啊呃哦额唔哈呵诶欸哎喂嘿]|那个|这个|就是|然后|[，,。.…、！!？? ])*$');

/// 「给我妈打电话」「帮我老板订票」「提醒我妈吃药」：「我」后面跟着人，不是客套话。
const _kin = '(?:[妈爸爷奶姥哥姐弟妹]|儿子|女儿|孩子|外[公婆]|老[公婆]|媳妇|对象|[男女]?朋友)';
const _mine = '(?:$_kin|老[板师]|领导|客户|同事|同学|家(?![长具务])|司)';

final _lead = RegExp(
  // 「额度申请」「喂猫」的头一个字不是语气词。
  r'^(?:[嗯啊呃哦诶欸哎嘿嗨]+|[额喂]+(?=[，,、。！!… ])|哈喽|你好|那个|就是|对了|话说|好的?(?=[，, ])|先(?=[叫打帮把给提记加开])|(?:现在|马上|赶紧|快)(?=帮|给我|请|麻烦)|(?:PISEN|品胜)?助理)[，,、。 ]*',
  caseSensitive: false,
);
final _please = RegExp(
  '^(?:请(?=你|[帮给替]我|帮忙|提醒|叫|打[开车个]|开始|停|记|查|看|回复|取消|把|告诉|亮|出示|加|问)|麻烦你?|劳驾|拜托|辛苦你?)?(?:你(?=[帮给替]|能|可|把|提醒|叫|看|查|记|告诉))?'
  '(能不能|可不可以|能否|可否|可以|能(?=[帮给替把]|叫|打|提醒|查|看|记|录|告诉|开始|停))?(?:帮忙|[帮给替]我(?!$_mine))?(?=.{2})',
);
final _want = RegExp(r'^我(?:想要|需要|想|要|得)(?=叫|打|约|查|看|录|记|加|亮|回|进|取消|开始|停)');
final _trail = RegExp(
  r'(?:[。.！!~～，, ]|(?<!(?<!喝)酒|网|氧)吧|啊|呀|哦|噢|啦|呗|哈|(?<!干)嘛|谢谢你?|谢了|好吗|好不好|行吗|行不行|可以吗|可不可以|麻烦了|拜托了?)+$',
);

/// 说到一半的「嗯」「那个」，识别出来前后都有逗号。
final _um = RegExp(r'[，,、。]\s*(?:[嗯呃额啊哦唔]+|那个|就是说?)(?=[，,、。])');
final _askEnd = RegExp(r'(?:吗|(?<![什怎多那这要])么|呢)?[？?]*$');

/// 去掉语气词和客套话，剩下真正要说的。
String tidy(String raw) {
  var t = raw
      .trim()
      .replaceAll(RegExp(r'[\r\n\t]+'), '，')
      .replaceAll(RegExp(r'(?<=[一-鿿]) +(?=[一-鿿])'), '，')
      .replaceAll(_um, '');
  for (var m = _lead.firstMatch(t); m != null && m.end > 0 && m.end < t.length; m = _lead.firstMatch(t)) {
    t = t.substring(m.end);
  }
  final polite = _please.firstMatch(t);
  if (polite != null && polite.end > 0) {
    t = t.substring(polite.end);
    // 「能不能帮我叫个车吗？」是客气，不是在问。
    if (polite[1] != null) t = t.replaceFirst(_askEnd, '');
  }
  // 「帮我，叫个车」：说到一半停了一下。
  t = t.replaceFirst(RegExp('^[，,、。 ]+'), '').replaceFirst(_want, '');
  return t.replaceFirst(_trail, '');
}

final _joint = RegExp(
  r'(?:[，,。；;、]|(?<=[？?！!])(?=.))\s*(?:然后|接着|顺便|另外|还有|同时|并且|以及|再)?|然后|接着|顺便|另外'
  r'|(?<=.)(?:再|还有|以及|并且)(?=提醒|叫|打|帮|看|查|记|加|开始|把|约)',
);

/// 按标点和「再、顺便」切开。后一截自己听得懂、前一截也听得懂才真的切，不然接回去：
/// 「明天下午三点，提醒我交报告」是一件事，「提醒我买牛奶，鸡蛋，还有面包」也是一件事。
List<String> _split(String t, Scene s) {
  final cuts = _joint.allMatches(t).toList();
  final out = <String>[];
  var from = 0;
  for (var i = 0; i < cuts.length; i++) {
    final next = t.substring(cuts[i].end, i + 1 < cuts.length ? cuts[i + 1].start : t.length);
    if (_one(t.substring(from, cuts[i].start), s) != null && _one(next, s) != null) {
      out.add(t.substring(from, cuts[i].start));
      from = cuts[i].end;
    }
  }
  return out..add(t.substring(from));
}

/* ---------------- 不带参数的 ---------------- */

const _card = '(?:电子|数字)?(?:名片|工牌)';

/// 说法 → 意图。都是整句对上才算，所以「怎么开始录音」「把录音列表打开」碰不到它们。
final _fixed = <(RegExp, Intent)>[
  (
    RegExp(r'^(?:(?:没事|没什么|没啥|算了|不用|不要|不需要|取消|当我没说|按错|误触|没有|先?不[办弄说叫])(?:了|啦)?[，, ]?){1,2}$'),
    const Nothing(),
  ),
  (
    // 前面的「你能」多半已经当客气话去掉了。
    RegExp(
      r'^你?(?:都?能|都?会|可以)?(?:帮我)?[做干办][些点]?(?:什么|啥|哪些)事?情?$|^你?都?会(?:什么|啥)$|^(?:怎么用|有(?:什么|哪些)功能|帮助|使用说明)$',
    ),
    const Help(),
  ),
  (
    RegExp(
      r'^(?:停止?|结束|关掉?|关闭|停掉|停下|先?别|不要|不用)再?(?:会议)?录(?:音|制)?[了掉停]?$'
      r'|^(?:会议)?录音(?:停止?|结束|关掉?|关闭|停掉|可以停|到此为止)(?:了|一下)?$',
    ),
    const StopRec(),
  ),
  (
    RegExp(
      r'^(?:开始|开启|打开|启动|开|来)?(?:一?[个段场]|一下)?(?:会议|开会)?(?:录音|录制|录个音|录一?段音?|录一下音?|录下来|录起来)$'
      r'|^开录$|^录音开始$|^(?:开始)?(?:录|记录)(?:一下)?(?:这?[个场]|本次)?(?:会议|会)$'
      r'|^把(?:这个?|这场|接下来的?|下一?[个场])?(?:会议?|会)(?:录下来|录一下|录起来)$',
    ),
    const StartRec(),
  ),
  (
    RegExp(
      '^(?:亮出?|打开|出示|展示|显示|调出|拿出|看看?|给(?:他|她|对方|客户|人家)看?(?:一下|看)?)(?:一下)?(?:我的)?$_card(?:出来|来)?\$'
      '|^把?(?:我的)?$_card(?:亮|拿|调|打开|展示|显示)(?:一下)?(?:出来|起来|给(?:他|她|对方|客户)看?看?)?\$'
      '|^把?(?:我的)?$_card给(?:他|她|对方|客户|人家)看(?:一下|看)?\$'
      '|^(?:我的)?$_card\$|^(?:交?换|换个)(?:一下)?$_card\$',
    ),
    const ShowBadge(),
  ),
  (
    RegExp(
      r'^(?:取消|退掉|不要|不用|别)了?(?:叫|打|约)?(?:这|那|刚才?[叫打约]?的?|我[叫打约]?的?)?[个辆单]?(?:滴滴|叫车|打车|快车|专车|约车|车单|行程|车)(?:订?单)?了?$'
      r'|^把?(?:刚才?(?:叫)?的?)?(?:那?[个辆])?(?:车|滴滴)(?:取消|退)[掉了]?$|^我?不[坐打叫]车了$|^(?:那?[个辆])?(?:车|滴滴)(?:我)?不(?:要|用|坐|叫|打)了$',
    ),
    const DropRide(),
  ),
  (
    RegExp(
      r'^(?:看一?下|看看|问一?下|查一?下)?(?:我[叫打约]的|我的|那[个辆])?(?:车|司机|师傅|滴滴|快车|专车)(?:现在|还)?'
      r'(?:到哪[里儿]?了?|在哪[里儿]?了?|[来到]了?没有?|[来到]了吗?|[还要有]{0,3}(?:多久|多长时间|几分钟)(?:能|才|会)?(?:到|来)?|(?:几点|什么时候)(?:能)?[到来]|接单了?(?:吗|没有?)?)$'
      r'|^(?:有)?(?:司机|人)接单了?(?:吗|没有?)?$|^[叫打]到车了?(?:吗|没有?)?$|^车牌号?(?:码)?(?:是)?(?:多少|什么)?$',
    ),
    const AskRide(),
  ),
  (
    RegExp(
      r'^(?:接受|同意)(?:这个?|那个?)?(?:会议?|会|日程)?的?(?:邀请|邀约)?$|^(?:回复|回|答复|说|就说|告诉(?:他们?|对方)|这个?会议?)?(?:说)?我?(?:同意|会|能|可以|准时)?(?:参加|出席|到场)$',
    ),
    const ReplyMeet(true),
  ),
  (
    RegExp(
      r'^(?:回复|回|答复|说|就说|告诉(?:他们?|对方)|这个?会议?)?(?:说)?我?(?:不参加|参加不了|去不了|来不了|没空|没时间|不能参加|不出席)(?:这个?|那个?)?(?:会议?|会|日程)?了?$'
      r'|^(?:拒绝|推掉)(?:这个?|那个?)?(?:会议?|会|日程)?的?(?:邀请|邀约)?$',
    ),
    const ReplyMeet(false),
  ),
  (
    RegExp(r'^(?:进入?|加入|入|上|参加)(?:这个?|下一?[个场]|钉钉|线上|视频|刚才的?)?的?(?:会议|会)$|^(?:打开|进)(?:钉钉)?会议$'),
    const JoinMeet(),
  ),
  // 背夹没有暂停。说成「停」会把一场录音切成两段，说成没听清又不老实。
  (RegExp(r'^暂停(?:一下)?录(?:音|制)?(?:一下)?$|^录音暂停(?:一下)?$'), const SmallTalk('录音不能暂停。要停就按一下背夹的左键。')),
];

/* ---------------- 带参数的 ---------------- */

/// 一看就是在问，不是在交代事情。
final _question = RegExp(r'[？?]$|[吗么呢]$|什么|啥|怎么|为什么|几点|几[个场件]|哪|多少|是不是|有没有|多久|多远|谁|如何|对不对');

/// 这些时机听不了：「会前十分钟」「到家以后」要看日程和位置，规则不懂。
final _event = RegExp(r'会前|会后|散会|开完会|会议?(?:开始|结束)|到家|到公司|下车|上车|见面|出门|落地|登机');

const _car = '(滴滴|快车|专车|优享|豪华车|出租车?|的士|网约车|车)';
final _rideTo = RegExp(
  '^(?:现在|马上|立刻|赶紧)?(?:(?:叫|打|约|拦|来|喊)(?:一?[个辆部台])?$_car|打(的))(?:[，,。、 ]?(?:送我)?(去|到|回)(.+))?\$',
);
final _toRide = RegExp('^(?:我要?|我想)?(去|到|回)(.+?)[，,]?(?:帮我|给我)?(?:叫|打|约)(?:一?[个辆部台])?$_car\$');
final _takeRide = RegExp('^(?:[坐乘]$_car|送我)(去|到|回)(.+)\$');
final _byCar = RegExp('[叫打约拦来喊坐乘](?:一?[个辆部台])?$_car|打的');

/// 「晚饭的地方」「下一场会那儿」：是日程里的地点，不是地名。
final _placeOf = RegExp(r'^(.*?)(?:的地方|的地点|那里|那儿|那边|会场)$');
final _meal = RegExp('[饭餐]');
final _mealName = RegExp('[饭餐吃聚]|火锅|烧烤|宴');

final _flight = RegExp('机票|航班|飞机|直飞|^比一?下?价\$|飞(?:往|去|到)?[一-鿿]{2}');
final _flightTo = RegExp(
  '(?:飞往|飞去|飞到|飞回|去|到|飞|往|回)([一-鿿]{2,6}?)(?=的|最|机票|航班|飞机|直飞|多少|价格|贵|便宜|怎么|\$)|^([一-鿿]{2,4}?)的?(?:直飞)?的?(?:机票|航班|飞机票)',
);
const _look = '(?:看看?|看一下|查查?|查一下|搜一?下?|找一?下?|比比|比较?一?下?|有没有|订|买)?(?:一下)?(?:一?张)?';
const _cost = '(?:比价|价格|多少钱|贵不贵|怎么样|最便宜的?|有?哪些|有什么)?';

/// 「从上海飞北京」「上海到北京的机票」里的上海。
final _flightFrom = RegExp(
  '从([一-鿿]{2,5}?)(?:出发|起飞|飞|去|到|往|回)|^([一-鿿]{2,4})(?:飞往|飞到|飞|到)[一-鿿]{2,6}的?(?:直飞)?的?(?:机票|航班)',
);
final _flightAsk = RegExp(
  '^$_look(?:从?[一-鿿]{2,5}?(?=飞|去|到|往|回))?(?:(?:飞往|飞去|飞到|飞回|去|到|飞|往|回)[一-鿿]{2,6}?|(?!改签|取消|报销|打印)[一-鿿]{2,4}?)?的?(?:直飞)?的?(?:机票|航班|飞机票)$_cost\$'
  '|^$_look(?:从[一-鿿]{2,5}?)?飞(?![行起机快了书])(?:往|去|到|回)?[一-鿿]{2,4}?$_cost\$|^比一?下?价\$',
);

/// 「提醒我订机票」是记一件事，不是现在就查。
final _tellingMe = RegExp('提醒|记得|别忘|待办|记一下|[叫喊]我|通知我');

final _finish = RegExp(r'^把?(.*?)(?:标记?[成为]|设[成为]|算)?(?:已经?|都)?(?:完成|做完|搞定|办完|弄完|弄好|处理完|处理好|做好)[了掉啦]?$');
final _tick = RegExp(r'^把?(.*?)(?:勾掉|划掉|打勾|打钩|勾上)了?$');
final _tickThat = RegExp(r'^(?:勾掉|划掉|完成)了?(.+)$');
final _did = RegExp(r'^(.{2,20}?)(?:已经)?[交发寄买付还打写订取拿办改报回]([完好过])?了$');
final _didIt = RegExp(r'^我?(?:刚刚?|刚才)?(?:已经)?(.{3,24})了$');
final _notYet = RegExp('不|没|别|该|要|快|想|得');

/// 「把买牛奶删了」「买牛奶不用买了」：删不在能做的事里（docs/08 §6 的白名单），不能当成做完了。
final _dropTodo = RegExp(r'^把?(.+?)(?:删掉?|删除|去掉|取消)[了掉]?$|^(?:删掉?|删除|去掉|取消|不要(?!忘))(.+)$|^(.+?)不用.{0,3}了$');
final _didThat = RegExp(r'^我?(?:已经)?([交发寄买付还打写订取拿办改报回])[完好过](.{1,20}?)了$');

final _putOff = RegExp(r'^[把将]?(.*?)(?:推迟|推后|延后|延迟|顺延|推|延|拖)[到至](.+)$');
final _putOffBy = RegExp(r'^[把将]?(.*?)(?:推迟|推后|延后|延迟|顺延|往后推|晚)(.{1,8}?)(?:再?(?:提醒我?|[说办弄做搞]))?$');

/// 「交报告提前一天」「往前挪半小时」。后面还有「提醒我」的不是在改时间。
final _bringOn = RegExp(r'^[把将]?(.*?)(?:提前|往前[推挪提移])(.{1,8})$');
final _notThat = RegExp(r'^(?:不对[，,]?)?不是(.{1,12}?)[，,]?(?:而是|是)(.{1,12})$');
final _moveTo = RegExp(r'^[把将]?(.*?)(?:的?(?:时间|提醒))?(?:改到|改成|改为|换到|换成|挪到|调到|调整到|提前到|定[在到])(.+)$');
final _again = RegExp(r'再(?:(?:提醒|叫|喊|通知)我?(?:一下)?|[说办弄])$');
final _long = RegExp(r'(?:半|\d{1,3}|[一二两三四五六七八九十]{1,3})个?半?个?(?:小时|钟头|分钟|刻钟|天|周|星期)');

final _remind = RegExp(
  '^(?:[定设订开]置?一?个?闹[钟铃][，,]?)?(?:到时候|到点|再)?(?:提醒|叫|喊|通知)(?:一下)?我(?!$_kin)(?:一下)?[，,：:]?(?:要|得|该|记得)?(.*)\$',
);
final _remindEnd = RegExp(r'^(.+?)[，,]?(?:到时候|到点)?(?:提醒|叫|喊|通知)(?:一下)?我(?:一下)?$');

/// 「开会提前十分钟提醒我」：没说几点开会，要看日程，规则不懂。说了几点的，「提前十分钟」已经跟着时间拿走了。
final _early = RegExp('提前');
final _newTodo = RegExp(
  r'^(?:(?:[加建记写来]|加入|新建|添加|新增|创建|加上)(?:一?[个条项件])?(?:新的?)?(重要|紧急)?的?(?:待办|代办|提醒|任务|日程)(?:事项)?[，,：:]?|待办(?:事项)?[，,：:])(?:叫|是|就是|内容是)?(.+)$',
);
final _intoTodo = RegExp(r'^把?(.+?)(?:加|记|放|写|添加)[到进在入](?:我的?)?(?:待办|提醒|清单)(?:里面?|中)?$');
final _dontForget = RegExp(r'^(?:可?别忘了?|不要忘了?|记得|记着)(?:要)?(.+)$');

/// 「定个十分钟的闹钟」「倒计时五分钟」：没说「后」，也是从现在算起。
final _timer = RegExp(
  '^(?:[定设订开来]置?)?(?:一?个)?(${_long.pattern})的?(?:闹[钟铃]|倒?计时|定时)\$|^(?:倒?计时|定时)(${_long.pattern})\$',
);

final _note = RegExp(
  // 光说「记录一下」「备忘录」没有下文，不是要记「一下」「录」。
  r'^(?:记一下|记下来?|记一笔|记个笔记|记录一下|记录|记[一个条]{0,2}闪记|闪记|(?:[记写加]一?[个条])?备忘(?:一下|录)?|备注一下|记住)(?!一?下$|录$|来$)[，,：: ]*(.+)$',
);
final _noteEnd = RegExp(r'^(.+?)[，,]?(?:记一下|记下来)$');

/// 转述别人的话是在留底，不是在安排事情，哪怕里面有日子。
final _quoting = RegExp('说|觉得|认为|提到|反馈|表示|同意|答应|要求|希望');

final _todoList = RegExp(
  r'^(?:看看?|查看?|看一下|念一下|说说|读一下|打开|报一下)?我?的?(?:待办|任务)(?:清单|列表|事项)?(?:有?(?:哪些|什么|几[个件条])|是什么|还有哪些|还剩(?:什么|多少|几个))?$'
  r'|^我?的?(?:还)?有(?:没有)?(?:哪些|什么|啥|几[个件条]|多少)?(?:没做完?的?|没完成的?|没办的?|要做的?|要办的?)?(?:待办|任务)(?:没有|吗|么)?$'
  r'|^我?(?:还)?有(?:什么|哪些|啥|几件)?(?:事情?)?(?:没做完?|没办完?|没完成|要做|要办)的?(?:吗|么)?$',
);
const _meet = '(?:会议?|会|日程|安排|行程|活动|事情?)';
final _agendaAsk = RegExp(
  '^我?的?(?:还)?有(?:没有)?(?:什么|哪些|几[个场件]|啥|多少)?(?:重要的?)?$_meet(?:要开|要参加)?(?:吗|么|没有|没|呢)?\$'
  '|^我?的?(?:(?:第一|最后一|头一)[个场])?$_meet(?:表|安排)?(?:是|有|都有)?(?:什么|哪些|几点|几个|什么时候|啥时候|怎么样|怎么安排|在哪里?|多少)(?:开始|开)?(?:吗|呢)?\$'
  '|^我?的?(?:会议|日程|安排|行程)(?:表|安排)?\$'
  '|^我?都?要?(?:[干做忙开]些?(?:什么|啥)会?|干嘛)\$|^我?(?:几点|什么时候|啥时候|(?:还有|还要)多久)(?:开会|有会|要开会)\$|^几点的?会议?\$'
  '|^我?(?:有没有空|有空|有时间|忙不忙|忙)(?:吗)?\$',
);
final _lookAt = RegExp(r'^(?:看一?下|看看?|查一?下|查[查看]?|问一?下|告诉我|说说|报一?下|念一?下)');
final _namedAsk = RegExp('^(.{2,16}?)(?:是|在|定在|安排在)?(?:几点|什么时候|啥时候|哪天|哪里|哪儿|什么地方|多久以?后)(?:开始|开|结束)?\$');
final _joinNamed = RegExp(r'^(?:进入?|加入|参加)(.{2,20}?)(?:的?会议?)?$|^打开(.{2,20}?)的会议?$');
final _clockAsk = RegExp(r'^现在(?:是|都)?(?:几点|什么时间|什么时候)了?$');
final _dayAsk = RegExp(r'^(今天|明天|后天)(?:是|都)?(?:几号|几月几号|(?:星期|周|礼拜)几|什么日子)了?$');
final _nextAsk = RegExp(
  '^(?=.*(?:会|日程|安排|行程|活动|事|什么|几点|啥|哪|干嘛|多久))我?的?(?:离|距离?)?(?:下一?[个场次件]|接下来|待会儿?|等会儿?|一会儿)的?$_meet?(?:是|还?有|还?要)?(?:什么时候|几点|啥时候|什么|在哪里?|啥|多久|做什么|干什么|干嘛)?$_meet?(?:开始|开)?(?:吗|呢)?\$'
  '|^(?:现在|这会儿|目前)有(?:什么)?(?:会|日程|安排)(?:要开)?(?:吗|么)?\$',
);

final _callBack = RegExp(r'^给?(.{0,8}?)(?:回(?:一?个)?电话|回拨|回电|打回去|回过去|拨回去)(?:过去|去)?$|^回(?:一?个)?电话给(.{1,8})$');

/// 「明天交报告」只有日子没有钟点，后面得像件要做的事才记：「明天下雨」「周五放假」「晚上好冷」不是。
final _doing = RegExp(
  '^(?:交|发|寄|买|取|拿|去|给|跟|和|开|写|做|打|回|订|约|看|见|接|送|付|还|带|找|办|改|准备|提交|整理|确认|联系|安排|参加|面试|体检|复诊|搬|洗|修|续|缴|报销|出差|上课|考试|吃|把|对账|复习|帮|替|陪|请|喂|遛|浇|剪|充|领|退|换|签|催|问(?!题)|通知|培训|聚餐|加班|值班|团建|汇报|答辩)',
);
final _notTodo = RegExp(
  r'^(?:是|有点|的$|了|不|没|就|也|都|在|会(?![议见客诊])|太|真|好|挺|很|刚|已经)|[了过]$'
  // 是在叫助理讲给他听，不是他自己要做的。
  r'|^(?:讲讲|说说|念念|聊聊|介绍一?下|总结一?下|解释一?下|翻译|推荐|告诉)',
);

final _dropIt = RegExp('^(?:取消|删|去掉)|^把.*(?:取消|删|推掉|改[成到为])');

/// 「下午那摊子事」「三点那个会」：时间是在说哪一件，不是要到点提醒。
final _ofThat = RegExp(r'(?:[点分半午晚上早天日号]|周[一二三四五六日天])(?:那|这)[个场件次摊些]');

Intent? _one(String raw, Scene s, [When? before]) {
  // 识别出来的字带标点，「今天有几个会？」要先把问号摘掉才对得上整句。
  final t = tidy(raw.replaceFirst(RegExp(r'[？?\s]+$'), ''));
  if (t.length < 2 || t.length > _oneMax) return null;
  for (final (re, intent) in _fixed) {
    if (re.hasMatch(t)) return intent;
  }
  final clock = _clockOf(t, s.now);
  if (clock != null) return clock;
  // 「不是三点，是四点」：改的是刚说的那条。
  final fix = _notThat.firstMatch(t);
  if (fix != null && parseWhen(fix[1]!, s.said) != null) return _moved('', fix[2]!, s, later: false);
  final asking = _question.hasMatch(t) || RegExp(r'[？?]\s*$').hasMatch(raw);
  final when = parseWhen(t, s.said, after: before, ride: _byCar.hasMatch(t));
  if (when != null && when.many) return null;
  final m = _timer.firstMatch(t), long = m?[1] ?? m?[2];
  if (long != null) return AddTodo('到点提醒', time: parseWhen('过$long后', s.said));
  final base = when == null ? t : tidy(when.rest);

  return _ride(base, when, s) ??
      _price(t, base, when, s) ??
      _change(t, s) ??
      (asking ? null : _done(t, when, s)) ??
      (asking || _event.hasMatch(t) ? null : _add(base, when, s)) ??
      (asking ? null : _memo(t, s)) ??
      _ask(t, s) ??
      (when == null ? _back(t) ?? _join(t, s) : null) ??
      (asking || _event.hasMatch(t) || _ofThat.hasMatch(t) ? null : _plain(base, when));
}

Intent? _ride(String base, When? when, Scene s) {
  final String product, dest;
  final m = _rideTo.firstMatch(base);
  if (m != null) {
    product = m[1] ?? '';
    dest = m[3] == '回' && m[4] == '去' ? '' : m[4] ?? '';
  } else {
    final m2 = _toRide.firstMatch(base);
    final m3 = m2 == null ? _takeRide.firstMatch(base) : null;
    if (m2 == null && m3 == null) return null;
    product = m2?[3] ?? m3?[1] ?? '';
    dest = m2?[2] ?? m3![3]!;
  }
  final kind = RegExp('快车|专车|优享|豪华车|出租车?').firstMatch(product)?[0] ?? '';
  final place = dest.replaceFirst(RegExp(r'[的去]$'), '');
  if (place.isEmpty) return CallRide(time: when, product: kind);
  if (place.length > 30 || RegExp(r'[，,。！!？?\s]').hasMatch(place) || _question.hasMatch(place)) return null;
  final of = _placeOf.firstMatch(place);
  if (of == null && !RegExp(r'^(?:下一?[个场])?(?:开会|会议|会)$').hasMatch(place)) {
    return CallRide(dest: place, time: when, product: kind);
  }
  final e = eventNamed(of?[1] ?? '', s);
  // 日程里找不着「晚饭」是哪一场：交给模型，它看得到全部标题。
  return e == null ? null : CallRide(eventId: e.id, time: when, product: kind);
}

/// 「晚饭」「下一场会」「评审」说的是日程里哪一件。只在有地点的里面找。
DayEvent? eventNamed(String words, Scene s) {
  final ahead = [
    for (final e in s.events)
      if (e.raw.place.isNotEmpty && e.raw.end.isAfter(s.now)) e,
  ];
  final w = words.replaceAll(RegExp(r'^(?:下一?[个场]|那个?|这个?)|的$'), '');
  if (w.isEmpty || RegExp(r'^(?:开会|会议|会)$').hasMatch(w)) {
    return ahead.where((e) => e.id == s.eventId).firstOrNull ?? ahead.firstOrNull;
  }
  final named = alike(w, ahead, (e) => e.raw.title);
  if (named.isNotEmpty) return named.first;
  return _meal.hasMatch(w) ? ahead.where((e) => _mealName.hasMatch(e.raw.title)).firstOrNull : null;
}

Intent? _price(String t, String base, When? when, Scene s) {
  if (!_flight.hasMatch(base) || _tellingMe.hasMatch(base) || !_flightAsk.hasMatch(base)) return null;
  // 「明早八点飞北京」说了几点，又没提机票：票已经买好了，是要记下来。
  final timed = when?.at != null && !when!.allDay && !when.about;
  if (timed && !RegExp('票|航班|比.?价').hasMatch(base)) return null;
  final m = _flightTo.firstMatch(base);
  final to = (m?[1] ?? m?[2] ?? '').replaceFirst(RegExp(r'^(?:看看?|查查?|订|买|找|比价)'), '');
  return AskPrice(
    to: to,
    from: flyFrom(base),
    day: spanAsked(t, s.said)?.from,
    direct: base.contains('直飞') ? true : null,
    eventId: to.isEmpty ? s.eventId : null,
    more: to.isEmpty,
  );
}

/// 说了从哪飞。没说是空的。
String flyFrom(String t) {
  final m = _flightFrom.firstMatch(t);
  return m?[1] ?? m?[2] ?? '';
}

Which _which(String words) {
  final w = words.replaceAll(
    RegExp(r'^(?:刚才|刚刚)?(?:加|记|说)?的?|[，, ]|(?:那|这)[条个件](?:事情?|待办|任务)?$|的?(?:待办|任务|提醒|事情?|时间)$'),
    '',
  );
  // 「刚才说错了，改到六点」也是在说刚才那条。
  return RegExp(r'^(?:它|这[个条件]?|那[个条件]?|刚才那?个?条?|(?:刚才|刚刚)?我?(?:说?错|不对)了?)?$').hasMatch(w)
      ? Which.here
      : Which(w);
}

/// 「半小时」「一个半小时」「三天」有多长。不是在说时长返回 null。
Duration? delayOf(String words, DateTime now) {
  final m = _long.firstMatch(words);
  if (m == null) return null;
  // 借「过半小时」的听法来算。它按最近的一分钟取整，所以从整分钟起算；只有日子的从零点起算。
  final base = DateTime(now.year, now.month, now.day);
  final w = parseWhen('过${m[0]}后', base);
  return w?.at?.difference(base);
}

/// 把 [words] 那条换到 [time]。后面还跟着别的话就不是在改时间。
Intent? _moved(String words, String time, Scene s, {required bool later}) {
  final w = parseWhen(time, s.said);
  if (w == null || w.many) return null;
  final clean = w.bad != null || RegExp(r'^再?(?:提醒我?|[说办弄做交发开去给打买写拿取])?$').hasMatch(w.rest);
  return clean ? ChangeTodo(_which(words), time: w, later: later) : null;
}

Intent? _change(String t, Scene s) {
  var m = _putOff.firstMatch(t);
  if (m != null) return _moved(m[1]!, m[2]!, s, later: true);
  m = _putOffBy.firstMatch(t);
  final by = m == null ? null : delayOf(m[2]!, s.said);
  if (by != null) return ChangeTodo(_which(m![1]!), by: by, later: true);
  m = _bringOn.firstMatch(t);
  final early = m == null || _long.firstMatch(m[2]!)?[0] != m[2] ? null : delayOf(m[2]!, s.said);
  if (early != null) return ChangeTodo(_which(m![1]!), by: -early);

  m = _moveTo.firstMatch(t);
  if (m != null) {
    final i = _moved(m[1]!, m[2]!, s, later: false);
    if (i != null) return i;
    // 没有时间就是在改内容。只有说清楚是哪条待办的才改，「把灯换成白色」不是。
    final which = _which(m[1]!);
    final known = which.isHere ? s.todoId != null : alike(which.words, s.todos, (x) => x.title).length == 1;
    return known && parseWhen(m[2]!, s.said) == null ? ChangeTodo(which, title: titleOf(m[2]!)) : null;
  }
  if (!_again.hasMatch(t)) return null;
  // 眼前没有待办，「晚点再说」就是先算了，不是要一小时后响一下。
  return s.todoId == null && t.endsWith('再说') ? const Nothing() : _moved('', t, s, later: true);
}

Intent? _done(String t, When? when, Scene s) {
  var m = _tick.firstMatch(t);
  if (m != null) return FinishTodo(_which(m[1]!));
  m = _dropTodo.firstMatch(t);
  final gone = m == null ? const <Todo>[] : alike(m[1] ?? m[2] ?? m[3]!, s.todos, (x) => x.title);
  if (gone.length == 1) {
    final name = cut(gone.single.title, 60);
    return SmallTalk('「$name」要在手机的待办里删。做完了就说「$name完成了」，我来勾掉。');
  }
  if (when != null) return null;
  m = _finish.firstMatch(t);
  if (m != null) {
    final w = _which(m[1]!);
    if (w.isHere) return m[1]!.isEmpty && s.todoId == null ? null : FinishTodo(w);
    return alike(w.words, s.todos, (x) => x.title).isEmpty ? null : FinishTodo(w);
  }
  m = _tickThat.firstMatch(t);
  if (m != null && alike(m[1]!, s.todos, (x) => x.title).isNotEmpty) return FinishTodo(_which(m[1]!));
  // 「报告交了」「我买完牛奶了」：待办里正好有一条像的才算，不然只是在说话。
  if (_notYet.hasMatch(t)) return null;
  // 「给张三回过电话了」：去掉「过、了」正好就是那条待办。
  final bare = _didIt.firstMatch(t)?[1]?.replaceAll(RegExp('已经|[完好过]'), '') ?? '';
  if (s.todos.where((x) => likeness(bare, x.title) >= 1).length == 1) return FinishTodo(Which(bare));
  m = _didThat.firstMatch(t);
  if (m == null && !_did.hasMatch(t)) return null;
  final words = m != null ? '${m[1]}${m[2]}' : t.replaceAll(RegExp(r'已经|[完好过]?了$'), '');
  return alike(words, s.todos, (x) => x.title).length == 1 ? FinishTodo(Which(words)) : null;
}

Intent? _add(String base, When? when, Scene s) {
  var m = _newTodo.firstMatch(base);
  if (m != null) {
    final title = titleOf(m[2]!);
    return title.isEmpty ? null : AddTodo(title, time: when, important: m[1] != null);
  }
  m =
      _remind.firstMatch(base) ??
      _remindEnd.firstMatch(base) ??
      _intoTodo.firstMatch(base) ??
      _dontForget.firstMatch(base);
  if (m == null) return null;
  if (_early.hasMatch(m[1]!)) return null;
  final title = titleOf(m[1]!);
  // 「十分钟后叫我」没说什么事，到点响一下就是他要的。
  // 眼前正开着一条待办的，是让它晚点再响。
  if (title.isEmpty) {
    if (when?.at == null) return null;
    return s.todoId != null ? ChangeTodo(Which.here, time: when, later: true) : AddTodo('到点提醒', time: when);
  }
  return AddTodo(title, time: when);
}

/// 「记一下…」要记的那段话。没有这种开头就整句都记。
String memoOf(String said) {
  final t = tidy(said);
  return ((_note.firstMatch(t) ?? _noteEnd.firstMatch(t))?[1] ?? t).trim();
}

Intent? _memo(String t, Scene s) {
  if (!_note.hasMatch(t) && !_noteEnd.hasMatch(t)) return null;
  final text = memoOf(t);
  final when = parseWhen(text, s.said);
  final at = when?.at;
  // 「记一下，明天三点交报告」：说了将来的钟点和要做的事，多半是想到时候有人提醒。记成待办，错了 10 秒内能撤；
  // 记成闪记就不会响了，漏掉的代价更大。
  if (at != null && !when!.many && !_quoting.hasMatch(text)) {
    final title = titleOf(when.rest), exact = !when.allDay && !when.about;
    // 「王总的生日是 3 月 5 号」：日子是内容的一部分，挖走就不成话了。
    if (title.length > 1 && !_notTodo.hasMatch(title) && (exact || _doing.hasMatch(title))) {
      return AddTodo(title, time: when);
    }
  }
  return SaveMemo(text);
}

Intent? _ask(String t, Scene s) {
  // 「看看今天还有什么会」：前面那个「看看」不算数。
  bool like(RegExp re, String q) => re.hasMatch(q) || re.hasMatch(q.replaceFirst(_lookAt, ''));
  if (like(_nextAsk, t)) return const AskAgenda();
  final span = spanAsked(t, s.said);
  final q = span == null ? t : tidy(span.rest);
  if (like(_todoList, q)) return AskTodos(span);
  if (!like(_agendaAsk, q)) return _askNamed(q, span, s);
  // 没说哪天：「会是几点」问的是下一场，「有什么安排」问的是今天。
  if (span == null && RegExp('几点|什么时候|啥时候|在哪|多久').hasMatch(q)) return const AskAgenda();
  return AskAgenda(span ?? spanAsked('今天', s.now));
}

/// 「评审会是几点」「客户拜访在哪里」：答那一场，不能答成下一场。每周都有的同名会，答最近的。
Intent? _askNamed(String q, Span? span, Scene s) {
  final m = _namedAsk.firstMatch(q);
  if (m == null) return null;
  final ahead = s.events.where(
    (e) =>
        e.raw.end.isAfter(s.now) &&
        (span == null || e.raw.start.isBefore(span.to) && e.raw.end.isAfter(span.from)),
  );
  final name = m[1]!.replaceFirst(RegExp(r'(?<=.{2})的?会议?$'), '');
  final found = alike(name, ahead, (e) => e.raw.title);
  if (found.map((e) => e.raw.title).toSet().length == 1) return AskAgenda(null, found.first.id);
  final meal = found.isEmpty && _meal.hasMatch(name)
      ? ahead.where((e) => _mealName.hasMatch(e.raw.title))
      : null;
  return meal == null || meal.isEmpty ? null : AskAgenda(null, meal.first.id);
}

Intent? _back(String t) {
  final m = _callBack.firstMatch(t);
  if (m == null) return null;
  return CallBack((m[1] ?? m[2] ?? '').replaceFirst(RegExp(r'^(?:他们?|她|对方)$'), ''));
}

/// 「加入产品评审」：日程里正好有一场叫这个的才算。
Intent? _join(String t, Scene s) {
  final m = _joinNamed.firstMatch(t);
  if (m == null) return null;
  final name = m[1] ?? m[2]!,
      found = alike(name, s.events.where((e) => e.raw.end.isAfter(s.now)), (e) => e.raw.title);
  return found.length == 1 ? JoinMeet(found.first.id) : null;
}

/// 现在几点、今天几号，手机自己就知道，没网也答得上。
Intent? _clockOf(String t, DateTime now) {
  if (_clockAsk.hasMatch(t)) return SmallTalk('现在 ${fmtClock(now)}。');
  final m = _dayAsk.firstMatch(t);
  if (m == null) return null;
  final plus = const ['今天', '明天', '后天'].indexOf(m[1]!);
  final d = DateTime(now.year, now.month, now.day + plus);
  return SmallTalk('${m[1]}是 ${d.month} 月 ${d.day} 日，${fmtWeekday(d)}。');
}

/// 「明天三点交报告」：没说提醒也没说待办，但时间和事情都有（J08）。
Intent? _plain(String base, When? when) {
  if (when?.at == null) return null;
  final title = titleOf(base);
  // 「取消明天三点的会」是现在就要办，不是到点再取消。
  if (title.length < 2 || _dropIt.hasMatch(title) || _quoting.hasMatch(title)) return null;
  // 「下班前把周报发了」的「了」是催着办，不是办完了。
  if (!title.startsWith('把') && _notTodo.hasMatch(title)) return null;
  if ((when!.allDay || when.about) && !_doing.hasMatch(title)) return null;
  return AddTodo(title, time: when);
}

/// 待办的标题：去掉开头的「我要」「的」。「明天三点的会」「创建会议」就是「开会」，「定个闹钟」就是「闹钟」。
String titleOf(String s) {
  final t = s
      .replaceAll(RegExp(r'^[\s，,。.、；;：:！!？?的]+|[\s，,。、；;：:！!？?]+$'), '')
      .replaceFirst(RegExp('^(?:我们?|咱们?)(?!$_mine)(?:需要|应该|要|得)?(?=.{2})'), '')
      .replaceFirst(RegExp(r'^(?:需要|应该|要|得)(?=[去把给跟和交发买取写做打开回订约看接送付还带找办改准])'), '');
  if (RegExp(r'^(?:创建|新建|安排|[约定开有])?(?:一?[个场])?(?:会|会议)$').hasMatch(t)) return '开会';
  return RegExp(r'^(?:[定设订开来]置?)?(?:一?个)?闹[钟铃]$').hasMatch(t) ? '闹钟' : t;
}

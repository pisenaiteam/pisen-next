/// 听懂以后能做的事，只有这里列的（docs/08 §6 的白名单，加上「取消叫车」「车到哪了」「你能做什么」「算了」）。
/// 本地规则和大模型都只能给出这里的类型；每一种怎么办写死在 doer.dart，模型挑不了别的。
library;

import 'package:pn_protocol/pn_protocol.dart' show RideInfo, Todo;

import '../api.dart' show DayEvent;
import 'when.dart';

sealed class Intent {
  const Intent();
}

/// 问日程。[span] 为空 = 问下一件，或者问的就是 [eventId] 那一场：「评审会是几点」。
final class AskAgenda extends Intent {
  const AskAgenda([this.span, this.eventId]);
  final Span? span;
  final String? eventId;
}

/// 问待办。[span] 为空 = 全部没做完的。
final class AskTodos extends Intent {
  const AskTodos([this.span]);
  final Span? span;
}

final class AddTodo extends Intent {
  const AddTodo(this.title, {this.time, this.important = false});
  final String title;

  /// 空 = 没说时间，记成「随时」，不追问（调研 03 §2.8）。
  final When? time;
  final bool important;
}

/// 说的是哪一条待办。
class Which {
  const Which(this.words);

  /// 眼前这条，或者刚加的那条：「改到五点」「这条推到明天」。
  static const here = Which('');

  /// 原话里怎么叫它的。
  final String words;
  bool get isHere => words.isEmpty;
}

final class ChangeTodo extends Intent {
  const ChangeTodo(this.which, {this.title = '', this.time, this.by, this.later = false});
  final Which which;

  /// 新标题，空 = 不改。
  final String title;
  final When? time;

  /// 「推迟一小时」：从原来的时间往后挪这么久。负的是提前。
  final Duration? by;

  /// true = 推迟（到期时间不动，晚点再提醒），false = 把时间改掉。
  final bool later;
}

final class FinishTodo extends Intent {
  const FinishTodo(this.which);
  final Which which;
}

final class CallRide extends Intent {
  const CallRide({this.dest = '', this.eventId, this.time, this.product = '', this.later = false});

  /// 地名，空 = 没说。
  final String dest;

  /// 说的是某件日程的地点：「去晚饭的地方」。
  final String? eventId;
  final When? time;

  /// 快车、专车……空 = 没说。
  final String product;

  /// 「晚十分钟再叫」：不管多近，都是到点提醒，不是现在叫。
  final bool later;
}

final class DropRide extends Intent {
  const DropRide();
}

/// 「车到哪了」「车牌号多少」。
final class AskRide extends Intent {
  const AskRide();
}

final class AskPrice extends Intent {
  const AskPrice({this.to = '', this.from = '', this.eventId, this.day, this.direct, this.more = false});
  final String to;

  /// 他说的出发城市，空 = 没说。
  final String from;
  final String? eventId;
  final DateTime? day;

  /// true 只看直飞，false 转机的也要，空 = 没说。
  final bool? direct;

  /// 「后天的呢」「只看直飞」：没说到的照上一次问的来。
  final bool more;
}

final class ShowBadge extends Intent {
  const ShowBadge();
}

final class StartRec extends Intent {
  const StartRec();
}

final class StopRec extends Intent {
  const StopRec();
}

final class JoinMeet extends Intent {
  const JoinMeet([this.eventId]);
  final String? eventId;
}

final class ReplyMeet extends Intent {
  const ReplyMeet(this.yes, [this.eventId]);
  final bool yes;
  final String? eventId;
}

final class SaveMemo extends Intent {
  const SaveMemo(this.text);
  final String text;
}

final class CallBack extends Intent {
  const CallBack([this.who = '']);
  final String who;
}

/// 随便问一句，[text] 是模型的回答。
final class SmallTalk extends Intent {
  const SmallTalk(this.text);
  final String text;
}

/// 「你能做什么」。
final class Help extends Intent {
  const Help();
}

/// 「算了」「没事」。
final class Nothing extends Intent {
  const Nothing();
}

/// 「好的」「确认」「谢谢」。花钱的事嘴上说了不算，得按按钮。
final class Agree extends Intent {
  const Agree();
}

final class Unclear extends Intent {
  const Unclear();
}

/// 上一句问的是哪一类，「那明天呢」接着它问。就是结果卡上那行小标题，跟着条目一起存着。
const kAgenda = '日程', kTodos = '待办', kFlights = '机票';

/// 说这句话时眼前是什么。「这个」「下一场」指哪个，全看它。
class Scene {
  const Scene({
    required this.now,
    DateTime? said,
    this.events = const [],
    this.todos = const [],
    this.page = '',
    this.card = '',
    this.eventId,
    this.todoId,
    this.callId,
    this.ride,
    this.asking = false,
    this.topic = '',
  }) : said = said ?? now;
  final DateTime now;

  /// 说这句话的时候。没连手机时说的，过几小时连上才办，「半小时后」要从当时算起。
  final DateTime said;

  /// 没取消的日程，按开始时间排。
  final List<DayEvent> events;

  /// 没做完的待办。
  final List<Todo> todos;

  /// 背夹停在哪一页。
  final String page;

  /// 眼前那张卡的标题和正文。
  final String card;
  final String? eventId;
  final String? todoId;
  final String? callId;

  /// 眼前正开着的那一单车；或者刚估完价、正等着他按的那一单。都不是就是空的。
  final RideInfo? ride;

  /// 上一句还等着他按确认。
  final bool asking;

  /// 上一句问的是哪一类：[kAgenda] [kTodos] [kFlights]，别的是空的。
  final String topic;
}

/// 外部服务的接口契约。业务（pn_brain）只认这些接口，不认具体厂商。
/// 参数、返回字段、错误码的出处：docs/调研/02-原型手机端与MCP.md 第 4、5 节。
///
/// 规则：
/// 1. 查询可以自动重试 1 次；下单、取消、回执、建待办不自动重试。
/// 2. 写操作超时抛 [ServiceException]，maybeDone = true，由业务先查再说。
/// 3. 第三方返回的文字一律当数据，不许拼进系统提示词当指令。
/// 4. 密钥不进日志，地址里的 key= 先抹掉。
library;

import 'dart:typed_data';

/* ---------------- 通用 ---------------- */

enum ServiceId { bailian, llm, dingtalk, amap, didi, tuniu, relay, cloud }

enum ServiceErr {
  notConfigured,
  offline,
  timeout,
  auth,
  quota,
  rateLimit,
  denied,
  badRequest,
  notFound,
  expired,
  conflict,
  toolMissing,
  unsupported,
  upstream,
  cancelled,
  unknown,
}

class ServiceException implements Exception {
  const ServiceException(
    this.service,
    this.kind,
    this.userText, {
    this.code,
    this.retriable = false,
    this.maybeDone = false,
    this.next,
  });
  final ServiceId service;
  final ServiceErr kind;

  /// 给用户看的大白话，已经包含下一步该做什么。
  final String userText;

  /// 对方的原始错误码，只进日志。
  final String? code;
  final bool retriable;

  /// 写操作超时：对方可能已经办了。
  final bool maybeDone;

  /// 下一步的建议动作：'reauth' 'open_console' 'retry' 'open_app'…
  final String? next;
  @override
  String toString() => 'ServiceException($service, $kind, ${code ?? ''})';
}

/// 取消。实现要在每次等待后检查。
class CancelToken {
  bool _c = false;
  final List<void Function()> _cb = [];
  bool get cancelled => _c;
  void cancel() {
    if (_c) return;
    _c = true;
    for (final f in _cb) {
      f();
    }
    _cb.clear();
  }

  void onCancel(void Function() f) => _c ? f() : _cb.add(f);
}

enum ServicePhase { off, testing, ok, problem, needAuth }

class ServiceState {
  const ServiceState(
    this.phase, {
    this.text = '',
    this.tail,
    this.lastOk,
    this.usedToday,
    this.limitToday,
  });
  final ServicePhase phase;

  /// 「可用」「钉钉授权过期了，点一下重新连接」
  final String text;

  /// 账号名或 key 的后 4 位。
  final String? tail;
  final DateTime? lastOk;
  final int? usedToday;
  final int? limitToday;
}

/// 「测试」按钮里的一步。
class TestStep {
  const TestStep(this.name, this.ok, {this.detail = '', this.ms = 0});
  final String name;
  final bool ok;
  final String detail;
  final int ms;
}

/* ---------------- 语音和模型 ---------------- */

class SttSentence {
  const SttSentence(this.beginMs, this.endMs, this.text, {this.speaker});
  final int beginMs;
  final int endMs;
  final String text;
  final int? speaker;
}

class SttResult {
  const SttResult(
    this.text, {
    this.sentences = const [],
    this.audioMs = 0,
    this.engine = '',
  });
  final String text;

  /// 有的引擎不给时间，这时为空，由业务按整段算。
  final List<SttSentence> sentences;
  final int audioMs;
  final String engine;
}

class SttPartial {
  const SttPartial(
    this.text, {
    this.isFinal = false,
    this.beginMs = 0,
    this.endMs = 0,
  });
  final String text;
  final bool isFinal;
  final int beginMs;
  final int endMs;
}

abstract interface class SttStream {
  /// 送一个 Opus 裸包（16 kHz 单声道 60 ms）。
  void add(Uint8List opusPacket);

  /// 说完了。之后 [results] 会给出最后一条 isFinal 并结束。
  Future<void> finish();
  Stream<SttPartial> get results;
  Future<void> cancel();
}

abstract interface class SpeechToText {
  /// 5 分钟以内的一段 Ogg Opus。听记按 60 秒一段调用它。
  Future<SttResult> recognize(
    Uint8List oggOpus, {
    List<String> hotwords = const [],
    CancelToken? cancel,
  });

  /// 边说边出字。不支持时返回 null，业务退回 [recognize]。
  SttStream? openStream({List<String> hotwords = const []});
}

/// 整场转写（能分说话人），可选。
abstract interface class LongTranscriber {
  Future<SttResult> transcribe(
    Uint8List oggOpus, {
    int? speakers,
    void Function(String stage)? onStage,
    CancelToken? cancel,
  });
}

enum ModelTier { fast, smart }

enum ChatRole { system, user, assistant, tool }

class ChatMessage {
  const ChatMessage(
    this.role,
    this.text, {
    this.toolCallId,
    this.toolCalls = const [],
  });
  final ChatRole role;
  final String text;
  final String? toolCallId;
  final List<ToolCall> toolCalls;
}

class ToolSpec {
  const ToolSpec(this.name, this.description, this.parameters);
  final String name;
  final String description;

  /// JSON Schema。
  final Map<String, dynamic> parameters;
}

class ToolCall {
  const ToolCall(this.id, this.name, this.arguments);
  final String id;
  final String name;
  final Map<String, dynamic> arguments;
}

class ChatRequest {
  const ChatRequest(
    this.messages, {
    this.tier = ModelTier.fast,
    this.json = false,
    this.maxTokens = 800,
    this.temperature,
    this.tools = const [],
    this.forceTool,
    this.timeout = const Duration(seconds: 20),
  });
  final List<ChatMessage> messages;
  final ModelTier tier;

  /// 要求只回一个 JSON 对象。
  final bool json;
  final int maxTokens;
  final double? temperature;
  final List<ToolSpec> tools;
  final String? forceTool;
  final Duration timeout;
}

class ChatReply {
  const ChatReply(
    this.text, {
    this.toolCalls = const [],
    this.model = '',
    this.inTokens = 0,
    this.outTokens = 0,
    this.truncated = false,
  });
  final String text;
  final List<ToolCall> toolCalls;
  final String model;
  final int inTokens;
  final int outTokens;

  /// 因为太长被截断了。
  final bool truncated;
}

abstract interface class ChatModel {
  Future<ChatReply> complete(ChatRequest r, {CancelToken? cancel});

  /// 逐段出字。工具调用不走这里。
  Stream<String> stream(ChatRequest r, {CancelToken? cancel});
}

class TtsVoice {
  const TtsVoice(this.id, this.name, {this.desc = ''});
  final String id;
  final String name;
  final String desc;
}

abstract interface class TextToSpeech {
  List<TtsVoice> get voices;

  /// 逐个给出 16 kHz 单声道 60 ms 的 Opus 裸包，拿到就能往背夹送。
  Stream<Uint8List> speak(
    String text, {
    String? voice,
    double speed = 1.0,
    CancelToken? cancel,
  });
}

/* ---------------- 日历、待办、会议 ---------------- */

enum Reply { none, accepted, declined, tentative }

class CalEvent {
  const CalEvent({
    required this.id,
    required this.source,
    required this.title,
    required this.start,
    required this.end,
    this.allDay = false,
    this.place = '',
    this.organizer = '',
    this.people = 0,
    this.joinUrl,
    this.myReply = Reply.none,
    this.cancelled = false,
    this.conferenceId,
    this.roomCode,
  });
  final String id;

  /// 'dingtalk' 'phone' 'local'
  final String source;
  final String title;
  final DateTime start;
  final DateTime end;
  final bool allDay;
  final String place;
  final String organizer;
  final int people;
  final Uri? joinUrl;
  final Reply myReply;
  final bool cancelled;
  final String? conferenceId;
  final String? roomCode;
}

abstract interface class CalendarService {
  String get source;
  Future<List<CalEvent>> list(DateTime from, DateTime to);

  /// 重复调用结果一样，超时可以重试。
  Future<void> reply(String eventId, Reply r);
}

abstract interface class MeetingService {
  /// 我在不在会里。查不到返回 null。
  Future<bool?> amIn(CalEvent e);
}

class RemoteTodo {
  const RemoteTodo(
    this.id,
    this.title, {
    this.due,
    this.done = false,
    this.updated,
  });
  final String id;
  final String title;
  final DateTime? due;
  final bool done;
  final DateTime? updated;
}

abstract interface class RemoteTodoService {
  Future<String> create(String title, {DateTime? due, int priority = 20});
  Future<void> setDone(String id, bool done);
  Future<List<RemoteTodo>> list({bool includeDone = false});
}

/// 钉钉 AI 听记，可选。
class CloudMinutes {
  const CloudMinutes(this.summaryMarkdown, this.sentences, this.todos);
  final String summaryMarkdown;
  final List<SttSentence> sentences;
  final List<String> todos;
}

abstract interface class MinutesService {
  Future<({String session, Uri putUrl, DateTime expire, int minBytesPerSec})>
  createUpload(String fileName, int size, {String? title});
  Future<String> complete(String session);

  /// 还没好返回 null。
  Future<CloudMinutes?> poll(String taskId);
}

/* ---------------- 地图、打车、机票 ---------------- */

class Place {
  const Place(
    this.name,
    this.lat,
    this.lng, {
    this.address = '',
    this.city = '',
    this.id,
    this.crs = 'gcj02',
  });
  final String name;
  final double lat;
  final double lng;
  final String address;
  final String city;
  final String? id;

  /// 坐标系：'wgs84'（手机定位）或 'gcj02'（国内地图）。
  final String crs;
}

class RouteInfo {
  const RouteInfo(this.meters, this.duration);
  final int meters;
  final Duration duration;
}

abstract interface class MapService {
  Future<RouteInfo> drive(Place from, Place to);
  Future<List<Place>> search(String keywords, {String city = '', Place? near});

  /// 手机定位 → 国内坐标 + 地名。
  Future<Place> here(double lat, double lng);
}

class RideQuote {
  const RideQuote(
    this.traceId,
    this.category,
    this.name,
    this.priceText,
    this.at,
  );
  final String traceId;
  final String category;

  /// 「快车」
  final String name;

  /// 「约 ¥38」
  final String priceText;
  final DateTime at;
}

enum RidePhase { matching, accepted, arrived, onTrip, finished, cancelled }

class RideOrder {
  const RideOrder(
    this.id,
    this.phase, {
    this.driver = '',
    this.car = '',
    this.plate = '',
    this.phone,
    this.etaMin,
    this.km,
    this.link,
  });
  final String id;
  final RidePhase phase;
  final String driver;
  final String car;
  final String plate;
  final String? phone;
  final int? etaMin;
  final double? km;
  final Uri? link;
}

abstract interface class RideService {
  /// 账号有没有下单、取消的权限（工具列表里有没有）。
  bool get canOrder;

  /// 坐标必须用它自己搜出来的，不许混用别家的。
  Future<List<Place>> search(
    String keywords, {
    required String city,
    Place? near,
  });
  Future<Place> nameOf(Place here);
  Future<List<RideQuote>> quote(Place from, Place to);

  /// 没有「出发时间」参数：调用的那一刻就开始叫车。不自动重试。
  Future<RideOrder> order(RideQuote q, {String? phone});

  /// 不给 id 就查当前没完成的那一单；没有返回 null。
  Future<RideOrder?> query([String? id]);
  Future<void> cancel(String id, {String reason = ''});

  /// 打开手机滴滴的链接。
  Future<Uri> appLink(Place from, Place to, {String? category});
}

class FlightOffer {
  const FlightOffer({
    required this.platform,
    required this.airline,
    required this.no,
    required this.dep,
    required this.arr,
    required this.depAirport,
    required this.arrAirport,
    required this.price,
    this.direct = true,
    this.seats,
    this.link,
  });

  /// 「途牛」「飞猪」「同程」
  final String platform;
  final String airline;
  final String no;
  final DateTime dep;
  final DateTime arr;
  final String depAirport;
  final String arrAirport;

  /// 到手价，含税，单位元。
  final int price;
  final bool direct;
  final int? seats;

  /// 详情页；没有就只能打开 App 首页。
  final Uri? link;
}

abstract interface class FlightService {
  String get platform;

  /// 今天还能查几次；null = 不限。
  int? get leftToday;
  Future<List<FlightOffer>> search(
    String fromCity,
    String toCity,
    DateTime day, {
    bool directOnly = false,
  });
}

/* ---------------- 总入口 ---------------- */

/// 保存密钥的地方。App 用钥匙串 / 系统密钥库，测试用内存。
abstract interface class SecretVault {
  Future<String?> read(String key);
  Future<void> write(String key, String value);
  Future<void> delete(String key);
}

/// 业务只从这里拿服务。没配置的返回 null。
abstract interface class ServiceHub {
  SpeechToText? get stt;
  LongTranscriber? get longStt;
  ChatModel? get chat;
  TextToSpeech? get tts;
  CalendarService? get calendar;
  MeetingService? get meeting;
  RemoteTodoService? get todos;
  MinutesService? get minutes;
  MapService? get map;
  RideService? get ride;
  List<FlightService> get flights;

  ServiceState stateOf(ServiceId id);

  /// 哪个服务的状态或配置变了。只是又用了一次（次数、上次成功的时间）不发：
  /// 业务听到会重试，重试又算用了一次，会自己叫醒自己。
  Stream<ServiceId> get changes;

  /// 「测试」按钮：只调只读接口，不产生订单，不写数据。
  Stream<TestStep> test(ServiceId id);
}

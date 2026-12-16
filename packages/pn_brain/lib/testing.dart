/// 假的手机、假的外部服务、假的背夹、假的兄弟模块。给各模块的测试和界面开发用，不进正式包。
///
/// 用法：
/// ```dart
/// fakeAsync((t) {
///   final w = FakeWorld(real: {'todos'});      // 时间从 2026-11-26 14:00 开始，跟着 fakeAsync 走
///   final m = TodoModule(w.k); w.k.todos = m;  // 被测的装真的，其余是假的
///   m.start(); t.flushMicrotasks();
///   w.bus.up();                                // 背夹连上，跑 onReady
///   w.bus.on_<TodoSyncReq>((r) => TodoSyncRsp(rev: r.rev, n: r.items.length));
///   w.bus.push(PushTodoOp(...));               // 背夹推一条；返回 false = 处理时抛错，没回确认
///   expect(w.bus.sent<TodoSyncReq>(), hasLength(1));
/// });
/// ```
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:clock/clock.dart' show clock;
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import 'pn_brain.dart';
import 'src/kernel.dart';
import 'src/store.dart';

export 'src/ids.dart';
export 'src/kernel.dart';
export 'src/store.dart';

/* ================= 存储 ================= */

final class MemStore implements Store {
  final files = <String, Uint8List>{};
  final exported = <String, Uint8List>{};

  /// 写过几次，查「是不是写得太勤」。
  int writes = 0;

  /// 设成 true 之后的写都失败。
  bool broken = false;

  /// 设成 true 之后读写都抛错，文件还在：iPhone 重启后还没解锁过就是这样。读不出来不等于没有，见 [Store.json]。
  bool locked = false;

  void _ok(String n) {
    if (!storeNameOk(n)) throw ArgumentError('存储名不合法：$n');
  }

  @override
  Future<Map<String, dynamic>?> json(String name) async {
    final b = await bytes(name);
    if (b == null) return null;
    try {
      return jsonDecode(utf8.decode(b)) as Map<String, dynamic>;
    } on Object {
      files['$name.bad'] = files.remove(name)!;
      return null;
    }
  }

  @override
  Future<void> putJson(String name, Map<String, dynamic> v) => putBytes(name, utf8.encode(jsonEncode(v)));
  @override
  Future<Uint8List?> bytes(String name) async {
    _ok(name);
    if (locked) throw StateError('文件打不开');
    return files[name];
  }

  @override
  Future<void> putBytes(String name, Uint8List b) async {
    _ok(name);
    if (broken || locked) throw StateError('写盘失败');
    writes++;
    files[name] = b;
  }

  @override
  Future<void> remove(String name) async {
    _ok(name);
    name.endsWith('/') ? files.removeWhere((k, _) => k.startsWith(name)) : files.remove(name);
  }

  @override
  Future<List<StoreItem>> list(String dir) async => [
    // 空 = 全部，和 FileStore 一样。
    for (final e in files.entries)
      if (dir.isEmpty || e.key.startsWith('$dir/')) StoreItem(e.key, e.value.length, DateTime(2026)),
  ];
  @override
  Future<String> export(String fileName, Uint8List b) async {
    if (broken) throw StateError('写盘失败');
    exported[fileName] = b;
    return 'mem:/$fileName';
  }

  @override
  Future<void> wipe() async => files.clear();
}

/* ================= 手机 ================= */

class FakeVault implements SecretVault {
  final m = <String, String>{};

  /// 设成 true 之后读写都抛错：iPhone 重启后还没解锁过就是这样。读不出来不等于没有。
  bool locked = false;
  void _ok() {
    if (locked) throw StateError('密钥库还锁着');
  }

  @override
  Future<String?> read(String key) async {
    _ok();
    return m[key];
  }

  @override
  Future<void> write(String key, String value) async {
    _ok();
    m[key] = value;
  }

  @override
  Future<void> delete(String key) async {
    _ok();
    m.remove(key);
  }
}

class FakeHost implements Host, HostVersions, HostCloud, HostLinks, HostPlaces, HostCalendar, HostNotifier, HostOpener, HostPhone, HostAudio, HostNet {
  FakeHost(this._now);
  final DateTime Function() _now;

  /// 编译时给的云端地址，默认没有云端。
  @override
  String cloudUrl = '';
  @override
  bool devBuild = false;

  @override
  String dataDir = '/fake';
  @override
  String phoneModel = 'iPhone 15 Pro';
  @override
  String platform = 'test';
  @override
  String appVersion = '0.1.0 (1)';
  @override
  String osVersion = 'iOS 18.1';
  @override
  final FakeVault vault = FakeVault();
  @override
  DateTime now() => _now();

  @override
  HostLinks get links => this;
  @override
  HostPlaces get places => this;
  @override
  HostCalendar get calendar => this;
  @override
  HostNotifier get notifier => this;
  @override
  HostOpener get opener => this;
  @override
  HostPhone get phone => this;
  @override
  HostAudio get audio => this;
  @override
  HostNet get net => this;

  // 蓝牙
  RadioState radioNow = RadioState.on;
  final radioC = StreamController<RadioState>.broadcast();
  List<ClipAdv> nearby = [];
  bool? bonded;

  /// 连上后给哪条线路。null = 连不上（超时）。
  ClipLink Function(String remoteId)? linkFor;
  int btSettings = 0;
  @override
  RadioState get radio => radioNow;
  @override
  Stream<RadioState> get radioChanges => radioC.stream;
  @override
  Stream<ClipAdv> scan() => Stream.fromIterable(nearby);
  @override
  Future<ClipLink> connect(String remoteId, {Duration timeout = const Duration(seconds: 15)}) async {
    final f = linkFor;
    if (f != null) return f(remoteId);
    await Future<void>.delayed(timeout);
    throw const LinkClosed('timeout');
  }

  @override
  Future<bool?> isBonded(String remoteId) async => bonded;
  @override
  Future<void> openBluetoothSettings() async => btSettings++;

  // 定位、日历
  Place? place = const Place('公司', 22.54, 114.05, city: '深圳', crs: 'wgs84');
  List<CalEvent>? phoneEvents = [];
  @override
  Future<Place?> here() async => place;
  @override
  Future<List<CalEvent>?> list(DateTime from, DateTime to) async =>
      phoneEvents?.where((e) => e.end.isAfter(from) && e.start.isBefore(to)).toList();

  // 通知、打开别的 App
  final notes = <({String id, NoteKind kind, String title, String body, String? route})>[];
  final cancelled = <String>[];
  final opened = <Uri>[];
  bool front = true;
  bool canOpen = true;
  final frontC = StreamController<bool>.broadcast();
  String? copied;
  @override
  Future<void> show(String id, NoteKind kind, String title, String body, {String? route}) async =>
      notes.add((id: id, kind: kind, title: title, body: body, route: route));

  /// [HostNotifier.cancel]
  @override
  Future<void> cancel(String id) async => cancelled.add(id);
  @override
  Future<bool> open(Uri uri, {Uri? fallback}) async {
    if (!canOpen || !front) return false;
    opened.add(uri);
    return true;
  }

  /// 网页授权：测试里扮演浏览器和用户。null = 用户关掉了弹层。
  Future<Uri?> Function(Uri page, String scheme)? onAuthorize;
  @override
  Future<Uri?> authorize(Uri page, {String scheme = 'pisennext'}) async => onAuthorize?.call(page, scheme);

  @override
  bool get foreground => front;
  @override
  Stream<bool> get foregroundChanges => frontC.stream;
  @override
  Future<void> copy(String text) async => copied = text;

  // 电话
  PhoneCaps phoneCaps = const PhoneCaps();
  final phoneC = StreamController<PhoneEvent>.broadcast();
  final phoneDid = <String>[];
  bool phoneOk = true;
  @override
  PhoneCaps get caps => phoneCaps;
  @override
  Stream<PhoneEvent> get events => phoneC.stream;
  @override
  Future<bool> answer() async => _did('answer');
  @override
  Future<bool> reject({String? sms}) async => _did(sms == null ? 'reject' : 'reject+sms');
  @override
  Future<bool> hangup() async => _did('hangup');
  @override
  Future<bool> dialPad(String number) async => _did('dial');
  bool _did(String s) {
    phoneDid.add(s);
    return phoneOk;
  }

  // 放音
  final played = <Uint8List>[];
  final posC = StreamController<Duration>.broadcast();
  Duration playFor = const Duration(seconds: 2);

  /// 叫停过几次。
  int stops = 0;
  Completer<void>? _stop;
  @override
  Future<void> play(Uint8List data, {String mime = 'audio/ogg'}) async {
    played.add(data);
    final c = _stop = Completer<void>();
    await Future.any([Future<void>.delayed(playFor), c.future]);
  }

  /// [HostAudio.stop]
  @override
  Future<void> stop() async {
    stops++;
    if (_stop?.isCompleted == false) _stop!.complete();
  }

  @override
  Stream<Duration> get position => posC.stream;

  // 网络
  bool isOnline = true;
  String? wifi = 'PISEN-Office';
  @override
  Future<bool> online() async => isOnline;
  @override
  Future<String?> wifiName() async => wifi;
}

/* ================= 外部服务 ================= */

/// 每个服务默认没配置（null）。要用哪个就给哪个赋值。
class FakeHub implements ServiceHub {
  @override
  SpeechToText? stt;
  @override
  LongTranscriber? longStt;
  @override
  ChatModel? chat;
  @override
  TextToSpeech? tts;
  @override
  CalendarService? calendar;
  @override
  MeetingService? meeting;
  @override
  RemoteTodoService? todos;
  @override
  MinutesService? minutes;
  @override
  MapService? map;
  @override
  RideService? ride;
  @override
  List<FlightService> flights = [];
  final states = <ServiceId, ServiceState>{};
  final _c = StreamController<ServiceId>.broadcast();
  void changed(ServiceId id) => _c.add(id);
  @override
  ServiceState stateOf(ServiceId id) => states[id] ?? const ServiceState(ServicePhase.off);
  @override
  Stream<ServiceId> get changes => _c.stream;
  @override
  Stream<TestStep> test(ServiceId id) => Stream.value(const TestStep('连得上', true));
}

/// 按先后给结果：[answers] 里放 String、SttResult、或要抛的错。用完了重复最后一个。
class FakeStt implements SpeechToText {
  FakeStt(this.answers);
  final List<Object> answers;
  final got = <Uint8List>[];
  Duration took = const Duration(milliseconds: 300);

  /// 给了就支持边说边出字。
  List<String>? live;
  @override
  Future<SttResult> recognize(Uint8List oggOpus, {List<String> hotwords = const [], CancelToken? cancel}) async {
    got.add(oggOpus);
    await Future<void>.delayed(took);
    final a = answers.length > 1 ? answers.removeAt(0) : answers.first;
    return switch (a) {
      final SttResult r => r,
      final String s => SttResult(s, audioMs: 1000, engine: 'fake'),
      _ => throw a,
    };
  }

  @override
  SttStream? openStream({List<String> hotwords = const []}) => live == null ? null : _FakeSttStream(live!);
}

class _FakeSttStream implements SttStream {
  _FakeSttStream(this._words);
  final List<String> _words;
  final _c = StreamController<SttPartial>();
  int _i = 0;
  @override
  void add(Uint8List opusPacket) {
    if (_i < _words.length - 1) _c.add(SttPartial(_words[_i++]));
  }

  @override
  Future<void> finish() async {
    _c.add(SttPartial(_words.last, isFinal: true));
    await _c.close();
  }

  @override
  Stream<SttPartial> get results => _c.stream;
  @override
  Future<void> cancel() => _c.close();
}

/// [answer] 看请求给回答；抛错就是服务出错。
class FakeChat implements ChatModel {
  FakeChat(this.answer);
  FutureOr<ChatReply> Function(ChatRequest r) answer;
  final got = <ChatRequest>[];
  Duration took = const Duration(milliseconds: 500);
  @override
  Future<ChatReply> complete(ChatRequest r, {CancelToken? cancel}) async {
    got.add(r);
    await Future<void>.delayed(took);
    return answer(r);
  }

  @override
  Stream<String> stream(ChatRequest r, {CancelToken? cancel}) async* {
    yield (await complete(r)).text;
  }
}

class FakeTts implements TextToSpeech {
  final said = <String>[];
  @override
  List<TtsVoice> voices = const [TtsVoice('a', '小雅')];
  @override
  Stream<Uint8List> speak(String text, {String? voice, double speed = 1.0, CancelToken? cancel}) {
    said.add(text);
    return Stream.fromIterable([for (var i = 0; i < 5; i++) Uint8List.fromList([0x58, i])]);
  }
}

class FakeCalendar implements CalendarService {
  FakeCalendar([this.events = const []]);
  List<CalEvent> events;
  final replies = <(String, Reply)>[];
  Object? fail;
  int lists = 0;
  @override
  String get source => 'dingtalk';
  @override
  Future<List<CalEvent>> list(DateTime from, DateTime to) async {
    lists++;
    if (fail != null) throw fail!;
    return events.where((e) => e.end.isAfter(from) && e.start.isBefore(to)).toList();
  }

  @override
  Future<void> reply(String eventId, Reply r) async {
    if (fail != null) throw fail!;
    replies.add((eventId, r));
  }
}

class FakeMeeting implements MeetingService {
  bool? inIt;
  @override
  Future<bool?> amIn(CalEvent e) async => inIt;
}

class FakeRemoteTodo implements RemoteTodoService {
  final items = <String, RemoteTodo>{};
  Object? fail;
  int _n = 0;
  @override
  Future<String> create(String title, {DateTime? due, int priority = 20}) async {
    if (fail != null) throw fail!;
    final id = 'rt${++_n}';
    items[id] = RemoteTodo(id, title, due: due);
    return id;
  }

  @override
  Future<void> setDone(String id, bool done) async {
    if (fail != null) throw fail!;
    final t = items[id]!;
    items[id] = RemoteTodo(id, t.title, due: t.due, done: done);
  }

  @override
  Future<List<RemoteTodo>> list({bool includeDone = false}) async =>
      items.values.where((t) => includeDone || !t.done).toList();
}

class FakeMap implements MapService {
  RouteInfo route = const RouteInfo(12000, Duration(minutes: 35));
  List<Place> places = const [Place('虹桥站', 31.19, 121.32, city: '上海')];
  Object? fail;
  @override
  Future<RouteInfo> drive(Place from, Place to) async => fail == null ? route : throw fail!;
  @override
  Future<List<Place>> search(String keywords, {String city = '', Place? near}) async => fail == null ? places : throw fail!;
  @override
  Future<Place> here(double lat, double lng) async => Place('公司', lat, lng, city: '深圳');
}

class FakeRide implements RideService {
  FakeRide(this._now);
  final DateTime Function() _now;
  @override
  bool canOrder = true;
  List<Place> places = const [Place('虹桥站', 31.19, 121.32, city: '上海')];

  /// 测试里直接改它，下一次 query 就看到。
  RideOrder? cur;
  Object? fail;
  final did = <String>[];
  void _f() {
    if (fail != null) throw fail!;
  }

  @override
  Future<List<Place>> search(String keywords, {required String city, Place? near}) async => places;
  @override
  Future<Place> nameOf(Place here) async => here;
  @override
  Future<List<RideQuote>> quote(Place from, Place to) async {
    did.add('quote');
    _f();
    return [RideQuote('t1', '1', '快车', '约 ¥38', _now()), RideQuote('t1', '8', '专车', '约 ¥72', _now())];
  }

  @override
  Future<RideOrder> order(RideQuote q, {String? phone}) async {
    did.add('order ${q.name}');
    _f();
    return cur = const RideOrder('o1', RidePhase.matching);
  }

  @override
  Future<RideOrder?> query([String? id]) async {
    did.add('query');
    _f();
    return cur;
  }

  @override
  Future<void> cancel(String id, {String reason = ''}) async {
    did.add('cancel $id');
    _f();
    cur = RideOrder(id, RidePhase.cancelled);
  }

  @override
  Future<Uri> appLink(Place from, Place to, {String? category}) async => Uri.parse('https://example.invalid/didi');
}

class FakeFlight implements FlightService {
  FakeFlight(this.platform, this.offers);
  @override
  final String platform;
  List<FlightOffer> offers;
  Object? fail;
  int searches = 0;
  @override
  int? leftToday = 50;
  @override
  Future<List<FlightOffer>> search(String fromCity, String toCity, DateTime day, {bool directOnly = false}) async {
    searches++;
    if (fail != null) throw fail!;
    return offers.where((o) => !directOnly || o.direct).toList();
  }
}

/* ================= 背夹 ================= */

PushState fakeState({int batt = 76, bool sd = true, String? rec, ClipRevs? revs, bool ext = false}) => PushState(
  bootId: 1,
  bootWhy: EBootWhy.powerOn,
  upS: 60,
  batt: batt,
  battMv: 3900,
  extPower: ext,
  low: batt <= 15,
  screen: true,
  net: const WifiNet(st: EWifiSt.off),
  fs: FsInfo(st: sd ? EFsState.ok : EFsState.none, total: 480000, free: 400000, rec: 0, text: 0, trash: 0, export: 0, log: 0, freeMin: 1860, unsynced: 0, cleanable: 0),
  fw: const FwVersions(p4: '0.1.0', c6: '0.1.0', res: '1', core: '0.1.0'),
  rec: rec,
  ancs: true,
  timeOk: true,
  revs: revs ?? const ClipRevs(cal: 0, todo: 0, set: 0, badge: 0, call: 0),
  pending: 0,
);

/// 假背夹：按操作类型写好应答，没写的操作一律回空的成功。
class FakeBus implements ClipBus {
  @override
  final Cell<bool> ready = Cell(false);

  /// 默认同意录音上云；要测没同意的，赋一份 cloudOk: false 的。
  @override
  final Cell<ClipSettings> settings = Cell(const ClipSettings(cloudOk: true, recSync: true, caption: true));
  @override
  PushState? state;
  Set<String> caps = {'sd', 'screen', 'touch', 'nfc', 'mic', 'spk', 'wifi', 'ancs', 'lan'};

  /// 发出去的全部请求，按先后。
  final log = <ClipRequest<Object?>>[];
  final _rsp = <Type, Object? Function(ClipRequest<Object?>)>{};
  final _on = <(bool Function(ClipPush), Future<void> Function(ClipPush))>[];
  final _sync = <(int, Future<void> Function(ClipRevs))>[];
  final voices = <int, StreamController<Uint8List>>{};

  /// 放过的声音：种类、包数、附带的文字。
  final plays = <({EPlayKind kind, int packets, String? text})>[];
  final files = <String, Uint8List>{};
  final fetched = <String>[];

  /// 慢操作的结果：一句话、要抛的错，或者一个 Future（过一会儿才有结果，等过头就按超时算）。
  final opResults = <int, Object>{};
  final busyBy = <String>{};

  Iterable<R> sent<R>() => log.whereType<R>();

  /// 写好某个操作的应答；抛 [BrainError] 就是背夹回错误。
  void on_<R extends ClipRequest<Object?>>(Object? Function(R r) f) => _rsp[R] = (r) => f(r as R);

  /// 连上并跑完 onReady。
  Future<void> up([PushState? s]) async {
    state = s ?? state ?? fakeState();
    ready.value = true;
    _sync.sort((a, b) => a.$1.compareTo(b.$1));
    for (final (_, f) in [..._sync]) {
      try {
        await f(state!.revs);
      } on BrainError {
        // 和真的一样：一个模块没补成，不影响别人。
      }
    }
  }

  void down() => ready.value = false;

  /// 背夹推一条。返回 true = 处理完、回了确认；false = 处理时抛错，背夹会重发。
  Future<bool> push(ClipPush p) async {
    if (p is PushState) state = p;
    try {
      for (final (is_, f) in [..._on]) {
        if (is_(p)) await f(p);
      }
      return true;
    } on Object {
      return false;
    }
  }

  @override
  bool has(String cap) => caps.contains(cap);
  @override
  Future<R> call<R>(ClipRequest<R> r) async {
    if (!ready.value) throw BrainError.noClip;
    log.add(r as ClipRequest<Object?>);
    await Future<void>.delayed(Duration.zero);
    final f = _rsp[r.runtimeType];
    if (f != null) return f(r) as R;
    return r.parseRsp(const {});
  }

  @override
  void on<T extends ClipPush>(Future<void> Function(T p) fn) => _on.add(((p) => p is T, (p) => fn(p as T)));
  @override
  void onReady(int order, Future<void> Function(ClipRevs revs) sync) => _sync.add((order, sync));
  @override
  Heard hear(int stream) => Heard((voices[stream] ??= StreamController<Uint8List>()).stream, () => 0);

  /// 给 [hear] 喂一段声音并结束。
  Future<void> speak(int stream, {int packets = 30}) async {
    final c = voices[stream] ??= StreamController<Uint8List>();
    for (var i = 0; i < packets; i++) {
      c.add(Uint8List.fromList([0x58, i & 0xff]));
    }
    await c.close();
  }

  @override
  Future<void> play(EPlayKind kind, Stream<Uint8List> packets, {String? text, CancelToken? cancel}) async {
    if (!ready.value) throw BrainError.noClip;
    plays.add((kind: kind, packets: await packets.length, text: text));
  }

  @override
  Future<String> opDone(int opId, {Duration timeout = const Duration(minutes: 5)}) async {
    final r = opResults[opId] ?? '';
    if (r is Future<String>) return r.timeout(timeout, onTimeout: () => throw const BrainError('背夹没回话。', code: ClipErr.timeout, maybeDone: true));
    return r is String ? r : throw r;
  }

  /// 要演传到一半断开、慢慢传，写在这里；不写就是一下子传完。
  Future<Uint8List> Function(EXferSrc src, String id, String file, void Function(int done, int total)? onProgress, CancelToken? cancel)? onFetch;
  Future<void> Function(int xfer, int off, Uint8List data, void Function(int done)? onProgress, CancelToken? cancel)? onSend;

  @override
  Future<Uint8List> fetch(EXferSrc src, String id, String file, {bool auto = false, void Function(int done, int total)? onProgress, CancelToken? cancel}) async {
    if (!ready.value) throw BrainError.noClip;
    fetched.add('${src.wire}/$id/$file');
    if (onFetch != null) return onFetch!(src, id, file, onProgress, cancel);
    final b = files['${src.wire}/$id/$file'];
    if (b == null) throw const BrainError('背夹上没有这个文件了。', code: ClipErr.notFound);
    onProgress?.call(b.length, b.length);
    return b;
  }

  @override
  Future<void> sendFile(int xfer, int off, Uint8List data, {void Function(int done)? onProgress, CancelToken? cancel}) async {
    if (!ready.value) throw BrainError.noClip;
    pushed.add((xfer, off, data.length));
    if (onSend != null) return onSend!(xfer, off, data, onProgress, cancel);
    onProgress?.call(data.length);
  }

  final pushed = <(int, int, int)>[];
  @override
  void busy(String who, bool on) => on ? busyBy.add(who) : busyBy.remove(who);
}

/* ================= 兄弟模块 ================= */

class FakeTrace implements TracePort {
  final steps = <({String step, bool ok, ELayer? layer, int? a, int? b, int? c, String? s})>[];
  @override
  void call(String step, {bool ok = true, ELayer? layer, int? a, int? b, int? c, String? s}) =>
      steps.add((step: step, ok: ok, layer: layer, a: a, b: b, c: c, s: s));
}

class FakeCloud implements CloudPort {
  FakeCloud([DateTime Function()? now]) : _now = now ?? clock.now;
  final DateTime Function() _now;

  @override
  bool on = false;

  /// 默认用一把固定的私钥在本机签。要演云端的各种回答，换成自己的。
  late Issuer issuerNow = LocalIssuer(P256KeyPair.fromPrivate(Uint8List(32)..[31] = 7), acctMask: '本机', now: _now);
  @override
  Future<Issuer> issuer() async => issuerNow;

  /// 「GET /v1/x」→ 应答，或要抛的错。
  final rsp = <String, Object>{};
  final log = <(String, Map<String, dynamic>)>[];
  final blobs = <String, Uint8List>{};
  Future<Map<String, dynamic>> _r(String key, Map<String, dynamic> body) async {
    if (!on) throw const BrainError('这一项要有云端服务才能用。', fix: Fix.configure, arg: 'cloud', code: 'no_cloud');
    log.add((key, body));
    final r = rsp[key];
    return r is Map<String, dynamic> ? r : throw r ?? const BrainError('云端没有这一项。', code: 'not_found');
  }

  @override
  Future<Map<String, dynamic>> get(String path, {Map<String, String> query = const {}}) => _r('GET $path', query);
  @override
  Future<Map<String, dynamic>> post(String path, Map<String, dynamic> body) => _r('POST $path', body);
  @override
  Future<Uint8List> download(Uri url, {void Function(int done, int total)? onProgress, CancelToken? cancel}) async =>
      blobs['$url'] ?? (throw const BrainError('下载失败，稍后再试。', fix: Fix.retry));
}

class FakeAgenda implements AgendaPort {
  @override
  final Cell<List<DayEvent>> events = Cell(const []);
  final hints = <String, String?>{};
  final mets = <String, String>{};
  final tracks = <String, List<TrackItem>>{};
  final replies = <(String, Reply)>[];
  int refreshes = 0;
  @override
  DayEvent? byId(String id) => events.value.where((e) => e.id == id).firstOrNull;
  @override
  DayEvent? around(DateTime t, {Duration slack = const Duration(minutes: 10)}) => events.value
      .where((e) => !e.raw.allDay && !e.raw.cancelled && e.raw.start.subtract(slack).isBefore(t) && e.raw.end.isAfter(t))
      .firstOrNull;
  @override
  void hint(String id, String? text, {ClipAction? act}) => hints[id] = text;
  @override
  void met(String id, String name) => mets[id] = name;
  @override
  void track(String owner, List<TrackItem> items) => tracks[owner] = items;
  @override
  Future<void> refresh({bool force = false}) async => refreshes++;
  @override
  Future<void> reply(String id, Reply r) async => replies.add((id, r));
}

class FakeCards implements CardPort {
  final cards = <String, PushCard>{};
  final deleted = <(String, String)>[];
  final owners = <ECardKind, CardOwner>{};
  int puts = 0;
  @override
  void own(ECardKind kind, CardOwner o) => owners[kind] = o;
  @override
  Future<void> put(PushCard c) async {
    puts++;
    cards[c.id] = c;
  }

  @override
  Future<void> del(String id, {String why = ''}) async {
    if (cards.remove(id) != null) deleted.add((id, why));
  }

  @override
  PushCard? get(String id) => cards[id];
  @override
  Future<CardEdit> edit(String id, String words) async {
    final c = cards[id];
    final o = c == null ? null : owners[c.kind];
    if (o == null) return const CardEdit(null, '这张卡已经没有了。');
    final r = await o.onEdit(c!, words: words);
    if (r.card != null) await put(r.card!);
    return r;
  }

  /// 用户在背夹上按了这张卡。
  Future<void> press(String id, ECardKey key, {String? chip}) async {
    final c = cards[id]!;
    final o = owners[c.kind]!;
    if (key == ECardKey.chip) {
      final r = await o.onEdit(c, chip: chip);
      if (r.card != null) await put(r.card!);
      return;
    }
    await o.onKey(c, PushCardAck(id: id, rev: c.rev, key: key, chip: chip, at: 0, via: EVia.key));
  }
}

class FakeToday implements TodayPort {
  final cards = <String, TodayCard>{};
  final _act = <String, Future<void> Function(String)?>{};
  @override
  void put(TodayCard c, {Future<void> Function(String key)? onAction}) {
    cards[c.id] = c;
    _act[c.id] = onAction;
  }

  @override
  void del(String id) {
    cards.remove(id);
    _act.remove(id);
  }

  Future<void> tap(String id, String key) => _act[id]!(key);
}

class FakeAct implements Act {
  FakeAct(this.req, {this.fromPhone = false});
  @override
  final PushActDo req;
  @override
  final bool fromPhone;
  final puts = <({EActSt st, String? title, String? text, String? err, ClipButton? yes, ClipButton? no})>[];

  /// 每次报的是第几步、一共哪几步，和 [puts] 一一对应。
  final steps = <({int? step, List<String>? steps})>[];
  EActSt? get last => puts.isEmpty ? null : puts.last.st;
  @override
  Future<void> put(EActSt st, {String? title, String? text, int? step, List<String>? steps, ClipButton? yes, ClipButton? no, String? err}) async {
    puts.add((st: st, title: title, text: text, err: err, yes: yes, no: no));
    this.steps.add((step: step, steps: steps));
  }
}

class FakeActs implements ActPort {
  final fns = <ERun, Future<void> Function(Act a)>{};
  final runs = <({ERun run, String? cardId, String? ref, String? arg, List<String> chips, bool confirmed})>[];
  final opened = <({Uri uri, String title, String text})>[];
  final notes = <({String id, NoteKind kind, String title, String text, String? route})>[];

  /// false = 手机在后台，只能弹通知。
  bool front = true;
  int _n = 0;
  @override
  void on(ERun run, Future<void> Function(Act a) fn) => fns[run] = fn;

  /// 背夹发来一件事，办完返回过程。
  Future<FakeAct> fire(ERun run, {String? actId, String? cardId, String? ref, String? arg, List<String>? chips, bool confirmed = false}) async {
    final a = FakeAct(PushActDo(actId: actId ?? 'ac-${++_n}', run: run, cardId: cardId, ref: ref, arg: arg, chips: chips, confirmed: confirmed, at: 0));
    await fns[run]!(a);
    return a;
  }

  @override
  Future<({EActSt st, String text})> run(ERun run, {String? cardId, String? ref, String? arg, List<String> chips = const [], bool confirmed = false}) async {
    runs.add((run: run, cardId: cardId, ref: ref, arg: arg, chips: chips, confirmed: confirmed));
    final f = fns[run];
    if (f == null) return (st: EActSt.success, text: '');
    final a = FakeAct(PushActDo(actId: 'ac-${++_n}', run: run, cardId: cardId, ref: ref, arg: arg, chips: chips, confirmed: confirmed, at: 0), fromPhone: true);
    await f(a);
    return (st: a.last ?? EActSt.success, text: a.puts.isEmpty ? '' : a.puts.last.text ?? '');
  }

  @override
  Future<EActSt> openOnPhone(Uri uri, {Uri? fallback, required String title, required String text}) async {
    opened.add((uri: uri, title: title, text: text));
    return front ? EActSt.handedOff : EActSt.needPhone;
  }

  @override
  Future<void> notify(String id, NoteKind kind, String title, String text, {String? route}) async =>
      notes.add((id: id, kind: kind, title: title, text: text, route: route));

  /// 撤过哪些通知，按先后。
  final unnoted = <String>[];
  @override
  Future<void> unnotify(String id) async => unnoted.add(id);
}

class FakeTrip implements RidePort, PricePort {
  @override
  RideInfo? current;
  final asked = <String>[];
  String answer = '估好了，约 ¥38，在背夹上确认就叫车。';
  @override
  Future<String> estimate({String? eventId, String? dest, DateTime? depart, String? product}) async {
    asked.add('ride ${eventId ?? dest}');
    return answer;
  }

  @override
  Future<String> query({String? eventId, String? to, DateTime? day, bool? directOnly}) async {
    asked.add('price ${eventId ?? to}');
    return '找到 3 个方案，在背夹上看。';
  }
}

class FakeTodos implements TodoPort {
  FakeTodos(this._now);
  final DateTime Function() _now;
  @override
  final all = <Todo>[];

  /// 加的时候说的来源，按编号。
  final froms = <String, String>{};
  int _n = 0;
  @override
  Todo? byId(String id) => all.where((t) => t.id == id).firstOrNull;
  @override
  Future<Todo> add(TodoDraft d, {String? id, TodoSrc? src, ClipAction? action, String from = ''}) async {
    final old = id == null ? null : byId(id);
    if (old != null) return old;
    if (id != null) froms[id] = from;
    final s = _now().millisecondsSinceEpoch ~/ 1000;
    final t = Todo(id: id ?? 'td-${++_n}', title: d.title, due: d.due == null ? null : d.due!.millisecondsSinceEpoch ~/ 1000, state: ETodoState.open, createdAt: s, updatedAt: s, src: src, action: action);
    all.add(t);
    return t;
  }

  void _up(String id, Todo Function(Todo t) f) {
    final i = all.indexWhere((t) => t.id == id);
    if (i >= 0) all[i] = f(all[i]);
  }

  @override
  Future<void> edit(String id, TodoDraft d) async => _up(
    id,
    (t) => Todo(
      id: t.id,
      title: d.title,
      note: d.note.isEmpty ? null : d.note,
      due: d.due == null ? null : d.due!.millisecondsSinceEpoch ~/ 1000,
      allDay: d.allDay ? true : null,
      remindAt: d.remindAt == null ? null : d.remindAt!.millisecondsSinceEpoch ~/ 1000,
      state: t.state,
      createdAt: t.createdAt,
      updatedAt: _now().millisecondsSinceEpoch ~/ 1000,
      src: t.src,
      action: t.action,
      pri: d.important ? 1 : null,
      repeat: d.repeat == ERepeat.none ? null : d.repeat,
    ),
  );
  @override
  Future<void> setDone(String id, bool done) async => _up(id, (t) => t.copyWith(state: done ? ETodoState.done : ETodoState.open));
  @override
  Future<void> later(String id, DateTime at) async => _up(id, (t) => t.copyWith(snoozeUntil: at.millisecondsSinceEpoch ~/ 1000));
  @override
  Future<void> remove(String id) async => all.removeWhere((t) => t.id == id);
}

class FakeRecords implements RecordPort {
  @override
  LiveRec? live;
  final saved = <({RecItem rec, String body, List<String> facts})>[];
  final notes = <(String, Duration, String)>[];
  @override
  Future<void> start({String? title, String? eventId}) async => live = LiveRec('r261126-1400-0001', title: title ?? '');
  @override
  Future<void> stop() async => live = null;
  @override
  Future<void> note(String recId, Duration at, String text) async => notes.add((recId, at, text));
  @override
  Future<void> save(RecItem r, {String body = '', List<String> facts = const []}) async => saved.add((rec: r, body: body, facts: facts));

  /// 删过的编号，按先后。
  final removed = <String>[];
  @override
  Future<void> remove(String id) async {
    removed.add(id);
    saved.removeWhere((s) => s.rec.id == id);
  }
}

class FakeTalk implements TalkPort {
  final said = <({String text, String head, ClipButton? link})>[];
  final spoken = <String>[];
  @override
  Future<void> say(String text, {String head = '', ClipButton? link}) async => said.add((text: text, head: head, link: link));
  @override
  Future<void> speak(String text) async => spoken.add(text);
}

class FakeCalls implements CallPort {
  @override
  bool busy = false;
  final back = <String>[];
  @override
  Future<EActSt> callback(String ref) async {
    back.add(ref);
    return EActSt.handedOff;
  }
}

/* ================= 凑成一套 ================= */

/// 一个全是假货的世界。[real] 里列出的端口留空，由测试装上真模块（端口只能装一次）。
class FakeWorld {
  FakeWorld({DateTime? at, Set<String> real = const {}}) : _t0 = at ?? DateTime(2026, 11, 26, 14) {
    _base = clock.now();
    host = FakeHost(now);
    k = Kernel(host: host, hub: hub, store: store);
    k.clip = bus;
    if (!real.contains('trace')) k.trace = trace;
    if (!real.contains('cloud')) k.cloud = cloud;
    if (!real.contains('agenda')) k.agenda = agenda;
    if (!real.contains('cards')) k.cards = cards;
    if (!real.contains('today')) k.today = today;
    if (!real.contains('acts')) k.acts = acts;
    if (!real.contains('ride')) k.ride = trip;
    if (!real.contains('price')) k.price = trip;
    if (!real.contains('todos')) k.todos = todos;
    if (!real.contains('records')) k.records = records;
    if (!real.contains('talk')) k.talk = talk;
    if (!real.contains('calls')) k.calls = calls;
  }

  final DateTime _t0;
  late final DateTime _base;

  /// 在 fakeAsync 里会跟着快进（package:clock 由 fake_async 带入）。
  DateTime now() => _t0.add(clock.now().difference(_base)).add(skew);

  /// 人为把手机时间往前往后拨。
  Duration skew = Duration.zero;

  late final FakeHost host;
  late final Kernel k;
  final hub = FakeHub();
  final store = MemStore();
  final bus = FakeBus();
  final trace = FakeTrace();
  late final cloud = FakeCloud(now);
  final agenda = FakeAgenda();
  final cards = FakeCards();
  final today = FakeToday();
  final acts = FakeActs();
  final trip = FakeTrip();
  late final todos = FakeTodos(now);
  final records = FakeRecords();
  final talk = FakeTalk();
  final calls = FakeCalls();
}

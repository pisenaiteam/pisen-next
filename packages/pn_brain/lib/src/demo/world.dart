/// 演示各块共用的底子：现在几点、定时器、按时间走的流程、横幅、导出的文件。
///
/// 演示的数据都是编的，只放在内存里，退出就没了，不碰用户真正的数据。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';

import '../api.dart';
import '../ids.dart';
import '../live.dart';
import 'account.dart';
import 'agenda.dart';
import 'badge.dart';
import 'calls.dart';
import 'clip.dart';
import 'connect.dart';
import 'diag.dart';
import 'files.dart';
import 'ota.dart';
import 'plan.dart';
import 'prefs.dart';
import 'records.dart';
import 'scene.dart';
import 'talk.dart';
import 'today.dart';
import 'todos.dart';

/// 横幅停多久。原型没写，取读完两行字的时间，待样机定。
const Duration kBannerShow = Duration(seconds: 4);

/* 装作在忙多久。没有真的东西可量，只为让人看清「正在…」那一下，待样机定。 */

/// 手机本机的，或者蓝牙上问一句就回的。
const Duration kQuick = Duration(milliseconds: 300);

/// 走一次网络的。
const Duration kOverNet = Duration(milliseconds: 600);

/// 要算一会儿，或者传一份东西的。
const Duration kSlow = Duration(milliseconds: 900);

/// 没连着的场景里，上一次连着是多久以前。
const Duration kLastSeen = Duration(hours: 2, minutes: 10);

const BrainError kNoNet = BrainError('手机连不上网。连上网再试一次。', fix: Fix.retry, code: 'offline');

/// 文件名留这么长。手机的文件系统上限是 255 字节，要给后缀和系统自己加的序号留地方。
const int _kNameBytes = 120;

Duration ms(int v) => Duration(milliseconds: v);

final class DemoWorld {
  DemoWorld(this.scene, this.now) : plan = DemoPlan(now()) {
    account = DemoAccount(this);
    prefs = DemoPrefs(this);
    connect = DemoConnect(this);
    clip = DemoClip(this);
    files = DemoFiles(this);
    records = DemoRecords(this);
    todos = DemoTodos(this);
    agenda = DemoAgenda(this);
    badge = DemoBadge(this);
    calls = DemoCalls(this);
    today = DemoToday(this);
    talk = DemoTalk(this);
    ota = DemoOta(this);
    diag = DemoDiag(this);
    // 存储用量按记录算，名下有哪台背夹看背夹的状态，都要等它们建好了才有数。
    files.publish();
    account.publish();
  }

  final DemoScene scene;

  /// 截图时可以固定不走，所以演示里的计时一律数定时器跳了几下，不用两个时刻相减。
  final DateTime Function() now;
  final DemoPlan plan;

  // 先建的不能在构造函数里用后建的。
  late final DemoAccount account;
  late final DemoPrefs prefs;
  late final DemoConnect connect;
  late final DemoClip clip;
  late final DemoFiles files;
  late final DemoRecords records;
  late final DemoTodos todos;
  late final DemoAgenda agenda;
  late final DemoBadge badge;
  late final DemoCalls calls;
  late final DemoToday today;
  late final DemoTalk talk;
  late final DemoOta ota;
  late final DemoDiag diag;

  bool get online => scene != DemoScene.offline;

  /// 场景一开始有没有数据。空场景里后来绑上背夹、接上服务，也不会凭空冒出记录。
  bool get seeded => scene.hasClip;

  void needNet() {
    if (!online) throw kNoNet;
  }

  final Cell<AppBanner?> banner = Cell(null);
  Timer? _bannerOff;

  void say(String title, String text, {Level level = Level.plain, String? route}) {
    banner.value = AppBanner(title, text, level: level, route: route);
    cancel(_bannerOff);
    _bannerOff = after(kBannerShow, () => banner.value = null);
  }

  /* ---------------- 时间 ---------------- */

  final _timers = <Timer>{};
  final _waits = <Completer<void>>{};
  final _flows = <DemoFlow<Object?>>{};
  bool _closed = false;

  /// 过 [d] 跑一次。演示已经退出就不再排。
  Timer? after(Duration d, void Function() f) {
    if (_closed) return null;
    late final Timer t;
    t = Timer(d, () {
      _timers.remove(t);
      f();
    });
    _timers.add(t);
    return t;
  }

  /// 每隔 [d] 跑一次，[f] 返回 false 就停。
  Timer? every(Duration d, bool Function() f) {
    if (_closed) return null;
    final t = Timer.periodic(d, (t) {
      if (!f()) cancel(t);
    });
    _timers.add(t);
    return t;
  }

  void cancel(Timer? t) {
    t?.cancel();
    _timers.remove(t);
  }

  /// 装作在忙。演示退出时立刻返回，不让调用的人一直等。
  Future<void> pause(Duration d) {
    if (_closed) return Future.value();
    final c = Completer<void>();
    _waits.add(c);
    after(d, () {
      // 清空的时候已经叫停了的，不用再叫。
      if (_waits.remove(c)) c.complete();
    });
    return c.future;
  }

  /// 清空手机数据时，办到一半的都停在这儿。让它们接着办，刚清掉的就又冒出来了。
  void dropWaits() {
    final waits = _waits.toList();
    _waits.clear();
    for (final c in waits) {
      c.completeError(const BrainError('手机上的数据刚清空，这件事没有办。要办就再来一次。', code: 'erased'));
    }
  }

  /// 一条按时间往下走的流程，见 [DemoFlow]。
  Stream<T> flow<T>(void Function(DemoFlow<T> f) script) {
    final f = DemoFlow<T>._(this, script);
    _flows.add(f);
    return f._c.stream;
  }

  /* ---------------- 导出的文件 ---------------- */

  Directory? _dir;

  /// 写一个临时文件，返回路径。[ext] 不带点。
  /// 用同步写法：快进时钟的测试里，异步读写永远等不到结果。
  String write(String name, String ext, String text) {
    // 正等着写的时候退出了演示：目录已经删掉，不再冒出一个没人收的。
    if (_closed) throw const BrainError('演示已经退出了。', code: 'closed');
    final dir = _dir ??= Directory.systemTemp.createTempSync('pisen-demo-');
    final safe = cut(name.replaceAll(RegExp(r'[\\/:*?"<>|]'), ' '), _kNameBytes);
    final file = File('${dir.path}/${safe.isEmpty ? '演示' : safe}.$ext')..writeAsBytesSync(utf8.encode(text));
    return file.path;
  }

  Future<void> close() async {
    if (_closed) return;
    _closed = true;
    for (final t in _timers) {
      t.cancel();
    }
    _timers.clear();
    for (final c in _waits.toList()) {
      c.complete();
    }
    _waits.clear();
    for (final f in _flows.toList()) {
      f.stop();
    }
    final dir = _dir;
    if (dir != null && dir.existsSync()) dir.deleteSync(recursive: true);
    await banner.close();
  }
}

/// 一条按时间往下走的流程。取消订阅 = 放弃：停在原地，后面的事不再发生。
final class DemoFlow<T> {
  DemoFlow._(this._w, void Function(DemoFlow<T> f) script) {
    // 演示已经退出的，一订阅就结束，不让人一直等。
    _c = StreamController<T>(onListen: () => _w._closed ? stop() : script(this), onCancel: stop);
  }

  final DemoWorld _w;
  late final StreamController<T> _c;
  final _timers = <Timer?>[];
  var _at = Duration.zero;

  /// 走完了或者放弃了，都要做的收尾。
  void Function()? onStop;

  void add(T v) {
    if (!_c.isClosed) _c.add(v);
  }

  /// 上一步之后再过 [gap]。
  void then(Duration gap, void Function() f) {
    _at += gap;
    _timers.add(_w.after(_at, f));
  }

  /// 给出最后一个值，流程到此为止。
  void end(T last) {
    add(last);
    stop();
  }

  void stop() {
    _timers.forEach(_w.cancel);
    _timers.clear();
    _w._flows.remove(this);
    unawaited(_c.close());
    // 走完以后订阅的那一头还会再来叫一次。
    final f = onStop;
    onStop = null;
    f?.call();
  }
}

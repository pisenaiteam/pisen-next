/// 和背夹的一切往来都从这里走：找到它、连上、互相证明身份、收发、断了再连、绑定和解绑。
///
/// 各管一摊，都在同目录：
/// - dialer 连接的状态机，binder 绑定和解绑，saved 存盘；
/// - line 一条线路从连上到断开，pushes 推送分给谁，ops 慢操作的结果；
/// - settings 设置，clock_sync 对时，wifi，adverts 扫描；
/// - voice 声音，files 文件，lan 局域网直连；
/// - words 状态表和文案，errors 错误怎么说，consts 全部时限和门限。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;

import '../api.dart';
import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'adverts.dart';
import 'binder.dart';
import 'clock_sync.dart';
import 'consts.dart';
import 'core.dart';
import 'dialer.dart';
import 'files.dart';
import 'line.dart';
import 'settings.dart';
import 'voice.dart';
import 'wifi.dart';
import 'words.dart';

class LinkModule extends BrainModule implements ClipBus, ClipApi {
  /// [nowMs]：单调时钟，只有测试要换。
  LinkModule(super.k, {int Function()? nowMs}) : _core = LinkCore(k, nowMs ?? _mono()) {
    _core.changed = _publish;
    _binder = Binder(_core, _dialer, _adverts);
    _dialer
      ..binder = _binder
      ..onReady(10, (_) => _setClock())
      ..onReady(20, (revs) => _settings.sync(revs.set))
      ..onReady(90, (_) => _wifi.sync())
      ..onReady(90, (_) => _binder.report());
  }

  /// 不用 package:clock 的秒表：那个是拿系统时间减出来的，用户改时间它会跟着跳。
  static int Function() _mono() {
    final sw = Stopwatch()..start();
    return () => sw.elapsedMilliseconds;
  }

  final LinkCore _core;
  late final Adverts _adverts = Adverts(_core);
  late final Dialer _dialer = Dialer(_core, _adverts, own: _own, onDown: _wifi.lost);
  late final Binder _binder;
  late final SettingsSync _settings = SettingsSync(_core);
  late final ClockSync _clock = ClockSync(_core);
  late final WifiRoom _wifi = WifiRoom(_core);
  late final FileRoom _files = FileRoom(_core);

  final Cell<ClipView> _view = Cell(const ClipView());
  Timer? _beat, _again;

  @override
  Future<void> start() async {
    try {
      await _core.book.load();
    } on Object {
      // 别让界面说「还没有背夹」：读不出来不等于没有
      _view.value = const ClipView(
        phase: ClipPhase.connecting,
        title: '正在连接',
        hint: '手机重启后还没解锁过。解锁一次，背夹会自己连上。',
      );
      _again = Timer(kLoadAgain, start);
      return;
    }
    _settings.refresh();
    _wifi.refresh();
    _clock.start();
    _binder.start();
    _dialer.start();
    _publish();
  }

  @override
  Future<void> stop() async {
    await _binder.stop();
    _dialer.stop();
    _clock.stop();
    _again?.cancel();
    _beat?.cancel();
    _files.dropAll();
  }

  /// 解绑就是这里办的，自己那一份在办完时已经清了，这里只收尾没传完的文件。
  @override
  Future<void> unbound() async => _files.dropAll();

  @override
  Future<void> wipe() async {
    await _binder.quit();
    _dialer.pause();
    _files.dropAll();
    _core.busy.clear();
    _busyChanged();
    try {
      await _core.book.wipe();
    } finally {
      _settings.refresh();
      _wifi.lost();
      _dialer.resume();
    }
  }

  /* ================= 推送 ================= */

  /// 归 link 管的先自己处理。返回 true = 别的模块不听也不算没人要。
  Future<bool> _own(Line l, ClipPush p) async {
    switch (p) {
      case PushState():
        await _state(l, p);
      case PushSettingsChg():
        await _settings.changed(p);
      case PushTimeReq():
        // 它不等应答；没对成它过一会儿会再要
        await _clock.send().then((_) {}, onError: (Object _) {});
      case PushRejectEvt():
        _core.book
          ..strangers = p.n
          ..strangersAt = toSec(k.now());
        await _core.book.saveSoft();
        _publish();
      case PushResetNotify():
        await _binder.resetNotify(l, p.ended);
      case PushOpDone():
        _core.ops.done(p);
      case PushWifiEvt():
        _wifi.event(p);
      case PushPlayEvt() || PushXferAck() || PushXferEnd() || PushAiEnd():
        // 协议包已经用掉了
        break;
      default:
        return false;
    }
    return true;
  }

  Future<void> _state(Line l, PushState p) async {
    final b = _core.book;
    b
      ..state = p.batt < 0 || p.batt > 100 ? p.copyWith(batt: p.batt.clamp(0, 100)) : p
      ..stateAt = toSec(k.now());
    b.ancs.value = p.ancs;
    if (!l.stated) {
      l.stated = true;
      k.trace(TraceName.sessState);
    }
    _wifi.net(p.net);
    await b.saveSoft();
  }

  Future<void> _setClock() async {
    try {
      await _clock.send();
      k.trace(TraceName.sessTime);
    } on BrainError catch (e) {
      k.trace(TraceName.sessTime, ok: false, s: e.code);
      rethrow;
    }
  }

  /* ================= 给界面 ================= */

  void _publish() {
    final b = _core.book, now = k.now();
    if (!b.loaded) return;
    final f = Facts(
      bound: b.cur != null && !b.unbinding,
      resuming: b.cur == null && b.next != null,
      unbinding: b.unbinding,
      reset: b.reset != null,
      locked: b.reset?.locked ?? false,
      radio: _dialer.radio,
      locationOff: _adverts.locationOff,
      wire: _dialer.wire,
      stuck: _dialer.stuck,
      appOld: _dialer.appOld,
      rebooting: _dialer.rebooting,
      turnedOff: _dialer.turnedOff,
      cloud: k.cloud.on,
      iphone: _core.iphone,
      ancs: b.ancs.value,
      acct: b.acct,
      phone: k.host.phoneModel,
      state: b.state,
    );
    final (title, hint, fix) = f.words;
    final fresh = toSec(now) - b.strangersAt < kStrangerKeep.inSeconds;
    _view.value = ClipView(
      phase: f.phase,
      deviceId: f.phase == ClipPhase.none ? null : b.deviceId,
      title: title,
      hint: hint,
      fix: fix,
      state: b.state,
      stateAt: b.state == null ? null : fromSec(b.stateAt),
      line: _core.line?.client.link.kind,
      account: f.accountLayer,
      pairing: f.pairingLayer,
      notify: f.notifyLayer,
      strangers: fresh ? b.strangers : 0,
    );
    _settings.refresh();
    _wifi.refresh();
  }

  @override
  Live<ClipView> get view => _view;
  @override
  Live<ClipSettings> get settings => _settings.cell;
  @override
  Live<WifiView> get wifi => _wifi.cell;

  @override
  Stream<List<ClipAdv>> scan() => _adverts.list();

  /// 码是背夹屏幕和包装盒上的短网址，末尾是设备编号；直接给编号也认。
  static final RegExp _code = RegExp(r'(?:^|/)(PSN-([0-9A-F]{4})-[0-9A-F]{4})/?$', caseSensitive: false);

  @override
  Future<ClipAdv?> findByCode(String qr) async {
    final m = qr.length > kQrMax ? null : _code.firstMatch(qr.trim().split(RegExp('[?#]')).first);
    if (m == null) throw const BrainError('这不是 PISEN 背夹上的码。扫背夹屏幕或包装盒上的那一个。', code: 'bad_qr');
    _dialer.needRadio();
    final tail = m[2]!.toUpperCase();
    final a = await _adverts.find((a) => a.tail == tail, kFindByCode);
    if (a != null) _adverts.expected[a.remoteId] = m[1]!.toUpperCase();
    return a;
  }

  @override
  Stream<BindProgress> bind(ClipAdv adv) => _binder.bind(adv);
  @override
  Stream<BindProgress> swapHere() => _binder.swapHere();
  @override
  Stream<BindProgress> repair() => _binder.repair();
  @override
  Stream<UnbindProgress> unbind() => _binder.unbind();
  @override
  Future<void> answerReset(ResetAnswer a) => _binder.answerReset(a);
  @override
  Future<void> reconnect() => _dialer.reconnect();
  @override
  Future<void> openBluetoothSettings() => k.host.links.openBluetoothSettings();

  /// 背夹最多响 30 秒，到时自己停（docs/02a 的 locate），手机不用管。
  @override
  Future<void> locate(bool on) async {
    _core.need();
    await call(LocateReq(on: on));
  }

  @override
  Future<void> power({required bool reboot}) async {
    _core.need();
    await call(PowerReq(do_: reboot ? 'reboot' : 'off'));
  }

  @override
  Future<void> setSettings(ClipSettings patch) => _settings.set(patch);
  @override
  Future<void> scanWifi() => _wifi.scan();
  @override
  Future<void> setWifi(String ssid, {String? password, bool hidden = false}) =>
      _wifi.set(ssid, password: password, hidden: hidden);
  @override
  Future<void> removeWifi(String ssid) => _wifi.remove(ssid);

  /* ================= 给别的模块 ================= */

  @override
  Live<bool> get ready => _core.ready;
  @override
  PushState? get state => _core.book.state;
  @override
  bool has(String cap) => _core.book.caps.contains(cap);

  @override
  Future<R> call<R>(ClipRequest<R> r) async {
    final rsp = await _core.call(r);
    // 接下来它会自己断开，界面上说「正在重启」，别说「没连上」
    if (r is PowerReq) _dialer.expectGone(reboot: (r as PowerReq).do_ == 'reboot');
    if (r is OtaApplyReq) _dialer.expectGone(reboot: true);
    return rsp;
  }

  @override
  void on<T extends ClipPush>(Future<void> Function(T p) fn) => _core.desk.on<T>(fn);
  @override
  void onReady(int order, Future<void> Function(ClipRevs revs) sync) => _dialer.onReady(order, sync);

  @override
  Heard hear(int stream) => _core.line?.voices.hear(stream) ?? VoiceBox.nothing;

  @override
  Future<void> play(EPlayKind kind, Stream<Uint8List> packets, {String? text, CancelToken? cancel}) async {
    final l = _core.line;
    if (!_core.ready.value || l == null) throw BrainError.noClip;
    return l.voices.play(kind, packets, text: text, cancel: cancel);
  }

  @override
  Future<String> opDone(int opId, {Duration timeout = const Duration(minutes: 5)}) =>
      _core.ops.wait(opId, timeout);

  @override
  Future<Uint8List> fetch(
    EXferSrc src,
    String id,
    String file, {
    bool auto = false,
    void Function(int done, int total)? onProgress,
    CancelToken? cancel,
  }) => _files.fetch(src, id, file, auto: auto, onProgress: onProgress, cancel: cancel);

  @override
  Future<void> sendFile(
    int xfer,
    int off,
    Uint8List data, {
    void Function(int done)? onProgress,
    CancelToken? cancel,
  }) => _files.send(xfer, off, data, onProgress: onProgress, cancel: cancel);

  @override
  void busy(String who, bool on) {
    on ? _core.busy.add(who) : _core.busy.remove(who);
    _busyChanged();
  }

  /// 办长活时隔一会儿问一声：半死的连接系统要很久才发现，早点断开才能早点接上。
  void _busyChanged() {
    if (_core.busy.isEmpty) {
      _beat?.cancel();
      _beat = null;
      return;
    }
    _beat ??= Timer.periodic(kBusyBeat, (_) async {
      final l = _core.line;
      if (l == null) return;
      try {
        await l.client.request(const StateGetReq(), urgent: true);
      } on ClipError catch (e) {
        if (e.kind == ClipErrKind.timeout) await l.close();
      }
    });
  }
}

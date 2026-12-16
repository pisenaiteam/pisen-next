/// 蓝牙线路：一次读写就是一帧。通道和特征值的对应见 docs/02-协议.md 第 1 节。
library;

import 'dart:async';
import 'dart:collection';
import 'dart:io';
import 'dart:math' as math;
import 'dart:typed_data';

import 'package:flutter/services.dart' show PlatformException;
import 'package:flutter_blue_plus/flutter_blue_plus.dart';
import 'package:pn_protocol/pn_protocol.dart';

import 'adv.dart';

/// [LinkClosed.reason] 和 [LinkState.reason] 会出现的值。
abstract final class BleWhy {
  /// 我们自己关的。
  static const closed = 'closed';

  /// 规定时间内没连上，或连上后问不出服务。
  static const timeout = 'timeout';
  static const radioOff = 'radio_off';
  static const unauthorized = 'unauthorized';

  /// 安卓 10、11 扫描时要开着系统的定位服务。
  static const locationOff = 'location_off';

  /// 手机里的旧配对和背夹对不上，要用户到系统蓝牙设置里「忽略此设备」。
  static const staleBond = 'stale_bond';

  /// 连上了，但不是背夹（没有我们的服务）。
  static const notClip = 'not_clip';

  /// 写不动了：系统缓冲一直满，或对方一直不应答。
  static const stuck = 'stuck';

  /// 断开，后面跟系统给的编号，如 `lost:19`。
  static const lost = 'lost';
}

const Map<int, String> _uuids = {
  Chan.devInfo: '5b793fc5-279b-451e-9f84-a4291d745151',
  Chan.signedCmd: '5b793fc6-279b-451e-9f84-a4291d745151',
  Chan.bindReq: '5b793fc7-279b-451e-9f84-a4291d745151',
  Chan.bindEvt: '5b793fc8-279b-451e-9f84-a4291d745151',
  Chan.bindState: '5b793fc9-279b-451e-9f84-a4291d745151',
  Chan.ctlRx: 'f96b58de-c6a0-46cf-9be8-b2db56bf9c65',
  Chan.ctlTx: 'f96b58df-c6a0-46cf-9be8-b2db56bf9c65',
  Chan.bulkRx: 'f96b58e0-c6a0-46cf-9be8-b2db56bf9c65',
  Chan.bulkTx: 'f96b58e1-c6a0-46cf-9be8-b2db56bf9c65',
};

/// 没加密时只有这三个能用，其余的要先 [BleLink.secure]。
const Set<int> _open = {Chan.devInfo, Chan.signedCmd, Chan.bindEvt};

class _Job {
  _Job(this.chan, this.bytes, this.response);
  final int chan;
  final Uint8List bytes;
  final bool response;
  final done = Completer<void>();
}

class BleLink implements ClipLink {
  /// 建好以后调 [connect]。连接期间也能 [close]，等着的连接会跟着取消。
  BleLink(String remoteId) : _dev = BluetoothDevice.fromId(remoteId);

  /// 超过这么久的 [connect] 改用系统的挂起式连接：交给系统等，App 在后台、被挂起也有效，
  /// 背夹回到身边时由系统叫醒我们。短的用直连，快，但只适合前台。
  static const Duration hangOver = Duration(seconds: 35);

  /// 等用户在两边比对六位数。背夹自己 30 秒超时（docs/02 §5.5），手机多等一会儿，好拿到它的结果。
  static const int pairSeconds = 45;

  /// 一帧被系统顶回来以后，最多等这么久。
  static const Duration stuckLimit = Duration(seconds: 5);

  final BluetoothDevice _dev;
  final _chars = <int, BluetoothCharacteristic>{};
  final _subs = <StreamSubscription<Object?>>[];
  final _states = StreamController<LinkState>.broadcast();

  // 不用广播流：上层还没来得及听，背夹就可能已经推了东西。
  final _frames = StreamController<LinkFrame>();

  // 控制和大数据各排一队。传文件、放语音时，按键结果不能排在几十帧数据后面。
  final _ctl = Queue<_Job>();
  final _bulk = Queue<_Job>();
  bool _pumping = false;

  // 连接还没成时被 close() 叫停。
  final _abort = Completer<void>();

  /// 诊断页用：收发帧数，和因为系统缓冲满而重试的次数。
  int txFrames = 0, rxFrames = 0, retries = 0;

  LinkState _state = const LinkState(LinkPhase.connecting);

  String get remoteId => _dev.remoteId.str;

  @override
  LineKind get kind => LineKind.ble;

  @override
  LinkState get state => _state;

  @override
  Stream<LinkState> get states => _states.stream;

  @override
  Stream<LinkFrame> get frames => _frames.stream;

  /// 蓝牙规定一个特征值最多 512 字节，MTU 再大也只能到这里。
  @override
  int get maxFrame => math.min(_dev.mtuNow - 3, 512);

  bool get _down => _state.phase == LinkPhase.down;

  /// 连上并问清楚服务才返回。失败抛 [LinkClosed]，原因见 [BleWhy]。
  Future<void> connect(Duration timeout) async {
    try {
      await _hook(timeout);
      await _setUp().timeout(const Duration(seconds: 25));
    } catch (e) {
      if (!_down) await _end(_reason(e));
      throw LinkClosed(_state.reason);
    }
  }

  Future<void> _hook(Duration timeout) async {
    if (timeout <= hangOver) {
      // 插件自己的超时只管「等连接事件」；安卓偶尔整个调用不返回，外面再套一层。
      await _dev.connect(timeout: timeout, mtu: null).timeout(timeout + const Duration(seconds: 5));
    } else {
      final up = _dev.connectionState.firstWhere((s) => s == BluetoothConnectionState.connected);
      await _dev.connect(autoConnect: true, mtu: null);
      await Future.any<void>([up, _abort.future]).timeout(timeout);
    }
    if (_down) throw LinkClosed(_state.reason);
    _subs.add(
      _dev.connectionState.listen((s) {
        if (s == BluetoothConnectionState.disconnected) unawaited(_end(_lostReason(_dev.disconnectReason)));
      }),
    );
  }

  Future<void> _setUp() async {
    if (Platform.isAndroid) {
      try {
        await _dev.requestMtu(517);
      } on FlutterBluePlusException {
        // 谈不成就用默认的 23，照样能用，只是慢。
      }
    }
    if (!await _findChars()) {
      // 固件升级后特征变了，安卓可能还拿着旧的缓存。
      if (!Platform.isAndroid) throw const LinkClosed(BleWhy.notClip);
      await _dev.clearGattCache();
      if (!await _findChars()) throw const LinkClosed(BleWhy.notClip);
    }
    for (final chan in const [Chan.bindEvt, Chan.bindState, Chan.ctlTx, Chan.bulkTx]) {
      _subs.add(_chars[chan]!.onValueReceived.listen((v) => _onValue(chan, v)));
    }
    await _chars[Chan.bindEvt]!.setNotifyValue(true);
    if (_down) throw LinkClosed(_state.reason);
    _set(const LinkState(LinkPhase.up));
  }

  Future<bool> _findChars() async {
    _chars.clear();
    for (final s in await _dev.discoverServices()) {
      if (s.uuid.str128 != kBindService && s.uuid.str128 != kDataService) continue;
      for (final c in s.characteristics) {
        for (final e in _uuids.entries) {
          if (e.value == c.uuid.str128) _chars[e.key] = c;
        }
      }
    }
    return _chars.length == _uuids.length;
  }

  void _onValue(int chan, List<int> v) {
    // 插件把「读的结果」和「通知」放在同一个流里。读到的是纯 JSON（`{` 开头），由 read() 交出去。
    if (v.isEmpty || (chan == Chan.bindState && v[0] == 0x7B) || _frames.isClosed) return;
    rxFrames++;
    _frames.add(LinkFrame(chan, v is Uint8List ? v : Uint8List.fromList(v)));
  }

  @override
  Future<Uint8List> read(int chan) async {
    if (chan != Chan.devInfo && chan != Chan.bindState) throw ArgumentError('通道 $chan 不能读');
    _check(chan);
    for (var i = 0; i < 4; i++) {
      final List<int> v;
      try {
        v = await _chars[chan]!.read();
      } catch (e) {
        throw await _broken(e);
      }
      // 等读的结果时恰好来了一条通知，插件会把通知当成结果。通知已经从 frames 送出去了，重读一次。
      if (v.isNotEmpty && v[0] == 0x7B) return Uint8List.fromList(v);
    }
    throw const FormatException('读到的不是 JSON');
  }

  @override
  Future<void> send(int chan, Uint8List frame, {bool withResponse = true}) {
    if (chan != Chan.signedCmd && chan != Chan.bindReq && chan != Chan.ctlRx && chan != Chan.bulkRx) {
      throw ArgumentError('通道 $chan 不能写');
    }
    _check(chan);
    if (frame.length > maxFrame) throw ArgumentError('一帧 ${frame.length} 字节，超过 $maxFrame');
    // bulk_rx 只支持不要应答的写，其余的只支持要应答的写（docs/02 §1），不跟着参数走。
    final bulk = chan == Chan.bulkRx;
    final job = _Job(chan, frame, !bulk);
    (bulk ? _bulk : _ctl).add(job);
    unawaited(_pump());
    return job.done.future;
  }

  Future<void> _pump() async {
    if (_pumping) return;
    _pumping = true;
    while (!_down && (_ctl.isNotEmpty || _bulk.isNotEmpty)) {
      final job = (_ctl.isNotEmpty ? _ctl : _bulk).removeFirst();
      try {
        await _write(job);
        txFrames++;
        job.done.complete();
      } catch (e) {
        job.done.completeError(await _broken(e));
      }
    }
    _pumping = false;
  }

  Future<void> _write(_Job job) async {
    var waited = Duration.zero;
    var wait = const Duration(milliseconds: 8);
    while (true) {
      try {
        return await _chars[job.chan]!.write(job.bytes, withoutResponse: !job.response);
      } catch (e) {
        if (_down || !_isBusy(e)) rethrow;
        if (waited >= stuckLimit) throw const LinkClosed(BleWhy.stuck);
        retries++;
        await Future<void>.delayed(wait);
        waited += wait;
        if (wait < const Duration(milliseconds: 250)) wait *= 2;
      }
    }
  }

  /// 系统缓冲满：苹果端插件直接报「要慢一点」；安卓是 201（上一笔没写完）或对方回 17（资源不够）。
  static bool _isBusy(Object e) {
    if (e is! FlutterBluePlusException && e is! PlatformException) return false;
    if (e is FlutterBluePlusException && e.platform == ErrorPlatform.android && e.code == 17) return true;
    final s = '$e';
    return const ['slow down', 'BUSY', 'INSUFFICIENT_RESOURCES', 'returned false'].any(s.contains);
  }

  @override
  Future<bool> secure({void Function(int code)? onNumber}) async {
    _check(Chan.signedCmd);
    if (_state.encrypted) return true;
    // 六位数由手机系统自己弹窗显示，App 拿不到，所以 [onNumber] 在手机上不回调。
    try {
      if (Platform.isAndroid && await _dev.bondState.first != BluetoothBondState.bonded) {
        await _dev.createBond(timeout: pairSeconds);
      }
      // 苹果没有「发起配对」的接口，读一个要加密的特征值，系统就会弹窗。
      await _chars[Chan.bindState]!.read(timeout: pairSeconds);
      for (final chan in const [Chan.bindState, Chan.ctlTx, Chan.bulkTx]) {
        await _chars[chan]!.setNotifyValue(true, timeout: pairSeconds);
      }
    } catch (e) {
      final why = _reason(e);
      if (_down || why == BleWhy.staleBond || why == BleWhy.radioOff) throw await _broken(e);
      return false;
    }
    if (_down) throw LinkClosed(_state.reason);
    _set(const LinkState(LinkPhase.up, encrypted: true, bonded: true));
    return true;
  }

  @override
  Future<void> close() => _end(BleWhy.closed);

  void _check(int chan) {
    if (_state.phase != LinkPhase.up) throw LinkClosed(_state.reason);
    if (!_open.contains(chan) && !_state.encrypted) throw StateError('通道 $chan 要先 secure()');
  }

  /// 读写出错以后怎么报。断线、写不动、没人应答都归成 [LinkClosed]；
  /// 对方明确拒绝某一笔（比如权限不够）时连接还在，原样抛出去。
  Future<Object> _broken(Object e) async {
    if (_down) return LinkClosed(_state.reason);
    final why = _reason(e);
    if (why == null) return e;
    await _end(why);
    return LinkClosed(why);
  }

  /// 收尾。对方先断的也要让系统放手：插件会替挂起式的连接自己偷偷重连，安卓还一直占着一份连接。
  /// 要不要重连由上层定，它会另外建一条。
  Future<void> _end(String? why) async {
    if (!_down) {
      _set(LinkState(LinkPhase.down, reason: why ?? BleWhy.lost));
      for (final job in [..._ctl, ..._bulk]) {
        job.done.completeError(LinkClosed(_state.reason));
      }
      _ctl.clear();
      _bulk.clear();
      for (final s in _subs) {
        unawaited(s.cancel());
      }
      unawaited(_frames.close());
      unawaited(_states.close());
      _abort.complete();
    }
    try {
      // 不排队：前面可能卡着一笔没人应答的读写。
      await _dev.disconnect(queue: false, timeout: 5);
    } catch (_) {
      // 蓝牙关了、系统已经断了，都算断开。
    }
  }

  void _set(LinkState s) {
    _state = s;
    _states.add(s);
  }

  static String _lostReason(DisconnectReason? r) {
    final code = r?.code;
    // 苹果 CBError：14 对方删了配对。安卓是 HCI 状态码：5 认证失败、6 钥匙没了、61 校验不对。
    final stale = switch (r?.platform) {
      ErrorPlatform.apple => code == 14,
      ErrorPlatform.android => code == 5 || code == 6 || code == 61,
      _ => false,
    };
    return stale ? BleWhy.staleBond : '${BleWhy.lost}:${code ?? '-'}';
  }

  /// 把各种异常归成 [BleWhy]。返回 null = 连接还好好的，只是这一笔没成。
  static String? _reason(Object? e) {
    if (e is LinkClosed) return e.reason;
    if (e is TimeoutException) return BleWhy.timeout;
    if (e is PlatformException) {
      final s = '${e.message}';
      if (s.contains('Permission')) return BleWhy.unauthorized;
      if (s.contains('Bluetooth must be turned on')) return BleWhy.radioOff;
      if (s.contains('disconnected')) return BleWhy.lost;
      return null;
    }
    if (e is! FlutterBluePlusException) return null;
    if (e.platform == ErrorPlatform.fbp) {
      return switch (FbpErrorCode.values.elementAtOrNull(e.code ?? -1)) {
        FbpErrorCode.timeout => BleWhy.timeout,
        FbpErrorCode.deviceIsDisconnected || FbpErrorCode.connectionCanceled => BleWhy.lost,
        FbpErrorCode.adapterIsOff => BleWhy.radioOff,
        _ => null,
      };
    }
    if (e.function == 'connect') return _lostReason(DisconnectReason(e.platform, e.code, e.description));
    // 苹果在读写时也会直接报「对方删了配对」。
    return e.platform == ErrorPlatform.apple && e.code == 14 ? BleWhy.staleBond : null;
  }
}

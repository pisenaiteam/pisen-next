import 'dart:async';
import 'dart:collection';
import 'dart:convert';

import 'package:flutter/services.dart' show PlatformException;
import 'package:flutter_blue_plus_platform_interface/flutter_blue_plus_platform_interface.dart';
import 'package:pn_protocol/pn_protocol.dart' show Chan;

const _bind = '5b793fc4-279b-451e-9f84-a4291d745151';
const _data = 'f96b58dd-c6a0-46cf-9be8-b2db56bf9c65';

/// docs/02 第 1 节的特征表。故意照文档再抄一遍，不引用被测代码里的那份。
const Map<int, (String service, String char)> _table = {
  Chan.devInfo: (_bind, '5b793fc5-279b-451e-9f84-a4291d745151'),
  Chan.signedCmd: (_bind, '5b793fc6-279b-451e-9f84-a4291d745151'),
  Chan.bindReq: (_bind, '5b793fc7-279b-451e-9f84-a4291d745151'),
  Chan.bindEvt: (_bind, '5b793fc8-279b-451e-9f84-a4291d745151'),
  Chan.bindState: (_bind, '5b793fc9-279b-451e-9f84-a4291d745151'),
  Chan.ctlRx: (_data, 'f96b58de-c6a0-46cf-9be8-b2db56bf9c65'),
  Chan.ctlTx: (_data, 'f96b58df-c6a0-46cf-9be8-b2db56bf9c65'),
  Chan.bulkRx: (_data, 'f96b58e0-c6a0-46cf-9be8-b2db56bf9c65'),
  Chan.bulkTx: (_data, 'f96b58e1-c6a0-46cf-9be8-b2db56bf9c65'),
};

/// 一台假背夹。用例按需要改它的表现。
class FakeClip {
  FakeClip(String id) : id = DeviceIdentifier(id) {
    FakeBle.it._clips[this.id] = this;
  }
  final DeviceIdentifier id;

  /// 在不在身边。不在时连接一直挂着，变成 true 就连上。
  bool get near => _near;
  bool _near = true;
  set near(bool v) {
    _near = v;
    if (v && _wanted && !connected) _up();
  }

  bool connected = false;
  bool _wanted = false;

  /// 系统现在会不会在背夹回来时自己连上。
  bool get systemStillWaiting => _wanted;

  /// 用户会不会在配对弹窗上点同意。
  bool acceptPair = true;
  bool bonded = false;

  /// 固件没带的特征。
  Set<int> missing = {};
  int mtu = 247;

  /// 还要顶回去几次「缓冲满」。
  int busy = 0;

  /// true = 写了不回应答，等 [ack] 放行。
  bool hold = false;
  final _held = Queue<BmWriteCharacteristicRequest>();

  /// 读 bind_state 之前先插一条通知。
  List<int>? noteBeforeRead;

  /// 写到背夹的东西，按到达顺序。
  final writes = <({int chan, List<int> bytes, bool response})>[];
  final notifying = <int>{};
  int connects = 0;

  void _up() {
    connected = true;
    FakeBle.it._conn.add(
      BmConnectionStateResponse(
        remoteId: id,
        connectionState: BmConnectionStateEnum.connected,
        disconnectReasonCode: null,
        disconnectReasonString: null,
      ),
    );
    FakeBle.it._mtu.add(BmMtuChangedResponse(remoteId: id, mtu: mtu));
  }

  /// 断线。[code] 是苹果的 CBError 编号。
  void drop(int code) {
    connected = false;
    FakeBle.it._conn.add(
      BmConnectionStateResponse(
        remoteId: id,
        connectionState: BmConnectionStateEnum.disconnected,
        disconnectReasonCode: code,
        disconnectReasonString: 'test',
      ),
    );
  }

  /// 背夹推一条通知。
  void notify(int chan, List<int> bytes) => FakeBle.it._received.add(_char(chan, bytes));

  /// 放行一笔压着的写。
  void ack() => _done(_held.removeFirst());

  void _done(BmWriteCharacteristicRequest r) =>
      FakeBle.it._written.add(_char(FakeBle._chanOf(r.characteristicUuid), r.value));

  BmCharacteristicData _char(int chan, List<int> v, {int error = 0}) => BmCharacteristicData(
    remoteId: id,
    primaryServiceUuid: null,
    serviceUuid: Guid(_table[chan]!.$1),
    characteristicUuid: Guid(_table[chan]!.$2),
    instanceId: 0,
    value: v,
    success: error == 0,
    errorCode: error,
    errorString: 'test',
  );
}

/// 假的系统蓝牙，表现照着苹果端的插件来。插件只在第一次用时挂监听，所以全部用例共用这一个，
/// 每个用例换一台背夹。
final class FakeBle extends FlutterBluePlusPlatform {
  FakeBle._();
  static final FakeBle it = FakeBle._();

  final _clips = <DeviceIdentifier, FakeClip>{};
  final _adapter = StreamController<BmBluetoothAdapterState>.broadcast();
  final _conn = StreamController<BmConnectionStateResponse>.broadcast();
  final _mtu = StreamController<BmMtuChangedResponse>.broadcast();
  final _received = StreamController<BmCharacteristicData>.broadcast();
  final _written = StreamController<BmCharacteristicData>.broadcast();
  final _services = StreamController<BmDiscoverServicesResult>.broadcast();
  final _scan = StreamController<BmScanResponse>.broadcast();

  /// 订阅不等描述符写完（[setNotifyValue] 返回 false），这个流只要不结束就行。
  final _descriptors = StreamController<BmDescriptorData>.broadcast();

  BmAdapterStateEnum adapter = BmAdapterStateEnum.on;

  /// 插件被碰过几次。没授权时必须是 0。
  int touched = 0;
  bool scanning = false;
  BmSetOptionsRequest? options;
  LogLevel? logLevel;

  void setAdapter(BmAdapterStateEnum s) {
    adapter = s;
    _adapter.add(BmBluetoothAdapterState(adapterState: s));
  }

  void advertise(String id, {String name = '', List<int>? maker, List<String> services = const [_bind]}) =>
      _scan.add(
        BmScanResponse(
          success: true,
          errorCode: 0,
          errorString: '',
          advertisements: [
            BmScanAdvertisement(
              remoteId: DeviceIdentifier(id),
              platformName: name,
              advName: name,
              connectable: true,
              txPowerLevel: null,
              appearance: null,
              manufacturerData: {0xFFFF: ?maker},
              serviceData: const {},
              serviceUuids: [for (final s in services) Guid(s)],
              rssi: -50,
            ),
          ],
        ),
      );

  static int _chanOf(Guid char) => _table.entries.firstWhere((e) => e.value.$2 == char.str128).key;

  FakeClip _clip(DeviceIdentifier id) => _clips[id]!;

  @override
  Stream<BmBluetoothAdapterState> get onAdapterStateChanged => _adapter.stream;
  @override
  Stream<BmConnectionStateResponse> get onConnectionStateChanged => _conn.stream;
  @override
  Stream<BmMtuChangedResponse> get onMtuChanged => _mtu.stream;
  @override
  Stream<BmCharacteristicData> get onCharacteristicReceived => _received.stream;
  @override
  Stream<BmCharacteristicData> get onCharacteristicWritten => _written.stream;
  @override
  Stream<BmDiscoverServicesResult> get onDiscoveredServices => _services.stream;
  @override
  Stream<BmScanResponse> get onScanResponse => _scan.stream;
  @override
  Stream<BmDescriptorData> get onDescriptorWritten => _descriptors.stream;

  @override
  Future<bool> setLogLevel(BmSetLogLevelRequest request) async {
    touched++;
    logLevel = request.logLevel;
    return true;
  }

  @override
  Future<bool> setOptions(BmSetOptionsRequest request) async {
    touched++;
    options = request;
    return true;
  }

  @override
  Future<BmBluetoothAdapterState> getAdapterState(BmBluetoothAdapterStateRequest request) async {
    touched++;
    return BmBluetoothAdapterState(adapterState: adapter);
  }

  @override
  Future<bool> startScan(BmScanSettings request) async {
    touched++;
    return scanning = true;
  }

  @override
  Future<bool> stopScan(BmStopScanRequest request) async {
    scanning = false;
    return true;
  }

  @override
  Future<bool> connect(BmConnectRequest request) async {
    final c = _clip(request.remoteId);
    c.connects++;
    if (c.connected) return false;
    c._wanted = true;
    if (c.near) scheduleMicrotask(c._up);
    return true;
  }

  @override
  Future<bool> disconnect(BmDisconnectRequest request) async {
    final c = _clip(request.remoteId);
    final had = c.connected || c._wanted;
    c._wanted = false;
    if (!had) return false;
    // 23789258 是插件约定的「我们自己断开的」。
    scheduleMicrotask(() => c.drop(23789258));
    return true;
  }

  @override
  Future<bool> discoverServices(BmDiscoverServicesRequest request) async {
    final c = _clip(request.remoteId);
    final services = [
      for (final s in [_bind, _data])
        BmBluetoothService(
          remoteId: c.id,
          primaryServiceUuid: null,
          serviceUuid: Guid(s),
          characteristics: [
            for (final e in _table.entries)
              if (e.value.$1 == s && !c.missing.contains(e.key))
                BmBluetoothCharacteristic(
                  remoteId: c.id,
                  primaryServiceUuid: null,
                  serviceUuid: Guid(s),
                  characteristicUuid: Guid(e.value.$2),
                  instanceId: 0,
                  descriptors: [],
                  properties: BmCharacteristicProperties(
                    broadcast: false,
                    read: true,
                    writeWithoutResponse: true,
                    write: true,
                    notify: true,
                    indicate: false,
                    authenticatedSignedWrites: false,
                    extendedProperties: false,
                    notifyEncryptionRequired: false,
                    indicateEncryptionRequired: false,
                  ),
                ),
          ],
        ),
    ];
    scheduleMicrotask(
      () => _services.add(
        BmDiscoverServicesResult(
          remoteId: c.id,
          services: services,
          success: true,
          errorCode: 0,
          errorString: '',
        ),
      ),
    );
    return true;
  }

  @override
  Future<bool> setNotifyValue(BmSetNotifyValueRequest request) async {
    _clip(request.remoteId).notifying.add(_chanOf(request.characteristicUuid));
    return false;
  }

  @override
  Future<bool> readCharacteristic(BmReadCharacteristicRequest request) async {
    final c = _clip(request.remoteId);
    final chan = _chanOf(request.characteristicUuid);
    scheduleMicrotask(() {
      if (chan == Chan.bindState && !c.bonded) {
        if (c.acceptPair) c.bonded = true;
        // 5 = CBATTError 的「认证不够」，用户点了取消就是它。
        if (!c.bonded) return _received.add(c._char(chan, const [], error: 5));
      }
      final note = c.noteBeforeRead;
      c.noteBeforeRead = null;
      if (note != null) c.notify(chan, note);
      c.notify(chan, utf8.encode('{"v":1,"chan":$chan}'));
    });
    return true;
  }

  @override
  Future<bool> writeCharacteristic(BmWriteCharacteristicRequest request) async {
    final c = _clip(request.remoteId);
    final response = request.writeType == BmWriteType.withResponse;
    if (!response && c.busy > 0) {
      c.busy--;
      throw PlatformException(
        code: 'writeCharacteristic',
        message: 'canSendWriteWithoutResponse is false. you must slow down',
      );
    }
    c.writes.add((chan: _chanOf(request.characteristicUuid), bytes: request.value, response: response));
    if (c.hold) {
      c._held.add(request);
    } else {
      scheduleMicrotask(() => c._done(request));
    }
    return true;
  }
}

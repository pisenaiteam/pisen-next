import 'dart:async';

import 'package:pn_brain/pn_brain.dart' show ClipAdv, HostLinks, RadioState;
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show SecretVault;

import 'ble/ble_link.dart' show BleWhy;

/// 连模拟器：蓝牙整个换成一条 TCP，其余照旧。只给开发用，没有加密。
/// 编译时加 `--dart-define=PN_SIM=127.0.0.1:端口`，不加就是真蓝牙。
class SimLinks implements HostLinks {
  SimLinks(this.addr, this._vault);

  /// 例 `127.0.0.1:7001`。
  final String addr;
  final SecretVault _vault;

  /// 代替「手机系统里的配对」。
  static const _ltk = 'sim.ltk';

  TcpLink? _live;
  int _turn = 0;

  @override
  RadioState get radio => RadioState.on;

  @override
  Stream<RadioState> get radioChanges => const Stream.empty();

  /// 每秒去看一眼，模拟器没开就接着等。
  @override
  Stream<ClipAdv> scan() =>
      Stream<void>.periodic(const Duration(seconds: 1))
          .asyncMap((_) => _look())
          .where((a) => a != null)
          .cast();

  Future<ClipAdv?> _look() async {
    try {
      final link = await _open(const Duration(seconds: 2));
      try {
        final d = DevInfo.parse(await link.read(Chan.devInfo));
        if (d == null) return null;
        final tail = d.deviceId.split('-').elementAtOrNull(1) ?? '';
        return ClipAdv(
          remoteId: addr,
          name: 'PISEN $tail',
          proto: d.proto,
          // 模拟器没有广播，看不到「在不在配对模式」，没绑定就当作在。
          pairing: d.st == EBindSt.unbound,
          bound: d.st == EBindSt.bound,
          hasEnded: d.ended != null,
          lowBatt: false,
          tail: tail,
          rssi: -40,
        );
      } finally {
        await link.close();
      }
    } on Exception {
      return null;
    }
  }

  /// 真蓝牙是交给系统一直等着，这里每秒试一次，对上层来说一样。再连一次会顶掉上一条，包括还在等的。
  @override
  Future<ClipLink> connect(String remoteId, {Duration timeout = const Duration(seconds: 15)}) async {
    final me = ++_turn;
    await _live?.close();
    final w = Stopwatch()..start();
    while (me == _turn) {
      try {
        final was = await _vault.read(_ltk);
        final link = _live = await _open(const Duration(seconds: 2), ltk: was);
        link.states.listen((s) {
          if (s.encrypted && link.ltk != was) unawaited(_vault.write(_ltk, link.ltk!));
        });
        return link;
      } on LinkClosed {
        if (w.elapsed >= timeout) throw const LinkClosed(BleWhy.timeout);
        await Future<void>.delayed(const Duration(seconds: 1));
      }
    }
    throw const LinkClosed(BleWhy.closed);
  }

  Future<TcpLink> _open(Duration timeout, {String? ltk}) {
    final at = addr.lastIndexOf(':');
    return TcpLink.connect(
      addr.substring(0, at),
      int.parse(addr.substring(at + 1)),
      ltk: ltk,
      timeout: timeout,
    );
  }

  @override
  Future<bool?> isBonded(String remoteId) async => await _vault.read(_ltk) != null;

  /// 没有系统设置可去，直接当作用户「忽略了此设备」。
  @override
  Future<void> openBluetoothSettings() => _vault.delete(_ltk);
}

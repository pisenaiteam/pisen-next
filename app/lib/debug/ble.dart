import 'dart:async';
import 'dart:convert';

import 'package:flutter/material.dart';
import 'package:flutter_blue_plus/flutter_blue_plus.dart' show BluetoothDevice;
import 'package:pn_brain/pn_brain.dart' show ClipAdv;
import 'package:pn_protocol/pn_protocol.dart';

import '../app/ask.dart';
import '../app/nav.dart';
import '../design/design.dart';
import '../host/ble/ble_link.dart';
import '../host/perms.dart';
import 'probe.dart';

/// 扫描 → 连接 → 读 → 加密 → 断线重连，一步一步手动走。
class BleDebugPage extends StatefulWidget {
  const BleDebugPage({super.key});
  @override
  State<BleDebugPage> createState() => _BleDebugState();
}

class _BleDebugState extends ProbeState<BleDebugPage> {
  final _found = <String, ClipAdv>{};
  StreamSubscription<ClipAdv>? _scan;
  String? _id;
  BleLink? _link;
  bool _keep = false;

  @override
  String get title => '蓝牙';

  @override
  void initState() {
    super.initState();
    listen(context.host.ble.radioChanges, (r) => '手机蓝牙 ${r.name}');
  }

  @override
  void dispose() {
    _keep = false;
    unawaited(_scan?.cancel());
    final l = _link;
    if (l != null) unawaited(l.close());
    super.dispose();
  }

  Future<Object?> _toggleScan() async {
    if (_scan != null) {
      await _scan!.cancel();
      setState(() => _scan = null);
      return '停了，共 ${_found.length} 台';
    }
    if (!await ensurePerm(context, Perm.bluetooth) || !mounted) return '没授权';
    _found.clear();
    _scan = context.host.ble.scan().listen(
      (a) {
        if (mounted) setState(() => _found[a.remoteId] = a);
      },
      onError: (Object e) {
        log.add('扫描出错：$e');
        if (mounted) setState(() => _scan = null);
      },
    );
    setState(() {});
    return '开始';
  }

  Future<Object?> _connect(String id, Duration timeout) async {
    _id = id;
    final link = await context.host.ble.connect(id, timeout: timeout) as BleLink;
    if (!mounted) {
      await link.close();
      return null;
    }
    setState(() => _link = link);
    link.states.listen((s) {
      log.add('线路 ${s.phase.name}${s.encrypted ? ' 已加密' : ''}${s.reason == null ? '' : ' 原因 ${s.reason}'}');
      if (s.phase != LinkPhase.down) return;
      if (mounted) setState(() => _link = null);
      // 断了立刻挂一个长连接等着：和正式的重连走同一条路。
      if (_keep && mounted && s.reason != BleWhy.closed) {
        unawaited(log.run('等它回来', () => _connect(id, const Duration(hours: 8))));
      }
    });
    link.frames.listen((f) {
      // 只显示帧头，内容里可能有号码和日程。
      final head = f.bytes.take(8).map((b) => b.toRadixString(16).padLeft(2, '0')).join(' ');
      log.add('收到 通道 0x${f.chan.toRadixString(16).padLeft(2, '0')} ${f.bytes.length} 字节 头 $head');
    });
    return '连上了，一帧最多 ${link.maxFrame} 字节';
  }

  Future<Object?> _read(int chan) async {
    final m = jsonDecode(utf8.decode(await _link!.read(chan))) as Map<String, Object?>;
    // 挑战数、证明这类长串不显示。
    return m.map((k, v) => MapEntry(k, v is String && v.length > 24 ? '（${v.length} 个字）' : v));
  }

  @override
  List<Widget> buttons(BuildContext context) {
    final link = _link, id = _id;
    return [
      button(_scan == null ? '开始找' : '停止找', _toggleScan),
      if (_found.isNotEmpty)
        PnList(
          children: [
            for (final a in _found.values)
              PnRow(
                '${a.name}  ${a.rssi} dBm',
                sub: [
                  '协议 ${a.proto}',
                  if (a.pairing) '配对模式',
                  if (a.bound) '已绑定',
                  if (a.hasEnded) '有结束证明',
                  if (a.lowBatt) '低电',
                ].join(' · '),
                onTap: () =>
                    unawaited(log.run('连接', () => _connect(a.remoteId, const Duration(seconds: 15)))),
              ),
          ],
        ),
      PnList(
        children: [
          PnSwitchRow(
            '断了自动重连',
            sub: '走远、关机、关蓝牙再打开，看它多久回来',
            value: _keep,
            onChanged: (v) => setState(() => _keep = v),
          ),
        ],
      ),
      if (id != null && link == null) button('挂起式连接（等 8 小时）', () => _connect(id, const Duration(hours: 8))),
      if (id != null) button('系统里有没有配对', () async => await context.host.ble.isBonded(id) ?? '系统不给查'),
      if (link != null) ...[
        button('读 dev_info', () => _read(Chan.devInfo)),
        button('加密（会弹系统配对框）', link.secure),
        button('读 bind_state', () => _read(Chan.bindState)),
        button('连读 20 次 dev_info', () async {
          final w = Stopwatch()..start();
          for (var i = 0; i < 20; i++) {
            await link.read(Chan.devInfo);
          }
          return '平均 ${(w.elapsedMilliseconds / 20).toStringAsFixed(1)} ms';
        }),
        button('信号和计数', () async {
          final rssi = await BluetoothDevice.fromId(link.remoteId).readRssi();
          return '$rssi dBm，发 ${link.txFrames} 收 ${link.rxFrames} 重试 ${link.retries}，一帧 ${link.maxFrame}';
        }),
        button('断开', link.close),
      ],
      button('系统蓝牙设置', context.host.ble.openBluetoothSettings),
    ];
  }
}

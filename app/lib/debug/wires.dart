import 'dart:async';
import 'dart:convert';

import 'package:flutter/material.dart';
import 'package:pn_protocol/pn_protocol.dart';

import '../app/ask.dart';
import '../app/nav.dart';
import '../design/design.dart';
import '../host/perms.dart';
import '../host/scanner.dart';
import 'probe.dart';

class ScanDebugPage extends StatefulWidget {
  const ScanDebugPage({super.key});
  @override
  State<ScanDebugPage> createState() => _ScanDebugState();
}

class _ScanDebugState extends ProbeState<ScanDebugPage> {
  bool _on = false;

  @override
  String get title => '扫码';

  @override
  List<Widget> buttons(BuildContext context) => [
    button(_on ? '关掉相机' : '打开相机', () async {
      if (_on) {
        setState(() => _on = false);
        return '相机的绿点应该灭了';
      }
      if (!await ensurePerm(context, Perm.camera) || !mounted) return '没授权';
      setState(() => _on = true);
      return '对准背夹上的码，离 20 厘米左右试试';
    }),
    if (_on)
      ClipRRect(
        borderRadius: BorderRadius.circular(PnRadius.card),
        child: AspectRatio(
          aspectRatio: 1,
          child: CodeScanner(
            host: context.host,
            onCode: (t) => log.add('认出来了：$t'),
            onFail: (why) => log.add('打不开：$why'),
          ),
        ),
      ),
  ];
}

class UsbDebugPage extends StatefulWidget {
  const UsbDebugPage({super.key});
  @override
  State<UsbDebugPage> createState() => _UsbDebugState();
}

class _UsbDebugState extends ProbeState<UsbDebugPage> {
  var _ports = const <String>[];
  final _path = TextEditingController();
  UsbLink? _link;

  @override
  String get title => 'USB 串口';

  @override
  void dispose() {
    _path.dispose();
    final l = _link;
    if (l != null) unawaited(l.close());
    super.dispose();
  }

  Future<Object?> _open(String path) async {
    final l = await context.host.serial.open(path);
    if (!mounted) {
      await l.close();
      return null;
    }
    setState(() => _link = l);
    l.states.listen((s) {
      log.add('线路 ${s.phase.name}${s.reason == null ? '' : ' 原因 ${s.reason}'}');
      if (s.phase == LinkPhase.down && mounted && _link == l) setState(() => _link = null);
    });
    l.frames.listen((f) => log.add('收到 通道 0x${f.chan.toRadixString(16)} ${f.bytes.length} 字节'));
    return '开着';
  }

  @override
  List<Widget> buttons(BuildContext context) {
    final l = _link;
    return [
      const PnFootnote('只有桌面版有，手机上列出来是空的。'),
      button('列出串口', () async {
        final p = await context.host.serial.ports();
        if (mounted) setState(() => _ports = p);
        return '${p.length} 个';
      }),
      if (_ports.isNotEmpty)
        PnList(
          children: [for (final p in _ports) PnRow(p, onTap: () => unawaited(log.run('打开', () => _open(p))))],
        ),
      PnList(
        children: [PnField(label: '或者填路径', controller: _path, hint: '模拟器给的伪终端')],
      ),
      button('打开填的路径', () => _open(_path.text.trim())),
      if (l != null) ...[
        button('问 dev_info', () async {
          final m = jsonDecode(utf8.decode(await l.read(Chan.devInfo))) as Map<String, Object?>;
          return '编号 ${m['id']}，共 ${m.length} 项';
        }),
        button('断开', l.close),
      ],
    ];
  }
}

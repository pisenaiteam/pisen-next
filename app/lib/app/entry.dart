import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../design/design.dart';
import '../host/app_host.dart';
import '../host/native.dart';

const agreements = {
  'policy': ('隐私政策', 'privacy'),
  'terms': ('用户协议', 'terms'),
  'collected': ('收集了哪些信息', 'collected'),
  'shared': ('共享给谁', 'shared'),
};

Future<String> legalDocument(String key) => rootBundle.loadString('assets/legal/${agreements[key]!.$2}.md');

class LegalText extends StatelessWidget {
  const LegalText(this.kind, {super.key});
  final String kind;
  @override
  Widget build(BuildContext context) => FutureBuilder<String>(
    future: legalDocument(kind),
    builder: (context, data) => SelectableText(data.hasError ? '文件无法打开，请重新安装后再试。' : data.data ?? '读取中…'),
  );
}

/// The environment lookup only locates the private directory. No phone,
/// Bluetooth, service hub or background subscriptions until consent.
class Consent {
  Consent(this.file, this.version);
  final File file;
  final String version;
  static Future<Consent> load() async {
    final env = HostEnv(await Native().map('env'));
    if (env.dataDir.isEmpty) throw const FileSystemException('Missing private directory');
    final texts = await Future.wait(agreements.keys.map(legalDocument));
    if (texts.any((s) => s.trim().isEmpty)) throw const FormatException();
    return Consent(File('${env.dataDir}/consent.v1'), texts.join('\n---\n'));
  }

  Future<bool> accepted() async => await file.exists() && await file.readAsString() == version;
  Future<void> accept() async {
    await file.parent.create(recursive: true);
    final tmp = File('${file.path}.tmp');
    await tmp.writeAsString(version, flush: true);
    await tmp.rename(file.path);
    if (!await accepted()) throw const FileSystemException('Consent write failed');
  }
}

class Welcome extends StatefulWidget {
  const Welcome({super.key, required this.accept});
  final Future<void> Function() accept;
  @override
  State<Welcome> createState() => _WelcomeState();
}

class _WelcomeState extends State<Welcome> {
  bool busy = false, preview = false, failed = false;
  String? reading;
  @override
  Widget build(BuildContext context) => MaterialApp(
    theme: pnTheme(Brightness.light),
    darkTheme: pnTheme(Brightness.dark),
    debugShowCheckedModeBanner: false,
    home: Scaffold(
      body: SafeArea(
        child: ListView(
          key: ValueKey(reading),
          padding: const EdgeInsets.symmetric(horizontal: 26, vertical: 46),
          children: [
            if (reading != null) ...[
              TextButton(onPressed: () => setState(() => reading = null), child: const Text('返回')),
              LegalText(reading!),
            ] else ...[
              const Text(
                'PISEN  /  NEXT',
                style: TextStyle(fontSize: 16, letterSpacing: 3, fontWeight: FontWeight.w700),
              ),
              const SizedBox(height: 50),
              Text(
                preview ? '背夹可以做什么？' : '让背夹记下\n重要的事',
                style: const TextStyle(fontSize: 36, fontWeight: FontWeight.w700, height: 1.25),
              ),
              const SizedBox(height: 24),
              if (preview) const Text('连接背夹后，在「今天」查看日程，勾选待办。在「记录」里开始听记、标记重点。在「设备」中管理文件和服务。'),
              const Text('蓝牙用于连接身边的背夹。相机、日历和电话等权限会在用到时单独询问。录音交给云端处理前，需要另行开启授权。'),
              const SizedBox(height: 16),
              for (final e in agreements.entries)
                ListTile(
                  contentPadding: EdgeInsets.zero,
                  title: Text(e.value.$1),
                  trailing: const Icon(Icons.arrow_forward_ios, size: 16),
                  onTap: busy ? null : () => setState(() => reading = e.key),
                ),
              const SizedBox(height: 22),
              if (failed) const Text('未能保存选择，请检查设备空间后重试。'),
              FilledButton(
                onPressed: busy
                    ? null
                    : () async {
                        setState(() => busy = true);
                        try {
                          await widget.accept();
                        } catch (_) {
                          if (mounted) {
                            setState(() {
                              failed = true;
                              busy = false;
                            });
                          }
                        }
                      },
                child: const Text('同意并继续'),
              ),
              TextButton(
                onPressed: busy ? null : () => setState(() => preview = !preview),
                child: Text(preview ? '返回介绍' : '先看看'),
              ),
            ],
          ],
        ),
      ),
    ),
  );
}

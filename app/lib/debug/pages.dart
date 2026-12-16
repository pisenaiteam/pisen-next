import 'dart:async';
import 'dart:math' show Random;

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:pn_brain/pn_brain.dart' show NoteKind;

import '../app/ask.dart';
import '../app/nav.dart';
import '../app/page_spec.dart';
import '../design/design.dart';
import '../host/perms.dart';
import 'probe.dart';

class DebugIndexPage extends StatelessWidget {
  const DebugIndexPage(this.pages, {super.key});
  final List<PageSpec> pages;

  @override
  Widget build(BuildContext context) {
    final env = context.host.env;
    return PnPage(
      title: '能力调试',
      back: '设备',
      status: '${env.model} · ${env.osVersion} · ${env.appVersion}',
      children: [
        PnFootnote('${env.bundleId}${env.wokenUp ? ' · 这次是系统叫醒的' : ''}'),
        PnList(children: [for (final p in pages.skip(1)) PnRow(p.title, onTap: () => context.go(p.path))]),
      ],
    );
  }
}

class PermsDebugPage extends StatefulWidget {
  const PermsDebugPage({super.key});
  @override
  State<PermsDebugPage> createState() => _PermsDebugState();
}

class _PermsDebugState extends ProbeState<PermsDebugPage> {
  @override
  String get title => '权限';

  @override
  List<Widget> buttons(BuildContext context) => [
    button('全部状态', () async {
      final m = [for (final p in Perm.values) '${p.name}=${(await context.host.perms.status(p)).name}'];
      return m.join(' ');
    }),
    PnList(
      children: [
        for (final p in Perm.values)
          PnRow(
            kPermTexts[p]!.name,
            sub: '先解释再问',
            onTap: () => unawaited(log.run('${p.name} 先解释再问', () => ensurePerm(context, p))),
            trailing: PnButton(
              '设置页',
              wide: false,
              kind: PnButtonKind.link,
              onTap: () => unawaited(log.run('${p.name} 设置页', () => context.host.perms.openSettings(p))),
            ),
          ),
      ],
    ),
  ];
}

class VaultDebugPage extends StatefulWidget {
  const VaultDebugPage({super.key});
  @override
  State<VaultDebugPage> createState() => _VaultDebugState();
}

class _VaultDebugState extends ProbeState<VaultDebugPage> {
  static const _key = 'debug.probe';

  @override
  String get title => '钥匙串';

  @override
  List<Widget> buttons(BuildContext context) {
    final v = context.host.vault;
    return [
      const PnFootnote('用一串随机字试，不显示内容，只说对不对得上。杀掉 App、重启手机后再点「读回来」，能验证锁屏和重启后还在。'),
      button('写一串随机字', () async {
        final r = Random.secure();
        final s = List.generate(24, (_) => r.nextInt(36).toRadixString(36)).join();
        await v.write(_key, s);
        return await v.read(_key) == s ? '写入后读回一致' : '读回来不一样';
      }),
      button('读回来', () async {
        final s = await v.read(_key);
        return s == null ? '没有' : '有，${s.length} 个字';
      }),
      button('删掉', () async {
        await v.delete(_key);
        return await v.read(_key) == null ? '删干净了' : '还在';
      }),
    ];
  }
}

class CalendarDebugPage extends StatefulWidget {
  const CalendarDebugPage({super.key});
  @override
  State<CalendarDebugPage> createState() => _CalendarDebugState();
}

class _CalendarDebugState extends ProbeState<CalendarDebugPage> {
  @override
  String get title => '日历';

  @override
  List<Widget> buttons(BuildContext context) => [
    button('读今天和明天', () async {
      if (!await ensurePerm(context, Perm.calendar) || !context.mounted) return '没授权';
      final now = DateTime.now();
      final d = DateTime(now.year, now.month, now.day);
      final l = await context.host.calendar.list(d, d.add(const Duration(days: 2)));
      if (l == null) return '没授权';
      // 日程标题是内容，只看结构：时间、人数、有没有入会链接。
      return '${l.length} 条\n${l.map((e) => '  ${e.start.toString().substring(5, 16)} 标题 ${e.title.length} 字 ${e.people} 人 ${e.myReply.name}${e.joinUrl == null ? '' : ' 有入会链接 ${e.joinUrl!.host}'}${e.cancelled ? ' 已取消' : ''}').join('\n')}';
    }),
  ];
}

class PlaceDebugPage extends StatefulWidget {
  const PlaceDebugPage({super.key});
  @override
  State<PlaceDebugPage> createState() => _PlaceDebugState();
}

class _PlaceDebugState extends ProbeState<PlaceDebugPage> {
  @override
  String get title => '定位和联网';

  @override
  List<Widget> buttons(BuildContext context) {
    final h = context.host;
    return [
      button('取一次定位', () async {
        if (!await ensurePerm(context, Perm.location)) return '没授权';
        final p = await h.places.here();
        return p == null
            ? '没拿到'
            : '${p.lat.toStringAsFixed(4)}, ${p.lng.toStringAsFixed(4)} ${p.crs} 误差 ${h.places.accuracy?.round()} 米';
      }),
      button('现在能上网吗', h.net.online),
      button('Wi-Fi 名', h.net.wifiName),
    ];
  }
}

class NotesDebugPage extends StatefulWidget {
  const NotesDebugPage({super.key});
  @override
  State<NotesDebugPage> createState() => _NotesDebugState();
}

class _NotesDebugState extends ProbeState<NotesDebugPage> {
  @override
  String get title => '通知';

  @override
  void initState() {
    super.initState();
    listen(context.host.notifier.taps, (r) => '点开了通知 route=$r');
  }

  Future<Object?> _show(NoteKind k) async {
    if (!await ensurePerm(context, Perm.notifications) || !mounted) return '没授权';
    await context.host.notifier.show(
      'debug.${k.name}',
      k,
      '测试通知：${k.name}',
      '点开后应该到「诊断」页',
      route: '/diagnose',
    );
    return '已交给系统';
  }

  @override
  List<Widget> buttons(BuildContext context) => [
    for (final k in NoteKind.values) button('现在弹：${k.name}', () => _show(k)),
    button('6 秒后弹（先切到后台）', () async {
      await Future<void>.delayed(const Duration(seconds: 6));
      return _show(NoteKind.confirm);
    }),
    button('全部收掉', () async {
      for (final k in NoteKind.values) {
        await context.host.notifier.cancel('debug.${k.name}');
      }
      return '好了';
    }),
  ];
}

class OpenDebugPage extends StatefulWidget {
  const OpenDebugPage({super.key});
  @override
  State<OpenDebugPage> createState() => _OpenDebugState();
}

class _OpenDebugState extends ProbeState<OpenDebugPage> {
  final _url = TextEditingController(text: 'https://example.com/');

  @override
  String get title => '打开别的 App';

  @override
  void initState() {
    super.initState();
    listen(context.host.opener.foregroundChanges, (v) => v ? '回到前台' : '切到后台');
  }

  @override
  void dispose() {
    _url.dispose();
    super.dispose();
  }

  @override
  List<Widget> buttons(BuildContext context) {
    final o = context.host.opener;
    return [
      PnList(
        children: [PnField(label: '网址或 App 链接', controller: _url, keyboard: TextInputType.url)],
      ),
      button('打开', () => o.open(Uri.parse(_url.text.trim()))),
      button(
        '打不开就退到网页',
        () => o.open(Uri.parse('pisen-not-installed://x'), fallback: Uri.parse(_url.text.trim())),
      ),
      button('6 秒后打开（先切到后台，应该变成通知）', () async {
        await Future<void>.delayed(const Duration(seconds: 6));
        return o.open(Uri.parse(_url.text.trim()));
      }),
      button('网页授权弹层', () async {
        final r = await o.authorize(Uri.parse(_url.text.trim()));
        // 回跳地址里带授权码，不显示。
        return r == null ? '用户关掉了' : '收到回跳，参数名：${r.queryParameters.keys.join('、')}';
      }),
      button('复制一段字', () async {
        await o.copy('来自 PISEN Next');
        return '好了，去别处粘贴看看';
      }),
    ];
  }
}

class PhoneDebugPage extends StatefulWidget {
  const PhoneDebugPage({super.key});
  @override
  State<PhoneDebugPage> createState() => _PhoneDebugState();
}

class _PhoneDebugState extends ProbeState<PhoneDebugPage> {
  final _number = TextEditingController(text: '10086');

  @override
  String get title => '电话';

  @override
  void initState() {
    super.initState();
    listen(
      context.host.phone.events,
      (e) => '${e.phase.name} 号码 ${maskNumber(e.number)} 名字${e.name == null ? '没有' : '有'}',
    );
  }

  @override
  void dispose() {
    _number.dispose();
    super.dispose();
  }

  @override
  List<Widget> buttons(BuildContext context) {
    final p = context.host.phone;
    return [
      button('能做什么', () async {
        await p.refresh();
        final c = p.caps;
        return '看来电=${c.see} 接=${c.answer} 拒=${c.reject} 拒接带短信=${c.sms} 挂断=${c.hangup} 拨号盘=${c.dial}';
      }),
      button('走一遍授权', () => ensurePerm(context, Perm.phone)),
      button('接听', p.answer),
      button('拒接', p.reject),
      button('拒接并回短信', () => p.reject(sms: '现在不方便接，稍后回你。')),
      button('挂断', p.hangup),
      PnList(
        children: [PnField(label: '号码', controller: _number, keyboard: TextInputType.phone)],
      ),
      button('打开拨号盘（不会直接拨出）', () => p.dialPad(_number.text)),
    ];
  }
}

class AudioDebugPage extends StatefulWidget {
  const AudioDebugPage({super.key});
  @override
  State<AudioDebugPage> createState() => _AudioDebugState();
}

class _AudioDebugState extends ProbeState<AudioDebugPage> {
  @override
  String get title => '放音';

  @override
  void initState() {
    super.initState();
    listen(context.host.audio.position, (d) => '放到 ${d.inMilliseconds} ms');
  }

  Future<Object?> _play(String file, String mime) async {
    final audio = context.host.audio;
    final b = await rootBundle.load('assets/probe/$file');
    await audio.play(b.buffer.asUint8List(b.offsetInBytes, b.lengthInBytes), mime: mime);
    return '开始放，应该听到三声由低到高';
  }

  @override
  List<Widget> buttons(BuildContext context) => [
    button('放一段 Ogg Opus', () => _play('chime.ogg', 'audio/ogg')),
    button('放一段 m4a', () => _play('chime.m4a', 'audio/mp4')),
    button('停', context.host.audio.stop),
  ];
}

class BackgroundDebugPage extends StatefulWidget {
  const BackgroundDebugPage({super.key});
  @override
  State<BackgroundDebugPage> createState() => _BackgroundDebugState();
}

class _BackgroundDebugState extends ProbeState<BackgroundDebugPage> {
  @override
  String get title => '后台';

  @override
  List<Widget> buttons(BuildContext context) {
    final b = context.host.background;
    return [
      const PnFootnote('安卓：开着服务重启手机，再进来看「系统叫醒的」是不是「是」。iPhone：连着背夹时把手机放进口袋走远再回来。'),
      button('现在的状态', () async => (await b.state()).raw),
      button('这次是系统叫醒的吗', () async => context.host.env.wokenUp ? '是' : '不是'),
      button('打开常驻服务（安卓）', () async {
        final note = await ensurePerm(this.context, Perm.notifications);
        await b.start('背夹已连接');
        return note ? '已打开' : '已打开，但没给通知权限，看不到那条通知';
      }),
      button('关掉常驻服务（安卓）', () async {
        await b.stop();
        return '已关';
      }),
      button('申请不受省电限制（安卓）', () async {
        await b.askBattery();
        return '已弹出系统的框';
      }),
      button('App 详情页（安卓）', () async {
        await b.openAppPage();
        return '已打开';
      }),
    ];
  }
}

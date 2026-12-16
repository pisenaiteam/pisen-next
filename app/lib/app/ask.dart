/// 权限：用到时才问，先说清楚为什么再弹系统的框；拒绝过的给「去设置」。
library;

import 'package:flutter/material.dart';

import '../design/design.dart';
import '../host/perms.dart';
import 'nav.dart';

class PermText {
  const PermText(this.icon, this.name, this.why, this.without);
  final PnIcons icon;
  final String name;

  /// 弹系统框之前说的话。
  final String why;

  /// 不给会怎样。给了「不给也能用」的底，用户才敢选。
  final String without;
}

const Map<Perm, PermText> kPermTexts = {
  Perm.bluetooth: PermText(PnIcons.bluetooth, '蓝牙', '用来找到背夹、和它保持连接。不会用来追踪你的位置。', '没有蓝牙权限就连不上背夹。'),
  Perm.notifications: PermText(
    PnIcons.bell,
    '通知',
    '有些事要在手机上点一下才能继续，比如入会、付车费。App 没打开时，靠通知提醒你。',
    '不开的话，要自己打开 App 才看得到这些事。',
  ),
  Perm.location: PermText(
    PnIcons.pin,
    '位置',
    '用来算几点该出发、打车从哪里上车。只在你用到打车和算路时取一次，不在后台记录行踪。',
    '不给的话，起点改用你填的常用地点。',
  ),
  Perm.calendar: PermText(PnIcons.calendar, '日历', '读手机日历里的日程，用来做会前提醒。只读，不改你的日历。', '不给的话，只用钉钉里的日程。'),
  Perm.camera: PermText(PnIcons.scan, '相机', '用来扫背夹上的码。照片不保存，也不上传。', '不给的话，可以在列表里对尾号选背夹。'),
  Perm.phone: PermText(PnIcons.phone, '来电', '来电时在背夹上显示是谁，并能在背夹上接听、拒接、挂断。听不到通话内容。', '不给的话，背夹上不显示来电。'),
};

/// 保证拿到 [p]，拿不到返回 false。页面在用到能力的那一刻调它。
Future<bool> ensurePerm(BuildContext context, Perm p) async {
  final host = context.host;
  final state = await host.perms.status(p);
  if (state == PermState.granted) return true;
  if (!context.mounted) return false;
  final t = kPermTexts[p]!;

  if (state == PermState.none) {
    await showPnSheet<void>(context, title: '这台设备用不了「${t.name}」', children: [PnNotice(t.without)]);
    return false;
  }
  if (state == PermState.ask) {
    final go = await showPnSheet<bool>(
      context,
      title: '需要用到「${t.name}」',
      // 只放一个按钮，按了就弹系统的框：苹果的设计规范要求说明页不能另给「取消」。
      children: [
        _Line(t.icon, t.why),
        PnFootnote(t.without),
        Builder(builder: (c) => PnButton.primary('继续', onTap: () => Navigator.pop(c, true))),
      ],
    );
    if (go != true) return false;
    final after = await host.perms.request(p);
    await host.refresh();
    if (after == PermState.granted) return true;
    if (!context.mounted) return false;
    if (p == Perm.phone) {
      // 来电不是普通权限，是请系统把背夹认成这台手机的伴侣设备，系统设置里没有对应的开关。
      await showPnSheet<void>(
        context,
        title: '没有完成关联',
        children: const [PnNotice('让背夹靠近手机并保持连接，打开手机的定位服务，再试一次。', tone: Tone.plain)],
      );
      return false;
    }
  }
  await showPnSheet<void>(
    context,
    title: '「${t.name}」没有打开',
    children: [
      _Line(t.icon, '${t.without}要用的话，到系统设置里打开。'),
      Builder(
        builder: (c) => PnButton.primary(
          '去设置',
          onTap: () {
            Navigator.pop(c);
            host.perms.openSettings(p);
          },
        ),
      ),
    ],
  );
  return false;
}

class _Line extends StatelessWidget {
  const _Line(this.icon, this.text);
  final PnIcons icon;
  final String text;

  @override
  Widget build(BuildContext context) => Row(
    crossAxisAlignment: CrossAxisAlignment.start,
    children: [
      PnAvatar(icon),
      const SizedBox(width: 12),
      Expanded(
        child: Padding(
          padding: const EdgeInsets.only(top: 5),
          child: Text(text, style: PnText.body.copyWith(color: context.pn.ink)),
        ),
      ),
    ],
  );
}

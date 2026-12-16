import 'package:flutter/material.dart';

import '../design/design.dart';

/// 全部组件摆在一页，切浅色深色和字号看效果。
class GalleryPage extends StatefulWidget {
  const GalleryPage({super.key});
  @override
  State<GalleryPage> createState() => _GalleryPageState();
}

class _GalleryPageState extends State<GalleryPage> {
  bool? _dark;
  double _scale = 1;
  bool _on = true;
  double _light = 60;
  int _step = 1;

  @override
  Widget build(BuildContext context) {
    final dark = _dark ?? Theme.of(context).brightness == Brightness.dark;
    return Theme(
      data: pnTheme(dark ? Brightness.dark : Brightness.light),
      child: MediaQuery(
        data: MediaQuery.of(context).copyWith(textScaler: TextScaler.linear(_scale)),
        child: Builder(builder: (context) => _body(context, dark)),
      ),
    );
  }

  Widget _body(BuildContext context, bool dark) => PnPage(
    title: '设计系统',
    back: '能力调试',
    status: 'PISEN 背夹 · 已连接',
    statusTone: Tone.ok,
    children: [
      PnList(
        children: [
          PnSwitchRow('深色', value: dark, onChanged: (v) => setState(() => _dark = v)),
          PnSlider(
            label: '字号',
            value: _scale,
            min: 1,
            max: 3,
            divisions: 8,
            text: (v) => '${v.toStringAsFixed(2)} 倍',
            onChanged: (v) => setState(() => _scale = v),
          ),
        ],
      ),
      const PnSection('按钮'),
      PnButton.primary('主按钮', onTap: () {}),
      PnButton('次按钮', onTap: () {}, icon: PnIcons.refresh),
      PnButton('解绑设备', onTap: () {}, kind: PnButtonKind.danger),
      PnButton('只有字', onTap: () {}, kind: PnButtonKind.link),
      const PnButton('点不了', onTap: null),
      PnButton.primary('正在连接', onTap: () {}, busy: true),
      const PnSection('卡片'),
      PnCard(
        eyebrow: '打车 · 滴滴',
        title: '司机已接单 · 3 分钟到',
        children: [
          Text('粤B·12345 白色比亚迪。到了公司南门会再提醒你。', style: PnText.body.copyWith(color: context.pn.sub)),
          const SizedBox(height: 10),
          const Wrap(
            spacing: 6,
            runSpacing: 6,
            children: [
              PnTag('普通'),
              PnTag('可用', tone: Tone.ok),
              PnTag('要重新授权', tone: Tone.warn),
              PnTag('没连上', tone: Tone.bad),
            ],
          ),
        ],
      ),
      PnSection('列表', action: '全部', onAction: () {}),
      PnList(
        children: [
          const PnRow(
            '账号绑定',
            sub: '138****6688 · 云端登记',
            leading: PnAvatar(PnIcons.check, tone: Tone.ok),
          ),
          const PnRow('通知共享', icon: PnIcons.bell, value: '没开', tone: Tone.warn),
          PnRow('背夹设置', icon: PnIcons.gear, onTap: () {}),
          PnSwitchRow('勿扰', sub: '到点的提醒先攒着', value: _on, onChanged: (v) => setState(() => _on = v)),
          PnSlider(label: '亮度', value: _light, onChanged: (v) => setState(() => _light = v)),
          const PnField(label: '百炼 key', hint: '粘贴在这里', secret: true),
        ],
      ),
      const PnSection('步骤'),
      PnSteps(current: _step, steps: const [PnStep('安全连接'), PnStep('背夹核对你的账号', '要几秒钟'), PnStep('绑到你的账号')]),
      PnButton('下一步', onTap: () => setState(() => _step = (_step + 1) % 4)),
      const PnSteps(current: 1, failed: true, steps: [PnStep('核对是你的账号'), PnStep('通知背夹解绑', '背夹断开了，靠近一点再试')]),
      const PnSection('提示和出错'),
      const PnNotice('账号和蓝牙配对绑好就能用；通知共享可以不开。', tone: Tone.plain),
      PnNotice('背夹电量太低，先充一会儿。', title: '还不能升级', onClose: () {}),
      PnNotice('钉钉授权过期了。', tone: Tone.bad, action: '重新连接', onAction: () {}),
      const PnSection('加载和空'),
      const PnBusyLine('正在找附近的背夹…'),
      const PnSkeleton(rows: 2),
      PnEmpty(icon: PnIcons.records, title: '还没有记录', text: '按住左键就能开始录音。', action: '看看怎么用', onAction: () {}),
      const PnSection('弹层'),
      PnButton(
        '操作表',
        onTap: () => showPnActions<bool>(
          context,
          title: '解绑这台背夹？',
          text: '会一起清掉：账号绑定、背夹上的蓝牙配对和通知共享，还有背夹上的录音（App 里的纪要还在）。',
          actions: const [PnAction('解绑', true, danger: true)],
        ),
      ),
      PnButton(
        '确认框',
        onTap: () =>
            showPnConfirm(context, title: '删掉这条录音？', text: '手机和背夹上都会删，找不回来。', ok: '删除', danger: true),
      ),
      PnButton(
        '底部弹层',
        onTap: () => showPnSheet<void>(context, title: '需要用到「位置」', children: const [PnFootnote('用来算几点该出发。')]),
      ),
      const PnSection('图标'),
      PnCard(
        children: [
          Wrap(
            spacing: 14,
            runSpacing: 14,
            children: [for (final i in PnIcons.values) PnIcon(i, label: i.name)],
          ),
        ],
      ),
    ],
  );
}

import 'dart:async';
import 'dart:convert';

import '../app/entry.dart';
import '../app/ask.dart';
import '../host/perms.dart';
import '../host/scanner.dart';

import 'package:flutter/material.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';

import '../app/nav.dart';
import '../app/page_spec.dart';
import '../design/design.dart';

class WorkspacePage extends StatefulWidget {
  const WorkspacePage({super.key, required this.brain, required this.spec, required this.args});
  final Brain brain;
  final PageSpec spec;
  final Map<String, String> args;
  static const paths = {
    '/device/code',
    '/device/check',
    '/device/binding',
    '/device/done',
    '/device/swap',
    '/device/unbinding',
    '/device/pending',
    '/device/forget',
    '/device/reclaim',
    '/device/taken',
    '/device/locked',
    '/privacy',
    '/privacy/policy',
    '/privacy/terms',
    '/privacy/collected',
    '/privacy/shared',
    '/privacy/data',
    '/push',
    '/places',
    '/services/import',
    '/card/received',
    '/help',
    '/help/report',
    '/today',
    '/today/events',
    '/today/event',
    '/records',
    '/records/todos',
    '/records/todo',
    '/records/todos/deleted',
    '/records/minutes',
    '/records/call',
    '/records/memo',
    '/records/talk',
    '/records/live',
    '/device',
    '/device/add',
    '/device/pair',
    '/device/selftest',
    '/device/storage',
    '/device/settings',
    '/device/wifi',
    '/device/firmware',
    '/call',
    '/call/demo',
    '/call/listen',
    '/diagnose',
    '/account',
    '/login',
    '/services',
    '/services/edit',
    '/card',
  };
  @override
  State<WorkspacePage> createState() => _WorkspacePageState();
}

class _WorkspacePageState extends State<WorkspacePage> {
  Brain get b => widget.brain;
  String get path => widget.spec.path;
  String get id => widget.args['id'] ?? '';
  bool scanningCode = false;
  bool busy = false;
  String message = '';
  List<ClipAdv> devices = [];
  List<FsItem> files = [];
  EFsKind kind = EFsKind.rec;
  String? cursor;
  String search = '';
  final _listeners = <StreamSubscription<Object?>>[];
  StreamSubscription<List<ClipAdv>>? _scan;
  StreamSubscription<BindProgress>? _binding;
  String progress = '';
  @override
  void initState() {
    super.initState();
    final streams = <Live<Object?>>[
      b.clip.view,
      b.banner,
      if (path == '/today') b.today.cards,
      if (path.startsWith('/today')) b.agenda.events,
      if (path.contains('todo') || path == '/today' || path == '/records') b.todos.items,
      if (path.endsWith('deleted')) b.todos.deleted,
      if (path.startsWith('/records')) ...[b.records.rows, b.records.live, b.records.player],
      if (path.endsWith('/talk') || path == '/today') b.talk.entries,
      if (path.startsWith('/records') && id.isNotEmpty && !path.contains('todo')) b.records.detail(id),
      if (path.startsWith('/call')) ...[
        b.calls.live,
        b.calls.config,
        b.calls.abilities,
        b.calls.setup,
        b.calls.relay,
        b.account.view,
      ],
      if (path.startsWith('/services')) b.connect.services,
      if (path == '/device/wifi') b.clip.wifi,
      if (path == '/device/settings' || path == '/push' || path == '/privacy') b.clip.settings,
      if (path == '/places' || path == '/push' || path == '/privacy') b.prefs.value,
      if (path == '/card/received') b.badge.peers,
      if (path == '/device/storage') b.files.info,
      if (path == '/device/firmware') b.ota.view,
      if (path == '/device/selftest' || path == '/diagnose') b.diag.view,
      if (path == '/account' || path == '/login') b.account.view,
      if (path == '/card') b.badge.mine,
    ];
    for (final l in streams) {
      _listeners.add(
        l.changes.listen((_) {
          if (mounted) setState(() {});
        }),
      );
    }
    if (path == '/device/storage') {
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (mounted) run(_files);
      });
    }
  }

  @override
  void dispose() {
    for (final sub in _listeners) {
      unawaited(sub.cancel());
    }
    unawaited(_scan?.cancel());
    unawaited(_binding?.cancel());
    super.dispose();
  }

  Future<void> run(Future<void> Function() work) async {
    if (busy || !mounted) return;
    setState(() {
      busy = true;
      message = '';
    });
    try {
      await work();
    } on BrainError catch (e) {
      message = e.text;
    } catch (_) {
      message = '操作没有完成，请检查连接和授权。';
    } finally {
      if (mounted) {
        setState(() {
          busy = false;
        });
      }
    }
  }

  Future<String?> prompt(String label, {String value = '', bool secret = false}) async {
    var result = value;
    return showDialog<String>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: Text(label),
        content: TextFormField(
          autofocus: true,
          initialValue: value,
          obscureText: secret,
          autocorrect: !secret,
          enableSuggestions: !secret,
          onChanged: (v) => result = v,
          onFieldSubmitted: (v) => Navigator.pop(ctx, v),
        ),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx), child: const Text('取消')),
          FilledButton(onPressed: () => Navigator.pop(ctx, result), child: const Text('确定')),
        ],
      ),
    );
  }

  Future<bool> confirm(String label) async =>
      await showDialog<bool>(
        context: context,
        builder: (ctx) => AlertDialog(
          title: Text(label),
          actions: [
            TextButton(onPressed: () => Navigator.pop(ctx, false), child: const Text('取消')),
            FilledButton(onPressed: () => Navigator.pop(ctx, true), child: const Text('确认')),
          ],
        ),
      ) ??
      false;
  Widget action(String label, Future<void> Function() work, {bool main = false}) => main
      ? FilledButton(onPressed: busy ? null : () => run(work), child: Text(label))
      : OutlinedButton(onPressed: busy ? null : () => run(work), child: Text(label));
  Widget group(List<Widget> children) => Wrap(spacing: 8, runSpacing: 6, children: children);
  Widget line(String title, [String detail = '', VoidCallback? onTap]) => Card(
    margin: EdgeInsets.zero,
    child: ListTile(
      title: Text(title),
      subtitle: detail.isEmpty ? null : Text(detail),
      onTap: onTap,
      trailing: onTap == null ? null : const Icon(Icons.chevron_right),
    ),
  );
  Widget to(String title, String route, [String detail = '']) => line(title, detail, () => context.go(route));
  Widget section(String t) => Padding(
    padding: const EdgeInsets.only(top: 10),
    child: Text(t, style: Theme.of(context).textTheme.titleMedium),
  );
  @override
  Widget build(BuildContext context) {
    final spec = widget.spec;
    return PnPage(
      title: spec.title,
      back: spec.back.isEmpty ? null : spec.back,
      status: b.clip.view.value.title,
      children: [
        if (busy) const Text('正在处理…'),
        if (message.isNotEmpty) Semantics(liveRegion: true, child: SelectableText(message)),
        if (b.banner.value case final banner?)
          line(banner.title, banner.text, banner.route == null ? null : () => context.go(banner.route!)),
        ...body(),
      ],
    );
  }

  List<Widget> body() {
    final clip = b.clip.view.value;
    if (path.contains('todo')) return tasks();
    if (path == '/today' || path == '/records') {
      final open = b.todos.items.value.where((i) => i.todo.state == ETodoState.open);
      return [
        if (path == '/today') ...[
          if (clip.deviceId == null) to('添加设备', '/device/add', '绑定后同步待办、日程和录音'),
          action('问助理', ask, main: true),
          for (final c in b.today.cards.value) ...[
            line(c.title, c.lines.join('\n'), c.route == null ? null : () => context.go(c.route!)),
            group([
              for (final a in c.actions) action(a.label, () => b.today.run(c.id, a.key)),
              action('收起', () => b.today.dismiss(c.id)),
            ]),
          ],
          to('日程', '/today/events', '${b.agenda.events.value.length} 项'),
        ],
        to('待办', '/records/todos', '${open.length} 项未完成'),
        if (path == '/today') ...[
          for (final t in open.take(5)) task(t),
          to('电话助理', '/call'),
          to('说过的话', '/records/talk'),
        ] else ...[
          to('听记', '/records/live', b.records.live.value?.title ?? '启动录音或查看实时字幕'),
          to('说过的话', '/records/talk'),
          to('电话助理', '/call'),
          TextField(
            decoration: const InputDecoration(labelText: '搜索标题或摘要'),
            onChanged: (v) => setState(() => search = v.trim()),
          ),
          for (final r in b.records.rows.value.where((r) => '${r.title} ${r.line}'.contains(search)))
            to(r.title, '/records/minutes?id=${Uri.encodeQueryComponent(r.id)}', '${r.status}  ${r.line}'),
          if (b.records.rows.value.isEmpty) const Text('还没有听记。连接背夹后可以开始录音。'),
        ],
      ];
    }
    if (path.startsWith('/today/')) {
      return [
        action('刷新日程', b.agenda.refresh),
        for (final e in b.agenda.events.value.where((e) => id.isEmpty || id == e.id)) ...[
          line(e.raw.title, '${e.raw.start.toLocal()}  ${e.raw.place}\n${e.hint}'),
          group([
            if (e.canJoin) action('入会', () => b.agenda.join(e.id)),
            if (e.canRide) action('查看车费', () => b.agenda.ride(e.id)),
          ]),
        ],
        if (b.agenda.events.value.isEmpty) to('还没有日程', '/services', '检查日历授权和服务连接'),
      ];
    }
    if (path.startsWith('/records/')) return records();
    if (path == '/device') {
      return [
        if (clip.hint != null) Text(clip.hint!),
        if (clip.deviceId == null)
          to('添加设备', '/device/add')
        else ...[
          line(clip.deviceId!),
          group([
            action('重新连接', b.clip.reconnect),
            action('寻找背夹', () => b.clip.locate(true)),
            action('停止寻找', () => b.clip.locate(false)),
          ]),
        ],
        if (clip.phase == ClipPhase.wasReset) to('确认恢复出厂操作', '/device/reclaim'),
        if (clip.phase == ClipPhase.unbinding) to('解绑进度', '/device/pending'),
        if (clip.phase == ClipPhase.unpaired) action('重新配对', () => watchBind(b.clip.repair())),
        if (clip.deviceId != null) to('解除绑定', '/device/unbinding'),
        to('换到这台手机', '/device/swap'),
        to('背夹设置', '/device/settings'),
        to('Wi-Fi', '/device/wifi'),
        to('存储与文件', '/device/storage'),
        to('硬件自检', '/device/selftest'),
        to('固件升级', '/device/firmware'),
        section('手机与服务'),
        to('连接与授权', '/services'),
        to('我的名片', '/card'),
        to('账号', '/account'),
        to('系统权限', '/permissions'),
        to('后台运行', '/background'),
        to('提醒偏好', '/push'),
        to('隐私与数据', '/privacy'),
        to('帮助与反馈', '/help'),
        to('关于', '/about'),
      ];
    }
    if (path.startsWith('/privacy')) return privacy();
    if (path == '/push' || path == '/places') return preferences();
    if (path.startsWith('/help')) {
      return [
        line('无法连接', '检查手机蓝牙和附近设备权限，将背夹放在手机旁边。在设备页重新连接。'),
        to('检查权限', '/permissions'),
        to('后台运行', '/background'),
        to('硬件自检', '/device/selftest'),
        line('录音与标记', '征得同意后长按左键开始或结束录音。录音中短按左键标记重点。'),
        to('配置语音和模型', '/services'),
        to('查看诊断、导出报告', '/diagnose'),
        const Text('报告仅保存到本机。请核对内容后再自行分享。'),
      ];
    }
    if (path == '/card/received') {
      return [
        if (b.badge.peers.value.isEmpty) const Text('还没有收到名片。'),
        for (final peer in b.badge.peers.value) ...[
          line(
            peer.name,
            [peer.org, peer.title, peer.phone, peer.email].where((t) => t.isNotEmpty).join(' · '),
          ),
          group([
            action('导出联系人', () async {
              message = await b.badge.peerCard(peer.id);
            }),
            action('删除名片', () async {
              if (await confirm('删除这张名片？')) await b.badge.removePeer(peer.id);
            }),
          ]),
        ],
      ];
    }
    if (path.startsWith('/device/') &&
        !const {
          '/device/settings',
          '/device/wifi',
          '/device/storage',
          '/device/selftest',
          '/device/firmware',
        }.contains(path)) {
      return lifecycle();
    }
    if (path == '/device/selftest' || path == '/diagnose') return diag();
    if (path == '/device/storage') return storage();
    if (path.startsWith('/call')) return calls();
    if (path.startsWith('/services')) return services();
    return settings();
  }

  Future<void> ask() async {
    final q = await prompt('想让助理做什么？');
    if (q == null || q.trim().isEmpty) return;
    await b.talk.ask(q.trim());
    if (mounted && path != '/records/talk') context.go('/records/talk');
  }

  Widget task(TodoItem item) {
    final t = item.todo;
    return CheckboxListTile(
      value: t.state == ETodoState.done,
      title: Text(t.title),
      subtitle: t.due == null ? null : Text(DateTime.fromMillisecondsSinceEpoch(t.due! * 1000).toString()),
      onChanged: busy ? null : (v) => run(() => b.todos.setDone(t.id, v!)),
      secondary: IconButton(
        tooltip: '编辑待办',
        onPressed: () => context.go('/records/todo?id=${Uri.encodeQueryComponent(t.id)}'),
        icon: const Icon(Icons.edit_outlined),
      ),
    );
  }

  List<Widget> tasks() {
    if (path.endsWith('deleted')) {
      return [
        if (b.todos.deleted.value.isEmpty) const Text('没有已删除的待办'),
        for (final item in b.todos.deleted.value)
          line(item.todo.title, '点按恢复', () => run(() => b.todos.restore(item.todo.id))),
      ];
    }
    if (path == '/records/todo' && id.isNotEmpty) {
      final t = b.todos.items.value.where((i) => i.todo.id == id).firstOrNull?.todo;
      if (t == null) return [const Text('待办已移除。'), action('撤销', b.todos.undo)];
      DateTime? date(int? s) => s == null ? null : DateTime.fromMillisecondsSinceEpoch(s * 1000);
      return [
        line(t.title, t.note ?? ''),
        action('编辑标题和备注', () async {
          final title = await prompt('标题', value: t.title);
          if (title == null || !mounted) return;
          final note = await prompt('备注', value: t.note ?? '');
          if (note == null) return;
          await b.todos.edit(
            id,
            TodoDraft(
              title,
              note: note,
              due: date(t.due),
              remindAt: date(t.remindAt),
              allDay: t.allDay ?? false,
              important: t.pri == 1,
              repeat: t.repeat ?? ERepeat.none,
            ),
          );
        }),
        action('一小时后提醒', () => b.todos.later(id, TodoLater.hour)),
        action('明天提醒', () => b.todos.later(id, TodoLater.tomorrow)),
        action('删除待办', () async {
          if (await confirm('删除这条待办？')) await b.todos.remove(id);
        }),
      ];
    }
    return [
      action('新建待办', () async {
        final t = await prompt('要做什么？');
        if (t != null && t.trim().isNotEmpty) await b.todos.add(TodoDraft(t.trim()));
      }, main: true),
      for (final item in b.todos.items.value) task(item),
      group([
        action('撤销上一步', b.todos.undo),
        TextButton(onPressed: () => context.go('/records/todos/deleted'), child: const Text('最近删除')),
      ]),
    ];
  }

  List<Widget> records() {
    if (path == '/records/talk') {
      return [
        action('问助理', ask, main: true),
        for (final e in b.talk.entries.value) ...[
          line(e.heard, '${e.head}\n${e.body}'),
          group([
            for (final (i, btn) in e.buttons.indexed) action(btn.label, () => b.talk.press(e.id, i)),
            if (e.canUndo) action('撤销', () => b.talk.undo(e.id)),
            if (e.canAgain) action('重试', () => b.talk.again(e.id)),
          ]),
        ],
      ];
    }
    final r = b.records;
    if (path == '/records/live') {
      final l = r.live.value;
      return l == null
          ? [const Text('请先征得在场人员同意。'), action('开始录音', () => r.start(), main: true)]
          : [
              line(l.title, '${l.dur.inSeconds} 秒 · ${l.marks.length} 个标记'),
              LinearProgressIndicator(value: (l.level / 100).clamp(0, 1)),
              Text(l.caption),
              group([action('标记', r.mark), action('结束录音', r.stop, main: true)]),
            ];
    }
    final d = id.isEmpty ? null : r.detail(id).value;
    if (d == null) return [to('返回记录列表', '/records')];
    return [
      line(d.row.title, d.row.status),
      for (final text in d.lines) Text(text),
      if (d.body.isNotEmpty) Text(d.body),
      group([
        action('播放', () => r.play(id)),
        action('暂停', r.pause),
        action('获取音频', () => r.fetchAudio(id)),
        action('重试', () => r.retry(id)),
        action('重命名', () async {
          final title = await prompt('标题', value: d.row.title);
          if (title != null) await r.rename(id, title);
        }),
        action('导出纪要', () async {
          message = await r.export(id, ExportKind.markdown);
        }),
      ]),
      if (d.todos.isNotEmpty) section('会议待办'),
      for (final t in d.todos.where((t) => !t.dropped))
        line(
          t.title,
          t.added ? '已加入待办' : '点按加入待办',
          t.added ? null : () => run(() => r.acceptTodos(id, [t.idx])),
        ),
      for (final l in d.text) line(l.text, '${l.at.inSeconds} 秒 · 发言人 ${l.spk}'),
      action('删除记录', () async {
        if (await confirm('删除这条记录？')) await r.remove(id);
      }),
    ];
  }

  Future<void> watchBind(Stream<BindProgress> stream) async {
    await _scan?.cancel();
    await _binding?.cancel();
    if (!mounted) return;
    devices = [];
    _binding = stream.listen(
      (p) {
        if (mounted) setState(() => progress = '${p.text} ${p.code?.toString().padLeft(6, '0') ?? ''}');
      },
      onError: (Object e) {
        if (mounted) setState(() => progress = e is BrainError ? e.text : '绑定中断，请重新扫描。');
      },
    );
  }

  List<Widget> lifecycle() {
    final clip = b.clip;
    if (path == '/device/done' || path == '/device/binding' || path == '/device/check') {
      return [
        line(clip.view.value.title, clip.view.value.hint ?? ''),
        to('查看设备', '/device'),
        to('添加设备', '/device/add'),
      ];
    }
    if (path == '/device/swap') {
      return [
        const Text('需要原账号和附近的背夹。确认后，原手机将无法继续控制。'),
        action('换到本机', () async {
          if (await confirm('确认替换原手机的配对？')) await watchBind(clip.swapHere());
        }),
        Text(progress),
        to('查看账号', '/account'),
      ];
    }
    if (path == '/device/forget' || path == '/device/pending') {
      return [
        line(clip.view.value.title, clip.view.value.hint ?? ''),
        const Text('背夹离线时要等它重新连接完成解绑。设备已解绑后，可到系统蓝牙设置中选择背夹，点击忽略此设备。'),
        action('打开蓝牙设置', clip.openBluetoothSettings),
        to('查看设备', '/device'),
      ];
    }
    if (path == '/device/unbinding') {
      return [
        const Text('解绑将清除背夹上的配对、设置和本机录音。未下载的内容可能丢失。'),
        to('先查看文件', '/device/storage'),
        action('解除绑定', () async {
          if (!await confirm('确认解绑并清除背夹数据？')) return;
          await for (final step in clip.unbind()) {
            if (!mounted) break;
            setState(() => progress = step.text + (step.needForget ? ' 请在系统蓝牙设置中忽略此设备。' : ''));
          }
        }),
        Text(progress),
        to('蓝牙设置说明', '/device/forget'),
      ];
    }
    if (path == '/device/reclaim') {
      return [
        if (clip.view.value.phase != ClipPhase.wasReset)
          Text(clip.view.value.title)
        else ...[
          action('是我，重新绑定', () => clip.answerReset(ResetAnswer.mine)),
          action('保持锁定', () => clip.answerReset(ResetAnswer.notMe)),
          action('释放设备', () async {
            if (await confirm('允许其他账号绑定这台设备？')) await clip.answerReset(ResetAnswer.release);
          }),
        ],
      ];
    }
    if (path == '/device/taken' || path == '/device/locked') {
      return [
        const Text('如果设备仍属于其他账号，请先联系原机主解绑。'),
        action('申请人工核实', () async {
          final device = await prompt('设备编号');
          if (device == null || !mounted) return;
          final note = await prompt('说明设备来源');
          if (note == null || !mounted) return;
          if (!await confirm('将编号和说明发送给账号服务？')) return;
          await b.account.askRelease(device.trim(), note);
          message = '申请已提交。';
        }),
      ];
    }
    return pairing();
  }

  List<Widget> privacy() {
    final kind = path.split('/').last;
    if (agreements.containsKey(kind)) return [LegalText(kind)];
    if (kind == 'data') {
      return [
        action('导出本机业务数据', () async {
          message = await b.prefs.exportAll();
        }),
        action('清空本机数据', () async {
          if (!await confirm('清空本机业务数据和凭证？此操作不可撤销。')) return;
          await b.prefs.eraseAll();
          message = '已清空。';
        }),
      ];
    }
    return [
      for (final e in agreements.entries) to(e.value.$1, '/privacy/${e.key}'),
      SwitchListTile(
        title: const Text('允许录音上云'),
        subtitle: const Text('所选语音和模型服务可处理录音、转写和纪要。'),
        value: b.clip.settings.value.cloudOk ?? false,
        onChanged: busy
            ? null
            : (value) => run(() async {
                if (value && !await confirm('确认允许将录音交给配置的云服务处理？')) return;
                await b.clip.setSettings(ClipSettings(cloudOk: value));
              }),
      ),
      to('导出或清空数据', '/privacy/data'),
      to('管理服务授权', '/services'),
    ];
  }

  List<Widget> preferences() {
    final pref = b.prefs.value.value;
    final c = b.clip.settings.value;
    if (path == '/places') {
      return [
        action('出发城市', () async {
          final city = await prompt('出发城市', value: pref.homeCity);
          if (city != null) await b.prefs.save(pref.copyWith(homeCity: city.trim()));
        }),
        for (final home in [true, false]) ...[
          line(home ? '家' : '公司', (home ? pref.home : pref.office)?.name ?? '未设置'),
          group([
            action('搜索地点', () async {
              final q = await prompt('地点关键词');
              if (q == null || q.trim().isEmpty) return;
              final places = await b.prefs.searchPlace(q.trim());
              if (!mounted) return;
              if (places.isEmpty) {
                message = '没有找到地点。';
                return;
              }
              final i = await showDialog<int>(
                context: context,
                builder: (ctx) => SimpleDialog(
                  title: const Text('选择地点'),
                  children: [
                    for (final (i, x) in places.indexed)
                      SimpleDialogOption(
                        onPressed: () => Navigator.pop(ctx, i),
                        child: Text('${x.name}  ${x.address}'),
                      ),
                  ],
                ),
              );
              if (i != null) {
                await b.prefs.save(home ? pref.copyWith(home: places[i]) : pref.copyWith(office: places[i]));
              }
            }),
            action(
              '清除',
              () => b.prefs.save(home ? pref.copyWith(clearHome: true) : pref.copyWith(clearOffice: true)),
            ),
          ]),
        ],
      ];
    }
    return [
      for (final x in <(String, bool?, ClipSettings Function(bool))>[
        ('会议', c.pushJoin, (v) => ClipSettings(pushJoin: v)),
        ('叫车', c.pushRide, (v) => ClipSettings(pushRide: v)),
        ('机票比价', c.pushPrice, (v) => ClipSettings(pushPrice: v)),
        ('待办', c.pushTodo, (v) => ClipSettings(pushTodo: v)),
        ('自动熄屏', c.autoOff, (v) => ClipSettings(autoOff: v)),
        ('录音后同步', c.recSync, (v) => ClipSettings(recSync: v)),
        ('录音实时字幕', c.caption, (v) => ClipSettings(caption: v)),
      ])
        SwitchListTile(
          title: Text(x.$1),
          value: x.$2 ?? false,
          onChanged: busy ? null : (v) => run(() => b.clip.setSettings(x.$3(v))),
        ),
      to('常用地点', '/places', pref.homeCity),
    ];
  }

  List<Widget> pairing() => [
    const Text('让背夹进入配对模式。核对两端显示的六位数字，相同再按背夹左键。'),
    action('扫描背夹二维码', () async {
      if (!await ensurePerm(context, Perm.camera) || !mounted) return;
      await _scan?.cancel();
      scanningCode = true;
    }),
    if (scanningCode)
      SizedBox(
        height: 265,
        child: CodeScanner(
          host: context.host,
          onCode: (value) {
            if (!scanningCode || busy) return;
            setState(() => scanningCode = false);
            run(() async {
              final adv = await b.clip.findByCode(value);
              if (adv == null) {
                message = '没有发现这台背夹。';
                return;
              }
              devices = [adv];
              progress = '请核对设备编号后点按连接。';
            });
          },
          onFail: (_) {
            if (mounted) {
              setState(() {
                scanningCode = false;
                progress = '不能使用相机，可以搜索附近的背夹。';
              });
            }
          },
        ),
      ),
    action('搜索附近的背夹', () async {
      scanningCode = false;
      if (!await ensurePerm(context, Perm.bluetooth) || !mounted) return;
      await _scan?.cancel();
      devices = [];
      progress = '搜索中…';
      _scan = b.clip.scan().listen(
        (list) {
          if (mounted) {
            setState(() {
              devices = list;
              progress = list.isEmpty ? '尚未发现背夹' : '请选择要连接的设备';
            });
          }
        },
        onError: (Object e) {
          if (mounted) setState(() => progress = e is BrainError ? e.text : '无法扫描，请检查蓝牙权限');
        },
      );
    }, main: true),
    if (progress.isNotEmpty) Text(progress),
    for (final adv in devices)
      line(adv.name, '${adv.tail} · ${adv.rssi} dBm', () => run(() => watchBind(b.clip.bind(adv)))),
    if (b.clip.view.value.deviceId != null) to('查看设备', '/device'),
    to('蓝牙授权', '/permissions'),
    to('账号与本机模式', '/account'),
  ];
  List<Widget> diag() {
    final d = b.diag, v = d.view.value;
    return [
      line(v.verdict.isEmpty ? '等待检查' : v.verdict, '已检查 ${v.done} / ${v.total} 项'),
      if (v.running) LinearProgressIndicator(value: v.total == 0 ? null : v.done / v.total),
      if (v.ask case final a?) ...[
        Text(a.item.ask ?? a.title),
        group([
          action('符合', () => d.answer(a.item.id, true)),
          action('不符合', () => d.answer(a.item.id, false)),
        ]),
      ],
      if (v.running)
        action('停止检查', d.stop)
      else
        group([
          action('快速自检', () => d.start(EDiagSuite.quick), main: true),
          action('完整自检', () async {
            if (await confirm('将测试屏幕、声音、无线和存储。请先结束录音和通话。')) await d.start(EDiagSuite.full);
          }),
          action('读取上次结果', d.loadLast),
        ]),
      group([
        action('导出报告', () async {
          message = await d.report();
        }),
        action('读取埋点', () async {
          final events = await d.events();
          message = '共读取 ${events.length} 条事件。可导出报告排查。';
        }),
        action('崩溃记录', () async {
          final r = await d.crash();
          message = r.found ? r.why ?? '有崩溃记录' : '没有崩溃记录';
        }),
      ]),
      for (final r in v.rows)
        line(r.title, '${r.item.st.wire}  ${r.item.val ?? ''}${r.item.unit ?? ''}\n${r.why}'),
    ];
  }

  Future<void> _files({bool more = false}) async {
    if (!more) {
      files = [];
      cursor = null;
      await b.files.refresh();
    }
    final p = await b.files.list(kind, cursor: more ? cursor : null);
    files = [...files, ...p.items];
    cursor = p.next;
  }

  List<Widget> storage() {
    final f = b.files;
    return [
      if (f.info.value case final s?) line('剩余可录 ${s.freeMin} 分钟', '空闲 ${s.free} KB · ${s.unsynced} 条未同步'),
      group([
        for (final e in EFsKind.values)
          ChoiceChip(
            label: Text(const ['录音', '闪记', '通话', '导出', '日志', '回收站'][e.index]),
            selected: e == kind,
            onSelected: busy
                ? null
                : (_) => run(() async {
                    kind = e;
                    await _files();
                  }),
          ),
      ]),
      action('刷新文件', _files),
      for (final i in files) ...[
        line(i.title, '${i.bytes} 字节'),
        group([
          if (kind == EFsKind.trash)
            action('恢复', () async {
              await f.restore([i.id]);
              await _files();
            })
          else ...[
            action('下载到手机', () async {
              message = await f.download(kind, i.id);
            }),
            action('移到回收站', () async {
              if (await confirm('将「${i.title}」移到回收站？')) {
                await f.remove(kind, [i.id]);
                await _files();
              }
            }),
          ],
        ]),
      ],
      if (cursor != null) action('下一页', () => _files(more: true)),
      action('清理已同步的音频', () async {
        final p = await f.cleanPreview();
        if (!mounted) return;
        if (p.n == 0) {
          message = '没有可清理的音频。';
          return;
        }
        if (await confirm('清理背夹上的 ${p.n} 条音频（${p.kb} KB）？手机中的副本将保留。')) {
          await f.clean();
          await _files();
        }
      }),
    ];
  }

  List<Widget> calls() {
    final a = b.calls, c = a.live.value;
    return [
      const Text('模拟来电使用测试对话。没有语音服务或未连接背夹时，仅显示文字。'),
      if (c == null || c.phase == ECallPhase.ended)
        action('模拟快递来电', () => a.simulate(script: 'parcel'), main: true),
      if (c != null) ...[
        line(c.demo ? '演示来电' : c.name, c.phase.wire),
        for (final l in c.lines) line(l.who.wire, l.text),
        if (c.phase != ECallPhase.ended)
          group([
            if (c.demo)
              action('代替来电者说话', () async {
                final t = await prompt('对方说');
                if (t != null) await a.peerSay(t);
              }),
            if (c.can & 1 != 0) action('接听', () => a.cmd(ECallCmd.answer)),
            if (c.can & 2 != 0) action('拒接', () => a.cmd(ECallCmd.reject)),
            if (c.demo || c.can & 16 != 0) action('挂断', () => a.cmd(ECallCmd.hangup)),
          ]),
      ],
      if (c != null && c.backend == ECallBackend.phone && c.phase == ECallPhase.owner) ...[
        const Text('开启免提并征得对方同意后，在背夹上开始旁听。仅本次通话有效。'),
        action(c.listening ? '撤销本次旁听授权' : '允许本次通话字幕', () async {
          if (!c.listening && !await confirm('已征得对方同意，允许把本次免提通话送到语音识别服务？')) return;
          if (a.live.value?.id != c.id || a.live.value?.phase != ECallPhase.owner) return;
          await a.cmd(ECallCmd.listen);
        }),
      ] else if (path == '/call/listen')
        const Text('手机接通来电后，才可授权本次免提旁听。'),
      section('接听方式'),
      action('编辑称呼和开场白', () async {
        final x = a.setup.value;
        final owner = await prompt('如何称呼你', value: x.owner);
        if (!mounted || owner == null) return;
        final opening = await prompt('开场白', value: x.opening);
        if (opening == null) return;
        await a.saveSetup(
          CallSetup(
            owner: owner,
            opening: opening,
            voice: x.voice,
            persona: x.persona,
            hotwords: x.hotwords,
            rules: x.rules,
            contacts: x.contacts,
          ),
        );
        message = '已保存到本机。';
      }),
      action(
        '试听开场白',
        () => a.tryVoice(
          a.setup.value.voice,
          a.setup.value.opening.isEmpty ? '您好，我是电话助理。' : a.setup.value.opening,
        ),
      ),
      if (a case final RelayVerification relay) ...[
        section('云端代接'),
        if (b.account.view.value.signedIn) ...[
          line(a.relay.value.text, a.relay.value.number ?? ''),
          group([
            action('刷新验证状态', relay.readRelay),
            action('启用并同步规则', () async {
              if (await confirm('将电话助理的设置、规则、热词和联系人发送到当前账号的云端并启用代接？')) await a.setRelay(true);
            }),
            if (a.relay.value.on) ...[
              action('开始验证', () => relay.verifyRelay(start: true)),
              action('取消验证', () => relay.verifyRelay(start: false)),
              action('关闭代接', () async {
                if (await confirm('关闭云端代接后还需在手机上取消呼叫转移。确认关闭？')) await a.setRelay(false);
              }),
            ],
          ]),
        ] else
          to('登录云端账号', '/account'),
      ],
      for (final status in a.abilities.value) line(status.name, status.text),
      if (a.config.value.popup != null)
        SwitchListTile(
          title: const Text('来电弹屏'),
          value: a.config.value.popup!,
          onChanged: busy ? null : (v) => run(() => a.setConfig(CallConfig(popup: v))),
        ),
      to('配置语音和模型', '/services'),
    ];
  }

  List<Widget> services() {
    if (path == '/services/import') {
      return [
        const Text('粘贴 pisen-next.provision/1 配置内容。先预览将要更改的服务，再确认存入系统钥匙串。'),
        action('粘贴配置并预览', () async {
          final value = await prompt('配置 JSON', secret: true);
          if (value == null || value.trim().isEmpty) return;
          final bytes = utf8.encode(value);
          final preview = await b.connect.previewImport(bytes);
          message = [...preview.applied, ...preview.skipped, ...preview.problems].join('\n');
          if (!mounted || preview.problems.isNotEmpty || preview.applied.isEmpty) return;
          if (!await confirm('导入以下配置？\n$message')) return;
          final result = await b.connect.importFile(bytes);
          message = [...result.applied, ...result.skipped, ...result.problems, '请妥善保管原始文件并清空剪贴板。'].join('\n');
        }),
      ];
    }
    final all = b.connect.services.value;
    final s = all.where((x) => x.id.name == id).firstOrNull;
    if (s == null) {
      return [
        to('导入配置', '/services/import'),
        for (final item in all)
          to(item.name, '/services/edit?id=${item.id.name}', '${item.gives}\n${item.state.text}'),
      ];
    }
    return [
      line(s.name, s.gives),
      Text(s.state.text),
      if (s.fields.isNotEmpty)
        action('编辑连接信息', () async {
          final draft = <String, String>{};
          final saved = await showDialog<bool>(
            context: context,
            builder: (ctx) => AlertDialog(
              title: Text(s.name),
              scrollable: true,
              content: Column(
                mainAxisSize: MainAxisSize.min,
                children: [
                  for (final f in s.fields)
                    TextFormField(
                      initialValue: f.kind == FieldKind.secret ? '' : f.value,
                      obscureText: f.kind == FieldKind.secret,
                      autocorrect: false,
                      enableSuggestions: false,
                      decoration: InputDecoration(labelText: f.label, helperText: f.hint, helperMaxLines: 3),
                      onChanged: (value) => draft[f.key] = value.trim(),
                    ),
                ],
              ),
              actions: [
                TextButton(onPressed: () => Navigator.pop(ctx, false), child: const Text('取消')),
                FilledButton(onPressed: () => Navigator.pop(ctx, true), child: const Text('保存')),
              ],
            ),
          );
          if (saved != true || draft.isEmpty) return;
          await b.connect.save(s.id, draft);
          message = '已保存，请测试连接。';
        }),
      if (s.oauth) action('打开授权', () => b.connect.authorize(s.id)),
      action('测试连接', () async {
        final rows = <String>[];
        await for (final t in b.connect.test(s.id)) {
          rows.add('${t.name} · ${t.ok ? '通过' : '失败'} ${t.detail}');
          if (mounted) setState(() => message = rows.join('\n'));
        }
      }),
      action('断开服务', () async {
        if (await confirm('断开 ${s.name} 并移除本机凭证？')) await b.connect.remove(s.id);
      }),
    ];
  }

  List<Widget> settings() {
    if (path == '/device/wifi') {
      final v = b.clip.wifi.value;
      return [
        action('扫描网络', b.clip.scanWifi),
        for (final ap in v.found)
          line(
            ap.ssid,
            '${ap.rssi ?? ''} dBm',
            () => run(() async {
              final key = ap.lock == false ? '' : await prompt('Wi-Fi 密码', secret: true);
              if (key != null) await b.clip.setWifi(ap.ssid, password: key);
            }),
          ),
        if (v.saved.isNotEmpty) section('已保存'),
        for (final ap in v.saved)
          line(
            ap.ssid,
            '移除网络',
            () => run(() async {
              if (await confirm('移除 ${ap.ssid}？')) await b.clip.removeWifi(ap.ssid);
            }),
          ),
      ];
    }
    if (path == '/device/firmware') {
      final v = b.ota.view.value;
      return [
        line(v.text, v.notes),
        LinearProgressIndicator(value: v.pct / 100),
        action('检查更新', b.ota.check),
        if (v.phase == OtaPhase.available)
          action('开始升级', () async {
            if (await confirm('确认升级到 ${v.next}？')) await b.ota.start();
          }),
        if ([OtaPhase.sending, OtaPhase.downloading].contains(v.phase)) action('取消', b.ota.cancel),
      ];
    }
    if (path == '/device/settings') {
      final s = b.clip.settings.value;
      return [
        SwitchListTile(
          title: const Text('勿扰模式'),
          value: s.dnd ?? false,
          onChanged: busy ? null : (v) => run(() => b.clip.setSettings(ClipSettings(dnd: v))),
        ),
        SwitchListTile(
          title: const Text('熄屏常显'),
          value: s.aod ?? false,
          onChanged: busy ? null : (v) => run(() => b.clip.setSettings(ClipSettings(aod: v))),
        ),
        for (final key in ['亮度', '音量'])
          line(
            key,
            '${(key == '亮度' ? s.bri : s.vol) ?? '—'}',
            () => run(() async {
              final v = int.tryParse(await prompt('$key（1–100）') ?? '');
              if (v == null) return;
              if (v < 1 || v > 100) throw const BrainError('请输入 1 到 100 之间的数值。');
              await b.clip.setSettings(key == '亮度' ? ClipSettings(bri: v) : ClipSettings(vol: v));
            }),
          ),
      ];
    }
    if (path == '/card') {
      final card = b.badge.mine.value;
      return [
        line(card.name, card.org),
        to('收到的名片', '/card/received'),
        action('更换名片链接', () async {
          if (await confirm('旧的名片链接将失效，确认更换？')) await b.badge.renew();
        }),
        action('编辑名片', () async {
          final name = await prompt('姓名', value: card.name);
          if (name == null || !mounted) return;
          final org = await prompt('公司', value: card.org);
          if (org == null || !mounted) return;
          final phone = await prompt('电话', value: card.phone);
          if (phone == null) return;
          await b.badge.save(
            MyBadge(
              name: name,
              org: org,
              phone: phone,
              title: card.title,
              email: card.email,
              note: card.note,
              showPhone: card.showPhone,
              showEmail: card.showEmail,
              on: card.on,
              until: card.until,
              url: card.url,
            ),
          );
        }),
      ];
    }
    final a = b.account, v = a.view.value;
    return [
      line(v.who.isEmpty ? '账号' : v.who, v.text),
      if (v.server != null) Text(v.server.toString()),
      if (v.signedIn) ...[
        action('退出登录', a.signOut),
        action('注销账号', () async {
          if (await confirm('注销会永久删除云端数据，需要先解绑。确认注销？')) await a.deleteAccount();
        }),
      ] else ...[
        action('配置云端地址', () async {
          final u = await prompt('服务器地址', value: v.server?.toString() ?? '');
          if (u != null) await a.useCloud(Uri.parse(u));
        }),
        action('验证码登录', () async {
          final phone = await prompt('手机号');
          if (phone == null) return;
          await a.sendCode(phone);
          if (!mounted) return;
          final code = await prompt('短信验证码', secret: true);
          if (code != null) await a.signIn(phone, code);
        }),
        action('仅用本机', a.useLocal),
      ],
    ];
  }
}

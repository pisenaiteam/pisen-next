/// 导出全部数据：手机上存的内容，一个文件原样放一个，再加一份说明，打成一个 ZIP。
///
/// 密钥在钥匙串里，不在这儿，[packAll] 碰都不碰它。
library;

import 'dart:convert';
import 'dart:typed_data';

import '../fmt.dart';
import '../kernel.dart';
import '../live.dart';
import '../store.dart';
import 'zip.dart';

/// 原声最多放多少。整个包要先在内存里拼好（[Store.export] 只收整块），放多了手机会把 App 关掉。
/// 按 24 kbps 算大约 19 小时。待样机定。
const int kSoundMax = 200 * 1024 * 1024;

/// 放进去的每一类是什么，写进说明。按存盘的名字，文件和同名的文件夹算一类。
const Map<String, String> _kinds = {
  'todo': '待办，包括最近删掉的',
  'plan': '日程',
  'rec': '录音的原声、转写的文字、三句话和待办。一条记录一个文件夹；原声是 .opus 文件，一分钟一段，用 VLC 这类播放器能放',
  'talk': '对背夹说过的话，和助理的回答',
  'calls': '来电记录',
  'badge': '我的名片，收到的名片',
  'ride': '打车',
  'price': '比价',
  'join': '提醒过的会',
  'cards': '推到背夹上的卡',
  'today': '「今天」页上的内容',
  'prefs': '偏好、常用地点、常用词',
};

/// 不放的：跟用户的内容没关系，或者离开这部手机就没有用。别的都放，以后多出来的文件也不会漏。
const Set<String> _skip = {
  'clip', 'account', 'connect', // 绑定、登录、授权办到哪一步
  'acts', 'diag', 'trace', // 办过的事的编号、自检、日志
  'files', 'ota', // 下到一半的文件、升级包
  'export', // 以前导出的
};

String _kind(String name) => name.split('/').first.replaceFirst(RegExp(r'\.json$'), '');

/// 返回压缩包，和里面有几个文件。
Future<({Uint8List data, int files})> packAll(Kernel k) async {
  final zip = Zip(), now = k.now(), kinds = <String>{};
  var missed = 0;
  Future<void> put(StoreItem f, {required bool squeeze}) async {
    final Uint8List? b;
    try {
      b = await k.store.bytes(f.name);
    } on Object {
      missed++;
      return;
    }
    if (b == null) return; // 列出来以后刚被删掉
    kinds.add(_kind(f.name));
    zip.add('data/${f.name}', b, f.at, squeeze: squeeze);
  }

  final sounds = <String, List<StoreItem>>{};
  final all = [
    for (final f in await k.store.list(''))
      if (!_skip.contains(_kind(f.name))) f,
  ]..sort((a, b) => a.name.compareTo(b.name));
  for (final f in all) {
    // 一条记录的几段要放都放，不放都不放。
    if (f.name.startsWith('rec/') && !f.name.endsWith('.json')) {
      (sounds[f.name.substring(0, f.name.lastIndexOf('/'))] ??= []).add(f);
    } else {
      await put(f, squeeze: f.name.endsWith('.json'));
    }
  }

  // 从最近的放起，放不下就到此为止：用户好记，「哪天以前的没有」。
  var used = 0, left = 0, leftBytes = 0;
  final recent = sounds.values.toList()..sort((a, b) => b.last.at.compareTo(a.last.at));
  for (final l in recent) {
    final size = l.fold(0, (n, f) => n + f.bytes);
    if (left > 0 || used + size > kSoundMax) {
      left++;
      leftBytes += size;
      continue;
    }
    used += size;
    for (final f in l) {
      await put(f, squeeze: false);
    }
  }

  final mark = 'AI 生成 · PISEN Next · ${_stamp(now)}';
  final readme = [
    'PISEN Next 全部数据',
    '${now.year}年${now.month}月${now.day}日 ${fmtClock(now)} 导出',
    '',
    if (kinds.isEmpty)
      '手机上还没有内容。'
    else ...[
      '内容都在 data 文件夹里。.json 是文字，用电脑上的记事本或浏览器就能打开：',
      for (final MapEntry(:key, :value) in _kinds.entries)
        if (kinds.contains(key)) '· $key：$value',
      for (final key in kinds.difference(_kinds.keys.toSet())) '· $key',
    ],
    '',
    '没放进来的：',
    '· 各项服务的 key、登录信息、背夹的绑定凭证。这些只留在手机里。',
    '· 自检和日志。要的话到「帮助与反馈」里单独导出。',
    if (left > 0) '· 比较早的 $left 条录音的原声，一共 ${fmtKb(leftBytes ~/ 1024)}，一个包装不下。文字都在。要听哪一条，到「记录」里点开它，单独导出声音。',
    if (missed > 0) '· 有 $missed 个文件没读出来。过一会儿再导出一次。',
    '',
    // 哪些是大模型写的，要标出来（docs/08 第 13 节、docs/12 的 L11）。
    '录音的三句话和待办、来电的摘要、助理的回答是大模型写的。',
    '${kinds.contains('rec') ? kAiMarkRec : kAiMark}。',
    '',
    '（$mark）',
    '',
  ].join('\r\n');
  zip.add('说明.txt', utf8.encode(readme), now);
  if (zip.count == 1 && missed > 0) {
    throw const BrainError('手机上存的内容暂时读不出来。解锁一次手机，再打开 App。', fix: Fix.retry, code: 'locked');
  }
  return (data: zip.close(mark), files: zip.count);
}

/// 这一份的编号：什么时候导出的。
String _stamp(DateTime t) {
  String two(int v) => '$v'.padLeft(2, '0');
  return '${t.year}${two(t.month)}${two(t.day)}-${two(t.hour)}${two(t.minute)}';
}

/// 存储这一块对用户说的话，和背夹给的列表、用量先检查再用。
///
/// 背夹回的错误名一个管好几件事：busy 可能是正在传文件、正在检查，也可能是录音盘借给了电脑。
/// 要连着录音盘现在的样子一起看，才说得清是怎么回事、下一步做什么。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../fmt.dart';
import '../ids.dart';
import '../live.dart';

/// 存储页的路径（docs/10 第 2 节，app/lib/pages/device/routes.dart）。
const String kStorageRoute = '/device/storage';

/// 「今天」页上提醒空间和录音盘的那张卡。
const String kDiskCard = 'fs-disk';

/// 剩不到这么多提醒，回到那么多才收，免得在线上来回跳。和背夹自己出卡的门限一样（pn_fsman_i.h、docs/03 M06）。
const int kLowKb = 50 * 1024;
const int kLowOffKb = 60 * 1024;

/// 录音盘最大当它有多大。现在用的是 512 MB（docs/01），到 1 TB 还认；再大就是乱写的。
const int _diskMax = 1 << 30;

/// 还能录多久最多写到多少分钟，也是防乱写：一年。
const int _minMax = 366 * 24 * 60;

/// 录音盘现在为什么用不了。能用、还不知道，是空的。
String diskTrouble(FsInfo? f) => switch (f?.st) {
  EFsState.none => '背夹没找到录音盘，录不了音，别的功能照常用。到「硬件自检」里测一下录音盘，测不过就联系客服。',
  EFsState.fault => '${_why(f!)}。先点「修复」，不会删录音；修不好，再到「硬件自检」里测一下录音盘。',
  EFsState.usb => '录音盘正借给电脑用。先在电脑上弹出，再点「断开」，或者直接拔掉线。',
  EFsState.busy => '背夹正在检查或者清空录音盘，做完再来。',
  _ => '',
};

String _why(FsInfo f) => (f.err ?? '').isEmpty ? '录音盘用不了' : f.err!;

/// 把背夹回的错误换成这件事上说得通的话。[again] = 好了以后再做什么，如「再点一次清理」。
BrainError whyNot(BrainError e, FsInfo? disk, String again) {
  BrainError say(String text, Fix fix) =>
      BrainError(text, fix: fix, arg: e.arg, code: e.code, maybeDone: e.maybeDone);
  final trouble = diskTrouble(disk);
  return switch (e.code) {
    ClipErr.noMedia || ClipErr.busy when trouble.isNotEmpty => say(trouble, Fix.none),
    ClipErr.noMedia => say('背夹刚才读不了录音盘。$again。', Fix.retry),
    ClipErr.busy => say('背夹正在传文件，或者在忙别的。等一会儿$again。', Fix.retry),
    ClipErr.recording => say('背夹正在录音。停下录音，$again。', Fix.retry),
    ClipErr.inCall => say('正在通话。打完电话，$again。', Fix.retry),
    ClipErr.notFound => say('背夹上已经没有这个了。下拉刷新看看。', Fix.none),
    ClipErr.io => say('录音盘读写出错。$again；还不行就点「修复」。', Fix.retry),
    _ => e,
  };
}

/// 「今天」页的提醒；没什么好提醒的是 null。[shown] = 已经提醒着。
///
/// 还能录多久写得粗一点：数字一变，用户划掉的卡就会再冒出来。
({String title, String line, Level level})? diskNotice(FsInfo f, {required bool shown}) {
  if (f.st == EFsState.none) return (title: '背夹没找到录音盘', line: diskTrouble(f), level: Level.bad);
  if (f.st == EFsState.fault) return (title: '背夹的录音盘用不了', line: diskTrouble(f), level: Level.bad);
  if ((f.st != EFsState.ok && f.st != EFsState.off) || f.total == 0) return null;
  if (f.free > (shown ? kLowOffKb : kLowKb)) return null;
  final left = f.freeMin < 10
      ? '录不了几分钟了'
      : '还能录约 ${fmtSpan(Duration(minutes: f.freeMin < 60 ? f.freeMin ~/ 10 * 10 : f.freeMin ~/ 60 * 60))}';
  return (
    title: '背夹快放不下录音了',
    line: f.unsynced > 0 ? '$left。有 ${f.unsynced} 场还没传到手机，传完就能清出地方。' : '$left。已经在手机里的声音可以从背夹上清掉，文字都留着。',
    level: Level.warn,
  );
}

/* ---------------- 先检查再用 ---------------- */

int _in(int v, int max) => v < 0 ? 0 : (v > max ? max : v);

FsInfo saneInfo(FsInfo f) {
  final total = _in(f.total, _diskMax);
  return FsInfo(
    st: f.st,
    total: total,
    free: _in(f.free, total),
    rec: _in(f.rec, _diskMax),
    text: _in(f.text, _diskMax),
    trash: _in(f.trash, _diskMax),
    export: _in(f.export, _diskMax),
    log: _in(f.log, _diskMax),
    freeMin: _in(f.freeMin, _minMax),
    unsynced: _in(f.unsynced, Lim.recMax),
    cleanable: _in(f.cleanable, _diskMax),
    err: switch (cut(f.err ?? '', 48)) {
      '' => null,
      final e => e.replaceAll(RegExp(r'[。！？]+$'), ''),
    },
  );
}

/// 编号要拿来当目录名、再发回给背夹，只认这两种写法：记录的编号、导出和日志的文件名（docs/07 第 16 节、pn_fsman.c 的 fsm_name_ok）。
final _recId = RegExp(r'^[rmcp][0-9A-Za-z-]{1,31}$');
final _fileName = RegExp(r'^[0-9A-Za-z_-][0-9A-Za-z._-]{0,46}$');

bool byRecord(EFsKind k) => k != EFsKind.export && k != EFsKind.log;
bool itemIdOk(EFsKind k, String id) => (byRecord(k) ? _recId : _fileName).hasMatch(id);

/// 背夹给的一条。看不懂的返回 null，不显示。
FsItem? saneItem(EFsKind kind, FsItem i, DateTime now) {
  if (i.kind != kind || !itemIdOk(kind, i.id)) return null;
  // 明天以后的时间是钟不准时写的，当不知道。
  final at = i.at > 0 && i.at <= toSec(now) + 86400 ? i.at : 0;
  final title = cut(i.title, Lim.titleMax);
  return FsItem(
    kind: kind,
    id: i.id,
    title: title.isNotEmpty ? title : kindName(kind, i.id),
    bytes: _in(i.bytes, 1 << 40),
    at: at,
    audio: i.audio,
    files: i.files == null ? null : _in(i.files!, 9999),
    expire: (i.expire ?? 0) > 0 ? i.expire : null,
  );
}

/// 没有标题时叫什么。
String kindName(EFsKind k, String id) => switch (k) {
  EFsKind.export || EFsKind.log => id,
  _ => switch (id[0]) {
    'r' => '录音',
    'c' => '对话',
    'p' => '通话',
    _ => '闪记',
  },
};

/// 演示的存储：用了多少、每一类有什么、下载、清理、回收站、连电脑。
/// 占多少是按记录的长短算出来的，删了、清了，数字跟着变。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../files/words.dart' show diskNotice, diskTrouble, kDiskCard, kStorageRoute, whyNot;
import '../fmt.dart';
import '../ids.dart';
import '../live.dart';
import 'scene.dart';
import 'world.dart';

/// 录音盘能用的大小（docs/01：512 MB 的 SD NAND，格式化后约 480 MB）。
const int _kTotalKb = 480 * 1024;

/// 一分钟录音多大。和 testing.dart 里假背夹的剩余空间、剩余分钟数是同一个比例。
const int _kKbPerMin = 215;

/// 每条记录的文字、标记占多少。
const int _kTextKb = 40;

/// 一页给几条，够看出「往下翻还有」。
const int _kPage = 10;

/// 回收站留几天（api.dart）。
const int _kTrashDays = 7;

const int _kTicks = 10;
const int _kTickMs = 200;

/// 下到一半断开了，最多等它 10 分钟。和真的一样（files/pull.dart）。
const int _kBackTicks = 10 * 60 * 1000 ~/ _kTickMs;

const BrainError _kGone = BrainError('和背夹断开了。让它靠近手机，再点一次下载，会从断的地方接着。', fix: Fix.connect, code: 'no_clip');

/// 等人在背夹上按一下。
const int _kPressMs = 2500;
const int _kCheckMs = 1500;

int audioKb(Duration d) => (d.inSeconds * _kKbPerMin / 60).ceil();

/// 反过来：这么大的录音有多长。
Duration audioDur(int bytes) => Duration(seconds: bytes ~/ 1024 * 60 ~/ _kKbPerMin);

EFsKind? _fsKind(ERecKind k) => switch (k) {
  ERecKind.meeting => EFsKind.rec,
  ERecKind.memo => EFsKind.memo,
  ERecKind.call => EFsKind.call,
  _ => null,
};

/// 正在传的一份。
final class _Pull {
  late final Future<void> done;

  /// 取消了。马上又点一次的是新的一份，互不相干。
  bool off = false;
}

final class DemoFiles implements FileApi {
  DemoFiles(this.w) {
    if (w.scene.hasClip) _seed();
    _broken = w.scene == DemoScene.storageFull ? 2 : 0;
  }

  final DemoWorld w;
  final _own = <FsItem>[];
  final _trash = <FsItem>[];

  /// 回收站里那些不是录音的，原来是哪一类的什么文件。
  final _was = <String, FsItem>{};
  final _pulls = <String, _Pull>{};

  /// 没下成的传到了第几格，再点一次从这里接着。
  final _left = <String, int>{};
  bool _usb = false;

  /// 检查能查出几场要修的录音。
  int _broken = 0;

  @override
  final Cell<FsInfo?> info = Cell(null);
  @override
  final Cell<List<TransferView>> transfers = Cell(const []);

  void _seed() {
    final p = w.plan;
    FsItem one(EFsKind kind, String id, String title, int kb, DateTime at, {int? keep}) => FsItem(
      kind: kind,
      id: id,
      title: title,
      bytes: kb * 1024,
      at: toSec(at),
      expire: keep == null ? null : toSec(p.at(keep, 3)),
    );
    _own.addAll([
      one(EFsKind.export, 'x-2', '${fmtDay(p.at(-1, 0), p.now)}的截屏', 310, p.at(-1, 17, 8)),
      one(EFsKind.export, 'x-1', '供应链周会.md', 24, p.supply.add(const Duration(minutes: 90))),
      for (var d = 0; d < 4; d++)
        one(EFsKind.log, 'l-$d', '运行日志 ${p.at(-d, 0).month}月${p.at(-d, 0).day}日', 480 + 36 * d, p.at(-d, 0)),
    ]);
    _trash.addAll([
      one(EFsKind.trash, 'r-old-1', '试录一段', 1290, p.at(-2, 11), keep: 5),
      one(EFsKind.trash, 'm-old-2', '闪记 09:00', 29, p.at(-5, 9), keep: 2),
    ]);
  }

  /// 重新算一遍用量，告诉背夹状态和存储页。
  void publish() {
    final old = info.value;
    if (!w.clip.bound || (old != null && !w.clip.connected)) return;
    final on = w.records.onClip;
    int sum(Iterable<int> v) => v.fold(0, (a, b) => a + b);
    final rec = sum(on.map((r) => audioKb(r.dur)));
    final text = w.records.rows.value.length * _kTextKb;
    int own(EFsKind k) => sum(_own.where((f) => f.kind == k).map((f) => f.bytes ~/ 1024));
    final trash = sum(_trash.map((f) => f.bytes ~/ 1024));
    final free = _kTotalKb - rec - text - trash - own(EFsKind.export) - own(EFsKind.log);
    final now = FsInfo(
      st: _usb ? EFsState.usb : EFsState.ok,
      total: _kTotalKb,
      free: free < 0 ? 0 : free,
      rec: rec,
      text: text,
      trash: trash,
      export: own(EFsKind.export),
      log: own(EFsKind.log),
      freeMin: free < 0 ? 0 : free ~/ _kKbPerMin,
      unsynced: on.where((r) => r.audio == EAudioWhere.clip).length,
      cleanable: sum(on.where((r) => r.audio == EAudioWhere.both).map((r) => audioKb(r.dur))),
    );
    info.value = now;
    w.clip.patch((s) => s.copyWith(fs: now));
    w.today.disk(diskNotice(now, shown: w.today.cards.value.any((c) => c.id == kDiskCard)));
  }

  /// 录音盘借给电脑了。
  bool get lent => _usb;

  /// 要读写录音盘的事，先过这一关。
  void need() {
    w.clip.needClip();
    if (_usb) throw BrainError(diskTrouble(info.value), code: ClipErr.busy);
  }

  /// 背夹不肯做，为什么。[again] = 好了以后怎么再来一次。
  BrainError _no(String code, [String again = '']) => whyNot(BrainError('', code: code), info.value, again);

  /// 新绑上一台，盘是空的。
  void attach() {
    _clear();
    info.value = null;
    publish();
  }

  void _clear() {
    _own.clear();
    _trash.clear();
    _was.clear();
    _broken = 0;
    _usb = false;
  }

  /// 解绑了：背夹上的都清掉，手机里的还在。
  void detach() {
    _empty();
    info.value = null;
  }

  /// 背夹上什么都没有了，正在下的、没下完的也接不上了。
  void _empty() {
    for (final t in transfers.value) {
      cancel(t.id);
    }
    w.records.clipAudioGone([for (final r in w.records.onClip) r.id]);
    _clear();
  }

  @override
  Future<void> refresh() async {
    need();
    await w.pause(kQuick);
    publish();
  }

  /* ---------------- 列表 ---------------- */

  List<FsItem> _items(EFsKind kind) {
    if (kind == EFsKind.trash) return _trash;
    return [
      for (final r in w.records.onClip)
        if (_fsKind(r.kind) == kind)
          FsItem(
            kind: kind,
            id: r.id,
            title: r.title,
            bytes: audioKb(r.dur) * 1024,
            at: r.start == null ? 0 : toSec(r.start!),
            audio: r.audio,
          ),
      ..._own.where((f) => f.kind == kind),
    ]..sort((a, b) => b.at.compareTo(a.at));
  }

  @override
  Future<({List<FsItem> items, String? next})> list(EFsKind kind, {String? cursor}) async {
    need();
    await w.pause(kQuick);
    final all = _items(kind);
    final from = cursor == null ? 0 : all.indexWhere((f) => f.id == cursor);
    if (from < 0) return (items: const <FsItem>[], next: null);
    final to = from + _kPage;
    return (items: all.skip(from).take(_kPage).toList(), next: to < all.length ? all[to].id : null);
  }

  /* ---------------- 传 ---------------- */

  List<TransferView> _but(String id) => [
    for (final t in transfers.value)
      if (t.id != id) t,
  ];

  /// 一格一格地传。同一个文件点两次只传一份。
  Future<void> transfer(String id, String title, int bytes) {
    if (_pulls[id] case final going?) return going.done;
    final p = _pulls[id] = _Pull();
    return p.done = _move(p, id, title, bytes).whenComplete(() {
      if (identical(_pulls[id], p)) _pulls.remove(id);
    });
  }

  Future<void> _move(_Pull p, String id, String title, int bytes) async {
    var i = _left.remove(id) ?? 0, away = 0;
    void show([String? err]) =>
        transfers.value = [..._but(id), TransferView(id, title, bytes * i ~/ _kTicks, bytes, err: err)];
    show();
    while (i < _kTicks) {
      await w.pause(ms(_kTickMs));
      if (p.off) throw const BrainError('已经取消，没有下载完。', code: ClipErr.cancelled);
      if (w.clip.connected && !_usb) {
        i++;
        away = 0;
        show();
      } else if (++away == 1) {
        // 停在这儿等，连上了、盘还回来了自己接着传。
        show(_usb ? '录音盘正借给电脑用，弹出后自动接着传。' : '背夹断开了，连上后自动接着传。');
      } else if (away > _kBackTicks) {
        _left[id] = i;
        show(_kGone.text);
        throw _kGone;
      }
    }
    transfers.value = _but(id);
  }

  /// 正在下的停掉，没下成的收走，再点一次都从头来。
  @override
  void cancel(String transferId) {
    _pulls.remove(transferId)?.off = true;
    _left.remove(transferId);
    transfers.value = _but(transferId);
  }

  @override
  Future<String> download(EFsKind kind, String id) async {
    need();
    final f = _items(kind).where((f) => f.id == id).firstOrNull;
    if (f == null) throw _no(ClipErr.notFound);
    await transfer('${kind.wire}:$id', f.title, f.bytes);
    if (f.audio == EAudioWhere.clip) {
      w.records.clipAudioBoth(id);
    }
    return w.write('${f.title} 演示', 'txt', '这是演示，没有真的文件。\n${f.title}\n${fmtKb(f.bytes ~/ 1024)}\n');
  }

  /* ---------------- 删、找回、清理 ---------------- */

  void _toTrash(FsItem f) {
    if (_own.contains(f)) _was[f.id] = f;
    _trash.insert(
      0,
      FsItem(
        kind: EFsKind.trash,
        id: f.id,
        title: f.title,
        bytes: f.bytes,
        at: f.at,
        audio: f.audio,
        expire: toSec(w.now().add(const Duration(days: _kTrashDays))),
      ),
    );
  }

  /// 手机上删掉一条记录，背夹那份进回收站。
  void trash(RecordRow r) {
    final kind = _fsKind(r.kind);
    final f = kind == null ? null : _items(kind).where((f) => f.id == r.id).firstOrNull;
    if (f != null) _toTrash(f);
  }

  @override
  Future<int> remove(EFsKind kind, List<String> ids, {bool hard = false}) async {
    need();
    List<FsItem> here() {
      final f = [
        for (final f in _items(kind))
          if (ids.contains(f.id)) f,
      ];
      if (f.isEmpty) throw const BrainError('这些已经不在背夹上了。下拉刷新看看。', code: ClipErr.notFound);
      return f;
    }

    // 正在下的先停，它一搬走就读不到了。
    for (final f in here()) {
      cancel('${kind.wire}:${f.id}');
    }
    await w.pause(kQuick);
    // 重新看一遍：连点两下的第二下到这里时，那几个已经删过了。
    final gone = here(), forever = hard || kind == EFsKind.trash;
    if (!forever) gone.forEach(_toTrash);
    final out = {for (final f in gone) f.id};
    if (kind == EFsKind.trash) _trash.removeWhere((f) => out.contains(f.id));
    _own.removeWhere((f) => f.kind == kind && out.contains(f.id));
    w.records.clipAudioGone(out);
    publish();
    // 进回收站的还占着地方，到期清掉才腾出来。
    return forever ? gone.fold<int>(0, (a, f) => a + f.bytes ~/ 1024) : 0;
  }

  @override
  Future<int> restore(List<String> ids) async {
    need();
    await w.pause(kQuick);
    final back = [
      for (final f in _trash)
        if (ids.contains(f.id)) f,
    ];
    if (back.isEmpty) throw const BrainError('「最近删除」里已经没有这些了。下拉刷新看看。', code: ClipErr.notFound);
    _trash.removeWhere(back.contains);
    for (final f in back) {
      final own = _was.remove(f.id);
      own == null ? w.records.clipAudioBack(f) : _own.add(own);
    }
    publish();
    return back.length;
  }

  List<RecordRow> get _safe => [
    for (final r in w.records.onClip)
      if (r.audio == EAudioWhere.both) r,
  ];

  @override
  Future<({int n, int kb})> cleanPreview() async {
    need();
    await w.pause(kQuick);
    return (n: _safe.length, kb: _safe.fold<int>(0, (a, r) => a + audioKb(r.dur)));
  }

  @override
  Future<({int n, int kb})> clean() async {
    need();
    await w.pause(kSlow);
    final gone = _safe;
    w.records.clipAudioGone([for (final r in gone) r.id]);
    publish();
    return (n: gone.length, kb: gone.fold<int>(0, (a, r) => a + audioKb(r.dur)));
  }

  /* ---------------- 检查、清空、连电脑 ---------------- */

  /// 修复、清空、连电脑，要在背夹上按 [yes] 那颗键才真的做。说法和真的一样（files/files.dart）。
  Future<void> _press(String doing, String yes, String again) async {
    if (w.records.live.value != null) throw _no(ClipErr.recording, again);
    w.say('去背夹上确认', '背夹屏上在问要不要$doing。看清楚，再按「$yes」。', level: Level.busy, route: kStorageRoute);
    await w.pause(ms(_kPressMs));
    if (w.clip.connected) return;
    throw BrainError(
      '背夹断开了，$doing这件事说不准办成没有。连上以后先下拉刷新看看，别急着再来。',
      fix: Fix.connect,
      code: 'no_clip',
      maybeDone: true,
    );
  }

  /// 查出什么由背夹说（pn_fsman.c 的 chk_end），下一步怎么办是手机补的。
  @override
  Future<String> check({bool repair = false}) async {
    need();
    if (repair) await _press('修复录音盘', '修复', '再点一次「修复」');
    await w.pause(ms(_kCheckMs));
    final n = _broken;
    if (n == 0) return '没发现问题。';
    if (!repair) return '有 $n 场录音要修复。点「修复」就能修，不会删录音。';
    _broken = 0;
    return '修好了 $n 场录音。';
  }

  @override
  Future<void> format() async {
    need();
    await _press('清空录音盘', '清空', '再点一次「格式化」');
    _empty();
    publish();
  }

  @override
  Future<void> usbDrive(bool on) async {
    w.clip.needClip();
    on ? await _press('让电脑读录音盘', '连接', '再点一次「连电脑」') : await w.pause(kSlow);
    _usb = on;
    publish();
    w.records.recheck();
  }
}

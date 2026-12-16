/// 下载到手机。录音一段一段取，取一段存一段，凑齐了接成一个能直接播放的文件。
///
/// 断开了就在这里等它回来接着传；App 被系统关了，取到的还在，再点一次从断的地方接着。
///
/// 下载成文件不算「已经传到手机」，不回 rec_ack：给出去的文件一天后就清掉（store.dart），
/// 背夹要是因此以为手机有了、把声音删了，就真的没了。「记录」里那份由 rec 管。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;

import '../api.dart';
import '../fmt.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import '../rec/consts.dart' show kRecMaxMs, kSegMaxBytes, kSegMaxMs, kSegsMax;
import '../rec/model.dart' show segFile, segName;
import '../rec/ogg.dart';
import 'words.dart';

/// 断开以后最多等多久。再久多半是人走远了，让他自己再点。待样机定。
const Duration kBackWait = Duration(minutes: 10);

/// 刚接上又断、一点没传动，连着这么多次就不接了。待样机定。
const int kBackMax = 8;

/// 下到一半的留多久。和给出去的文件一样，一天（store.dart）。
const Duration kPartKeep = Duration(days: 1);

/// 同一段内容对不上、读写出错时，最多取几次。待样机定。
const int kPullTries = 3;

/// 连着几段都读不出来，就当是整个盘有问题，不再一段段试下去。待样机定。
const int kBadRow = 3;

const String _dir = 'files';
const String _leftFile = '$_dir/left.json';
const String _resume = '再点一次下载，会从断的地方接着';

/// 这几种是断开了，不是办不成。
final _gone = {ClipError.linkLost, ClipErr.noSession, BrainError.noClip.code};

const BrainError _cancelled = BrainError('已经取消，没有下载完。', code: ClipErr.cancelled);

/// 一段声音。回收站里的问不到段表，只知道有几段，其余是 null。
typedef _Want = ({int n, int? at, int? bytes, int? crc});

class _Job {
  _Job(this.id, this.title, this.total);

  /// 「rec:r261126-1400-7f3a」，也是 [TransferView.id]。
  final String id;
  String title;
  int total;

  /// 已经落定的，和正在传的那一个里到手的。
  int base = 0, part = 0;
  final CancelToken cancel = CancelToken();
  final Completer<void> stopped = Completer();

  /// 彻底停了，不会再写任何东西。
  final Completer<void> over = Completer();
  late final Future<String> result;
  int get done => base + part;
}

class Puller {
  Puller(this.k, this._why, this._tell);
  final Kernel k;

  /// 把背夹回的错误换成说得通的话。
  final Future<BrainError> Function(BrainError e, String again) _why;

  /// 掉一条横幅。
  final void Function(String title, String text) _tell;

  final Cell<List<TransferView>> views = Cell(const []);
  final _rows = <String, TransferView>{};
  final _jobs = <String, _Job>{};

  /// 没下完的：编号 → 标题、多大、什么时候开始的。存着，重启后看得到「上次没下载完」。
  Map<String, ({String title, int total, int at})> _left = {};

  /// 一个一个来：同时取几个会把「记录」自动取声音的路也占满。
  Future<void> _turn = Future.value();
  bool _off = false;

  /// 刚下完的那个，取到的先留着：下得久，人多半走开了，回来再点一次马上就有。
  /// 下一个下完、下次启动就清掉，不会越攒越多。
  String? _fresh;

  bool get busy => _jobs.isNotEmpty;

  /* ---------------- 起停 ---------------- */

  Future<void> start() async {
    _off = false;
    final now = k.now().millisecondsSinceEpoch;
    for (final MapEntry(key: id, value: v) in (await k.store.json(_leftFile) ?? const {}).entries) {
      if (v case {'t': final String t, 'n': final int n, 'at': final int at} when n >= 0) {
        // 手机的钟被往回拨过，算出来是负的，同样当过期。
        if ((now - at).abs() < kPartKeep.inMilliseconds) _left[id] = (title: t, total: n, at: at);
      }
    }
    final have = <String, int>{}, keep = {for (final id in _left.keys) _folder(id): id};
    for (final f in await k.store.list(_dir)) {
      if (f.name == _leftFile) continue;
      final id = keep[f.name.substring(0, f.name.lastIndexOf('/') + 1)];
      id == null ? await k.store.remove(f.name) : have[id] = (have[id] ?? 0) + f.bytes;
    }
    for (final MapEntry(key: id, value: v) in _left.entries) {
      _rows[id] = TransferView(id, v.title, min(have[id] ?? 0, v.total), v.total, err: '上次没下载完。$_resume。');
    }
    _emit();
  }

  /// App 要停了。下到一半的留着，下次接着来。
  void stop() {
    _off = true;
    _stopAll();
  }

  /// 解绑、清空：手上的停掉，下到一半的删掉。停干净了才返回，后面不会再冒出文件来。
  Future<void> drop() async {
    final all = [for (final j in _jobs.values) j.over.future];
    _stopAll();
    // 取消以后马上就停；万一卡在等背夹应答上，它醒来先看取消没有，也不会再写。
    await Future.wait(all).timeout(const Duration(seconds: 2), onTimeout: () => const []);
    _rows.clear();
    _left = {};
    _fresh = null;
    _emit();
    await k.store.remove('$_dir/');
  }

  void _stopAll() {
    for (final j in [..._jobs.values]) {
      j.cancel.cancel();
    }
  }

  /// 正在下的停掉；没下成的、下完了还留着的，手机里取到的也删掉。
  void cancel(String id) {
    final j = _jobs[id];
    if (j != null) return j.cancel.cancel();
    if (!_rows.containsKey(id) && id != _fresh) return;
    // 马上又点了下载的，等这边删干净再开始，不然刚取到的会被一起删掉。
    final gone = _forget(id);
    _turn = _turn.then((_) => gone);
  }

  /* ---------------- 一个下载 ---------------- */

  /// [item] 是列表里那一条；没翻到过它就是 null。同一个点两次，只下一份。
  Future<String> get(EFsKind kind, String id, FsItem? item) {
    final tid = '${kind.wire}:$id';
    final going = _jobs[tid];
    if (going != null) return going.result;
    final j = _jobs[tid] = _Job(tid, item?.title ?? kindName(kind, id), item?.bytes ?? 0);
    j.cancel.onCancel(j.stopped.complete);
    return j.result = _run(j, kind, id, item);
  }

  Future<String> _run(_Job j, EFsKind kind, String id, FsItem? item) async {
    final before = _turn;
    _turn = before.then((_) => j.over.future);
    _show(j);
    StreamSubscription<bool>? link;
    try {
      await _begun(j);
      await Future.any([before, j.stopped.future]);
      _alive(j);
      link = k.clip.ready.changes.listen((_) => _line(j));
      _line(j);
      k.clip.busy(_dir, true);
      final (name, data) = switch (kind) {
        EFsKind.rec || EFsKind.trash => await _sound(j, kind, id, item),
        EFsKind.memo || EFsKind.call => await _words(j, kind, id, item),
        EFsKind.export || EFsKind.log => (id, await _whole(j, kind, id)),
      };
      _alive(j);
      final path = await _keep(() => k.store.export(name, data), '再点一次下载');
      _alive(j);
      await _done(j.id);
      return path;
    } on Object catch (e) {
      if (j.cancel.cancelled) {
        if (!_off) await _forget(j.id);
        throw _cancelled;
      }
      final x = switch (e) {
        // 不是手机取消的，是背夹那边停下了：要检查、清空录音盘，它会先停掉所有传输。
        BrainError(code: ClipErr.cancelled) => const BrainError(
          '背夹中途停下了。$_resume。',
          fix: Fix.retry,
          code: ClipErr.cancelled,
        ),
        final BrainError e => e,
        _ => const BrainError('没下载成。再点一次下载。', fix: Fix.retry, code: 'app'),
      };
      _show(j, err: x.text);
      throw x;
    } finally {
      unawaited(link?.cancel());
      _jobs.remove(j.id);
      if (_jobs.isEmpty) k.clip.busy(_dir, false);
      j.over.complete();
    }
  }

  static Future<T> _keep<T>(Future<T> Function() f, String again) async {
    try {
      return await f();
    } on Object {
      throw BrainError('手机存不下了。清出一些空间，$again。', fix: Fix.retry, code: 'phone_store');
    }
  }

  /// 每次等完都先看一眼：用户取消了、解绑了，就到此为止。
  void _alive(_Job j) {
    if (j.cancel.cancelled) throw _cancelled;
  }

  void _line(_Job j) => _show(j, err: k.clip.ready.value ? null : '背夹断开了，连上后自动接着传。');

  /// 断开了就等它回来再做一遍 [f]。短的断线 [f] 自己会接上（link/files.dart），到这里的都断了有一阵。
  Future<T> _steady<T>(_Job j, Future<T> Function() f) async {
    var stuck = 0, was = j.done;
    while (true) {
      try {
        final r = await f();
        _alive(j);
        return r;
      } on BrainError catch (e) {
        _alive(j);
        if (!_gone.contains(e.code)) rethrow;
        stuck = j.done > was ? 0 : stuck + 1;
        was = j.done;
        final back = stuck < kBackMax && await _back(j);
        _alive(j);
        if (!back) throw BrainError('和背夹断开了。让它靠近手机，$_resume。', fix: Fix.connect, code: e.code);
      }
    }
  }

  Future<bool> _back(_Job j) async {
    if (k.clip.ready.value) return true;
    final on = Completer<bool>();
    void done(bool v) => on.isCompleted ? null : on.complete(v);
    final sub = k.clip.ready.changes.listen((v) => v ? done(true) : null);
    final t = Timer(kBackWait, () => done(false));
    unawaited(j.stopped.future.then((_) => done(false)));
    try {
      return await on.future;
    } finally {
      t.cancel();
      unawaited(sub.cancel());
    }
  }

  /* ---------------- 录音 ---------------- */

  Future<(String, Uint8List)> _sound(_Job j, EFsKind kind, String id, FsItem? item) async {
    final trash = kind == EFsKind.trash;
    var title = item?.title ?? '', at = item?.at ?? 0, audio = item?.audio;
    // 背夹说有几段，和真正要取的。
    int told;
    final List<_Want> want;
    if (trash) {
      if (id[0] != 'r') throw const BrainError('它还在「最近删除」里。先放回去，再下载。', code: 'in_trash');
      // 回收站里的问不到段表，有几段只有列表里写着。
      if (item == null) throw const BrainError('列表是旧的。下拉刷新，再点一次下载。', code: 'stale');
      told = min(item.files ?? 0, kSegsMax);
      want = [for (var n = 1; n <= told; n++) (n: n, at: null, bytes: null, crc: null)];
    } else {
      final (rec, segs) = await _table(j, id);
      if (rec.state == ERecState.recording) {
        throw const BrainError('这一场还在录。停下录音，再点一次下载。', fix: Fix.retry, code: ClipErr.recording);
      }
      title = cut(rec.title, Lim.titleMax);
      at = rec.start;
      audio = rec.audio;
      told = min(rec.segs ?? segs.length, kSegsMax);
      want = [for (final s in segs) (n: s.n, at: s.t0Ms, bytes: s.bytes, crc: s.crc32)];
      if (title.isNotEmpty) j.title = title;
      j.total = want.fold(0, (a, w) => a + w.bytes!);
      _line(j);
      await _begun(j);
    }

    final onClip = audio == null || audio == EAudioWhere.clip || audio == EAudioWhere.both;
    final got = <({int? at, String file})>[];
    // 声音没了的段，背夹干脆不列在段表里：数目对不上，差几段就是没了几段（pn_reclib_sd.c 的 get_work）。
    var lost = max(0, told - want.length), row = 0;
    for (final w in want) {
      final file =
          await _have(j, id, w) ??
          (onClip ? await _seg(j, trash ? EXferSrc.trash : EXferSrc.rec, id, w) : null);
      _alive(j);
      if (file == null) {
        lost++;
        // 读得出别的几段，说明盘是好的，只是这一段坏了；一上来就连着坏，别让人干等几百段。
        if (++row >= kBadRow && got.isEmpty) break;
        continue;
      }
      row = 0;
      got.add((at: w.at, file: file));
      _line(j);
    }
    // 背夹上已经没有、手机里又不全的，不给半份。
    if (got.isEmpty || !onClip && lost > 0) {
      throw switch (audio) {
        EAudioWhere.phone when !trash => const BrainError(
          '声音已经在手机里，背夹上的清掉了。到「记录」里打开这一条，点导出。',
          code: 'on_phone',
        ),
        _ when !onClip || told == 0 => const BrainError('这一场没有留下声音。', code: 'no_audio'),
        _ => const BrainError('背夹上的声音读不出来。先点「修复」，再下载一次。', code: 'bad_audio'),
      };
    }

    final join = OggJoin();
    for (final g in got) {
      final b = await k.store.bytes(g.file);
      _alive(j);
      try {
        b == null ? lost++ : join.add(b, at: g.at);
      } on FormatException {
        lost++;
      }
      // 一段一段来，中间让界面喘口气。
      await Future<void>.delayed(Duration.zero);
    }
    if (join.ms == 0) throw const BrainError('这一场的声音打不开，可能录的时候就坏了。点「修复」，再下载一次。', code: 'bad_audio');
    if (lost > 0) _tell('有 $lost 段声音没拿到', '背夹上读不出来，文件里那几处听不到声音。先别删背夹上的，点「修复」再下载一次。');
    return (fileNameOf(title, at, 'ogg', kindName(kind, id)), join.done());
  }

  /// 段表。一页最多 60 段，翻到没有新的为止。
  Future<(RecItem, List<RecSegment>)> _table(_Job j, String id) async {
    final segs = <RecSegment>[];
    var marks = 0;
    while (true) {
      final last = segs.isEmpty ? 0 : segs.last.n;
      final RecGetRsp r;
      try {
        r = await _steady(
          j,
          () => k.clip.call(
            RecGetReq(id: id, segFrom: last == 0 ? null : last + 1, markFrom: marks == 0 ? null : marks),
          ),
        );
      } on BrainError catch (e) {
        if (e.code == ClipErr.cancelled) rethrow;
        throw await _why(e, '再点一次下载');
      }
      if (r.rec.id != id) {
        throw const BrainError('背夹没回应这一条。再点一次下载。', fix: Fix.retry, code: ClipError.badReply);
      }
      final had = segs.length;
      for (final s in r.segs) {
        if (s.n > (segs.isEmpty ? 0 : segs.last.n) && _segOk(s)) segs.add(s);
      }
      marks += r.marks.length;
      if (!r.more || segs.length == had) return (r.rec, segs);
    }
  }

  /// 数字大得离谱的是乱写的，不按它去取。
  static bool _segOk(RecSegment s) {
    bool within(int v, int from, int to) => v >= from && v <= to;
    return within(s.n, 1, kSegsMax) &&
        within(s.t0Ms, 0, kRecMaxMs) &&
        within(s.durMs, 1, kSegMaxMs) &&
        within(s.bytes, 1, kSegMaxBytes);
  }

  /// 手机里已经有这一段：上次下到一半留下的，或者「记录」里早就传好的。核对一样才算，省得再传一遍。
  Future<String?> _have(_Job j, String id, _Want w) async {
    for (final f in [_partFile(j.id, w.n), if (w.crc != null) segFile(id, w.n)]) {
      final b = await k.store.bytes(f);
      if (b == null || w.crc != null && (b.length != w.bytes || crc32(b) != w.crc)) continue;
      j.base += b.length;
      return f;
    }
    return null;
  }

  /// 取一段、存好，返回存在哪。null = 背夹上这一段没了，或者怎么都读不出来。
  Future<String?> _seg(_Job j, EXferSrc src, String id, _Want w) async {
    for (var n = 1; ; n++) {
      final Uint8List b;
      try {
        b = await _steady(
          j,
          () => k.clip.fetch(src, id, segName(w.n), onProgress: (d, _) => _part(j, d), cancel: j.cancel),
        );
        if (w.crc != null && (b.length != w.bytes || crc32(b) != w.crc)) {
          throw const BrainError('', code: ClipErr.badHash);
        }
      } on BrainError catch (e) {
        _part(j, 0);
        if (e.code == ClipErr.notFound) return null;
        final again = e.code == ClipErr.io || e.code == ClipErr.badHash;
        if (again && n < kPullTries) continue;
        if (e.code == ClipErr.io) return null;
        if (again) throw const BrainError('传过来的声音对不上。再点一次下载。', fix: Fix.retry, code: ClipErr.badHash);
        throw e.code == ClipErr.cancelled || e.fix == Fix.connect ? e : await _why(e, _resume);
      }
      final f = _partFile(j.id, w.n);
      await _keep(() => k.store.putBytes(f, b), _resume);
      j
        ..base += b.length
        ..part = 0;
      return f;
    }
  }

  /* ---------------- 文字、导出、日志 ---------------- */

  /// 闪记、对话、通话在背夹上只有一段文字，没有单独的文件名（pn_reclib.c 的 res_text）。
  Future<(String, Uint8List)> _words(_Job j, EFsKind kind, String id, FsItem? item) async {
    final body = utf8.decode(await _whole(j, kind, id), allowMalformed: true).replaceAll('�', '').trim();
    if (body.isEmpty) throw const BrainError('这一条是空的，没有可以下载的。', code: 'empty');
    final title = item?.title ?? '', at = fromSecOrNull(item?.at);
    final plain = title.replaceAll(RegExp(r'[.…]+$'), '');
    final out = [
      // 闪记的标题就是正文的开头，不写两遍。
      if (plain.isNotEmpty && !body.startsWith(plain)) title,
      if (at != null) '${at.year}年${at.month}月${at.day}日 ${fmtWeekday(at)} ${fmtClock(at)}',
      '',
      body,
      // 对话的回答、通话的摘要是大模型写的，闪记是自己说的（docs/08 第 13 节）。
      if (id[0] != 'm') ...['', kAiMark],
      // 藏在文件里的标记，和「记录」里导出的同一种写法（docs/12 的 L11）。
      '',
      '（AI 生成 · PISEN Next · $id）',
    ];
    return (
      fileNameOf(title, item?.at ?? 0, 'txt', kindName(kind, id)),
      utf8.encode('${out.join('\n').trimLeft()}\n'),
    );
  }

  Future<Uint8List> _whole(_Job j, EFsKind kind, String id) async {
    final src = switch (kind) {
      EFsKind.memo => EXferSrc.memo,
      EFsKind.call => EXferSrc.call,
      EFsKind.export => EXferSrc.export,
      _ => EXferSrc.log,
    };
    try {
      return await _steady(
        j,
        // 这几类一个编号就是一个文件，文件名留空。
        () => k.clip.fetch(src, id, '', onProgress: (d, all) => _part(j, d, all), cancel: j.cancel),
      );
    } on BrainError catch (e) {
      throw e.code == ClipErr.cancelled || e.fix == Fix.connect ? e : await _why(e, '再点一次下载');
    }
  }

  /* ---------------- 界面和存盘 ---------------- */

  void _part(_Job j, int done, [int? total]) {
    if (j.cancel.cancelled) return;
    j.part = done;
    if (total != null) j.total = total;
    // 一包一包地报太密，动了百分之一才刷新。
    int pct(int d, int all) => all == 0 ? 0 : d * 100 ~/ all;
    final was = _rows[j.id];
    if (was == null || was.total != j.total || pct(was.done, was.total) != pct(j.done, j.total)) _line(j);
  }

  void _show(_Job j, {String? err}) {
    _rows[j.id] = TransferView(j.id, j.title, j.total > 0 ? min(j.done, j.total) : j.done, j.total, err: err);
    _emit();
  }

  void _emit() => views.value = List.unmodifiable(_rows.values);

  Future<void> _done(String id) async {
    _rows.remove(id);
    _emit();
    _left.remove(id);
    await _note();
    final old = _fresh;
    _fresh = id;
    if (old != null && old != id) await _drop(old);
  }

  Future<void> _forget(String id) async {
    _rows.remove(id);
    _emit();
    if (id == _fresh) _fresh = null;
    if (_left.remove(id) != null) await _note();
    await _drop(id);
  }

  Future<void> _drop(String id) async {
    try {
      await k.store.remove(_folder(id));
    } on Object {
      // 没删掉的，下次启动时发现没人认领会再删。
      return;
    }
  }

  /// 记下有这么个下载没完，叫什么、多大。
  Future<void> _begun(_Job j) {
    _left[j.id] = (title: j.title, total: j.total, at: k.now().millisecondsSinceEpoch);
    return _note();
  }

  /// 没记上也不耽误下载，只是重启后看不到「上次没下载完」。
  Future<void> _note() async {
    try {
      await k.store.putJson(_leftFile, {
        for (final MapEntry(key: id, value: v) in _left.entries) id: {'t': v.title, 'n': v.total, 'at': v.at},
      });
    } on Object {
      return;
    }
  }

  /// 编号里的冒号不能当目录名。
  static String _folder(String id) => '$_dir/${id.replaceFirst(':', '-')}/';
  static String _partFile(String id, int n) => '${_folder(id)}${segName(n)}.opus';
}

/// 给人看的文件名：标题加日子和钟点，两场都叫「周会」也不会互相盖掉。标题里不能当文件名的字换成减号。
String fileNameOf(String title, int at, String ext, String none) {
  final t = title.replaceAll(RegExp(r'[/\\:*?"<>|\x00-\x1f]+'), '-').trim();
  final name = t.isEmpty ? none : t.runes.take(40).map(String.fromCharCode).join();
  final d = fromSecOrNull(at);
  // 「录音 11-26 14:00」自己带着时间。
  if (d == null || RegExp(r'\d:\d\d$').hasMatch(title)) return '$name.$ext';
  String two(int v) => v.toString().padLeft(2, '0');
  return '$name ${d.year}-${two(d.month)}-${two(d.day)} ${two(d.hour)}${two(d.minute)}.$ext';
}

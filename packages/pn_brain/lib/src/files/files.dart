/// 背夹上存的东西：用了多少、有些什么、下载、删除、清理、修复、格式化、连电脑。
///
/// 会删东西、会让录音停下的三件事（修复、格式化、连电脑）都要用户在背夹屏上点头，手机只能发起（docs/03 M08、M09）。
/// 结果说清楚是哪一种：办好了、背夹上没同意、等了很久没消息、断开了说不准。说不准的不自己再来一次。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'pull.dart';
import 'words.dart';

/// 上次看到的用量，没连上时给界面看。
const String kInfoFile = 'files.json';

/// 一页几条、一次删几条：协议的上限（docs/02a 的 fs_list、fs_remove）。
const int kPageItems = 16;
const int kIdsMax = 20;

/// 等用户在背夹上按。背夹熄屏就算没同意，会自己回话；这么久没消息，是那句话没送到。待样机定。
const Duration kAgreeWait = Duration(minutes: 3);

/// 检查、修复要把每一场都读一遍，录满的盘要好几分钟。待样机定。
const Duration kCheckWait = Duration(minutes: 10);

/// 横幅挂多久。
const Duration _bannerShow = Duration(seconds: 8);

/// 过这么久还没结果，才提示「去背夹上确认」。没插线、正忙的当场就有结果，不让横幅闪一下。
const Duration _askAfter = Duration(milliseconds: 500);

class FilesModule extends BrainModule implements FileApi {
  FilesModule(super.k);

  @override
  final Cell<FsInfo?> info = Cell(null);

  late final Puller _pull = Puller(k, (e, again) => _why(e, again, own: true), (title, text) {
    final b = _banner(title, text, Level.warn);
    Timer(_bannerShow, () => _unbanner(b));
  });

  @override
  Live<List<TransferView>> get transfers => _pull.views;

  /// 翻到过的：下载时要知道标题、多大、有几段。
  final _known = <String, FsItem>{};

  /// 每一类翻到过的编号，按先后。
  final _walked = <EFsKind, List<String>>{};

  /// 「今天」页的提醒是哪天几点开始挂的；没挂是 null。
  DateTime? _noticeAt;

  /* ---------------- 起停 ---------------- */

  @override
  Future<void> start() async {
    k.clip
      ..on<PushState>((p) async => _seen(p.fs))
      ..on<PushFsEvt>((p) async => _seen(p.info));
    final j = await k.store.json(kInfoFile), last = j == null ? k.clip.state?.fs : FsInfo.fromJson(j);
    if (last != null) info.value ??= saneInfo(last);
    await _pull.start();
  }

  @override
  Future<void> stop() async => _pull.stop();

  @override
  Future<void> unbound() async {
    await wipe();
    await k.store.remove(kInfoFile);
  }

  @override
  Future<void> wipe() async {
    info.value = null;
    _known.clear();
    _walked.clear();
    _noticeAt = null;
    k.today.del(kDiskCard);
    await _pull.drop();
  }

  /* ---------------- 用量 ---------------- */

  void _seen(FsInfo raw) {
    final f = saneInfo(raw), was = info.value;
    if (was == null || jsonEncode(was.toJson()) != jsonEncode(f.toJson())) {
      info.value = f;
      // 没存上不要紧：下次连上背夹会再报。
      unawaited(k.store.putJson(kInfoFile, f.toJson()).catchError((Object _) {}));
    }
    _remind(f);
  }

  void _remind(FsInfo f) {
    final n = diskNotice(f, shown: _noticeAt != null);
    if (n == null) {
      _noticeAt = null;
      // 上次开 App 时挂的也要收，所以不看这次挂没挂过。
      return k.today.del(kDiskCard);
    }
    // 「今天」页过了当天会收起，第二天还没好就再挂一次。
    final now = k.now(), at = _noticeAt;
    final same = at != null && at.year == now.year && at.month == now.month && at.day == now.day;
    final since = _noticeAt = same ? at : now;
    k.today.put(
      TodayCard(
        id: kDiskCard,
        kind: TodayKind.notice,
        kicker: '存储',
        title: n.title,
        lines: [n.line],
        level: n.level,
        at: since,
        route: kStorageRoute,
      ),
    );
  }

  @override
  Future<void> refresh() async => _seen((await k.clip.call(const FsStatReq())).info);

  /* ---------------- 列表 ---------------- */

  @override
  Future<({List<FsItem> items, String? next})> list(EFsKind kind, {String? cursor}) async {
    final walked = _walked[kind] ??= [];
    var at = cursor;
    FsListRsp? r;
    while (r == null) {
      try {
        r = await k.clip.call(FsListReq(kind: kind, cursor: at, limit: kPageItems));
      } on BrainError catch (e) {
        if (at == null || e.code != ClipErr.notFound) throw await _why(e, '再刷新一次');
        // 上一页最后那条刚被删掉：往前退一条接着翻。都没了就从头来，那时前面也确实什么都没有了。
        final i = walked.indexOf(at);
        at = i > 0 ? walked[i - 1] : null;
      }
    }
    // 只留到这次接着翻的那一条，同一页翻两遍也不会记两遍。
    walked.removeRange(at == null ? 0 : walked.indexOf(at) + 1, walked.length);
    final now = k.now(), next = r.next;
    final more = next != null && itemIdOk(kind, next) && !walked.contains(next);
    final items = [
      for (final i in r.items.take(kPageItems))
        if (saneItem(kind, i, now) case final FsItem x) x,
    ];
    for (final i in items) {
      _known[_key(kind, i.id)] = i;
      walked.add(i.id);
    }
    // 给的下一页是翻过的，说明它绕回来了，到此为止。
    return (items: items, next: more ? next : null);
  }

  static String _key(EFsKind kind, String id) => '${kind.wire}:$id';

  /* ---------------- 下载 ---------------- */

  @override
  Future<String> download(EFsKind kind, String id) {
    if (!itemIdOk(kind, id)) {
      return Future.error(const BrainError('没有这个文件。下拉刷新看看。', code: ClipErr.notFound));
    }
    if (!k.clip.ready.value) return Future.error(BrainError.noClip);
    return _pull.get(kind, id, _known[_key(kind, id)]);
  }

  @override
  void cancel(String transferId) => _pull.cancel(transferId);

  /* ---------------- 删除、放回去 ---------------- */

  @override
  Future<int> remove(EFsKind kind, List<String> ids, {bool hard = false}) async {
    if (!k.clip.ready.value) throw BrainError.noClip;
    // 正在下载的先停：它一搬走，背夹那边也读不到了。下过的，手机里留的零碎也一起清掉。
    for (final id in ids) {
      _pull.cancel(_key(kind, id));
    }
    var kb = 0;
    final n = await _batches(kind, ids, '删', (part) async {
      final r = await k.clip.call(FsRemoveReq(kind: kind, ids: part, hard: hard ? true : null));
      kb += max(0, r.freedKb);
      return r.n;
    });
    if (n == 0) throw const BrainError('这些已经不在背夹上了。下拉刷新看看。', code: ClipErr.notFound);
    return kb;
  }

  @override
  Future<int> restore(List<String> ids) async {
    final n = await _batches(
      EFsKind.trash,
      ids,
      '放回去',
      (part) async => (await k.clip.call(FsRestoreReq(ids: part))).n,
    );
    if (n == 0) throw const BrainError('「最近删除」里已经没有这些了。下拉刷新看看。', code: ClipErr.notFound);
    return n;
  }

  /// 一次最多 20 条，多了分几次发。返回一共办了几条。
  Future<int> _batches(
    EFsKind kind,
    List<String> ids,
    String doing,
    Future<int> Function(List<String> part) send,
  ) async {
    final want = [
      for (final id in {...ids})
        if (itemIdOk(kind, id)) id,
    ];
    var n = 0;
    for (var i = 0; i < want.length; i += kIdsMax) {
      final part = want.sublist(i, min(i + kIdsMax, want.length));
      try {
        n += (await send(part)).clamp(0, part.length);
      } on BrainError catch (e) {
        if (e.maybeDone) {
          throw _unsure(e, '背夹没回话，说不准$doing了没有。下拉刷新看看，还是老样子就再来一次。');
        }
        final w = await _why(e, '再$doing一次');
        throw n == 0 ? w : BrainError('$doing了 $n 条，其余的没办成。${w.text}', fix: w.fix, code: w.code);
      }
    }
    return n;
  }

  /* ---------------- 清理 ---------------- */

  @override
  Future<({int n, int kb})> cleanPreview() => _clean(dry: true);

  @override
  Future<({int n, int kb})> clean() => _clean(dry: false);

  Future<({int n, int kb})> _clean({required bool dry}) async {
    try {
      final r = await k.clip.call(FsCleanReq(dry: dry));
      return (n: max(0, r.n), kb: max(0, r.freedKb));
    } on BrainError catch (e) {
      if (e.maybeDone && !dry) {
        throw _unsure(e, '背夹没回话，说不准清完了没有。下拉刷新看看剩多少，没变就再清一次。');
      }
      throw await _why(e, '再点一次清理');
    }
  }

  /* ---------------- 检查、格式化、连电脑 ---------------- */

  @override
  Future<String> check({bool repair = false}) async {
    final said = repair
        ? await _slow(
            () async => (await k.clip.call(const FsCheckReq(repair: true))).opId,
            doing: '修复录音盘',
            again: '再点一次「修复」',
            // 修的时候整个盘都读不了，背夹会接着问要不要清空：先弄清楚是盘坏了，还是只是内容乱了。
            broken: '到「硬件自检」里测一下录音盘：测得过，点「格式化」清空就还能用，里面的录音会没；测不过是盘坏了，联系客服',
            press: '修复',
            wait: kCheckWait,
          )
        : await _slow(
            () async => (await k.clip.call(const FsCheckReq())).opId,
            doing: '检查录音盘',
            again: '再检查一次',
            broken: '点「修复」试一次，不会删录音',
            wait: kCheckWait,
          );
    if (said.isEmpty) return repair ? '修复做完了。' : '检查做完了。';
    // 背夹只说有几场，下一步怎么办在这里补上（pn_fsman.c 的 chk_end）。
    if (!repair && RegExp(r'\d').hasMatch(said)) return '$said点「修复」就能修，不会删录音。';
    return said.contains('修不了') ? '$said修不了的，点「下载」还能拿到没坏的部分。' : said;
  }

  @override
  Future<void> format() async {
    await _slow(
      () async => (await k.clip.call(const FsFormatReq())).opId,
      doing: '清空录音盘',
      again: '再点一次「格式化」',
      broken: '再点一次「格式化」；还不行，到「硬件自检」里测一下录音盘，测不过就联系客服',
      press: '清空',
      wait: kAgreeWait,
    );
    _known.clear();
    _walked.clear();
    // 背夹上什么都没有了，没下完的也接不上了。
    await _pull.drop();
  }

  @override
  Future<void> usbDrive(bool on) async {
    if (on && !k.clip.has('usb_drive')) {
      if (!k.clip.ready.value) throw BrainError.noClip;
      throw const BrainError('这台背夹还不能连电脑。用「下载」把录音拿到手机，再发到电脑上。', code: ClipErr.notSupported);
    }
    await _slow(
      () async => (await k.clip.call(UsbDriveReq(on: on))).opId,
      doing: on ? '让电脑读录音盘' : '收回录音盘',
      again: on ? '再点一次「连电脑」' : '再点一次「断开」，或者直接拔掉线',
      broken: '拔掉线再插上，再试一次',
      press: on ? '连接' : null,
      wait: kAgreeWait,
    );
  }

  /// 慢操作：发出去，等背夹说办完了，返回它说的那句话。
  ///
  /// [press] 给了就是要用户在背夹上点头的，是那颗键上的字。[again] 是怎么再来一次，[broken] 是录音盘读写出错时怎么办。
  Future<String> _slow(
    Future<int> Function() begin, {
    required String doing,
    required String again,
    required String broken,
    required Duration wait,
    String? press,
  }) async {
    final int op;
    try {
      op = await begin();
    } on BrainError catch (e) {
      if (e.maybeDone && press != null) throw _unsure(e, '背夹没回话。看看它的屏：在问就按「$press」，没在问就$again。');
      throw await _why(e, again);
    }
    AppBanner? ask;
    final hint = press == null
        ? null
        : Timer(_askAfter, () {
            ask = _banner('去背夹上确认', '背夹屏上在问要不要$doing。看清楚，再按「$press」。', Level.busy);
          });
    try {
      final said = cut(await k.clip.opDone(op, timeout: wait), Lim.titleMax);
      return said.isEmpty || RegExp(r'[。！？]$').hasMatch(said) ? said : '$said。';
    } on BrainError catch (e) {
      throw switch (e.code) {
        // 说不准的：等的时候断开了，或者等了很久没消息。办没办都有可能，绝不自己再来一次。
        ClipErr.timeout when e.maybeDone => _unsure(
          e,
          info.value?.st == EFsState.busy
              ? '背夹还在$doing，没做完。过一会儿回来看。'
              : press == null
              ? '等了 ${wait.inMinutes} 分钟没有结果。让背夹靠近手机，$again。'
              : '等了 ${wait.inMinutes} 分钟没有结果。看看背夹的屏：还在问就按「$press」；没在问就下拉刷新，没变化的话，$again。',
        ),
        _ when e.maybeDone => _unsure(e, '背夹断开了，$doing这件事说不准办成没有。连上以后先下拉刷新看看，别急着再来。'),
        // 按了取消，或者一直没按、屏自己熄了，背夹都这么回。
        ClipErr.cancelled when press != null => BrainError(
          '背夹上没有按「$press」，什么都没动。要$doing，$again，然后在背夹上按「$press」。',
          fix: Fix.retry,
          code: e.code,
        ),
        ClipErr.cancelled => BrainError('背夹中途停下了，没做完。$again。', fix: Fix.retry, code: e.code),
        // 盘不应答、读出来对不上，背夹分开报，用户要做的是同一件事。
        ClipErr.io || ClipErr.timeout || ClipErr.badHash => BrainError('${e.text}$broken。', code: e.code),
        _ => e,
      };
    } finally {
      hint?.cancel();
      _unbanner(ask);
    }
  }

  /* ---------------- 公共 ---------------- */

  static BrainError _unsure(BrainError e, String text) =>
      BrainError(text, fix: e.fix == Fix.connect ? Fix.connect : Fix.none, code: e.code, maybeDone: true);

  /// [own] = 下载自己问的，那就不是被下载占着。
  Future<BrainError> _why(BrainError e, String again, {bool own = false}) async {
    if (e.code == ClipErr.noMedia || e.code == ClipErr.busy) {
      // 「用不了」「正忙」各有好几种原因，先问一声录音盘现在什么样，话才说得准。
      try {
        await refresh();
      } on BrainError {
        // 问不到就按上次的说。
      }
      if (!own && _pull.busy && e.code == ClipErr.busy && diskTrouble(info.value).isEmpty) {
        return BrainError('手机正在从背夹下载文件。等下完，或者先取消下载，$again。', code: e.code);
      }
    }
    return whyNot(e, info.value, again);
  }

  AppBanner _banner(String title, String text, Level level) =>
      k.banner.value = AppBanner(title, text, level: level, route: kStorageRoute);

  void _unbanner(AppBanner? b) {
    if (b != null && identical(k.banner.value, b)) k.banner.value = null;
  }
}

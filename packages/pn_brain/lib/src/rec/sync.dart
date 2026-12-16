/// 和背夹对账，把声音拿到手机上。
///
/// 背夹封好一段就推 rec_seg；手机不在时的，连上后用 rec_list、rec_get 对出缺哪些。
/// 一段一段取：核对长度和 CRC → 存盘 → 记进清单 → 才回 rec_ack。背夹收齐确认才许自动清理，
/// 所以哪一步断了都不会丢，最多重取一段。同时只取一个文件，新的录音先取。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io' show FileSystemException;
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show CancelToken;

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'consts.dart';
import 'model.dart';
import 'rest.dart';
import 'text.dart';
import 'view.dart';

const String _kBadDisk = '背夹的录音盘读不出来，去「存储」看看';

class Sync {
  Sync(this.k, this.book, this.view, this._next) : _rest = Rest(k.now);
  final Kernel k;
  final Book book;
  final View view;

  /// 有新的声音、录完了、或者确定拿不到了：看看能不能往下整理。
  final void Function() _next;
  Now get now => view.now;

  DateTime? _full;
  bool _running = false, _again = false, _off = false;

  /// 正在取的那条，和它的取消开关。
  Rec? _cur;
  CancelToken? _cancel;

  /// 要再问一遍段表的：漏了推送、重新连上时正在录、段表可能旧了。
  final _asks = <String>{};

  /// 取不动的。空编号 = 对账本身没对完。
  final Rest _rest;
  bool _listDue = false;

  /// 用户拖到了还没取到的地方：从第几段开始取。
  final _from = <String, int>{};

  /// 这一段背夹说没有，再问过段表还是没有，就认定丢了。
  final _miss = <String>{};
  String _disk = '', _phone = '';
  Timer? _timer;

  /// 这次开机是第几次、什么时候开的机。没对过时的录音靠它倒推时间。
  int _bootId = -1;
  DateTime? _bootAt;

  Future<void> start() async {
    _off = false;
    final ms = (await k.store.json(kSyncFile))?['full'];
    if (ms is int) _full = DateTime.fromMillisecondsSinceEpoch(ms);
  }

  void listen() {
    k.clip
      ..on<PushRecEvt>((p) async {
        await book.loaded;
        // 没存住就抛错，背夹过几秒重发；知道的先办着。
        await take(p.rec).whenComplete(kick);
      })
      ..on<PushRecSeg>((p) async {
        await book.loaded;
        await _sealed(p.id, p.seg).whenComplete(kick);
      })
      ..on<PushRecMark>((p) async {
        await book.loaded;
        final r = book.byClip(p.id);
        if (r != null && _mark(r, p.mark)) await book.save(r);
      })
      ..on<PushState>((p) async {
        _bootId = p.bootId;
        _bootAt = k.now().subtract(Duration(seconds: p.upS));
        _fs(p.fs);
      })
      ..on<PushFsEvt>((p) async => _fs(p.info))
      ..on<PushPoke>((p) async {
        if (p.why == EPokeWhy.upload) kick();
      })
      ..onReady(80, _ready);
  }

  void stop() {
    _off = true;
    _timer?.cancel();
    _cancel?.cancel();
  }

  Future<void> wipe() async {
    stop();
    _full = null;
    _forget();
    _disk = _phone = now.hold = '';
    _off = false;
  }

  void _forget() {
    _listDue = false;
    _asks.clear();
    _from.clear();
    _rest.clear();
    _miss.clear();
    now.stuck.clear();
  }

  /* ---------------- 对账 ---------------- */

  Future<void> _ready(ClipRevs revs) async {
    await book.loaded;
    _forget();
    _phone = '';
    _asks.addAll([
      for (final r in book.all)
        if (r.live) r.id,
    ]);
    final s = k.clip.state;
    if (s != null) _fs(s.fs);
    try {
      for (final id in book.due) {
        await _remove(id);
      }
      await _list();
    } on Object {
      _listDue = true;
      _rest.fail('');
      rethrow;
    } finally {
      // 对账没对完也照样取手上知道的。
      kick();
    }
  }

  /// 上次没对完（手机存不下、背夹一时没应）：隔一会儿从头再对。不等下次重连，那可能是明天。
  Future<void> _relist() async {
    try {
      await _list();
      _listDue = false;
      _rest.ok('');
    } on Object {
      _rest.fail('');
    }
  }

  /// 在手机上删过的，背夹那份也放进它的「最近删除」。
  Future<void> _remove(String id) async {
    try {
      await k.clip.call(RecRemoveReq(id: id));
    } on BrainError catch (e) {
      if (e.code != ClipErr.notFound) rethrow;
    }
    await book.told(id);
  }

  /// 把欠着的删除告诉背夹。没连着就等下次连上。
  Future<void> flushRemovals() async {
    if (!k.clip.ready.value) return;
    try {
      for (final id in book.due) {
        await _remove(id);
      }
    } on BrainError {
      // 记着呢，下次连上再说。
    }
  }

  Future<void> _list() async {
    final at = k.now();
    final last = _full;
    final full = last == null || at.isBefore(last) || at.difference(last) >= kFullListEvery;
    final seen = <String>{};
    var end = false, again = false;
    String? cursor;
    for (var p = 0; p < kListPages; p++) {
      final RecListRsp rsp;
      try {
        rsp = await k.clip.call(RecListReq(cursor: cursor, limit: kListLimit));
      } on BrainError catch (e) {
        // 上一页最后那条刚被删了，背夹接不上：从头再翻一次。
        if (e.code != ClipErr.notFound || cursor == null || again) rethrow;
        again = true;
        cursor = null;
        continue;
      }
      var news = false;
      for (final it in rsp.items) {
        seen.add(it.id);
        if (await take(it, asked: true)) news = true;
      }
      // 翻到一半断了，下次要从头来，不然后面几页没见过的会漏掉。
      if (news && _full != null) await _remember(null);
      final next = rsp.next;
      end = next == null || next.isEmpty;
      // 翻不动了；或者这一页全是知道的，更早的就不用看了。
      if (end || next == cursor || (!full && !news)) break;
      cursor = next;
    }
    await _remember(end ? at : last);
    if (!end) return;
    // 从头翻到了尾：手机上记着有、背夹却没列出来的，就是在背夹上没了。盘不在、坏了时列表可能不全，不做这个判断。
    if (_disk.isEmpty) {
      for (final r in [...book.all]) {
        if (r.onClip && r.seenAt.isBefore(at) && !seen.contains(r.clipId)) await _lost(r.clipId);
      }
    }
  }

  Future<void> _remember(DateTime? full) async {
    if (full == _full) return;
    _full = full;
    full == null
        ? await k.store.remove(kSyncFile)
        : await book.write(kSyncFile, {'full': full.millisecondsSinceEpoch});
  }

  /// 收下背夹说的一条。[asked] = 刚问来的，说的是现在；推来的可能是重发的旧消息。
  /// 返回 true = 手机原来不知道，或者变了。
  Future<bool> take(RecItem it, {bool asked = false}) async {
    final id = it.id;
    if (!recIdOk(id)) return false;
    if (it.state == ERecState.trashed || it.state == ERecState.deleted) {
      await _lost(id, thrown: true);
      return true;
    }
    if (book.isGone(id)) {
      // 手机上刚删：这是路上的旧消息。
      if (book.justGone(id)) return false;
      // 删过的又出现：用户在背夹的「最近删除」里找回来了。
      await book.forgive(id);
    }
    await book.reread(id);
    var r = book.byClip(id);
    final fresh = r == null;
    r ??= _sameNote(it) ?? Rec(id, it.kind, k.now());
    final known = book[r.id] != null;
    final before = known ? jsonEncode(r.toJson()) : '';
    if (r.id != id) r.twin = id;
    _apply(r, it, asked: asked);
    // 录到一半才知道有它：前面封好的几段要问。
    if (r.live && (it.segs ?? 0) > r.segs.length) _asks.add(r.id);
    // 别的手机整理过的：不替用户再花一遍流量和识别的钱，等他点。
    if (fresh && !known && it.state == ERecState.ready && (it.segs ?? 0) > 0) r.foreign = true;
    if (!known) {
      await book.add(r);
    } else if (jsonEncode(r.toJson()) != before) {
      await book.save(r);
    } else {
      return false;
    }
    return true;
  }

  void _apply(Rec r, RecItem it, {required bool asked}) {
    r
      ..onClip = true
      ..clipGone = false;
    if (it.recovered == true) r.recovered = true;
    if (it.eventId case final e? when e.isNotEmpty && e.length <= Lim.idMax) r.eventId = e;
    final at = _startOf(it);
    // 对过时的为准；推算出来的只在还不知道时用，免得每次差几秒。
    if (at != null && (it.clock || r.start == null)) r.start = at;
    final ms = it.durMs.clamp(0, kRecMaxMs);
    if (ms > 0) r.durMs = ms;
    if (it.state != ERecState.recording) {
      r.live = false;
      r.endedAt ??= k.now();
    } else if (r.endedAt == null) {
      r.live = true;
    } else if (asked) {
      // 停了 5 秒内又点了「继续录」，手机正好在那 5 秒里问过：还是同一场，后面还有声音要收。
      r
        ..live = true
        ..endedAt = null
        ..synced = false
        ..told = false;
      if (r.builtRun == r.run) r.reopen();
    } else if (!r.live) {
      _asks.add(r.id);
    }
    // 背夹断电丢了最后几步，它说的和上次告诉它的对不上：重新说一遍。
    if (asked && r.putState.startsWith(ERecState.ready.wire) && it.state != ERecState.ready) {
      r
        ..putState = ''
        ..putRev = 0
        ..putText = 0
        ..putPage = 0;
    }
    final n = it.segs ?? 0;
    r.clipAudio = it.audio == null ? n > 0 : it.audio == EAudioWhere.clip || it.audio == EAudioWhere.both;
    if (n == 0 && r.kind != ERecKind.meeting) {
      // 闪记、对话、通话多半没留声音，没有段要对。
      r.synced = true;
    } else if (!r.live && n != (r.segs.isEmpty ? 0 : r.segs.last.n)) {
      r.synced = false;
    }
    if (!r.clipAudio) _giveUp(r);
    // 确认收到的数比手机记的少：背夹断电丢了几条，补一遍。
    if (it.acked case final a? when a < r.segs.where((s) => s.acked).length) {
      for (final s in r.segs) {
        s.acked = false;
      }
    }
    name(r, it.title);
    if (it.line case final l? when r.kind != ERecKind.meeting) {
      final t = cut(l, Lim.lineMax);
      if (r.line.isEmpty) r.line = t;
      if (r.body.isEmpty) r.body = t;
    }
  }

  /// 背夹或日程给的名字。用户改过的、已经起好的不动。
  void name(Rec r, String title) {
    if (r.by != TitleBy.none || !r.hasTalk && r.title.isNotEmpty) return;
    var t = cut(title, Lim.titleMax);
    if (isDefaultTitle(t)) {
      t = r.kind == ERecKind.meeting ? cut(eventOf(k, r)?.title ?? '', Lim.titleMax) : '';
      if (t.isNotEmpty) r.nameDue = true;
    }
    if (t.isEmpty) return;
    r
      ..title = t
      ..by = TitleBy.event;
  }

  DateTime? _startOf(RecItem it) {
    final now = k.now();
    if (it.clock) {
      final t = fromSecOrNull(it.start);
      // 早于这个产品、或者在明天以后的，是背夹的钟错了。
      return t == null || t.year < 2025 || t.isAfter(now.add(const Duration(days: 1))) ? null : t;
    }
    // 没对过时：编号里有开机序号，还是这次开机录的，就能从开机时刻倒推。start 这时是开机后的第几秒。
    final boot = _bootAt;
    if (boot == null || !it.id.startsWith('r0-$_bootId-')) return null;
    if (it.start > 0) {
      final t = boot.add(Duration(seconds: it.start));
      return t.isAfter(now) ? null : t;
    }
    return it.state == ERecState.recording ? now.subtract(Duration(milliseconds: it.durMs)) : null;
  }

  /// 闪记、对话背夹也会自己存一份，编号是它自己起的。同一类、时间挨着、开头一样的就是同一条。
  Rec? _sameNote(RecItem it) {
    if ((it.segs ?? 0) > 0 || (it.kind != ERecKind.memo && it.kind != ERecKind.chat)) return null;
    for (final r in book.all) {
      if (r.onClip || r.kind != it.kind || !sameNote(r, _startOf(it), it.title, it.line ?? '')) continue;
      return r;
    }
    return null;
  }

  static bool sameNote(Rec r, DateTime? start, String title, String line) {
    final at = r.start;
    if (at == null || start == null || at.difference(start).abs() > kTwinGap) return false;
    final said = cut(line, Lim.lineMax), mine = cut(r.body.isEmpty ? r.line : r.body, Lim.bodyMax);
    if (said.isNotEmpty && mine.isNotEmpty) return mine.startsWith(said) || said.startsWith(mine);
    return title.isNotEmpty && title == r.title;
  }

  /// 手机不认识这个编号（推送先到了、还没对账）：单独问一次。
  Future<Rec?> pull(String id) async {
    if (!recIdOk(id) || book.isGone(id)) return null;
    final rsp = await k.clip.call(RecGetReq(id: id));
    if (rsp.rec.id == id) await take(rsp.rec, asked: true);
    return book.byClip(id);
  }

  /* ---------------- 段和标记 ---------------- */

  static bool _segOk(RecSegment s) =>
      s.n >= 1 &&
      s.n <= kSegsMax &&
      s.t0Ms >= 0 &&
      s.t0Ms <= kRecMaxMs &&
      s.durMs > 0 &&
      s.durMs <= kSegMaxMs &&
      s.bytes > 0 &&
      s.bytes <= kSegMaxBytes;

  void _putSeg(Rec r, RecSegment s) {
    final i = r.segs.indexWhere((x) => x.n >= s.n);
    // 已经拼好全文了又来了新的、或者变了的一段：全文要重新拼。
    if (r.builtRun == r.run && (i < 0 || r.segs[i].n != s.n || !r.segs[i].same(s))) r.reopen();
    if (i < 0) {
      r.segs.add(Seg(s.n)..take(s));
    } else if (r.segs[i].n == s.n) {
      r.segs[i].take(s);
    } else {
      r.segs.insert(i, Seg(s.n)..take(s));
    }
  }

  bool _mark(Rec r, RecMark m) =>
      m.ms >= 0 && m.ms <= kRecMaxMs && r.marks.length < kMarksMax && r.addMark(m);

  Future<void> _sealed(String id, RecSegment s) async {
    final r = book.byClip(id);
    if (r == null) {
      // 录到一半手机才起来：等下面对账时问。抛错的话背夹也不会重发这种推送。
      if (recIdOk(id) && !book.isGone(id)) unawaited(_pullQuietly(id));
      return;
    }
    if (!_segOk(s)) return;
    // 中间缺号：有推送没收到，问一遍段表。
    if (s.n > r.segs.length + 1) _asks.add(r.id);
    _putSeg(r, s);
    r.clipAudio = true;
    await book.save(r);
  }

  Future<void> _pullQuietly(String id) async {
    try {
      final r = await pull(id);
      if (r != null) _asks.add(r.id);
      kick();
    } on BrainError {
      // 下次连上会从头对账。
    }
  }

  /// 问一遍段表和标记。
  Future<void> _ask(Rec r) async {
    final ended = !r.live;
    final segs = <int, RecSegment>{}, marks = <RecMark>[];
    RecItem? item;
    var last = 0;
    for (var p = 0; p < kGetPages; p++) {
      final rsp = await k.clip.call(
        RecGetReq(id: r.clipId, segFrom: p == 0 ? null : last + 1, markFrom: p == 0 ? null : marks.length),
      );
      if (r.dead) return;
      if (rsp.rec.id != r.clipId) {
        throw const BrainError('背夹没回应这条录音，等会儿再试。', fix: Fix.retry, code: ClipError.badReply);
      }
      item = rsp.rec;
      final had = segs.length + marks.length;
      for (final s in rsp.segs) {
        if (s.n > last) last = s.n;
        if (_segOk(s)) segs[s.n] = s;
      }
      marks.addAll(rsp.marks);
      if (!rsp.more || segs.length + marks.length == had) break;
    }
    for (final s in segs.values) {
      _putSeg(r, s);
    }
    for (final m in marks) {
      _mark(r, m);
    }
    if (item != null) _apply(r, item, asked: true);
    if (ended && !r.live) {
      r.synced = true;
      for (final s in r.missing) {
        if (!segs.containsKey(s.n)) s.lost = true;
      }
    }
    _asks.remove(r.id);
    await book.save(r);
  }

  /// 背夹上已经没有声音，还没取到的就永远取不到了。
  void _giveUp(Rec r) {
    for (final s in r.missing) {
      s.lost = true;
    }
  }

  /// 背夹上没有这条了：删了、格式化了、清掉了。手机上的纪要留着。[thrown] = 背夹明说是扔掉的。
  Future<void> _lost(String id, {bool thrown = false}) async {
    if (book.isDue(id)) await book.told(id);
    final r = book.byClip(id);
    if (r == null) return;
    await book.noteClipGone(id);
    if (r.live && thrown) {
      // 还没录完就扔了（太短、点了不要）：手机上已经取到的几段也不留。
      if (identical(_cur, r)) _cancel?.cancel();
      return book.drop(r);
    }
    r.clipGone = true;
    await _detach(r);
    _next();
  }

  Future<void> _detach(Rec r) async {
    r
      ..onClip = false
      ..clipAudio = false
      ..live = false
      ..nameDue = false
      ..want = false
      ..synced = true
      ..endedAt ??= k.now();
    _giveUp(r);
    if (identical(_cur, r)) _cancel?.cancel();
    r.empty ? await book.drop(r) : await book.save(r);
  }

  Future<void> unbound() async {
    for (final r in [...book.all]) {
      if (r.onClip || r.live) await _detach(r);
    }
    await book.forgetDue();
    _forget();
    await _remember(null);
  }

  /* ---------------- 取声音 ---------------- */

  void _fs(FsInfo f) {
    final was = _disk;
    _disk = switch (f.st) {
      EFsState.usb => '录音盘正借给电脑用，弹出后接着传',
      EFsState.busy => '背夹正在检查录音盘，好了接着传',
      EFsState.fault => _kBadDisk,
      EFsState.none => '背夹上没有录音盘',
      EFsState.ok || EFsState.off => '',
    };
    if (_disk == was) return;
    if (_disk.isEmpty && was != _kBadDisk) {
      // 盘刚走的那一下没办成的，不算它们的错，不用等到点。坏过又好了的照样等：不能一直去读坏掉的地方。
      _rest.clear();
      now.stuck.clear();
    }
    _holds();
    if (_disk.isEmpty) kick();
  }

  void _holds() {
    final t = _phone.isNotEmpty ? _phone : _disk;
    if (t == now.hold) return;
    now.hold = t;
    book.touchAll();
  }

  /// 用户点了「再试」「把声音拿过来」：之前放着的现在就取，从第 [from] 段取起。
  void push(Rec r, {int from = 1}) {
    _from[r.id] = from;
    _rest.ok(r.id);
    now.stuck.remove(r.id);
    _phone = '';
    _holds();
    if (!r.synced) _asks.add(r.id);
    kick();
  }

  void kick() {
    _again = true;
    if (!_running && !_off) unawaited(_run());
  }

  Future<void> _run() async {
    _running = true;
    _timer?.cancel();
    try {
      while (_again && !_off && k.clip.ready.value) {
        _again = false;
        while (!_off && k.clip.ready.value) {
          if (_listDue && !_rest.has('')) await _relist();
          final job = await _pick();
          if (job == null || _off) break;
          await _try(job.$1, job.$2);
        }
      }
    } finally {
      _running = false;
      _cur = null;
      _cancel = null;
      if (now.fetching != null) {
        final id = now.fetching!;
        now.fetching = null;
        book.touch(id);
      }
      k.clip.busy('rec', false);
      if (!_off) _arm();
    }
  }

  Future<void> _try(Rec r, Future<void> Function(Rec r) job) async {
    try {
      await job(r);
      if (_rest.ok(r.id) | (now.stuck.remove(r.id) != null)) book.touch(r.id);
      if (!r.dead) await _got(r);
    } on BrainError catch (e) {
      if (e.code == ClipErr.notFound && identical(job, _askJob)) return _lost(r.clipId);
      // 断开的不算它没办成，连上从头来。
      if (!k.clip.ready.value || _off || r.dead) return;
      _stay(r, Trouble(e.text, fix: e.fix == Fix.none ? Fix.retry : e.fix, arg: e.arg));
    } on Object {
      // 想不到的错不能让这条路从此停住，别的录音还等着。
      k.trace(TraceName.recFetch, ok: false, layer: ELayer.app, s: 'app');
      if (!_off && !r.dead) _stay(r, const Trouble('这条没处理好，等会儿自动再试'));
    }
    _next();
  }

  /// 先放一放，把原因写在这一条上。
  void _stay(Rec r, Trouble why) {
    _rest.fail(r.id);
    now.stuck[r.id] = why;
    book.touch(r.id);
  }

  late final Future<void> Function(Rec) _askJob = _ask;

  /// 下一件：先还确认，再问段表，再取声音；都是新的在前。
  Future<(Rec, Future<void> Function(Rec))?> _pick() async {
    // 这三样背夹都要读盘才答得上来。
    if (_disk.isNotEmpty) return null;
    if (k.prefs.value.fetch == FetchWhen.wifi) now.wifi = await k.host.net.wifiName() != null;
    final can = [
      for (final r in book.newest)
        if (r.onClip && (!r.foreign || r.want) && !_rest.has(r.id)) r,
    ];
    for (final r in can) {
      if (r.clipAudio && r.segs.any((s) => s.got && !s.acked)) return (r, _ack);
    }
    for (final r in can) {
      if (_asks.contains(r.id) || (!r.live && !r.synced)) return (r, _askJob);
    }
    if (now.hold.isNotEmpty) return null;
    for (final r in can) {
      if (r.clipAudio && r.missing.isNotEmpty && (r.want || r.hasTalk && view.auto)) return (r, _fetch);
    }
    return null;
  }

  Future<void> _ack(Rec r) async {
    for (final s in [...r.segs]) {
      if (!s.got || s.acked || r.dead) continue;
      try {
        await k.clip.call(RecAckReq(id: r.clipId, seg: s.n, crc32: s.crc));
        s.acked = true;
      } on BrainError catch (e) {
        if (e.code == ClipErr.notFound) {
          // 背夹那边已经没有这一段，没什么可确认的了。
          s.acked = true;
        } else if (e.code == ClipErr.badHash) {
          // 背夹说不是它那一份：段表旧了，问清楚重取。
          s.got = false;
          _asks.add(r.id);
        } else {
          rethrow;
        }
      }
    }
    await book.save(r);
  }

  static EXferSrc _src(Rec r) => switch (r.kind) {
    ERecKind.memo => EXferSrc.memo,
    ERecKind.call => EXferSrc.call,
    _ => EXferSrc.rec,
  };

  Future<void> _fetch(Rec r) async {
    final from = _from[r.id] ?? 1;
    final s = r.missing.firstWhere((s) => s.n >= from, orElse: () => r.missing.first);
    _cur = r;
    final cancel = _cancel = CancelToken();
    k.clip.busy('rec', true);
    _progress(r, 0);
    for (var n = 1; ; n++) {
      final t0 = k.now();
      final Uint8List b;
      try {
        b = await k.clip.fetch(
          _src(r),
          r.clipId,
          segName(s.n),
          auto: !r.want,
          onProgress: (done, total) => _progress(r, done),
          cancel: cancel,
        );
      } on BrainError catch (e) {
        if (r.dead || cancel.cancelled) return;
        k.trace(TraceName.recFetch, ok: false, a: s.n, c: n, s: e.code);
        if (e.code != ClipErr.notFound) rethrow;
        // 段表说有、文件却没有：再问一遍段表，还这么说就是丢了。
        if (_miss.add('${r.id}/${s.n}')) {
          _asks.add(r.id);
        } else {
          s.lost = true;
          await book.save(r);
        }
        return;
      }
      if (r.dead || cancel.cancelled) return;
      if (b.length != s.bytes || crc32(b) != s.crc) {
        k.trace(TraceName.recFetch, ok: false, a: s.n, c: n, s: ClipErr.badHash);
        if (n < kFetchTries) continue;
        _asks.add(r.id);
        throw const BrainError('传过来的声音对不上，等会儿再传。', fix: Fix.retry, code: ClipErr.badHash);
      }
      try {
        await k.store.putBytes(segFile(r.id, s.n), b);
      } on Object catch (e) {
        // 28 = 磁盘满（iOS、安卓一样）。
        final full = e is FileSystemException && e.osError?.errorCode == 28;
        _phone = full ? '手机存不下了，清出一些空间再传' : '录音存不进手机，等会儿再试';
        _holds();
        throw BrainError('$_phone。', fix: Fix.retry, code: 'phone_store');
      }
      if (r.dead) return _sweep(r);
      s.got = true;
      _miss.remove('${r.id}/${s.n}');
      try {
        await book.save(r);
      } on BrainError {
        // 没记住就不算拿到：不然会告诉背夹「收好了」，它一清理就真没了。
        s.got = false;
        rethrow;
      }
      final ms = k.now().difference(t0).inMilliseconds;
      k.trace(TraceName.recFetch, a: s.n, b: b.length ~/ (ms < 1 ? 1 : ms), c: n, s: r.id);
      return;
    }
  }

  /// 存的时候这条被删了：把刚写下的也清掉。
  Future<void> _sweep(Rec r) => k.store.remove(recDir(r.id));

  void _progress(Rec r, int part) {
    var all = 0, done = part;
    for (final s in r.segs) {
      all += s.bytes;
      if (s.got) done += s.bytes;
    }
    final pct = all == 0 ? 0 : (done * 100 ~/ all).clamp(0, 99);
    if (now.fetching == r.id && now.pct == pct) return;
    now
      ..fetching = r.id
      ..pct = pct;
    book.touch(r.id);
  }

  Future<void> _got(Rec r) async {
    final first = !r.gotAll;
    if (!r.whole || r.here.isEmpty || !first && !r.want) return;
    r
      ..gotAll = true
      ..want = false;
    await book.save(r);
    if (!first) return;
    k.trace(
      TraceName.recGot,
      a: r.here.length,
      b: r.here.fold<int>(0, (a, s) => a + s.bytes) ~/ 1024,
      s: r.id,
    );
  }

  /// 有放着的、或在等 Wi-Fi，到点再看一眼。
  void _arm() {
    var wait = _rest.next;
    void by(Duration d) => wait = wait == null || d < wait! ? d : wait;
    if (_phone.isNotEmpty) by(kBackoff.first);
    if (k.prefs.value.fetch == FetchWhen.wifi &&
        !now.wifi &&
        book.all.any((r) => r.onClip && r.missing.isNotEmpty)) {
      by(kNetPoll);
    }
    if (wait == null || !k.clip.ready.value) return;
    _timer = Timer(wait!, () {
      _phone = '';
      _holds();
      kick();
    });
  }
}

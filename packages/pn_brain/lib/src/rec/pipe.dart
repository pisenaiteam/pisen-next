/// 转文字和整理：一段一段识别 → 接成全文 → 三句话、待办、标题。
///
/// 每一步做完先存盘，重启后看 [Rec] 里的事实就知道从哪接着来。没同意上云时一个字节都不往外发；
/// 同意、连上网、接好服务以后自己接着做。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'consts.dart';
import 'model.dart';
import 'ogg.dart';
import 'sum.dart';
import 'text.dart';
import 'upload.dart';
import 'view.dart';

class Pipe {
  Pipe(this.k, this.book, this.view, this._put, this._done) : _sum = Summarizer(k);
  final Kernel k;
  final Book book;
  final View view;
  final PutFile _put;

  /// 整理好了一遍。
  final void Function(Rec r) _done;
  final Summarizer _sum;
  Now get now => view.now;

  /// 正在识别的段，「编号/段号」。
  final _hearing = <String>{};

  /// 整场转写、写全文、总结，各自同时只做一件。
  final _lanes = <String>{};
  final _stops = <CancelToken>{};
  Timer? _timer, _net;
  DateTime? _chanceAt;
  bool _off = false;

  Future<void> start() async {
    _off = false;
    for (final r in [...book.all]) {
      // 整场转写做到一半 App 被关了：对方做没做完不知道，算一次没成，隔一会儿再来，不连着重交。
      if (!r.began) continue;
      r.began = false;
      await _failed(r, const BrainError('上次转到一半 App 被关了，等会儿自动接着来', fix: Fix.retry));
    }
  }

  void stop() {
    _off = true;
    _timer?.cancel();
    _net?.cancel();
    _net = null;
    cancelAll();
  }

  /// 收回同意、清空、关掉：手上的马上停，已经在路上的结果也不要。
  void cancelAll() {
    for (final s in [..._stops]) {
      s.cancel();
    }
  }

  Future<void> wipe() async {
    stop();
    now.offline = false;
    _chanceAt = null;
    _off = false;
  }

  /* ---------------- 什么时候做 ---------------- */

  /// 看看有什么能做的。哪里变了都可以叫，不会重复开工。
  void pump() {
    if (_off) return;
    while (_hearing.length < kSttParallel) {
      final j = _nextSeg();
      if (j == null) break;
      unawaited(_hear(j.$1, j.$2));
    }
    _lane(
      '整场',
      (r) => view.engineOf(r) != Engine.seg && r.builtRun != r.run && r.whole && r.hasSound,
      _whole,
    );
    _lane('全文', (r) => r.engine == Engine.seg && r.builtRun != r.run && _heard(r), _build);
    _lane('总结', (r) => r.builtRun == r.run && (!r.ready || r.again), _summarize);
    _arm();
  }

  void _lane(String name, bool Function(Rec r) want, Future<void> Function(Rec r, CancelToken stop) job) {
    if (_lanes.contains(name)) return;
    final r = _first(want);
    if (r == null) return;
    _lanes.add(name);
    unawaited(
      _guard(r, (stop) => job(r, stop)).whenComplete(() {
        _lanes.remove(name);
        pump();
      }),
    );
  }

  Rec? _first(bool Function(Rec r) want) {
    for (final r in book.newest) {
      if (_go(r) && want(r)) return r;
    }
    return null;
  }

  /// 这条现在能往外发、也没在等着重试。
  bool _go(Rec r) =>
      !r.dead &&
      r.hasTalk &&
      !r.foreign &&
      !r.stuck &&
      view.consent &&
      !now.offline &&
      _left(r) == Duration.zero;

  /// 还要等多久。时间被往回调了，算出来会很久，那就不等了。
  Duration _left(Rec r) {
    final at = r.nextAt;
    if (at == null) return Duration.zero;
    final d = at.difference(k.now());
    return d.isNegative || d > kBackoff.last ? Duration.zero : d;
  }

  bool _heard(Rec r) => r.whole && r.hasSound && r.segs.every(r.segDone);

  (Rec, Seg)? _nextSeg() {
    if (k.hub.stt == null) return null;
    for (final r in book.newest) {
      if (r.engine != Engine.seg || r.builtRun == r.run || !_go(r)) continue;
      Seg? best;
      for (final s in r.segs) {
        if (!s.got || r.segDone(s) || _hearing.contains('${r.id}/${s.n}')) continue;
        // 没试过的先来，免得一段坏的挡住后面的。
        if (best == null || s.tries < best.tries) best = s;
      }
      if (best != null) return (r, best);
    }
    return null;
  }

  Future<void> _guard(Rec r, Future<void> Function(CancelToken stop) job) async {
    final stop = CancelToken();
    _stops.add(stop);
    try {
      await job(stop);
    } on BrainError catch (e) {
      if (!r.dead && !stop.cancelled) await _failed(r, e);
    } on Object {
      // 想不到的错也算没办成，过一会儿再来；当没发生的话会马上又来一遍，停不下来。
      k.trace(TraceName.recText, ok: false, layer: ELayer.app, s: 'app');
      if (!r.dead && !stop.cancelled) {
        await _failed(r, const BrainError('整理时出了点问题，等会儿自动再试', fix: Fix.retry, code: 'app'));
      }
    } finally {
      _stops.remove(stop);
    }
  }

  Future<void> _failed(Rec r, BrainError e) async {
    final began = r.began;
    r.began = false;
    if (e.code == ServiceErr.offline.name) {
      if (began) await _keep(r);
      return _offline();
    }
    if (e.fix == Fix.configure) {
      // key 不对、没授权、额度用完：自己重试没有用，等用户去弄好。
      r
        ..trouble = Trouble(e.text, fix: e.fix, arg: e.arg, code: e.code)
        ..stuck = true
        ..nextAt = null;
    } else {
      r
        ..tries += 1
        ..trouble = Trouble(e.text, code: e.code)
        ..stuck = r.tries > kBackoff.length
        ..nextAt = r.stuck ? null : k.now().add(kBackoff[r.tries - 1]);
    }
    await _keep(r);
  }

  void _fine(Rec r) => r
    ..tries = 0
    ..nextAt = null
    ..stuck = false
    ..trouble = null
    ..began = false;

  /// 存盘。存不进去也别停在半路：内存里的还在，下次再存。
  Future<void> _keep(Rec r) async {
    try {
      await book.save(r);
    } on BrainError catch (e) {
      k.trace(TraceName.recText, ok: false, layer: ELayer.app, s: e.code);
    }
  }

  /// 没网不算失败，隔一会儿看一眼，有网了接着来。
  void _offline() {
    if (_off || _net != null) return;
    now.offline = true;
    book.touchAll();
    _net = Timer.periodic(kNetPoll, (_) async {
      if (!await k.host.net.online() || _off) return;
      _net?.cancel();
      _net = null;
      now.offline = false;
      book.touchAll();
      chance();
    });
  }

  /// 又有机会了：连上背夹、有网了、服务配置变了（[sure]），或者回到前台。停下来的再试一次。
  void chance({bool sure = true}) {
    final t = k.now(), last = _chanceAt;
    if (!sure && last != null && t.difference(last).abs() < kChanceGap) return;
    _chanceAt = t;
    for (final r in book.all) {
      if (!r.stuck) continue;
      r
        ..stuck = false
        // 只多给一次；再不成就接着停着，等下一个机会。
        ..tries = kBackoff.length;
    }
    book.touchAll();
    pump();
  }

  void _arm() {
    _timer?.cancel();
    Duration? wait;
    for (final r in book.all) {
      if (r.nextAt == null || r.stuck || r.dead || r.ready && !r.again) continue;
      final d = _left(r);
      if (d > Duration.zero && (wait == null || d < wait)) wait = d;
    }
    if (wait != null) _timer = Timer(wait, pump);
  }

  /* ---------------- 一段一段识别 ---------------- */

  Future<void> _hear(Rec r, Seg s) async {
    final key = '${r.id}/${s.n}';
    _hearing.add(key);
    await _guard(r, (stop) => _recognize(r, s, stop));
    _hearing.remove(key);
    pump();
  }

  Future<void> _recognize(Rec r, Seg s, CancelToken stop) async {
    final stt = k.hub.stt, run = r.run;
    if (stt == null) return;
    final crc = s.crc, b = await k.store.bytes(segFile(r.id, s.n));
    if (b == null || b.isEmpty) return _noFile(r, s);
    // 路上这一段换了内容（背夹断电恢复后重新封过口），转出来的也不算数。
    bool late() => r.dead || r.run != run || s.crc != crc || stop.cancelled;
    final SttResult res;
    try {
      res = await k.svc(
        TraceName.recStt,
        () => stt.recognize(b, hotwords: hotwordsOf(k, r), cancel: stop),
        s: r.id,
        ok: (x) => (a: null, b: s.n, c: x.text.length),
      );
    } on BrainError catch (e) {
      // 没网、没配好是整件事的问题，不怪这一段。
      if (late() || e.code == ServiceErr.offline.name || e.fix == Fix.configure) rethrow;
      s.tries++;
      final others = r.segs.any((x) => x.run == run);
      // 对方说这段声音不行，或者别的段都好、就它试了几次都不成：跳过去，别拖住整场。
      if (e.code != ServiceErr.badRequest.name && !(others && s.tries >= kBackoff.length)) rethrow;
      s.badRun = run;
      return book.save(r);
    }
    if (late()) return;
    final t = linesOf(s, res, base: s.t0, dur: s.dur, maxChars: kSegMaxChars);
    await book.write(sttFile(r.id, run, s.n), {'timed': t.timed, 'lines': t.lines});
    if (r.dead) return _sweep(r);
    s
      ..run = run
      ..tries = 0;
    _fine(r);
    await book.save(r);
  }

  /// 清单说有、文件却没了（系统清理、换手机没带全）：背夹上还有就再取，没有就是丢了。
  Future<void> _noFile(Rec r, Seg s) {
    s
      ..got = false
      ..acked = false
      ..lost = !r.clipAudio;
    return book.save(r);
  }

  Future<void> _sweep(Rec r) => k.store.remove(recDir(r.id));

  Future<void> _build(Rec r, CancelToken stop) async {
    final run = r.run, segs = [...r.segs], parts = <SegText>[];
    for (final s in segs) {
      if (s.run != run) continue;
      final j = await k.store.json(sttFile(r.id, run, s.n));
      if (j == null) {
        // 这一段的结果丢了，重转一次。
        s.run = 0;
        return book.save(r);
      }
      parts.add(SegText(s, Line.listOf(j['lines']), timed: j['timed'] == true));
    }
    if (parts.isEmpty) {
      r
        ..stuck = true
        ..trouble = const Trouble('这段声音没法转成文字，原声还在');
      return book.save(r);
    }
    final holes = segs.length - parts.length;
    if (!await _write(r, stitch(parts), Engine.seg, holes, segs.length)) return;
    // 有没转成的段，用户还能点「再试」只补那几段，所以留着；都成了就不用留。
    if (holes == 0) await _dropStt(r, run);
  }

  Future<void> _dropStt(Rec r, int run) async {
    for (final s in r.segs) {
      await k.store.remove(sttFile(r.id, run, s.n));
    }
  }

  /* ---------------- 整场转写 ---------------- */

  Future<Uint8List> join(Rec r) async {
    final j = OggJoin();
    for (final s in r.segs) {
      final b = s.got ? await k.store.bytes(segFile(r.id, s.n)) : null;
      if (b == null) continue;
      try {
        j.add(b, at: s.t0);
      } on FormatException {
        // 这一段读不出来，下一段会补上静音，时间不会错。
      }
      // 一段一段来，中间让界面喘口气。
      await Future<void>.delayed(Duration.zero);
    }
    final all = j.ms;
    if (r.segs.isNotEmpty) j.quiet(r.segs.last.end - all);
    if (all == 0) throw const BrainError('这条录音的声音打不开了', code: 'bad_audio');
    return j.done();
  }

  Future<void> _whole(Rec r, CancelToken stop) async {
    if (r.engine == Engine.ding) return _ding(r, stop);
    final long = k.hub.longStt, run = r.run, n = r.segs.length;
    if (long == null) return _noService(r, ServiceId.bailian);
    final data = await join(r);
    if (stop.cancelled) return;
    r.began = true;
    await book.save(r);
    final res = await k.svc(
      TraceName.recStt,
      () => long.transcribe(data, speakers: r.people, cancel: stop),
      s: r.id,
      // 0 = 整场一起转的。
      ok: (x) => (a: null, b: 0, c: x.text.length),
    );
    if (r.dead || r.run != run || stop.cancelled) return;
    await _writeWhole(r, res, Engine.long, n);
  }

  Future<void> _noService(Rec r, ServiceId id) => _failed(
    r,
    BrainError(
      '能分说话人的服务没接上，去「连接与授权」看看',
      fix: Fix.configure,
      arg: id.name,
      code: ServiceErr.notConfigured.name,
    ),
  );

  /// [n] = 转的时候一共几段。
  Future<void> _writeWhole(Rec r, SttResult res, Engine by, int n) async {
    final dur = r.segs.last.end;
    final t = linesOf(
      Seg(1, dur: dur),
      res,
      base: 0,
      dur: dur,
      maxChars: kSegMaxChars * r.segs.length,
    );
    await _write(r, t.lines, by, 0, n);
  }

  /// 钉钉听记：要地址 → 传上去 → 说传完了 → 过一会儿问好了没有。每走一步存一次，
  /// 被杀掉以后不重传；「传完了」官方写明重复说只建一份。
  Future<void> _ding(Rec r, CancelToken stop) async {
    final m = k.hub.minutes, run = r.run;
    if (m == null) return _noService(r, ServiceId.dingtalk);
    Future<T> svc<T>(Future<T> Function() f) => k.svc(TraceName.recStt, f, s: r.id, ok: (_) => null);
    if (r.dingTask == null) {
      if (!r.dingPut) {
        final data = await join(r);
        if (stop.cancelled) return;
        final u = await svc(() => m.createUpload('${r.id}.ogg', data.length, title: r.showTitle));
        if (r.dead || stop.cancelled) return;
        // 照对方说的最低速度算要多久，再留一分钟。
        final s = u.minBytesPerSec > 0 ? data.length ~/ u.minBytesPerSec : 600;
        await svc(
          () => _put(
            u.putUrl,
            data,
            timeout: Duration(seconds: s + 60),
            cancel: stop,
          ),
        );
        if (r.dead || r.run != run || stop.cancelled) return;
        r
          ..dingSession = u.session
          ..dingPut = true;
        await book.save(r);
      }
      final String task;
      try {
        task = await svc(() => m.complete(r.dingSession!));
      } on BrainError catch (e) {
        // 这次上传作废了：下次从头传。
        if (e.code == ServiceErr.expired.name) _forgetDing(r);
        rethrow;
      }
      if (r.dead || r.run != run) return;
      r
        ..dingTask = task
        ..dingAt = k.now();
      await book.save(r);
    }
    final got = await svc(() => m.poll(r.dingTask!));
    if (r.dead || r.run != run || stop.cancelled) return;
    if (got != null) {
      _forgetDing(r);
      return _writeWhole(r, SttResult('', sentences: got.sentences), Engine.ding, r.segs.length);
    }
    final waited = k.now().difference(r.dingAt ??= k.now());
    if (waited > kDingWait) {
      // 不重传：再传一遍就多花一份额度，钉钉里还会多出一份。再问几次同一份，要从头来用户自己点「重新整理」。
      throw const BrainError('钉钉一直没整理好', fix: Fix.retry);
    }
    // 等得越久问得越少，不然两小时要问三百多次，钉钉的调用次数是有限额的。
    final gap = waited ~/ 10;
    r.nextAt = k.now().add(gap > kDingPoll ? gap : kDingPoll);
    await book.save(r);
  }

  void _forgetDing(Rec r) => r
    ..dingSession = null
    ..dingPut = false
    ..dingTask = null
    ..dingAt = null;

  /* ---------------- 全文和总结 ---------------- */

  /// 写好这一遍的全文。[n] = 动手时一共几段：写的时候又来了新的一段、又接着录了，这份就不全，
  /// 返回 false，等声音齐了重来。
  Future<bool> _write(Rec r, List<Line> raw, Engine by, int holes, int n) async {
    final run = r.run, lines = fitLines(raw);
    await book.write(textFile(r.id, run), {'by': by.name, 'holes': holes, 'lines': lines});
    if (r.dead) {
      await _sweep(r);
      return false;
    }
    if (r.run != run || r.live || r.missing.isNotEmpty || r.segs.length != n) {
      r.began = false;
      await book.save(r);
      return false;
    }
    _fine(r);
    r
      ..builtRun = run
      ..builds += 1;
    // 头一回先把文字给用户看。重新整理时旧的留着，等三句话也好了一起换。
    if (r.sumRun == 0) _show(r, by, holes, lines);
    k.trace(TraceName.recText, a: lines.fold<int>(0, (a, l) => a + l.text.length), b: holes, s: r.id);
    await book.save(r);
    return true;
  }

  void _show(Rec r, Engine by, int holes, List<Line> lines) {
    // 换了一遍全文，说话人的编号也重新排过，旧名字会贴错人。
    if (r.textRun != r.run) {
      final spk = {
        for (final l in lines)
          if (l.spk > 0) l.spk,
      }.toList()..sort();
      r.speakers = {for (final n in spk) n: '说话人 $n'};
    }
    r
      ..newText(k.now())
      ..textRun = r.run
      ..textBy = by
      ..holes = holes
      ..nLines = lines.length;
  }

  Future<({List<Line> lines, Engine by, int holes})?> readText(Rec r, int run) async {
    if (run == 0) return null;
    final j = await k.store.json(textFile(r.id, run));
    return j == null
        ? null
        : (
            lines: Line.listOf(j['lines']),
            by: Engine.values.asNameMap()[j['by']] ?? Engine.seg,
            holes: j['holes'] is int ? j['holes'] as int : 0,
          );
  }

  Future<void> _summarize(Rec r, CancelToken stop) async {
    final run = r.run, no = r.builds, t0 = k.now();
    final text = await readText(r, run);
    if (text == null) {
      // 全文文件坏了：从识别结果重新拼，没有就重转。
      r
        ..builtRun = 0
        ..again = false;
      throw const BrainError('文字稿打不开了，等会儿重新转', fix: Fix.retry);
    }
    final lines = text.lines, star = starred(lines, r.stars);
    final short = lines.fold(0, (a, l) => a + l.text.length) < kTinyChars;
    var d = Summarizer.plain(lines, star);
    var again = false, bad = false;
    BrainError? why;
    if (!short && r.kind == ERecKind.meeting) {
      if (k.hub.chat == null) {
        again = true;
        why = BrainError(
          '接上大模型就能写三句话和待办',
          fix: Fix.configure,
          arg: ServiceId.llm.name,
          code: ServiceErr.notConfigured.name,
        );
      } else {
        try {
          final m = await _sum.run(r, lines, star, cancel: stop);
          if (m == null && !stop.cancelled) {
            // 回了两次都不成样子：先用原话顶着，用户点「再试」才重写。
            bad = true;
            k.trace(TraceName.recSum, ok: false, s: ServiceErr.upstream.name);
          }
          d = m ?? d;
        } on BrainError catch (e) {
          if (e.code == ServiceErr.offline.name) rethrow;
          // 服务一时不行：先把原话摘三句给用户看，过一会儿再请大模型写。
          again = true;
          why = e;
        }
      }
    }
    if (r.dead) return _sweep(r);
    if (r.run != run || stop.cancelled) return;
    // 写的时候又补来一段，全文重新拼了：这份总结漏了后来的，照新的再写。
    if (r.builtRun != run || r.builds != no) return;
    // 已经有摘的原话顶着了，这次还是没写成，就不用再通知一遍。
    if (why != null && r.ready) return _failed(r, why);
    _fine(r);
    final old = r.sumRun == 0 ? 0 : r.textRun;
    if (r.textRun != run) _show(r, text.by, text.holes, lines);
    _take(r, d, lines);
    r
      ..plain = again || bad
      ..again = again
      ..sumRun = run
      ..readyAt = k.now()
      ..rev += 1;
    await book.save(r);
    if (!r.plain) {
      k.trace(TraceName.recSum, a: k.now().difference(t0).inMilliseconds, b: r.lines.length, s: r.id);
      k.trace(TraceName.recTodo, a: r.openTasks.length, s: r.id);
    }
    if (why != null) await _failed(r, why);
    await _clear(r, old);
    _done(r);
  }

  void _take(Rec r, Draft d, List<Line> lines) {
    if (r.kind == ERecKind.memo) {
      // 闪记就一两句，正文就是全部。
      r
        ..body = lines.map((l) => l.text).join()
        ..line = lines.isEmpty ? kNoVoice : d.lines.first;
      return;
    }
    r
      ..lines = d.lines
      ..line = d.lines.isEmpty ? kNoVoice : d.lines.first;
    if (d.title.isNotEmpty && (r.by == TitleBy.none || r.by == TitleBy.ai)) {
      r
        ..title = d.title
        ..by = TitleBy.ai;
    }
    // 用户动过的留着：转走的、改过的、去掉的。其余换成新的。
    final kept = [
      for (final t in r.todos)
        if (t.added || t.dropped || t.edited) t,
    ];
    final names = {for (final t in kept) t.title};
    r.todos = [
      ...kept,
      for (final f in d.tasks)
        if (r.nextTask < kTaskIdxMax && names.add(f.title))
          Task(r.nextTask++, f.title, due: f.due, allDay: f.allDay, who: f.who, at: f.at),
    ];
  }

  /// 上一遍留下的文件不要了。长会摘好的几块，还要接着写的话留着，别从头再花一遍钱。
  Future<void> _clear(Rec r, int old) async {
    if (!r.again) await k.store.remove(partFile(r.id, r.run));
    if (old == 0 || old == r.run) return;
    await k.store.remove(partFile(r.id, old));
    await k.store.remove(textFile(r.id, old));
    await _dropStt(r, old);
  }

  /* ---------------- 用户点的 ---------------- */

  /// 从断掉的那一步接着来。已经好了的：有几段没转成就只补那几段，三句话是摘的原话就请大模型重写。
  Future<void> retry(Rec r) async {
    _fine(r);
    r
      ..foreign = false
      ..again = r.ready && r.plain;
    for (final s in r.segs) {
      if (s.badRun != r.run) continue;
      s
        ..badRun = 0
        ..tries = 0;
      r.reopen();
    }
    await book.save(r);
    pump();
  }

  Future<void> redo(Rec r, Engine by, {int? people}) async {
    _fine(r);
    _forgetDing(r);
    for (final s in r.segs) {
      s.tries = 0;
    }
    if (r.run != r.textRun) {
      // 上一次重新整理还没做完就又点了：那一遍的半成品不要了。
      await k.store.remove(partFile(r.id, r.run));
      await k.store.remove(textFile(r.id, r.run));
      await _dropStt(r, r.run);
    }
    r
      ..run += 1
      ..engine = by
      ..people = people
      ..again = false;
    await book.save(r);
    pump();
  }
}

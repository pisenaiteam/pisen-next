/// 把手机这边的进度和结果告诉背夹：走到哪一步、三句话和待办、全文的每一页。
///
/// 没连着就先欠着，连上以后补。送到哪一页记在 [Rec] 里，断了从那一页接着送。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'consts.dart';
import 'model.dart';
import 'pipe.dart';
import 'rest.dart';
import 'text.dart';
import 'view.dart';

/// rec_state_put.err 最多多少字节。
const int _kErrBytes = 48;

class Teller {
  Teller(this.k, this.book, this.view, this.pipe) : _rest = Rest(k.now);
  final Kernel k;
  final Book book;
  final View view;
  final Pipe pipe;

  bool _running = false, _again = false, _off = false;

  /// 背夹没收下的。
  final Rest _rest;
  Timer? _timer;

  /// 最近一条的全文分好的页。背夹翻页时不用每次都读文件。
  (String, int, List<List<Utterance>>)? _pages;

  void listen() {
    k.clip
      ..on<PushTextNeed>(_need)
      ..ready.changes.listen((on) {
        if (!on) return;
        _rest.clear();
        kick();
      });
  }

  void start() => _off = false;
  void stop() {
    _off = true;
    _timer?.cancel();
  }

  void wipe() {
    _pages = null;
    _rest.clear();
    _timer?.cancel();
  }

  void kick() {
    _again = true;
    if (!_running && !_off) unawaited(_run());
  }

  Future<void> _run() async {
    _running = true;
    while (_again && !_off) {
      _again = false;
      for (final r in book.newest) {
        if (_off || !k.clip.ready.value) break;
        if (r.dead || !r.onClip || _rest.has(r.id)) continue;
        try {
          await _tell(r);
          _rest.ok(r.id);
        } on Object catch (e) {
          // 一条送不过去，不耽误别的。
          if (!k.clip.ready.value) break;
          _rest.fail(r.id);
          if (r.ready) k.trace(TraceName.recShow, ok: false, s: e is BrainError ? e.code : 'app');
        }
      }
      if (!k.clip.ready.value) break;
    }
    _running = false;
    _timer?.cancel();
    final wait = _rest.next;
    if (wait != null && !_off) _timer = Timer(wait, kick);
  }

  Future<void> _tell(Rec r) async {
    if (r.nameDue) {
      final t = r.title;
      await k.clip.call(RecRenameReq(id: r.clipId, title: t));
      // 说的时候用户又改了名，还要再说一次。
      if (t != r.title) return kick();
      r.nameDue = false;
      await book.save(r);
    }
    if (!r.hasTalk || r.foreign || r.live) return;
    if (!r.ready) await _state(r);
    // 还没整理出过东西。
    if (r.readyAt == null) return;
    if (r.putRev != r.rev) await _minutes(r);
    if (r.putText != r.textNo) await _text(r);
    // 三句话和全文都送到了，才说「好了」。
    if (r.ready && !r.dead) await _state(r);
  }

  /* ---------------- 走到哪一步 ---------------- */

  Future<void> _state(Rec r) async {
    final look = view.look(r);
    final pct = look.pct == null ? null : look.pct! ~/ kPctStep * kPctStep;
    final state = switch (look.stage) {
      RecStage.recording => ERecState.recording,
      RecStage.onClip => ERecState.saved,
      RecStage.fetching => ERecState.uploading,
      // 没同意上云时只说存好了，背夹自己会写「等你在手机上同意」。没网、等着重试的会自己接着来，照样说在办。
      RecStage.transcribing || RecStage.summarizing when !view.consent => ERecState.saved,
      RecStage.transcribing => ERecState.transcribing,
      RecStage.summarizing => ERecState.summarizing,
      RecStage.ready => ERecState.ready,
      RecStage.failed => ERecState.failed,
    };
    // 背夹只在没整理成时看原因，而且要的是原因名：怎么说、下一步做什么它自己写（固件 pn_rec_ui.c）。
    final why = state == ERecState.failed ? cut(look.code, _kErrBytes) : '';
    final now = '${state.wire}/${pct ?? ''}/$why';
    if (r.putState == now) return;
    await k.clip.call(RecStatePutReq(id: r.clipId, state: state, pct: pct, err: why.isEmpty ? null : why));
    if (r.putState == now) return;
    r.putState = now;
    await book.save(r);
    if (r.ready) k.trace(TraceName.recShow, s: r.id);
  }

  /* ---------------- 三句话、待办、名字 ---------------- */

  Future<void> _minutes(Rec r) async {
    final rev = r.rev;
    final pages = await _pagesOf(r);
    // 还没办的在前：背夹只放得下五条。
    final todos = [...r.openTasks, ...r.todos.where((t) => t.added && !t.dropped)].take(kSumTodos);
    await k.clip.call(
      MinutesPutReq(
        id: r.clipId,
        rev: r.wire,
        title: r.showTitle,
        lines: r.lines.isEmpty ? [r.line] : r.lines,
        todos: [
          for (final t in todos)
            MinuteTodo(
              idx: t.idx,
              title: t.title,
              // 协议里没有「只说了哪天」，给零点的话背夹会写成 00:00，所以不给；日子写在手机上。
              due: t.due == null || t.allDay ? null : toSec(t.due!),
              who: t.who.isEmpty ? null : t.who,
              added: t.added ? true : null,
            ),
        ],
        pages: pages.length,
        nUtt: r.nLines,
        spks: r.speakers.isEmpty
            ? null
            : [for (final e in r.speakers.entries.take(kSpeakersMax)) SpeakerName(n: e.key, name: e.value)],
      ),
    );
    if (r.dead) return;
    r.putRev = rev;
    await book.save(r);
    // 送的时候又改了：再送一次新的。
    if (r.rev != rev) kick();
  }

  /* ---------------- 全文 ---------------- */

  Future<List<List<Utterance>>> _pagesOf(Rec r) async {
    final have = _pages;
    if (have != null && have.$1 == r.id && have.$2 == r.textNo) return have.$3;
    final t = await pipe.readText(r, r.textRun);
    final p = t == null ? const <List<Utterance>>[] : pagesOf(t.lines, starred(t.lines, r.stars));
    _pages = (r.id, r.textNo, p);
    return p;
  }

  Future<void> _text(Rec r) async {
    final no = r.textNo, pages = await _pagesOf(r);
    for (var p = r.putPage; p < pages.length; p++) {
      await _page(r, pages, p);
      if (r.dead) return;
      if (r.textNo != no) {
        r.putPage = 0;
        return kick();
      }
      r.putPage = p + 1;
      // 一场两百多页，攒十页存一次；断了最多重送十页。
      if (p % 10 == 9) await book.save(r);
    }
    r
      ..putText = no
      ..putPage = 0;
    await book.save(r);
  }

  Future<void> _page(Rec r, List<List<Utterance>> pages, int p) =>
      k.clip.call(TextPutReq(id: r.clipId, rev: r.wire, page: p, pages: pages.length, items: pages[p]));

  /// 用户在背夹上翻到了没有的一页：马上补，不排队。
  Future<void> _need(PushTextNeed p) async {
    await book.loaded;
    final r = book.byClip(p.id);
    if (r == null || r.textRun == 0) return;
    final pages = await _pagesOf(r);
    if (p.page < pages.length) await _page(r, pages, p.page);
  }
}

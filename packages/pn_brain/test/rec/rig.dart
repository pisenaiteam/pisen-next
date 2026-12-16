/// 听记测试的台子：一台会记事的假背夹、会听话的假识别、会写总结的假模型。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/rec/rec.dart';
import 'package:pn_brain/src/rec/upload.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

const String kId = 'r261126-1330-7f3a';

/// 第 [n] 段的第 [i] 个包：认得出是哪一段、第几个。
Uint8List pkt(int n, int i) => Uint8List.fromList([0x58, n & 0xff, n >> 8, i & 0xff, i >> 8]);

/// 一段声音，1000 包正好 60 秒。
Uint8List sound(int n, {int packets = 1000}) => muxOggOpus([for (var i = 0; i < packets; i++) pkt(n, i)]);

/// 这段声音是第几段。
int segOf(Uint8List ogg) {
  final p = demuxOggOpus(ogg).packets.first;
  return p[1] | p[2] << 8;
}

/// 背夹上的一条。
class OnClip {
  OnClip(
    this.id, {
    this.kind = ERecKind.meeting,
    this.title = '',
    this.start = 0,
    this.clock = true,
    this.state = ERecState.saved,
    this.audio,
    this.line,
    this.eventId,
  });
  final String id;
  final ERecKind kind;
  String title;
  int start;
  bool clock;
  ERecState state;
  EAudioWhere? audio;
  String? line, eventId;
  final segs = <RecSegment>[];
  final marks = <RecMark>[];
  final acked = <int>{};

  /// 收到的纪要和全文。
  int rev = 0;
  MinutesPutReq? minutes;
  final pages = <int, List<Utterance>>{};
  int textRev = 0;
  String st = '';

  int get ms => segs.isEmpty ? 0 : segs.last.t0Ms + segs.last.durMs;
  RecItem get item => RecItem(
    id: id,
    kind: kind,
    title: title,
    start: start,
    clock: clock,
    durMs: ms,
    state: state,
    segs: segs.length,
    audio: audio ?? (segs.isEmpty ? EAudioWhere.none : EAudioWhere.clip),
    acked: acked.length,
    line: line,
    eventId: eventId,
  );

  /// 背夹上能看到的全文。
  String get text => [
    for (var p = 0; p < pages.length; p++)
      for (final u in pages[p]!) u.text,
  ].join('|');
}

BrainError clipNo(String code) => BrainError('背夹回了 $code。', code: code);

/// 照固件 pn_reclib 的规矩应答：新的在前、游标没了回 not_found、版本小的不收。
class FakeClip {
  final recs = <String, OnClip>{};
  final trash = <String>[];
  final files = <String, Uint8List>{};

  /// 下一次 rec_ctl start 给的编号；stop 回什么。
  String nextId = 'r261126-1400-0001';
  ERecState stopped = ERecState.saved;

  /// 录音盘借给电脑了、正在检查：段表在盘上，问段表和确认收到都答不上来。
  bool away = false;

  /// 列表刚发出去、收到一页全文、收到纪要。要它出错就在里面抛。
  void Function(RecListRsp rsp)? onListed;
  void Function(TextPutReq q)? onPage;
  void Function(MinutesPutReq q)? onMinutes;

  OnClip operator [](String id) => recs[id]!;

  /// 放一场录好的。
  OnClip add(
    String id, {
    int segs = 2,
    int packets = 1000,
    DateTime? start,
    String title = '录音 11-26 13:30',
  }) {
    final r = recs[id] = OnClip(id, title: title, start: toSec(start ?? DateTime(2026, 11, 26, 13, 30)));
    for (var i = 1; i <= segs; i++) {
      seal(r, packets: packets);
    }
    return r;
  }

  /// 封好一段。
  RecSegment seal(OnClip r, {int packets = 1000, int gap = 0}) {
    final n = r.segs.length + 1, b = sound(n, packets: packets);
    final s = RecSegment(
      n: n,
      t0Ms: r.ms + gap,
      durMs: packets * Lim.opusFrameMs,
      bytes: b.length,
      crc32: crc32(b),
    );
    r.segs.add(s);
    files['${r.kind == ERecKind.memo ? 'memo' : 'rec'}/${r.id}/seg_${'$n'.padLeft(4, '0')}'] = b;
    return s;
  }

  void attach(FakeBus b) {
    b
      ..on_<RecListReq>((q) {
        final all = recs.values.toList()..sort((a, b) => b.start.compareTo(a.start));
        final at = q.cursor == null ? -1 : all.indexWhere((r) => r.id == q.cursor);
        if (q.cursor != null && at < 0) throw clipNo(ClipErr.notFound);
        final page = all.skip(at + 1).take(q.limit).toList();
        final more = at + 1 + page.length < all.length;
        final rsp = RecListRsp(items: [for (final r in page) r.item], next: more ? page.last.id : null);
        onListed?.call(rsp);
        return rsp;
      })
      ..on_<RecGetReq>((q) {
        final r = _read(q.id), from = (q.segFrom ?? 1) - 1, mark = q.markFrom ?? 0;
        final segs = r.segs.skip(from).take(60).toList(), marks = r.marks.skip(mark).take(40).toList();
        return RecGetRsp(
          rec: r.item,
          segs: segs,
          marks: marks,
          more: from + segs.length < r.segs.length || mark + marks.length < r.marks.length,
        );
      })
      ..on_<RecAckReq>((q) {
        final r = _read(q.id);
        if (r.segs[q.seg - 1].crc32 != q.crc32) throw clipNo(ClipErr.badHash);
        r.acked.add(q.seg);
        return RecAckRsp(acked: r.acked.length);
      })
      ..on_<RecRemoveReq>((q) {
        _of(q.id);
        recs.remove(q.id);
        trash.add(q.id);
        return const Ack();
      })
      ..on_<RecRenameReq>((q) {
        _of(q.id).title = q.title;
        return const Ack();
      })
      ..on_<RecStatePutReq>((q) {
        _of(q.id)
          ..state = q.state
          ..st = '${q.state.wire}${q.pct == null ? '' : ' ${q.pct}%'}${q.err == null ? '' : ' ${q.err}'}';
        return const Ack();
      })
      ..on_<MinutesPutReq>((q) {
        final r = _of(q.id);
        onMinutes?.call(q);
        if (q.rev < r.rev) return const Ack();
        r
          ..rev = q.rev
          ..minutes = q;
        return const Ack();
      })
      ..on_<TextPutReq>((q) {
        final r = _of(q.id);
        if (q.rev < r.rev) return const Ack();
        if (q.rev != r.textRev) r.pages.clear();
        r
          ..textRev = q.rev
          ..pages[q.page] = q.items;
        onPage?.call(q);
        return const Ack();
      })
      ..on_<RecCtlReq>((q) {
        if (q.do_ == ERecDo.start) return RecCtlRsp(id: nextId, state: ERecState.recording);
        return RecCtlRsp(id: nextId, state: q.do_ == ERecDo.stop ? stopped : ERecState.recording);
      });
  }

  OnClip _of(String id) => recs[id] ?? (throw clipNo(ClipErr.notFound));

  /// 要读盘才答得上来的。
  OnClip _read(String id) => away ? throw clipNo(ClipErr.busy) : _of(id);
}

/// 按段号回话的识别。没写的段回「第 n 段。」。
class Ear implements SpeechToText {
  Ear([this.says = const {}]);

  /// 段号 → String、SttResult、要抛的错，或者一串（一次用一个，用完重复最后一个）。
  Map<int, Object> says;
  final got = <int>[];
  final words = <List<String>>[];
  final _times = <int, int>{};
  Duration took = const Duration(seconds: 1);

  /// 此刻同时在识别几段，最多到过几段。
  int now = 0, most = 0;
  SttStream? Function(List<String> hotwords)? live;

  @override
  Future<SttResult> recognize(
    Uint8List oggOpus, {
    List<String> hotwords = const [],
    CancelToken? cancel,
  }) async {
    final n = segOf(oggOpus);
    got.add(n);
    words.add(hotwords);
    now++;
    if (now > most) most = now;
    await Future<void>.delayed(took);
    now--;
    var a = says[n] ?? '第 $n 段。';
    if (a is List<Object>) {
      final i = _times[n] = (_times[n] ?? -1) + 1;
      a = a[i < a.length ? i : a.length - 1];
    }
    return switch (a) {
      final SttResult r => r,
      final String s => SttResult(s),
      _ => throw a,
    };
  }

  @override
  SttStream? openStream({List<String> hotwords = const []}) => live?.call(hotwords);
}

ServiceException no(ServiceErr kind, [ServiceId id = ServiceId.bailian]) =>
    ServiceException(id, kind, '服务说不行：${kind.name}。');

ChatReply reply(Object j) => ChatReply(j is String ? j : jsonEncode(j));

/// 一句要点，依据是哪几行。
Map<String, Object> point(String text, [List<int> from = const [1]]) => {'text': text, 'from': from};
Map<String, Object> todo(String title, List<int> from, {String who = '', String when = ''}) => {
  'title': title,
  'who': who,
  'when': when,
  'from': from,
};

class Rig {
  Rig(
    this.t, {
    FakeClip? clip,
    Map<String, Uint8List>? files,
    DateTime? at,
    void Function(FakeWorld w)? set,
    this.put,
  }) : clip = clip ?? FakeClip(),
       w = FakeWorld(at: at, real: {'records'}) {
    if (files != null) w.store.files.addAll(files);
    this.clip.attach(w.bus);
    w.hub
      ..stt = ear
      ..chat = chat;
    for (final id in [ServiceId.bailian, ServiceId.llm, ServiceId.dingtalk]) {
      w.hub.states[id] = const ServiceState(ServicePhase.ok);
    }
    set?.call(w);
    m = put == null ? RecModule(w.k) : RecModule(w.k, put: put!);
    w.k.records = m.port;
    unawaited(m.start());
    t.flushMicrotasks();
  }
  final FakeAsync t;
  final FakeClip clip;
  final FakeWorld w;
  final PutFile? put;
  final ear = Ear();
  late final chat = FakeChat(
    (_) => reply({
      'title': '',
      'lines': [point('第 1 段。')],
      'todos': <Object>[],
    }),
  );
  late final RecModule m;
  RecordApi get api => m.api;
  FakeBus get bus => w.bus;
  List<String> get fetched => w.bus.fetched;

  /// 过一会儿。
  void wait([Duration d = const Duration(seconds: 10)]) => t.elapse(d);

  /// 背夹上的声音文件有变。
  void sync() => bus.files
    ..clear()
    ..addAll(clip.files);

  void up([PushState? s]) {
    sync();
    unawaited(bus.up(s));
    wait(const Duration(milliseconds: 50));
  }

  /// 做完一件事，返回结果；出错照抛。
  T run<T>(Future<T> Function() f, {Duration max = const Duration(minutes: 2)}) {
    Object? err;
    T? out;
    var done = false;
    unawaited(
      f().then(
        (v) {
          out = v;
          done = true;
        },
        onError: (Object e) {
          err = e;
          done = true;
        },
      ),
    );
    final end = t.elapsed + max;
    while (!done && t.elapsed < end) {
      t.elapse(const Duration(milliseconds: 5));
    }
    if (err != null) throw err!;
    if (!done) fail('一直没办完');
    return out as T;
  }

  /// 该出错的一件事，返回那个错。
  BrainError bad(Future<Object?> Function() f) {
    try {
      run(f);
    } on BrainError catch (e) {
      return e;
    }
    fail('该报错却没报');
  }

  bool push(ClipPush p) => run(() => bus.push(p));

  RecordRow row([String id = kId]) => api.rows.value.firstWhere((r) => r.id == id);
  bool has(String id) => api.rows.value.any((r) => r.id == id);

  /// 详情要读文件，等它读完。
  RecordDetail detail([String id = kId]) {
    final d = api.detail(id);
    d.value;
    wait(const Duration(milliseconds: 5));
    return d.value!;
  }

  List<String> text([String id = kId]) => [for (final l in detail(id).text) l.text];

  Map<String, dynamic> meta([String id = kId]) =>
      jsonDecode(utf8.decode(w.store.files['rec/$id/meta.json']!)) as Map<String, dynamic>;

  /// 系统把 App 杀了：存盘停在这一刻，内存里的都没了。再开起来。
  Rig restart({void Function(FakeWorld w)? set, PutFile? put}) {
    final files = {...w.store.files};
    final at = w.now();
    bus.down();
    unawaited(m.stop());
    t.flushMicrotasks();
    return Rig(t, clip: clip, files: files, at: at, set: set, put: put ?? this.put);
  }
}

void go(String name, void Function(FakeAsync t) f) => test(name, () => fakeAsync(f));

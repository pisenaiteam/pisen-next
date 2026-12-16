/// 假的录音盘，和跑一件事等它有结果的小工具。
library;

import 'dart:math';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/files/files.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

const linkLost = BrainError('和背夹断开了，靠近一点再试。', fix: Fix.connect, code: ClipError.linkLost, maybeDone: true);
const noReply = BrainError('背夹没回应，靠近一点再试。', fix: Fix.retry, code: ClipErr.timeout, maybeDone: true);
BrainError refused(String code, [String text = '背夹不干。']) => BrainError(text, fix: Fix.retry, code: code);

/// 第 [seg] 段的声音：一包 60 毫秒，每包都认得出是谁。
List<Uint8List> packets(int seg, int n) => [
  for (var i = 0; i < n; i++) Uint8List.fromList([0x58, seg, i & 0xff, i >> 8, 1, 2, 3]),
];

/// 照固件 pn_fsman_page.c、pn_reclib.c 的规矩回话的录音盘。
class Disk {
  Disk(this.bus) {
    bus
      ..on_<FsStatReq>((r) => FsStatRsp(info: info))
      ..on_<FsListReq>(_list)
      ..on_<RecGetReq>(_get)
      ..on_<FsRemoveReq>(_remove)
      ..on_<FsRestoreReq>(_restore)
      ..on_<FsCleanReq>((r) => FsCleanRsp(n: 10, freedKb: 20480))
      ..on_<FsCheckReq>((r) => const FsCheckRsp(opId: 7))
      ..on_<FsFormatReq>((r) => const FsFormatRsp(opId: 8))
      ..on_<UsbDriveReq>((r) => const UsbDriveRsp(opId: 9));
  }
  final FakeBus bus;
  FsInfo info = const FsInfo(
    st: EFsState.off,
    total: 480000,
    free: 300000,
    rec: 170000,
    text: 400,
    trash: 1300,
    export: 300,
    log: 900,
    freeMin: 1620,
    unsynced: 2,
    cleanable: 90000,
  );
  final items = <EFsKind, List<FsItem>>{for (final k in EFsKind.values) k: []};
  final segs = <String, List<RecSegment>>{};
  final recs = <String, RecItem>{};

  /// 每段要传多久；0 = 一下子。
  Duration pace = Duration.zero;

  /// 加一场录音，[lens] 是每段几包。
  void rec(
    String id,
    String title,
    List<int> lens, {
    DateTime? at,
    EAudioWhere audio = EAudioWhere.clip,
    ERecState state = ERecState.saved,
    List<int>? t0,
  }) {
    final table = <RecSegment>[];
    var ms = 0;
    for (final (i, n) in lens.indexed) {
      final b = muxOggOpus(packets(i + 1, n));
      bus.files['rec/$id/seg_${'${i + 1}'.padLeft(4, '0')}'] = b;
      final from = t0?[i] ?? ms;
      table.add(RecSegment(n: i + 1, t0Ms: from, durMs: n * 60, bytes: b.length, crc32: crc32(b)));
      ms = from + n * 60;
    }
    segs[id] = table;
    final start = at == null ? 0 : toSec(at);
    recs[id] = RecItem(
      id: id,
      kind: ERecKind.meeting,
      title: title,
      start: start,
      clock: at != null,
      durMs: ms,
      state: state,
      segs: lens.length,
      audio: audio,
    );
    items[EFsKind.rec]!.add(
      FsItem(
        kind: EFsKind.rec,
        id: id,
        title: title,
        bytes: table.fold(0, (a, s) => a + s.bytes),
        at: start,
        audio: audio,
        files: lens.length,
      ),
    );
  }

  /// 加一条只有文字的：闪记、对话、通话、导出、日志。
  void text(EFsKind kind, String id, String title, List<int> body, {DateTime? at}) {
    bus.files['${kind.wire}/$id/'] = Uint8List.fromList(body);
    items[kind]!.add(
      FsItem(kind: kind, id: id, title: title, bytes: body.length, at: at == null ? 0 : toSec(at)),
    );
  }

  /// 有快有慢地传：一段分四口，断开了就抛断线，取消了就停。
  void slow([Duration each = const Duration(milliseconds: 400)]) {
    pace = each;
    bus.onFetch = (src, id, file, onProgress, cancel) async {
      final b = bus.files['${src.wire}/$id/$file'];
      if (b == null) throw refused(ClipErr.notFound);
      for (var i = 1; i <= 4; i++) {
        await Future<void>.delayed(pace ~/ 4);
        if (cancel?.cancelled ?? false) throw const BrainError('已取消。', code: ClipErr.cancelled);
        if (!bus.ready.value) throw linkLost;
        onProgress?.call(b.length * i ~/ 4, b.length);
      }
      return b;
    };
  }

  Object? _list(FsListReq r) {
    final all = items[r.kind]!;
    final from = r.cursor == null ? 0 : all.indexWhere((i) => i.id == r.cursor) + 1;
    if (r.cursor != null && from == 0) throw refused(ClipErr.notFound);
    final page = all.skip(from).take(min(16, r.limit)).toList();
    return FsListRsp(items: page, next: from + page.length < all.length ? page.last.id : null);
  }

  Object? _get(RecGetReq r) {
    final rec = recs[r.id];
    if (rec == null || !items[EFsKind.rec]!.any((i) => i.id == r.id)) throw refused(ClipErr.notFound);
    final left = [
      for (final s in segs[r.id]!)
        if (s.n >= (r.segFrom ?? 1)) s,
    ];
    return RecGetRsp(rec: rec, segs: left.take(60).toList(), marks: const [], more: left.length > 60);
  }

  Object? _remove(FsRemoveReq r) {
    final hard = r.kind == EFsKind.trash || (r.hard ?? false);
    final gone = [
      for (final i in items[r.kind]!)
        if (r.ids.contains(i.id)) i,
    ];
    items[r.kind]!.removeWhere(gone.contains);
    if (!hard) items[EFsKind.trash]!.addAll([for (final i in gone) i.copyWith(kind: EFsKind.trash)]);
    return FsRemoveRsp(n: gone.length, freedKb: hard ? gone.fold(0, (a, i) => a + i.bytes ~/ 1024) : 0);
  }

  Object? _restore(FsRestoreReq r) {
    final back = [
      for (final i in items[EFsKind.trash]!)
        if (r.ids.contains(i.id)) i,
    ];
    items[EFsKind.trash]!.removeWhere(back.contains);
    items[EFsKind.rec]!.addAll([for (final i in back) i.copyWith(kind: EFsKind.rec)]);
    return FsRestoreRsp(n: back.length);
  }
}

class Rig {
  Rig(this.t, {Rig? after, bool up = true, DateTime? at}) : w = FakeWorld(at: at) {
    // App 被杀过：只有存盘的还在。
    if (after != null) w.store.files.addAll(after.w.store.files);
    w.bus.caps.add('usb_drive');
    disk = Disk(w.bus);
    m = FilesModule(w.k);
    w.k.modules.add(m);
    ok(m.start());
    if (up) connect();
  }
  final FakeAsync t;
  final FakeWorld w;
  late final Disk disk;
  late final FilesModule m;

  /// 出过的错，最后一起查说法。
  final said = <String>[];

  void connect() {
    final s = fakeState().copyWith(fs: disk.info);
    ok(w.bus.up(s));
    push(s);
  }

  void push(ClipPush p) {
    ok(w.bus.push(p));
  }

  void info(FsInfo i) {
    disk.info = i;
    push(PushFsEvt(info: i));
  }

  /// 等到有结果，最多等 [upTo]。
  T ok<T>(Future<T> f, {Duration upTo = const Duration(minutes: 1)}) {
    Object? err;
    T? out;
    var done = false;
    f.then(
      (v) {
        out = v;
        done = true;
      },
      onError: (Object e) {
        err = e;
        done = true;
      },
    );
    t.flushMicrotasks();
    for (var left = upTo; !done && left > Duration.zero; left -= const Duration(milliseconds: 100)) {
      t.elapse(const Duration(milliseconds: 100));
    }
    if (!done) fail('等了 $upTo 还没有结果');
    if (err != null) throw err!;
    return out as T;
  }

  /// 该出错的。
  BrainError bad(Future<Object?> f, {Duration upTo = const Duration(minutes: 1)}) {
    try {
      ok(f, upTo: upTo);
    } on BrainError catch (e) {
      expect(e.text, matches(RegExp(r'[。！？]$')), reason: '错误要成句');
      said.add(e.text);
      return e;
    }
    fail('该出错的没出错');
  }

  void run(Duration d) => t.elapse(d);
  TransferView? row(String id) => m.transfers.value.where((x) => x.id == id).firstOrNull;
  List<String> get names => [...w.store.files.keys];
}

/// 在假的时间里跑。
void sim(String name, void Function(Rig r) body) => test(name, () => fakeAsync((t) => body(Rig(t))));

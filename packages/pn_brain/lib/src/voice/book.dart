/// 说过的话：存盘、给界面看、把最近几句同步到背夹的主页对话，再加上撤销和确认的倒计时。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'entry.dart';
import 'limits.dart';

const _file = 'talk.json';
String _audio(String id) => 'talk/$id.ogg';

class TalkBook {
  TalkBook(this.k, {required this.giveUp});
  final Kernel k;

  /// 等确认的那件不等了：到点没人按，说了「算了」，或者又问了一遍。
  final void Function(Entry e) giveUp;

  /// 新的在前。
  final _all = <Entry>[];
  final entries = Cell<List<TalkEntry>>(const []);

  /// 倒计时，按条目编号。只认计时器，不认手机时间：时间会被拨来拨去。
  final _clocks = <String, List<Timer>>{};

  /// 界面上还有「撤销」的；过了 10 秒、只认背夹迟到的推送的。
  final _open = <String>{}, _late = <String>{};

  /// 背夹的主页对话里现在有什么：行编号 → 内容。内容是空的 = 说不准，要重发：App 或背夹重启过。
  final _shown = <String, String>{};
  int? _boot;

  /// 在手机上删掉了、背夹上还留着的行：编号 → 那一行的时间。协议里没有删一行，只能盖成「已删除」。
  final _gone = <String, int>{};

  Future<void> _writing = Future.value(), _sending = Future.value();
  bool _dirty = false, _full = false;

  /// 清空一次加一。清空之前排着的写盘和同步都不作数，不然删掉的话又会冒出来。
  int _life = 0;

  Iterable<Entry> get all => _all;
  Entry? byId(String id) => _all.where((e) => e.id == id).firstOrNull;

  /// [e] 的上一句。助理自己说的不算，隔久了的也不算：那时候说的「那明天呢」多半不是接着它。
  Entry? before(Entry e) {
    final i = _all.indexOf(e);
    final last = i < 0 ? null : _all.skip(i + 1).where((x) => !x.blank && !x.told).firstOrNull;
    return last == null || e.at.difference(last.at).abs() > kJustNow ? null : last;
  }

  Future<void> load() async {
    final j = await k.store.json(_file), items = j?['items'], shown = j?['shown'], gone = j?['gone'];
    if (items is List) _all.addAll(items.map(Entry.parse).nonNulls.take(kKeepEntries));
    if (shown is List) _shown.addAll({for (final id in shown.whereType<String>()) id: ''});
    if (gone is Map<String, dynamic>) {
      _gone.addAll({
        for (final MapEntry(:key, :value) in gone.entries)
          if (value is int) key: value,
      });
    }
    await _sweep();
    show();
  }

  /// 存声音和存条目之间被杀掉，会留下没主的声音：手机上看不到也删不掉。趁还没有新的，启动时清掉。
  Future<void> _sweep() async {
    final mine = {
      for (final e in _all)
        if (e.audio) _audio(e.id),
    };
    try {
      for (final f in await k.store.list('talk')) {
        if (!mine.contains(f.name)) await k.store.remove(f.name);
      }
    } on Object {
      // 清不掉就下次启动再清。
    }
  }

  void stop() {
    for (final t in _clocks.values.expand((l) => l)) {
      t.cancel();
    }
    _clocks.clear();
  }

  void clear() {
    _life++;
    stop();
    _all.clear();
    _open.clear();
    _late.clear();
    _dirty = false;
    _full = false;
    unpair();
    show();
  }

  /// 换一台背夹，它那边什么都没有。
  void unpair() {
    _shown.clear();
    _gone.clear();
    _boot = null;
  }

  /* ---------------- 增、删、存 ---------------- */

  void add(Entry e) {
    // 上一句什么都没听到的，背夹已经知道了就不留着占地方。
    _all.removeWhere((x) => x.blank && !x.owed);
    _all.insert(0, e);
    while (_all.length > kKeepEntries) {
      _forget(_all.removeLast());
    }
    show();
  }

  Future<void> remove(Entry e) {
    _all.remove(e);
    _forget(e);
    for (final l in _lines(e)) {
      if (_shown.containsKey(l.id)) _gone[l.id] = l.at;
    }
    return save();
  }

  void _forget(Entry e) {
    disarm(e);
    if (e.audio) unawaited(dropAudio(e));
  }

  void show() => entries.value = [
    for (final e in _all)
      if (!e.blank) e.view(canUndo: _open.contains(e.id)),
  ];

  /// 改完就叫它，返回时已经写到盘上。写不进去不抛错：话还在内存里，下次改动再一起写。
  Future<void> save() {
    _dirty = true;
    show();
    final life = _life;
    return _writing = _writing.then((_) async {
      if (life != _life || !_dirty) return;
      _dirty = false;
      try {
        await k.store.putJson(_file, {
          'v': 1,
          'items': [for (final e in _all) e.toJson()],
          if (_shown.isNotEmpty) 'shown': [..._shown.keys],
          if (_gone.isNotEmpty) 'gone': _gone,
        });
        _full = false;
      } on Object {
        _dirty = true;
        // 要告诉他，但连着说几句不用弹几次。
        if (!_full) {
          k.banner.value = const AppBanner('刚才的对话没存上', '手机空间可能满了。清出一点再说一句，会一起存上。', level: Level.warn);
        }
        _full = true;
      }
    });
  }

  /* ---------------- 还没办成的声音 ---------------- */

  /// 存不上也不耽误正事，只是没法「再办一次」。
  Future<void> keepAudio(Entry e, Uint8List ogg) async {
    final life = _life;
    try {
      await k.store.putBytes(_audio(e.id), ogg);
      if (life == _life && _all.contains(e)) e.audio = true;
    } on Object {
      return;
    }
    if (!e.audio) return unawaited(k.store.remove(_audio(e.id)));
    for (final old in _all.where((x) => x.audio).skip(kKeepAudio).toList()) {
      await dropAudio(old);
    }
  }

  Future<Uint8List?> audioOf(Entry e) => k.store.bytes(_audio(e.id));

  Future<void> dropAudio(Entry e) async {
    if (!e.audio) return;
    e.audio = false;
    try {
      await k.store.remove(_audio(e.id));
    } on Object {
      // 删不掉就多占一点地方，清空手机数据时会一起删。
    }
  }

  /* ---------------- 撤销和确认的倒计时 ---------------- */

  /// 有了结果就开始倒计时。[gone]：App 重启过，已经过去了多久。
  void arm(Entry e, {Duration gone = Duration.zero}) {
    disarm(e);
    final clocks = _clocks[e.id] = [];
    void after(Duration d, void Function() f) => clocks.add(Timer(d - gone, f));
    if (e.undo.isNotEmpty && gone < kUndoFor && (e.st == TalkSt.done || e.st == TalkSt.needConfirm)) {
      _open.add(e.id);
      after(kUndoFor, () {
        _open.remove(e.id);
        _late.add(e.id);
        show();
      });
      after(kUndoFor + kUndoGrace, () => _late.remove(e.id));
    }
    if (e.st == TalkSt.needConfirm) after(kConfirmFor, () => giveUp(e));
    show();
  }

  void disarm(Entry e) {
    for (final t in _clocks.remove(e.id) ?? const <Timer>[]) {
      t.cancel();
    }
    _open.remove(e.id);
    _late.remove(e.id);
  }

  /// 背夹在第 9.9 秒按下的，推送可能晚几秒才到，也算数。
  bool canUndo(Entry e, {bool fromClip = false}) {
    if (!_open.contains(e.id) && !(fromClip && _late.contains(e.id))) return false;
    // App 在后台被冻住时计时器也停了，这时手机时间才说得准。
    return k.now().difference(e.doneAt ?? e.at) <= kUndoFor + kUndoGrace;
  }

  /* ---------------- 背夹主页上的对话 ---------------- */

  List<TalkLine> _lines(Entry e) {
    // 录音时的备注只给自己看（G05），不往主页上放；什么都没听清的也不放（J12）。
    if (e.kind == EVoiceKind.note || (e.heard.isEmpty && !e.told)) return const [];
    final at = toSec(e.at);
    final head = cut(e.head, 96), body = cut(e.body, Lim.bodyMax);
    return [
      if (e.heard.isNotEmpty)
        TalkLine(id: '${e.id}q', at: at, who: ETalkWho.me, text: cut(e.heard, Lim.bodyMax)),
      if (!e.busy && (head.isNotEmpty || body.isNotEmpty))
        TalkLine(
          // 用条目编号，背夹拿这一行就能撤销它。
          id: e.id,
          at: at,
          who: ETalkWho.ai,
          text: body.isEmpty ? head : body,
          head: body.isEmpty || head.isEmpty ? null : head,
          link: e.link == null ? null : buttonFor(e.link!),
          undone: e.st == TalkSt.undone ? true : null,
        ),
    ];
  }

  /// 把背夹上的对话补成和手机一样，只发变了的。没连着什么也不做，连上会再来。
  Future<void> sync() {
    final life = _life;
    return _sending = _sending.then((_) async {
      if (life != _life || !k.clip.ready.value) return;
      final boot = k.clip.state?.bootId;
      if (boot != _boot) _shown.updateAll((_, _) => '');
      _boot = boot;

      final board = <TalkLine>[];
      for (final e in _all) {
        final l = _lines(e);
        if (board.length + l.length > Lim.talkMax) break;
        board.insertAll(0, l);
      }
      final keep = {for (final l in board) l.id};
      _shown.removeWhere((id, _) => !keep.contains(id) && !_gone.containsKey(id));
      final due = [
        for (final MapEntry(:key, :value) in _gone.entries)
          if (_shown.containsKey(key)) TalkLine(id: key, at: value, who: ETalkWho.sys, text: '已删除'),
        for (final l in board)
          if (_shown[l.id] != jsonEncode(l.toJson())) l,
      ];
      if (due.isEmpty) return;
      for (var i = 0; i < due.length; i += kTalkBatch) {
        final part = due.skip(i).take(kTalkBatch).toList();
        try {
          await k.clip.call(TalkPutReq(items: part));
        } on BrainError {
          break;
        }
        if (life != _life) return;
        for (final l in part) {
          if (_gone.remove(l.id) != null) {
            _shown.remove(l.id);
          } else {
            _shown[l.id] = jsonEncode(l.toJson());
          }
        }
      }
      // 记住背夹上有哪几行：App 重启以后再删，才知道要去盖掉。
      await save();
    });
  }
}

/// 按钮发给背夹之前截到协议允许的长度。
ClipButton buttonFor(ClipButton b) => ClipButton(
  label: cut(b.label, 24),
  run: b.run,
  do_: b.do_ == null
      ? null
      : ClipAction(
          type: b.do_!.type,
          label: b.do_!.label == null ? null : cut(b.do_!.label!, 24),
          arg: b.do_!.arg == null ? null : cut(b.do_!.arg!, 64),
        ),
  arg: b.arg == null ? null : cut(b.arg!, 64),
);

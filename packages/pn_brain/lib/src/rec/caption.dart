/// 录音时的实时字幕（docs/02 第 14 节）：背夹边录边把声音送来，手机用能边说边出字的服务识别，
/// 每出一小段就送回去。只显示、不保存，和正式的转写没有关系。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'consts.dart';
import 'model.dart';
import 'text.dart';
import 'view.dart';

class Captions {
  Captions(this.k, this.book, this.view, this._show);
  final Kernel k;
  final Book book;
  final View view;

  /// 手机上的录音页也显示同一句。
  final void Function(String recId, String text) _show;

  String _req = '', _rec = '';

  /// 最近开过的几路。同一条推送可能来两次：在听的别重开，已经结束的别又开起来。
  final _seen = <String>[];
  StreamSubscription<Uint8List>? _mic;
  StreamSubscription<SttPartial>? _words;
  SttStream? _stt;
  DateTime? _began, _openedAt;
  Timer? _gap, _again;
  bool _sending = false, _got = false;
  String _text = '', _sent = '';
  int _tries = 0;

  void listen() {
    k.clip
      ..on<PushAiBegin>((p) async {
        if (p.kind == EVoiceKind.caption) _begin(p);
      })
      ..on<PushAiEnd>((p) async {
        if (p.reqId == _req) end();
      })
      ..ready.changes.listen((on) {
        if (!on) end();
      })
      ..settings.changes.listen((_) {
        if (!_allowed) end();
      });
  }

  bool get _allowed => view.consent && k.clip.settings.value.caption != false;

  void _begin(PushAiBegin p) {
    if (_seen.contains(p.reqId)) return;
    _seen.add(p.reqId);
    if (_seen.length > 8) _seen.removeAt(0);
    end();
    final id = p.recId ?? '';
    if (!recIdOk(id)) return;
    _req = p.reqId;
    _rec = id;
    _began = k.now();
    _tries = 0;
    _got = false;
    if (!_allowed || !_open()) return _refuse();
    _mic = k.clip.hear(p.stream).packets.listen((b) {
      // 空的是路上丢了的那一包。
      if (b.isNotEmpty) _stt?.add(b);
    });
  }

  bool _open() {
    final r = book.byClip(_rec);
    final SttStream? s;
    try {
      s = k.hub.stt?.openStream(hotwords: r == null ? k.prefs.value.hotwords : hotwordsOf(k, r));
    } on ServiceException {
      return false;
    }
    if (s == null) return false;
    unawaited(_words?.cancel());
    _stt = s;
    _openedAt = k.now();
    _words = s.results.listen(
      (x) => _heard(x.text),
      onError: (Object e) => _broke(e is ServiceException ? e.kind : ServiceErr.unknown),
      onDone: () => _broke(ServiceErr.upstream),
    );
    return true;
  }

  void _heard(String all) {
    final t = _tail(all);
    if (t.isEmpty) return;
    _tries = 0;
    if (!_got) {
      _got = true;
      k.trace(TraceName.recCaption, a: k.now().difference(_began!).inMilliseconds, s: _rec);
    }
    _text = t;
    _show(_rec, t);
    _flush();
    // 一路听久了换一路，挑一句话说完的时候换；一直不停的，两倍时间也换。
    final age = k.now().difference(_openedAt!);
    if (age < kCaptionTurn || !isSentenceEnd(all) && age < kCaptionTurn * 2) return;
    final old = _stt;
    if (_open()) unawaited(old?.cancel());
  }

  /// 只留最后一两行，尽量从一个停顿后面开始，不从半个词起。
  static String _tail(String all) {
    final t = cut(all, all.length * 4);
    if (t.length <= kCaptionChars) return t;
    final w = t.substring(t.length - kCaptionChars);
    final i = w.indexOf(RegExp('[，。！？；,!?; ]'));
    return (i >= 0 && i < w.length - 1 ? w.substring(i + 1) : w).trimLeft();
  }

  /// 400 毫秒内最多发一次，发的总是最新的。
  void _flush() {
    if (_gap != null || _sending || _text == _sent || _req.isEmpty) return;
    _sent = _text;
    _gap = Timer(kCaptionGap, () {
      _gap = null;
      _flush();
    });
    unawaited(_send(CaptionPutReq(id: _rec, text: cut(_text, Lim.lineMax), final_: false)));
  }

  Future<void> _send(CaptionPutReq q) async {
    _sending = true;
    try {
      await k.clip.call(q);
    } on BrainError {
      // 字幕只是显示，丢一句没关系，下一句就来。
    } finally {
      _sending = false;
    }
    _flush();
  }

  void _broke(ServiceErr kind) {
    if (_req.isEmpty) return;
    // 出错以后它还会再报一次「结束」，只算一次。
    unawaited(_words?.cancel());
    _words = null;
    _stt = null;
    final hopeless = switch (kind) {
      ServiceErr.notConfigured ||
      ServiceErr.auth ||
      ServiceErr.denied ||
      ServiceErr.quota ||
      ServiceErr.unsupported => true,
      _ => false,
    };
    if (hopeless || ++_tries > kCaptionTries) {
      k.trace(TraceName.recCaption, ok: false, s: kind.name);
      return _refuse();
    }
    // 断网、对方断开：等一下再开一路，中间的不补。
    _again = Timer(Duration(seconds: 2 * _tries), () {
      if (_req.isNotEmpty && !_open()) _refuse();
    });
  }

  /// 做不了就回一条空的、最后的，背夹收到后这一场不再送声音。
  void _refuse() {
    final id = _rec;
    end();
    unawaited(_send(CaptionPutReq(id: id, text: '', final_: true)));
  }

  void end() {
    if (_req.isEmpty) return;
    final id = _rec;
    _req = _rec = _text = _sent = '';
    _gap?.cancel();
    _again?.cancel();
    _gap = _again = null;
    unawaited(_mic?.cancel());
    unawaited(_words?.cancel());
    unawaited(_stt?.cancel());
    _mic = null;
    _words = null;
    _stt = null;
    _show(id, '');
  }
}

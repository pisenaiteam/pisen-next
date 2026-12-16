/// 名片送到背夹：内容变了才发；有人打开、有人回递，跟背夹说一声，没连着就等连上再说。
library;

import 'dart:async';
import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';

import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'db.dart';

/// 连着却没发成，隔多久再发。断了线的不管，连上会从头来。和待办、推送卡一样。
const List<Duration> _kRetry = [Duration(seconds: 5), Duration(seconds: 15), Duration(seconds: 60)];

/// 多久以前打开的就不再说了。背夹上那句「有人打开了你的名片」没写时间，隔了一天再说会让人误会。
const int _kOpenedFresh = 86400;

/// 断线时攒下的，连上以后最多补说几张。再多背夹上也看不过来，手机里都有。待样机定。
const int _kCatchUp = 10;

/// 背夹嫌内容不对，再发一遍也没用的。
const Set<String> _kRefusals = {ClipErr.badJson, ClipErr.badField, ClipErr.tooBig};

final class BadgeClip {
  BadgeClip(this._k, this._db);
  final Kernel _k;
  final BadgeDb _db;

  /// 背夹手里的版本号。null = 没连着，或者还没轮到名片。
  int? _theirs;

  /// 背夹不收的那一版。改过才再发。
  int? _refused;

  Future<void>? _running;
  bool _again = false;
  Timer? _retry;
  int _fails = 0;

  Future<void> onReady(ClipRevs revs) {
    _theirs = revs.badge;
    _refused = null;
    _fails = 0;
    _again = true;
    return _go();
  }

  void onLost() {
    _theirs = null;
    _retry?.cancel();
  }

  void poke() {
    if (_theirs == null) return;
    _again = true;
    _go().ignore();
  }

  Future<void> _go() => _running ??= _loop();

  Future<void> _loop() async {
    _retry?.cancel();
    try {
      await _db.load();
      while (_again) {
        _again = false;
        while (_theirs != null && await _step()) {}
        _fails = 0;
      }
    } on BrainError {
      if (_theirs != null) _retry = Timer(_kRetry[min(_fails++, _kRetry.length - 1)], poke);
      rethrow;
    } finally {
      // 和上面最后一次看 _again 之间没有空当，来晚的一定会另起一轮。
      _running = null;
    }
  }

  /// 说一件。都说完了返回 false。
  Future<bool> _step() async {
    final b = _db.value, now = _k.now(), me = badgeInfo(b, now);
    if (me.rev != _theirs && me.rev != _refused) {
      if (await _say(BadgeSetReq(badge: me))) {
        if (_theirs != null) _theirs = me.rev;
      } else {
        _refused = me.rev;
      }
      return true;
    }
    if (b.opened > b.openedTold) {
      if (toSec(now) - b.openedAt < _kOpenedFresh) await _say(const BadgeEvtReq(opened: true));
      await _db.write((x) => x.copyWith(openedTold: b.opened));
      return true;
    }
    final untold = [
      for (final p in b.peers)
        if (!p.told) p,
    ];
    if (untold.isEmpty) return false;
    final old = untold.length > _kCatchUp ? untold.take(untold.length - _kCatchUp).toSet() : const <Peer>{};
    final p = untold[old.length];
    await _say(BadgeEvtReq(peer: p.wire()));
    await _db.write(
      (x) => x.copyWith(
        // 说的时候他又回递了一次、内容变了的，不是同一份，还要再说。
        peers: [for (final q in x.peers) identical(q, p) || old.contains(q) ? q.copyWith(told: true) : q],
      ),
    );
    return true;
  }

  /// 返回 false = 背夹不收，再发也一样。
  Future<bool> _say(ClipRequest<Object?> r) async {
    try {
      await _k.clip.call(r);
      return true;
    } on BrainError catch (e) {
      if (!_kRefusals.contains(e.code)) rethrow;
      return false;
    }
  }
}

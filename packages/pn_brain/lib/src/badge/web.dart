/// 名片网页和回递（docs/调研/02 第 3.5 节、cloud/docs/接口.md 第 4 节）：手机上改了什么，慢慢告诉云端；
/// 云端有人打开、有人回递，拉回手机。云端不会主动来叫，只能自己去看：亮着名片时看得勤，平时很少看。
library;

import 'dart:async';
import 'dart:math';

import '../api.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'cloud.dart';
import 'db.dart';

const int _kSec = 1000, _kMin = 60 * _kSec;

/// 没办成，隔多久再试：1、5、30 分钟（docs/08 第 7 节），之后每 30 分钟一次。
const List<int> _kRetry = [_kMin, 5 * _kMin, 30 * _kMin];

/// 名片亮着时多久看一次（接口.md 第 4 节）。亮着不收的，也只看得这么勤 3 分钟。
const int _kFast = 3 * _kSec;
const int _kFastFor = 3 * _kMin;

/// 收起以后对方可能还在填，再稍微勤一会儿。待样机定。
const int _kWarm = 20 * _kSec;
const int _kWarmFor = 15 * _kMin;

/// 平时多久看一次。链接发给过别人的，随时可能有人打开。待样机定。
const int _kSlow = 15 * _kMin;

/// 散会以后多久收的还算那一场：名片多半是站着聊时换的。待样机定。
const Duration _kAfterMeeting = Duration(minutes: 15);

/// 刚启动、刚登录，先让别的事办完，也等手机的网络缓过来。
const int _kCalm = 3 * _kSec;

/// 收满了就只问打开过几次：从一个不会有的位置往后要，一条都不会给。
const int _kFarEnd = 1 << 52;

final class BadgeWeb {
  /// [changed]：登录、退出，上次办成没有，变了叫一声。[got]：新收到的几张，已经存好了。
  BadgeWeb(this._k, this._db, {required void Function() changed, required void Function(List<Peer> l) got})
    : _changed = changed,
      _got = got;
  final Kernel _k;
  final BadgeDb _db;
  final void Function() _changed;
  final void Function(List<Peer> l) _got;
  late final BadgeCloud _cloud = BadgeCloud(_k);

  Timer? _timer;
  bool _stopped = true, _busy = false;

  /// 登录的是谁，null = 没登录。换过几次。
  String? _who;
  int _life = 0;

  /// 什么时候核对过云端现在什么样，0 = 这次登录以后还没有。没核对就去改，会盖掉另一部手机上改的。
  int _looked = 0;

  /// 欠着的上次为什么没办成。
  BrainError? get err => _err;
  BrainError? _err;
  int _rest = 0, _fails = 0;

  /// 上次看回递是什么时候，0 = 该看一次了；连着几次没看成。不用存盘：重启后先看一次正好。
  int _pulled = 0, _misses = 0;

  /// 背夹上亮着没有，上次有动静是什么时候。
  bool _lit = false;
  int _shown = 0;

  /// 换链接和后台的活不能同时办。
  Future<void> _tail = Future.value();

  int get _now => _k.now().millisecondsSinceEpoch;

  /// 到点没有。比最长的间隔还远，是手机的钟往回拨过，当作到了。
  bool _past(int at) => at <= _now || at > _now + _kRetry.last;

  void start() {
    _stopped = false;
    signed();
  }

  void stop() {
    _stopped = true;
    _timer?.cancel();
  }

  /// 账号有变化。登录、退出、换了一个号，才要从头来。
  void signed() {
    final a = _k.modules.whereType<AccountApi>().firstOrNull?.view.value;
    final who = _k.cloud.on ? a?.who ?? '' : null;
    if (_stopped || who == _who) return;
    _who = who;
    _life++;
    _err = null;
    _looked = _fails = 0;
    _rest = _now + _kCalm;
    _changed();
    _arm();
  }

  /// 用户刚存过、删过，或者回到 App：别等着，现在就办。
  void hurry() {
    _rest = 0;
    _arm();
  }

  void front() {
    if (_now - _pulled > _kMin) _pulled = 0;
    // 隔久了再核对一遍：可能在另一部手机上换过链接，背夹上那个就打不开了。
    if (_now - _looked > _kSlow) _looked = 0;
    hurry();
  }

  /// 背夹上亮出名片、收起，或者有手机贴上来。
  void shown({required bool on}) {
    _lit = on;
    _shown = _now;
    _pulled = _misses = 0;
    _arm();
  }

  bool _owes(BadgeBook b) => _looked == 0 || b.owe != Owe.nothing || b.drops.isNotEmpty;

  /// 从来没有过网页的不用看。关掉、到期以后没有新的了，把剩下的看完就行。
  bool _watches(BadgeBook b) => _looked != 0 && b.url != null && (_pulled == 0 || b.reachable(_k.now()));

  int get _pace {
    final t = (_now - _shown).abs();
    final p = _lit && t < _kFastFor ? _kFast : (t < _kWarmFor ? _kWarm : _kSlow);
    // 看不成就越隔越久，最多翻 9 倍，再往上都比平时还慢了。
    return min(p << min(_misses, 9), _kSlow);
  }

  void _arm() {
    _timer?.cancel();
    if (_stopped || _busy || _who == null) return;
    final b = _db.value;
    final at = [if (_owes(b)) _rest, if (_watches(b)) _pulled + _pace];
    if (at.isEmpty) return;
    final wait = at.map((a) => _past(a) ? 0 : a - _now).reduce(min);
    _timer = Timer(Duration(milliseconds: wait), () => unawaited(_tick()));
  }

  Future<void> _tick() async {
    _busy = true;
    final had = _err, life = _life;
    try {
      while (!_stopped && _who != null && await _solo(_step)) {}
    } on BrainError catch (e) {
      // 等的工夫里换了号，上一个号没办成的不算数。
      if (life == _life) {
        _err = e;
        _rest = _now + _kRetry[min(_fails++, _kRetry.length - 1)];
      }
    } finally {
      _busy = false;
      if (!_stopped && !identical(_err, had)) _changed();
      _arm();
    }
  }

  Future<T> _solo<T>(Future<T> Function() f) {
    final run = _tail.then((_) => f());
    _tail = run.then((_) {}, onError: (_) {});
    return run;
  }

  /// 办一件。没有要办的返回 false。
  Future<bool> _step() async {
    final b = _db.value;
    if (_owes(b) && _past(_rest)) {
      if (_looked == 0) {
        await _look();
      } else if (b.owe != Owe.nothing) {
        // 网页本来就没开，云端什么都不用知道。
        final c = b.mine.on || b.live ? await _cloud.tell(webBody(b.mine)) : null;
        await _db.write((x) => x.onTold(b.mine, c));
        // 刚关掉：关之前那一会儿可能还有人回递。
        if (!b.mine.on) _pulled = 0;
      } else {
        final id = b.drops.first;
        await _cloud.drop(id);
        await _db.write((x) => x.copyWith(drops: [...x.drops]..remove(id)));
      }
      _err = null;
      _fails = 0;
      return true;
    }
    // 欠着的还没到再试的时候，照样可以去看回递。
    return _watches(b) && _past(_pulled + _pace) && await _pull();
  }

  Future<void> _look() async {
    final life = _life, c = await _cloud.look();
    if (life != _life) return;
    await _db.write((b) => b.onWeb(c));
    _looked = _now;
  }

  /// 拉一页。后面还有就返回 true。看不成不算大事，过一会儿再看。
  Future<bool> _pull() async {
    final full = _db.value.peers.length >= kPeersMax;
    _pulled = _now;
    final Replies r;
    try {
      r = await _cloud.peers(full ? _kFarEnd : _db.value.next);
    } on BrainError {
      _misses++;
      return false;
    }
    _misses = 0;
    final fresh = <Peer>[];
    var left = false;
    await _db.write((b) {
      final l = [...b.peers], had = {...b.drops, for (final p in l) ...p.cloudIds};
      for (final raw in r.peers) {
        if (!had.add(raw.cloudIds.single)) continue;
        final p = _at(raw), same = l.indexWhere((x) => x.samePerson(p));
        if (same >= 0) {
          fresh.add(l[same] = l[same].merge(p));
        } else if (l.length < kPeersMax) {
          l.add(p);
          fresh.add(p);
        } else {
          left = true;
        }
      }
      // 没放下的，位置先不往前走，腾出地方再从这一页拉起。
      final next = full || left ? b.next : r.next;
      if (fresh.isEmpty && next == b.next && r.opened == b.opened) return null;
      // 同一秒里来的好几张，照云端给的先后。
      final order = {for (final (i, p) in l.indexed) p: i};
      l.sort((x, y) => x.at == y.at ? order[x]! - order[y]! : x.at - y.at);
      return b.copyWith(peers: l, next: next, opened: r.opened, openedAt: r.openedAt);
    });
    if (fresh.isNotEmpty) _got(fresh);
    if (!r.more || full || left) return false;
    _pulled = 0;
    return true;
  }

  /// 挂到当时那场会。散会后站着聊时换的也算。
  Peer _at(Peer p) {
    final t = DateTime.fromMillisecondsSinceEpoch(p.at * _kSec);
    final e = _k.agenda.around(t) ?? _k.agenda.around(t.subtract(_kAfterMeeting));
    return e == null ? p : p.during(e.id, e.raw.title);
  }

  /// 换一个链接。
  Future<void> renew() => _solo(() async {
    final old = _db.value.url;
    try {
      final c = await _cloud.renew();
      await _db.write((b) => b.onRenew(c));
    } on BrainError catch (e) {
      if (!e.maybeDone) rethrow;
      // 说不准换没换成：看一眼现在是哪个链接就知道了。现在看不了，等会儿也要看。
      _looked = 0;
      try {
        await _look();
      } on BrainError {
        _arm();
        throw e;
      }
      if (_db.value.url == old) throw const BrainError('链接没换成，再点一次。', fix: Fix.retry, code: 'timeout');
    }
  });

  /// 清空手机数据之前先把网页关掉：清完就没有登录、也没有名片了，想关都关不了。关不掉就抛错，什么都不改。
  Future<void> shut() => _solo(() async {
    if (!_db.value.live) return;
    final off = switched(_db.value.mine, false), c = await _cloud.tell(webBody(off));
    await _db.write((b) => b.copyWith(mine: off).onTold(off, c));
  });
}

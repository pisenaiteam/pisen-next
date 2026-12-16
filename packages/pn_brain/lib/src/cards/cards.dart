/// 推送卡：存着、按序发、补发、过期撤回、每天几张的上限。
/// 规则见 docs/08 第 4 节；背夹那一侧见 docs/07 第 4 节和固件 pn_card.c。
///
/// 背夹用自己的时钟到点弹卡，手机不在身边也弹，所以卡要提前送过去。这里只管一件事：
/// 「现在该在背夹上的」（[CardsModule._wanted]）和「背夹确认收下的」（[CardRec.sent]）对得上。
/// 哪里变了就叫一声 [CardsModule._kick]，它反复找下一件没对上的去办。断线、重启都只是从头再对一遍。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'card_rec.dart';
import 'disk.dart';
import 'today.dart';

/// 每天主动推几张（docs/08 第 4 节，待拍板）。
const int kCardsPerDay = 8;

/// 不占每天份额的：入会（docs/08 第 4 节）；来电后续、升级是对刚发生的事的回应，不是助理主动找你。
const Set<ECardKind> kFreeKinds = {ECardKind.join, ECardKind.call, ECardKind.ota};

/// 事情在手机上办完了，撤卡时写这个原因。背夹认这个词，会记进「已处理」（pn_card.c 的 on_del）。
const String kDoneOnPhone = 'done_on_phone';

/// 背夹一共放 24 张，它自己也要放（待办到点、没办完的话、存储快满、录音恢复了，docs/07 第 4 节），留 4 个位置。
const int _kRoom = Lim.cardsMax - 4;

/// 连上以后等背夹把断线时攒的回执倒完，再补它那边缺的卡：缺的多半是刚被办掉的，不是丢了。待样机定。
const Duration _kOutboxWait = Duration(seconds: 3);

/// 过期后等背夹报一声的时间。没等到（没连着、没送到过）就按手机的钟算过期。
const Duration _kExpireWait = Duration(seconds: 60);

/// 背夹点了条件只等 3 秒（pn_card.c 的 CHIP_MS），主人 2 秒没改好就先发过渡版，路上留 1 秒。
const Duration _kEditSoon = Duration(seconds: 2);

/// 主人最多改多久：估价、查价各按 10 秒算超时（调研 02 第 4.9 节），两步加起来。
const Duration _kEditMax = Duration(seconds: 20);

/// 没改成的原因在卡上留多久，够看清就行。待样机定。
const Duration _kNoteStay = Duration(seconds: 30);

/// 背夹说忙、没应答时隔多久再发。
const List<Duration> kClipBackoff = [Duration(seconds: 5), Duration(seconds: 15), Duration(seconds: 60)];

/// 没写过期时间的卡，拍过板以后记多久，防主人又送来同一张。
const int _kKeepDays = 30;

const int _kWhyMax = 24;
const int _kWordsMax = 600;
const int _kDayS = 86400;
const String _kFile = 'cards.json';

const String _kGone = '这张卡已经处理过了。';
const String _kEditLost = '刚才没改成，再点一次试试。';
const String _kEditSlow = '改得太久，先按原来的。过一会儿再点一次。';
const String _kEditOff = '这张卡现在改不了条件，先按原来的办。';

/// 再发多少次也一样的错。
const Set<String> kClipRefused = {
  ClipErr.badField,
  ClipErr.tooBig,
  ClipErr.badOp,
  ClipErr.badJson,
  ClipErr.notSupported,
  ClipErr.denied,
};

final class CardsModule extends BrainModule implements CardPort {
  CardsModule(super.k) : today = TodayBoard(k);

  /// 「今天」页。装配时 `k.cards = m; k.today = m.today;`，给界面的 `Brain.today` 也是它。
  final TodayBoard today;

  final _recs = <String, CardRec>{};
  final _owners = <ECardKind, CardOwner>{};

  /// 背夹上有、这里没有或已经办完的，等着收走。
  final _strays = <String>{};

  /// 正在发、或发了没等到回话的：说不准背夹收没收到，撤的时候不能当它没发过。
  final _unsure = <String>{};

  /// 这次对账时背夹上已经没有的，等它倒完回执再定：多半是他刚按掉了，回执还在路上。
  final _missing = <String>{};

  /// 推出来以后又收走的，今天有几张。也占份额，不然撤一张就能多推一张。
  int _spent = 0;
  int _spentDay = 0;

  /// 上次对账时背夹是第几次开机。
  int? _boot;

  int _room = _kRoom;
  int _fails = 0;

  /// 这次连接轮到推送卡了（onReady 60）。对时、设置在前面，轮到之前不发。
  bool _open = false;

  /// 这次连接对过账了。
  bool _synced = false;

  /// 停掉以后不再定闹钟、不再发、不再写盘：手里的活可能还在等回话，重开的那一份已经接着用同一个文件了。
  bool _live = true;

  /// 第几次连接、第几次清空。等回话时变了，等到的就不作数。
  int _conn = 0;
  int _gen = 0;

  late final _disk = Disk(k.store, _kFile, _load);
  Completer<void>? _running;

  /// 回执一条一条处理：前一条没存住时，重发来的那条不能抢先回「收到」。
  Future<void> _ackTail = Future.value();
  Timer? _retry;
  Timer? _late;
  Timer? _tick;
  final _subs = <StreamSubscription<Object?>>[];

  int get _now => toSec(k.now());

  @override
  Future<void> start() async {
    k.clip.on<PushCardAck>(_onAck);
    k.clip.onReady(60, (_) => _sync());
    _subs
      ..add(
        k.clip.ready.changes.listen((on) {
          if (on) return;
          _open = _synced = false;
          _conn++;
          _late?.cancel();
        }),
      )
      // 手机睡着时定时器不走，回到前台补看一遍。
      ..add(
        k.host.opener.foregroundChanges.listen((on) {
          if (on) _wake();
        }),
      );
    await today.start();
    await _disk.tried;
  }

  @override
  Future<void> stop() async {
    _live = _open = false;
    _conn++;
    _disk.stop();
    _stopTimers();
    await today.stop();
    for (final s in _subs) {
      await s.cancel();
    }
    _subs.clear();
  }

  /// 没拍板的卡留着，换一台背夹绑上还要发过去。
  @override
  Future<void> unbound() async {
    await _disk.loaded;
    _open = _synced = false;
    _conn++;
    _late?.cancel();
    _retry?.cancel();
    _retry = null;
    _strays.clear();
    _unsure.clear();
    _missing.clear();
    _recs.removeWhere((_, r) => r.drop != null);
    for (final r in _recs.values) {
      r.sent = null;
    }
    await _keep();
  }

  @override
  Future<void> wipe() async {
    _gen++;
    _stopTimers();
    _recs.clear();
    _strays.clear();
    _unsure.clear();
    _missing.clear();
    _spent = 0;
    _disk.blank();
    await today.wipe();
  }

  void _stopTimers() {
    for (final t in [_retry, _late, _tick]) {
      t?.cancel();
    }
    _retry = null;
  }

  /* ================= 存盘 ================= */

  void _load(Map<String, dynamic>? j) {
    if (j?['spent'] case final int n) _spent = n;
    if (j?['spent_day'] case final int n) _spentDay = n;
    if (j?['boot'] case final int n) _boot = n;
    if (j?['cards'] case final List<dynamic> l) {
      for (final v in l) {
        final r = CardRec.tryParse(v);
        if (r == null) continue;
        _recs[r.id] = r;
        // 改到一半 App 被杀了：背夹上停在「正在…」，换回原来的并说一声。
        if (r.editing) r.alive ? _explain(r, _kEditLost) : r.clearNote();
      }
    }
    _wake();
  }

  Future<void> _save() async {
    if (!_live) throw StateError('已经停了');
    await k.store.putJson(_kFile, {
      'v': 1,
      'spent': _spent,
      'spent_day': _spentDay,
      'boot': ?_boot,
      'cards': [for (final r in _recs.values) r.toJson()],
    });
  }

  /// 手机满了也让卡照常发：丢了的由主人下次同步时再送来。用户按的键不走这里，那个存不下就不回「收到」。
  Future<void> _keep() async {
    try {
      await _save();
    } on Object {
      // 见上。
    }
  }

  /* ================= 主人用的 ================= */

  /// 登记完可能马上收到上次运行时没听到的按键，所以主人先读完自己的存盘再登记。
  @override
  void own(ECardKind kind, CardOwner o) {
    if (_owners.containsKey(kind)) throw StateError('${kind.name} 这类卡已经有主人了');
    _owners[kind] = o;
    unawaited(_disk.loaded.then((_) => _tellAll()));
  }

  /// 还等着拍板的才给；拍过板的、收走的是 null。
  @override
  PushCard? get(String id) {
    final r = _recs[id];
    return r != null && r.alive ? r.card : null;
  }

  @override
  Future<void> put(PushCard c) async {
    await _disk.loaded;
    final nowS = _now;
    var t = tidyCard(c, nowS);
    final r = _recs[t.id];
    if (t.showAt == 0) t = t.copyWith(showAt: _showAt(r, nowS));
    if (t.expireAt != 0 && t.expireAt <= nowS) {
      // 主人把它改成已经过去的了，收走。自己到点过期的不在这里管，见 [_wake]。
      if (r != null && !r.expired(nowS)) await del(t.id, why: 'expired');
      return;
    }
    if (r == null) {
      _recs[t.id] = CardRec(t.copyWith(rev: nowS));
      k.trace(TraceName.cardMake, a: t.kind.index, s: t.id);
    } else if (r.done != null) {
      if (!_again(r, t)) return;
      _spend(r, nowS);
      r
        ..done = null
        ..sentAt = null
        ..clearNote()
        ..renew(t, nowS);
      k.trace(TraceName.cardMake, a: t.kind.index, s: t.id);
    } else {
      if (r.drop == null && sameCard(t, r.card)) return;
      r.drop = null;
      // 正在改条件的，过渡版那句话留着，改完自然换掉。
      if (!r.editing) r.clearNote();
      r.renew(t, nowS);
    }
    await _keep();
    _kick();
  }

  @override
  Future<void> del(String id, {String why = ''}) async {
    await _disk.loaded;
    final r = _recs[id];
    // 拍过板的留着当记号，「当天不再推」靠它认。
    if (r == null || !r.alive) return;
    if (r.sent == null && !_unsure.contains(id)) {
      _bury(r, why);
    } else {
      r.drop = cut(why, _kWhyMax);
    }
    await _keep();
    _kick();
  }

  @override
  Future<CardEdit> edit(String id, String words) async {
    await _disk.loaded;
    final r = _recs[id];
    if (r == null || !r.alive) return const CardEdit(null, _kGone);
    return _edit(r, words: cut(words, _kWordsMax));
  }

  /// 「马上」定成一个具体时刻：主人第二次送来时内容才比得出一样，背夹也靠它分辨是不是新的一次。
  int _showAt(CardRec? r, int nowS) {
    if (r == null) return nowS;
    final d = r.done, was = r.card.showAt;
    // 原来排在后面的，这次说了马上，就提前。
    if (d == null) return was < nowS ? was : nowS;
    return dayOfSec(d.at) >= dayOfSec(nowS) ? was : nowS;
  }

  /// 拍过板的又送来，是不是新的一次。
  static bool _again(CardRec r, PushCard c) {
    final d = r.done!;
    if (d.key == ECardKey.expire) {
      return c.showAt > r.card.showAt || c.expireAt == 0 || c.expireAt > r.card.expireAt;
    }
    // 时刻没变就是同一次：提前办掉的，到点也不再推。
    return c.showAt != r.card.showAt && _newRound(d, c.showAt);
  }

  /// 拍板以后，[showAt] 那一次还推不推：说了不办的，当天不再提。
  /// 和背夹的 is_new_round 同一套判断，不然它应答收下，却不显示。
  static bool _newRound(PushCardAck d, int showAt) =>
      showAt > d.at && (d.key != ECardKey.no || dayOfSec(showAt) != dayOfSec(d.at));

  /// 从背夹上收走了。在手机上办完的要留个记号，不然主人下次同步又推一遍。
  void _bury(CardRec r, String why) {
    final nowS = _now;
    r.drop = null;
    if (why == kDoneOnPhone) {
      r.done = PushCardAck(id: r.id, rev: r.card.rev, key: ECardKey.yes, at: nowS, via: EVia.auto);
    } else {
      _spend(r, nowS);
      _recs.remove(r.id);
    }
  }

  /// 今天推出来过的一张要从账上拿掉了，先把份额记下。
  void _spend(CardRec r, int nowS) {
    final day = dayOfSec(nowS);
    if (_free(r.card.kind) || !r.shown(nowS) || r.day(nowS) != day) return;
    _spent = _spentDay == day ? _spent + 1 : 1;
    _spentDay = day;
  }

  /* ================= 该有哪几张 ================= */

  /// 不占份额的。设置里关掉的那几类背夹自己藏着不显示，也不能占。
  bool _free(ECardKind kind) {
    final s = k.clip.settings.value;
    return kFreeKinds.contains(kind) ||
        switch (kind) {
          ECardKind.ride => s.pushRide == false,
          ECardKind.price => s.pushPrice == false,
          ECardKind.todo => s.pushTodo == false,
          _ => false,
        };
  }

  static int _byPri(CardRec a, CardRec b) {
    if (a.card.pri != b.card.pri) return a.card.pri.compareTo(b.card.pri);
    if (a.card.showAt != b.card.showAt) return a.card.showAt.compareTo(b.card.showAt);
    return a.id.compareTo(b.id);
  }

  /// 现在该在背夹上的：每天的份额先给已经推出来的，再按急不急给；背夹放不下时先放快到点的。
  List<CardRec> _wanted(int nowS) {
    final used = <int, int>{_spentDay: _spent};
    final out = <CardRec>[];
    final wait = <CardRec>[];
    for (final r in _recs.values) {
      final free = _free(r.card.kind);
      final counted = !free && r.shown(nowS);
      if (counted) used.update(r.day(nowS), (n) => n + 1, ifAbsent: () => 1);
      if (!r.alive || r.expired(nowS)) continue;
      free || counted ? out.add(r) : wait.add(r);
    }
    for (final r in wait..sort(_byPri)) {
      final day = r.day(nowS);
      final n = used[day] ?? 0;
      if (n >= kCardsPerDay) continue;
      used[day] = n + 1;
      out.add(r);
    }
    out.sort(
      (a, b) => a.card.showAt != b.card.showAt ? a.card.showAt.compareTo(b.card.showAt) : _byPri(a, b),
    );
    return out.take(_room).toList();
  }

  /// 下一件要跟背夹说的：put 有值是发这张，没有是收走 [id]。都对上了返回 null。
  ({String id, CardRec? put})? _next(int nowS) {
    final want = _wanted(nowS);
    final puts = want.where((r) => r.dirty).toList()..sort(_byPri);
    for (final r in puts) {
      if (r.urgent) return (id: r.id, put: r);
    }
    // 先收再发，腾出位置。
    if (_strays.isNotEmpty) return (id: _strays.first, put: null);
    final keep = {for (final r in want) r.id};
    for (final r in _recs.values) {
      // 过期的不用收：背夹自己会放进「错过的」，当天还能翻到。
      final pushedOut = r.alive && r.sent != null && !r.expired(nowS) && !keep.contains(r.id);
      final dropped = r.drop != null && !_missing.contains(r.id);
      if (dropped || pushedOut) return (id: r.id, put: null);
    }
    return puts.isEmpty ? null : (id: puts.first.id, put: puts.first);
  }

  /* ================= 跟背夹对账 ================= */

  Future<void> _sync() async {
    final conn = ++_conn;
    await _disk.loaded;
    // 等读盘的工夫断开过：下次连上再来。
    if (conn != _conn) return;
    _open = true;
    _synced = false;
    _fails = 0;
    _room = _kRoom;
    _retry?.cancel();
    _retry = null;
    _tellAll();
    await _run();
  }

  void _kick() {
    _arm();
    unawaited(_run());
  }

  /// 同时只有一趟在跑，后来的等这一趟。
  Future<void> _run() {
    if (_running case final now?) return now.future;
    final me = _running = Completer<void>();
    unawaited(_loop().whenComplete(me.complete));
    return me.future;
  }

  Future<void> _loop() async {
    var unsaved = false;
    try {
      while (true) {
        final go = _open && _retry == null;
        final j = go && _synced ? _next(_now) : null;
        if (go && !_synced) {
          await _reconcile();
          unsaved = true;
        } else if (j != null) {
          await (j.put == null ? _sendDel(j.id) : _sendPut(j.put!));
          unsaved = true;
        } else if (unsaved) {
          // 存盘要几毫秒，这当中可能又来了新的，所以存完回头再看一眼。
          unsaved = false;
          await _keep();
        } else {
          return;
        }
      }
    } finally {
      // 看完「没有要发的了」到这里不能有 await：夹在中间来的会以为这一趟还在跑，就没人管了。
      _running = null;
      _arm();
    }
  }

  /// 背夹上有哪几张。多的收走，少的补上。
  Future<void> _reconcile() async {
    final conn = _conn, gen = _gen;
    final Set<String> ids;
    try {
      ids = (await k.clip.call(const CardListReq())).ids.toSet();
    } on BrainError {
      if (conn == _conn) _backoff();
      return;
    }
    if (conn != _conn || gen != _gen) return;
    final nowS = _now;
    // 背夹重启过：断电前刚收下的可能还没写进它的存储（pn_store.c 攒 800 毫秒才写），开机后是旧的一版。
    final boot = k.clip.state?.bootId;
    final reboot = boot == null || boot != _boot;
    _boot = boot;
    _strays.clear();
    _unsure.clear();
    _missing.clear();
    for (final id in ids) {
      // 背夹自己的卡不归这里管。按约定它不会列出来，万一列了也别去撤。
      if (id.startsWith('ck-') || id.startsWith('rm-')) continue;
      if (!(_recs[id]?.alive ?? false)) _strays.add(id);
    }
    for (final r in [..._recs.values]) {
      if (ids.contains(r.id)) {
        // 说不准它手里是第几版的再发一次，背夹看 rev 一样会当重复的。没记下的，是上次送到了 App 却没来得及存。
        if (r.alive && (reboot || r.sent == null)) r.sent = 0;
      } else if (r.drop == kDoneOnPhone) {
        _bury(r, kDoneOnPhone);
      } else if (r.drop != null || r.alive && r.sent != null && !r.expired(nowS)) {
        _missing.add(r.id);
      }
    }
    _synced = true;
    _fails = 0;
    if (_missing.isNotEmpty) _late = Timer(_kOutboxWait, _settleMissing);
  }

  /// 回执该倒完了。还没听说他按过的：主人要撤的就忘掉，其余是背夹真的丢了，补发。
  void _settleMissing() {
    for (final id in _missing) {
      final r = _recs[id];
      if (r?.drop case final why?) _bury(r!, why);
      if (r != null && r.alive) r.sent = null;
    }
    _missing.clear();
    unawaited(_keep());
    _kick();
  }

  Future<void> _sendPut(CardRec r) async {
    final conn = _conn, gen = _gen, rev = r.card.rev;
    _unsure.add(r.id);
    try {
      await k.clip.call(CardPutReq(card: r.wire));
    } on BrainError catch (e) {
      if (gen != _gen) return;
      k.trace(TraceName.cardPut, ok: false, s: e.code);
      if (conn != _conn) return;
      if (kClipRefused.contains(e.code)) {
        _unsure.remove(r.id);
        r.refused = rev;
      } else if (e.code == ClipErr.noSpace) {
        // 背夹自己的卡也占位置，比预想的多。先只留现在这么多，有卡走了再往上补。
        _unsure.remove(r.id);
        final nowS = _now;
        _room = _recs.values
            .where((x) => x.alive && !x.expired(nowS) && x.sent != null && x.id != r.id)
            .length;
      } else {
        _backoff();
      }
      return;
    }
    if (gen != _gen) return;
    k.trace(TraceName.cardPut, s: r.id);
    _fails = 0;
    _unsure.remove(r.id);
    r
      ..sent = rev
      ..sentAt ??= _now;
    if (rev == r.card.rev) r.urgent = false;
  }

  Future<void> _sendDel(String id) async {
    final conn = _conn, gen = _gen;
    final why = _recs[id]?.drop ?? '';
    try {
      await k.clip.call(CardDelReq(id: id, why: why.isEmpty ? null : why));
    } on BrainError catch (e) {
      if (gen != _gen || conn != _conn) return;
      // 说没有这张，要的就是这个结果；说不许，再发也一样。
      if (e.code != ClipErr.notFound && !kClipRefused.contains(e.code)) return _backoff();
    }
    if (gen != _gen) return;
    _fails = 0;
    _strays.remove(id);
    _unsure.remove(id);
    final r = _recs[id];
    if (r == null) return;
    // 收走的路上主人又送来了，或者只是被挤下来的：记成背夹上没有，该发时再发。
    r.sent = null;
    if (r.drop != null) _bury(r, r.drop!);
  }

  void _backoff() {
    final wait = kClipBackoff[_fails < kClipBackoff.length ? _fails : kClipBackoff.length - 1];
    _fails++;
    _retry = Timer(wait, () {
      _retry = null;
      _kick();
    });
  }

  /* ================= 到点的事 ================= */

  /// 过期、说明收起来、换了一天，都在这里。
  void _wake() {
    final nowS = _now;
    final today = dayOfSec(nowS);
    var changed = false;
    _room = _kRoom;
    for (final r in [..._recs.values]) {
      if (r.alive &&
          r.expired(nowS) &&
          (r.sent == null || nowS >= r.card.expireAt + _kExpireWait.inSeconds)) {
        changed = true;
        final a = PushCardAck(
          id: r.id,
          rev: r.card.rev,
          key: ECardKey.expire,
          at: r.card.expireAt,
          via: EVia.auto,
        );
        if (r.sentAt != null) k.trace(TraceName.cardSkip, a: 3, s: r.id);
        r
          ..done = a
          ..untold.add(a);
        unawaited(_tell(r));
      }
      if (r.alive && r.noteTill != null && r.noteTill! <= nowS) {
        changed = true;
        r
          ..clearNote()
          ..renew(r.card, nowS);
      }
      final d = r.done;
      if (d == null) continue;
      // 记到拍板那天和有效期都过完；主人一直没登记的多留一天。
      final till = r.card.expireAt != 0 ? r.card.expireAt : d.at + _kKeepDays * _kDayS;
      final last = dayOfSec(d.at) + (r.untold.isEmpty ? 0 : 1);
      if (nowS >= till && today > last) {
        changed = true;
        _recs.remove(r.id);
      }
    }
    if (changed) unawaited(_keep());
    _kick();
  }

  /// 把闹钟定到最近的一件事，最晚到 0 点（换了一天，份额重新算）。
  void _arm() {
    _tick?.cancel();
    if (_recs.isEmpty || !_live) return;
    final now = k.now();
    final nowS = toSec(now);
    var at = toSec(DateTime(now.year, now.month, now.day + 1));
    for (final r in _recs.values) {
      if (!r.alive) continue;
      final gone = r.card.expireAt + (r.sent == null ? 0 : _kExpireWait.inSeconds);
      if (r.card.expireAt != 0 && gone < at) at = gone;
      if (r.noteTill != null && r.noteTill! < at) at = r.noteTill!;
    }
    _tick = Timer(Duration(seconds: at > nowS ? at - nowS : 1), _wake);
  }

  /* ================= 用户按了 ================= */

  /// 办 > 不办 > 过期。先说不办、又从「已处理」里点开办成了，背夹会再报一次 yes（pn_card_result）。
  static int _weight(ECardKey? key) => switch (key) {
    ECardKey.yes => 3,
    ECardKey.no => 2,
    ECardKey.expire => 1,
    _ => 0,
  };

  Future<void> _onAck(PushCardAck a) {
    final run = _ackTail.then((_) => _ack(a));
    _ackTail = run.catchError((Object _) {});
    return run;
  }

  /// 存住了才算收到；主人什么时候听到不影响这条回执。
  Future<void> _ack(PushCardAck raw) async {
    await _disk.loaded;
    final r = _recs[raw.id];
    if (r == null || r.seen(raw)) return;
    final nowS = _now;
    // 背夹没对过时的时候是 0；和手机差一天以上的也不信。
    final a = raw.at >= kTimeMin && raw.at <= nowS + _kDayS ? raw : raw.copyWith(at: nowS);
    final done = r.done, drop = r.drop;
    switch (a.key) {
      case ECardKey.chip:
        break;
      case ECardKey.later:
        if (done != null) return;
        r.untold.add(a);
      case ECardKey.yes || ECardKey.no || ECardKey.expire:
        if (drop == kDoneOnPhone) {
          // 在手机上办完了，撤卡的那条还没送到，背夹自己先收了：两边已经对上，主人也早知道了。
          _bury(r, kDoneOnPhone);
          return _keep();
        }
        // 主人要撤的，过没过期不用再告诉它。
        if (_weight(a.key) <= _weight(drop == null ? done?.key : ECardKey.expire)) return;
        // 过期的是旧的一版，新的一版（改期了）还没过期。
        if (a.key == ECardKey.expire && a.rev < r.card.rev && !r.expired(nowS)) return;
        r
          ..done = a
          ..drop = null
          ..untold.add(a);
        // 他拍的是改期以前的那一次，新的一次还要推。
        if (drop == null && a.rev < r.round && _newRound(a, r.card.showAt)) r.done = null;
    }
    r.see(raw);
    try {
      await _save();
    } on Object {
      r
        ..done = done
        ..drop = drop
        ..untold.remove(a)
        ..unsee(raw);
      rethrow;
    }
    switch (a.key) {
      case ECardKey.yes:
        k.trace(TraceName.cardYes, a: a.via.index, s: r.id);
      case ECardKey.no:
        k.trace(TraceName.cardSkip, a: 1, s: r.id);
      case ECardKey.later:
        k.trace(TraceName.cardSkip, a: 2, s: r.id);
      case ECardKey.expire:
        k.trace(TraceName.cardSkip, a: 3, s: r.id);
      case ECardKey.chip:
        unawaited(_edit(r, chip: a.chip ?? ''));
        return;
    }
    unawaited(_tell(r));
    _kick();
  }

  void _tellAll() {
    for (final r in [..._recs.values]) {
      unawaited(_tell(r));
    }
  }

  /// 告诉主人。主人没登记、或者没处理成，就留在存盘里：它登记时、下次连上、下次启动再说一遍。
  Future<void> _tell(CardRec r) async {
    final o = _owners[r.card.kind];
    if (o == null || r.telling || r.untold.isEmpty) return;
    final gen = _gen;
    // 没写动作的卡（提示、升级），主人听到就是办完了；写了动作的由 act 在办完时打。
    bool mine(PushCardAck? a) => a?.key == ECardKey.yes && (r.card.yesRun ?? ERun.none) == ERun.none;
    r.telling = true;
    try {
      while (_live && r.untold.isNotEmpty) {
        final a = r.untold.first;
        await o.onKey(r.card, a);
        if (gen != _gen) return;
        r.untold.remove(a);
        await _keep();
        if (mine(a)) k.trace(TraceName.cardDone, s: r.id);
      }
    } on Object catch (e) {
      if (gen == _gen && mine(r.untold.firstOrNull)) {
        k.trace(TraceName.cardDone, ok: false, s: e is BrainError ? e.code : 'app');
      }
    } finally {
      r.telling = false;
    }
  }

  /* ================= 改条件 ================= */

  Future<CardEdit> _edit(CardRec r, {String? chip, String? words}) {
    final run = r.editTail.then((_) => _editNow(r, chip: chip, words: words));
    r.editTail = run.then((_) {});
    return run;
  }

  /// 小标签：背夹在等一张新卡，所以不管成没成都要发一张。说话改的：没改成由说话那边回话，卡不动。
  Future<CardEdit> _editNow(CardRec r, {String? chip, String? words}) async {
    final gen = _gen;
    bool over() => gen != _gen || !identical(_recs[r.id], r) || !r.alive;
    if (over()) return const CardEdit(null, _kGone);
    if (chip != null && !(r.card.chips ?? const <CardChip>[]).any((h) => h.key == chip)) {
      // 他点的是旧卡上的，现在这张没有这一条了：把现在的再发一遍。
      r.renew(r.card, _now);
      await _push(r);
      return CardEdit(r.card, '');
    }
    final o = _owners[r.card.kind];
    if (o == null) return _editFailed(r, _kEditOff, tell: chip != null);

    Timer? soon;
    if (chip != null) {
      soon = Timer(_kEditSoon, () {
        if (over()) return;
        r
          ..clearNote()
          ..editing = true
          ..flip = chip
          ..note = switch (r.card.kind) {
            ECardKind.ride => '正在重新估价…',
            ECardKind.price => '正在重新查价…',
            _ => '正在改…',
          }
          ..renew(r.card, _now);
        unawaited(_push(r));
      });
    }
    final who = 'card ${r.id}';
    k.clip.busy(who, true);
    try {
      final CardEdit res;
      try {
        res = await o.onEdit(r.card, chip: chip, words: words).timeout(_kEditMax);
      } finally {
        // 一回话就停：晚一步，过渡版会盖掉最终版。
        soon?.cancel();
      }
      if (over()) return const CardEdit(null, _kGone);
      final c = res.card;
      if (c == null) return await _editFailed(r, res.text, tell: chip != null);
      if (c.id != r.id || c.kind != r.card.kind) throw StateError('onEdit 还回来的不是同一张卡');
      final nowS = _now, t = tidyCard(c, nowS);
      r
        ..clearNote()
        ..renew(t.showAt == 0 ? t.copyWith(showAt: _showAt(r, nowS)) : t, nowS);
      await _push(r);
      return CardEdit(r.card, res.text);
    } on Object catch (e) {
      if (over()) return const CardEdit(null, _kGone);
      final why = switch (e) {
        BrainError() => e.text,
        TimeoutException() => _kEditSlow,
        _ => _kEditLost,
      };
      return await _editFailed(r, why, tell: chip != null);
    } finally {
      k.clip.busy(who, false);
    }
  }

  Future<CardEdit> _editFailed(CardRec r, String why, {required bool tell}) async {
    final text = why.isEmpty ? _kEditLost : why;
    if (tell) {
      _explain(r, text);
      await _push(r);
    }
    return CardEdit(null, text);
  }

  /// 没改成：内容换回原来的，原因写在卡上，过一会儿再收掉。
  void _explain(CardRec r, String why) {
    final nowS = _now;
    r
      ..clearNote()
      ..note = why
      ..noteTill = nowS + _kNoteStay.inSeconds
      ..renew(r.card, nowS);
  }

  Future<void> _push(CardRec r) async {
    r.urgent = true;
    await _keep();
    _kick();
  }
}

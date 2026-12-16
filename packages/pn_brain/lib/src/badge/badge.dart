/// 名片（docs/调研/02 第 3.5 节）：我的一张，和别人回递的。
///
/// 背夹上亮名字不用云端；二维码、碰一碰打开的是云端那一页，要登录，还要用户自己把网页打开。
/// 主意以手机为准。book.dart 存盘的样子和规则；web.dart 和云端；clip.dart 和背夹。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'clip.dart';
import 'db.dart';
import 'vcard.dart';
import 'web.dart';

/// 「今天」页上最多放几张收来的，别的去「收到的名片」里看。待样机定。
const int _kCards = 3;

/// 名片到期是半夜的事，隔一阵看一眼就够；手机的钟被拨过也能发现。
const Duration _kNap = Duration(hours: 1);

const BrainError _noCloud = BrainError(
  '名片网页要登录以后才有。先去「账号」里登录。',
  fix: Fix.configure,
  arg: 'cloud',
  code: 'no_cloud',
);

class BadgeModule extends BrainModule implements BadgeApi {
  BadgeModule(super.k) {
    _build();
  }

  @override
  final Cell<MyBadge> mine = Cell(const MyBadge());
  @override
  final Cell<List<PeerView>> peers = Cell(const []);

  late BadgeDb _db;
  late BadgeWeb _web;
  late BadgeClip _clip;
  final _subs = <StreamSubscription<Object?>>[];
  Timer? _night;

  /// 「今天」页上现在有的。重启后重新放一遍，内容没变的不会重复。
  final _shown = <String>{};

  void _build({bool blank = false}) {
    _db = BadgeDb(k, blank: blank)..onChange = _changed;
    _web = BadgeWeb(k, _db, changed: _changed, got: _got);
    _clip = BadgeClip(k, _db);
  }

  @override
  Future<void> start() async {
    k.clip
      ..on<PushBadgeShow>((p) async => _web.shown(on: p.on))
      ..onReady(30, (revs) => _clip.onReady(revs));
    _subs.addAll([
      k.clip.ready.changes.listen((on) {
        if (!on) _clip.onLost();
      }),
      k.host.opener.foregroundChanges.listen((front) {
        if (!front) return;
        _read();
        _web.front();
      }),
      ?k.modules.whereType<AccountApi>().firstOrNull?.view.changes.listen((_) => _web.signed()),
    ]);
    await _read();
    _web.start();
    _changed();
  }

  /// 读不出来（手机重启后还没解锁过）就等用户打开 App 再读。
  Future<void> _read() => _db.load().onError<BrainError>((_, _) {});

  @override
  Future<void> stop() async {
    _halt();
    final subs = [..._subs];
    _subs.clear();
    for (final s in subs) {
      await s.cancel();
    }
  }

  void _halt() {
    _night?.cancel();
    _web.stop();
    _clip.onLost();
  }

  @override
  Future<void> unbound() async {
    _clip.onLost();
    await _db.write((b) => b.forgetClip());
  }

  @override
  Future<void> wipe() async {
    _halt();
    _shown
      ..forEach(k.today.del)
      ..clear();
    await _db.close();
    _build(blank: true);
    _web.start();
    _changed();
  }

  /// 清空手机数据之前叫，关不掉就抛错。见 [BadgeWeb.shut]。
  Future<void> closePage() => _web.shut();

  /* ---------------- 界面 ---------------- */

  @override
  Future<void> save(MyBadge b) async {
    final card = checkCard(b), cloud = k.cloud.on;
    var kept = false;
    await _db.write((x) {
      // 没登录打不开网页：开关留在原来的位置，其余照存。要关的先记下，登录以后就去关。
      final on = card.on && (cloud || x.mine.on);
      kept = card.on && !on;
      final owe = on != x.mine.on || x.owe == Owe.all ? Owe.all : Owe.words;
      return x.copyWith(mine: switched(card, on), owe: owe);
    });
    if (kept) k.banner.value = const AppBanner('名片存好了', '名片网页要登录以后才有。背夹上照样能亮出来。');
    _web.hurry();
  }

  @override
  Future<void> renew() async {
    if (!k.cloud.on) throw _noCloud;
    if (!_db.value.live) throw const BrainError('名片网页还没打开，没有链接可换。先把网页打开。', code: 'page_off');
    await _web.renew();
  }

  @override
  Future<void> removePeer(String id) async {
    await _db.write((b) {
      final gone = b.peers.where((p) => p.id == id);
      return gone.isEmpty
          ? null
          : b.copyWith(
              peers: [
                for (final p in b.peers)
                  if (p.id != id) p,
              ],
              drops: [...b.drops, for (final p in gone) ...p.cloudIds],
            );
    });
    _web.hurry();
  }

  @override
  Future<String> peerCard(String id) async {
    final p = _db.value.peers.where((p) => p.id == id).firstOrNull;
    if (p == null) throw const BrainError('这张名片已经删掉了。', code: 'gone');
    final d = DateTime.fromMillisecondsSinceEpoch(p.at * 1000), day = '${d.year}年${d.month}月${d.day}日';
    final data = vcard(
      name: p.name,
      org: p.org,
      title: p.title,
      phone: p.phone,
      email: p.email,
      // 过一年再翻通讯录，想得起这是谁。
      note: [
        if (p.note.isNotEmpty) p.note,
        '$day${p.eventTitle == null ? '' : '，${p.eventTitle}'}',
      ].join('\n'),
    );
    try {
      return await k.store.export('${_fileName(p.name)}.vcf', utf8.encode(data));
    } on Object {
      throw const BrainError('手机存不下这个文件，清出一些空间再试。', fix: Fix.retry, code: 'io');
    }
  }

  /// 有的系统文件名里不许有这些字符。
  static String _fileName(String name) {
    final t = name.replaceAll(RegExp(r'[/\\:*?"<>|.]+'), ' ').trim();
    return t.isEmpty ? '名片' : t;
  }

  /* ---------------- 显示 ---------------- */

  void _changed() {
    final b = _db.value, now = k.now(), m = b.mine;
    final (level, text, fix, arg) = _say(b, now);
    mine.value = MyBadge(
      name: m.name,
      org: m.org,
      title: m.title,
      phone: m.phone,
      email: m.email,
      note: m.note,
      showPhone: m.showPhone,
      showEmail: m.showEmail,
      until: m.until,
      on: m.on,
      url: b.url == null ? null : Uri.parse(b.url!),
      opened: b.opened,
      webLevel: level,
      webText: text,
      webFix: fix,
      webArg: arg,
    );
    peers.value = [for (final p in b.peers.reversed) p.view()];
    _cards(b, now);
    _clip.poke();
    _night?.cancel();
    final left = untilOff(m, now);
    if (m.on && left != null) _night = Timer(left < _kNap ? left : _kNap, _changed);
  }

  /// 网页现在怎么样、下一步做什么。
  (Level, String, Fix, String?) _say(BadgeBook b, DateTime now) {
    final m = b.mine, err = _web.err, owing = b.owe != Owe.nothing && (m.on || b.live);
    if (m.name.isEmpty) return (Level.plain, '先把名字填上，名片就能亮出来。', Fix.none, null);
    if (!k.cloud.on) {
      return b.live
          ? (Level.warn, '没有登录，之前开着的名片网页改不了，也关不掉。重新登录就能管；注销过账号的，网页已经一起关了。', Fix.configure, 'cloud')
          : (Level.plain, '扫码和碰一碰要登录以后才能用。背夹上照样能亮出你的名字。', Fix.configure, 'cloud');
    }
    if (owing && err != null) {
      final was = m.on ? '网页上还是旧的' : '网页还没关掉，对方仍然打得开';
      // 这两种最常见，而且会自己再试，说清楚不用管它；别的按云端说的来。
      return switch (err.code) {
        'offline' => (Level.warn, '$was：手机没网，连上后会自己补上。', Fix.retry, null),
        'timeout' => (Level.warn, '$was：云端没有回应，过一会儿会自己再试。', Fix.retry, null),
        _ => (Level.warn, '$was：${err.text}', err.fix, err.arg),
      };
    }
    if (owing) return (Level.busy, m.on ? '正在更新网页…' : '正在关掉网页…', Fix.none, null);
    if (b.peers.length >= kPeersMax) {
      return (Level.warn, '收到的名片满 $kPeersMax 张了，新的先放在云端，最多放 30 天。删掉几张就接着收。', Fix.none, null);
    }
    if (!m.on) return (Level.plain, '网页关着，对方打不开。', Fix.none, null);
    if (expired(m, now)) return (Level.warn, '过了你设的日子，网页已经自己关掉。', Fix.none, null);
    return (Level.ok, '网页开着，对方扫码或碰一碰就能看到。', Fix.none, null);
  }

  /* ---------------- 收到新的 ---------------- */

  void _got(List<Peer> l) {
    for (final p in l) {
      if (p.eventId case final id?) k.agenda.met(id, p.name);
    }
  }

  /// 今天收到的放到「今天」页，删掉的、被后来的挤下去的收走。
  void _cards(BadgeBook b, DateTime now) {
    final day = DateTime(now.year, now.month, now.day).millisecondsSinceEpoch ~/ 1000;
    final want = {for (final p in b.peers.reversed.where((p) => p.at >= day).take(_kCards)) 'bg-${p.id}': p};
    for (final id in _shown.difference(want.keys.toSet())) {
      _shown.remove(id);
      k.today.del(id);
    }
    want.forEach((id, p) {
      _shown.add(id);
      k.today.put(
        TodayCard(
          id: id,
          kind: TodayKind.badge,
          kicker: '名片',
          title: [p.name, if (p.org.isNotEmpty) p.org].join(' · '),
          lines: [
            if (p.title.isNotEmpty) p.title,
            p.eventTitle == null ? '把名片回给你了。' : '在「${p.eventTitle}」上把名片回给你了。',
          ],
          at: DateTime.fromMillisecondsSinceEpoch(p.at * 1000),
          route: '/card/received',
        ),
      );
    });
  }
}

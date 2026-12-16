/// 和云端对账。背夹每次连上报一次心跳，顺便听云端有什么话；App 启动、回到前台、登录以后，问一次名下的背夹。
///
/// 云端说的和手机上记的不一样时：
///
/// | 云端说 | 怎么办 |
/// | --- | --- |
/// | 在别处点过解绑，等背夹确认 | 把它给的命令交给 link，按平时解绑那样转交 |
/// | 已经解绑了，背夹上还留着我的绑定 | 同上 |
/// | 换到别的手机上了 | 横幅，点开是「换到这台手机」。不转交解绑：背夹正在那部手机上用着 |
/// | 恢复过出厂 | 横幅。等它靠近，link 会问是不是本人操作的 |
/// | 背夹身上的绑定和云端记的对不上 | 横幅，点开是「换到这台手机」 |
/// | 云端说绑着、背夹说没有 | 横幅，点开是「添加设备」 |
/// | 没有这台 | 账号页上写清楚：照样能用，要解绑得恢复出厂 |
///
/// 心跳里还会带 `ota`（有新版本）和 `next: end_report`，这里不用管：升级模块自己隔一天问一次清单；
/// 绑定结束的证明由 link 从背夹拿到就报。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'cloud_issuer.dart';
import 'consts.dart';
import 'errors.dart';
import 'names.dart';
import 'outbox.dart';
import 'session.dart';

typedef Tell = void Function(String title, String text, {Level level, String? route});

class Checker {
  Checker(
    this._k,
    this._book,
    this._net,
    this._cloud,
    this._box, {
    required Tell tell,
    required void Function() changed,
  }) : _tell = tell,
       _changed = changed;
  final Kernel _k;
  final Book _book;
  final Session _net;
  final CloudIssuer _cloud;
  final Outbox _box;
  final Tell _tell;
  final void Function() _changed;

  /// 云端没有现在绑着的这一台。
  bool unknown = false;

  ClipApi? get clip {
    final Object c = _k.clip;
    return c is ClipApi ? c : null;
  }

  static const Set<ClipPhase> _gone = {ClipPhase.none, ClipPhase.unbinding, ClipPhase.wasReset};

  /// 有一台背夹归这部手机管。等着解绑的不算：命令已经拿到，收不回来了。
  bool get tied {
    final v = clip?.view.value;
    return v == null ? _book.held != null : !_gone.contains(v.phase);
  }

  /// 现在绑着的那一次。link 也说绑着这一台才算：解绑完、换了一台，手上的记录就过时了。
  Held? get held {
    final h = _book.held, v = clip?.view.value;
    return h == null || v == null || (tied && v.deviceId == h.dev) ? h : null;
  }

  /// 同上，还得是现在这个账号签的。本机签的、别的账号名下的，云端都不认，不用问。
  Held? get _mine {
    final h = held, me = _net.login;
    return h != null && me != null && h.by == AccountMode.cloud && h.signer == me.account ? h : null;
  }

  /// 换了账号、清空了：以前问到的都不算数了。
  void reset() {
    unknown = _due = false;
    _askedAt = null;
    _refused = _waiting = null;
  }

  /// 没办成的再来一遍，办完才返回。[now]：刚登录、网刚回来，不管上次是什么时候问的。
  Future<void> again({bool now = false}) async {
    if (now && _k.clip.ready.value) _due = true;
    var fresh = now;
    if (_due) {
      await _report();
      // 没网，再问别的也是白问
      if (_due && _net.offline) return;
      final h = _mine;
      // 刚绑好、刚换过来的，名下的背夹里还没有它
      if (h != null && !_due) {
        fresh = fresh || !_book.devices.any((d) => d.id == h.dev && d.phoneId == _book.phoneNow);
      }
    }
    await ask(now: fresh);
  }

  /* ---------------- 心跳 ---------------- */

  /// 这次连上还没报成。
  bool _due = false;
  bool _beating = false;

  /// 背夹不认的那一条解绑命令。每次连上云端都会再给一遍，再转交也是不认。
  String? _refused;

  /// 交给 link、等背夹回来的那一条。
  String? _waiting;

  /// 背夹连上了。不等云端回话：网慢的时候，别的模块还等着补发。
  Future<void> ready() async {
    _due = true;
    unawaited(again());
  }

  Future<void> _report() async {
    if (_beating) return;
    _beating = true;
    try {
      if (!await _book.unlock()) return;
      await _adopt();
      await _beat();
    } finally {
      _beating = false;
    }
  }

  /// 刚换到这部手机，登记那一步没走到 App 就被杀了：能连上就说明换成了，把它认下来。
  Future<void> _adopt() async {
    final r = _book.renewed, me = _net.login;
    if (held != null || r == null || me == null || !_k.clip.ready.value) return;
    if (r.dev != clip?.view.value.deviceId) return;
    try {
      await _book.change(
        () => _book
          ..renewed = null
          ..held = Held(dev: r.dev, bid: r.bid, by: AccountMode.cloud, signer: me.account, who: me.who),
      );
    } on Object {
      // 没存下也不耽误什么，下次连上再认
      return;
    }
  }

  /// [fixed]：已经按背夹身上的编号改过一次了。
  Future<void> _beat({bool fixed = false}) async {
    final h = _mine, s = _k.clip.state, renewed = _book.renewed;
    if (h == null) return;
    final g = _net.gen;
    final Map<String, dynamic> r;
    try {
      r = await _net.call(
        'POST',
        devicePath(h.dev, 'heartbeat'),
        body: {
          'st': EBindSt.bound.wire,
          'bind_id': h.bid,
          'fw': cut(s?.fw.p4 ?? '', kVerMax),
          if (s != null && s.batt >= 0 && s.batt <= 100) 'batt': s.batt,
        },
        again: true,
      );
    } on CloudFail catch (e) {
      _k.trace(kTraceBeat, ok: false, s: e.code);
      // 没网、服务器忙：留着，网回来、回到前台、每半小时再报
      if (g != _net.gen || e.later) return;
      _due = false;
      if (e.code == CloudFail.notOwner) _setUnknown(true);
      return;
    }
    _k.trace(kTraceBeat, s: r['state'] is String ? cut(r['state'] as String, 24) : null);
    // 等的时候解绑了、换账号了，这份回话就过时了
    if (g != _net.gen || _mine?.bid != h.bid) return;
    _due = false;
    _setUnknown(false);
    if (readCmd(r['cmd']) case final cmd?) return _handOver(cmd, h, fixed: fixed);
    // 云端认这个编号，那条没用上的换手机命令就不用惦记了
    if (renewed != null && _book.renewed == renewed && r['next'] == null) {
      await _book.change(() => _book.renewed = null).catchError((Object _) {});
    }
    switch (r['next']) {
      case 'swap':
        await _once('beat', 'swap ${h.dev}', '背夹和云端对不上', '点「换到这台手机」办一次就对上了，背夹里的东西都在。', '/device/swap');
      case 'readd':
        await _once('beat', 'readd ${h.dev}', '背夹要重新添加', '云端还记着它，背夹自己已经清空了。让它靠近手机，添加一次。', '/device/add');
      default:
        await _calm('beat');
    }
  }

  void _setUnknown(bool v) {
    if (unknown == v) return;
    unknown = v;
    _changed();
  }

  /// 云端让背夹解绑。命令由 link 去送：它在身边就当场清，不在就记下，等它回来。
  Future<void> _handOver(SignedCmd cmd, Held h, {required bool fixed}) async {
    final c = cmd.content, link = clip, near = _k.clip.ready.value;
    if (link == null || c.typ != SignTyp.unbind || c.deviceId != h.dev) return;
    final id = hexEncode(c.cmdId!);
    if (id == _refused || (id == _waiting && !near)) return;
    _cloud.relay = cmd;
    UnbindProgress end;
    try {
      end = await link.unbind().last;
    } on Object {
      end = const UnbindProgress(UnbindStage.failed);
    }
    _cloud.relay = null;
    switch (end.stage) {
      case UnbindStage.done:
        _tell('背夹已经解绑', '云端那边已经解绑，它刚把自己清干净。要接着用，重新添加一次。${end.text}', level: Level.ok);
      case UnbindStage.pending:
        _waiting = id;
        _tell('背夹等着解绑', '云端那边已经解绑。它下次连上手机时，会清掉配对、账号和背夹上的录音。', level: Level.warn, route: '/device/pending');
      default:
        // 背夹身上的编号比这里记的新，CloudIssuer 已经改过来了，按对的再要一条
        final now = _mine;
        if (!fixed && now != null && now.bid != h.bid) return _beat(fixed: true);
        if (near) _refused = id;
        final why = end.text.isEmpty ? '让它靠近手机，到「背夹」页再点一次「解绑」。' : full(end.text);
        _tell('背夹没解绑成', '云端那边已经解绑。$why', level: Level.warn, route: '/device');
    }
  }

  /* ---------------- 名下的背夹 ---------------- */

  bool _asking = false, _more = false;
  DateTime? _askedAt;

  /// [now]：刚有变化，不管上次是什么时候问的。
  Future<void> ask({bool now = false}) async {
    if (_asking) {
      _more = _more || now;
      return;
    }
    final t = _askedAt;
    // 手机时间会被往回改，所以取绝对值
    if (!now && t != null && _k.now().difference(t).abs() < kAskEvery) return;
    _asking = true;
    try {
      do {
        await _ask();
      } while (_more);
    } finally {
      _asking = false;
    }
  }

  Future<void> _ask() async {
    if (_net.login != null) await _box.flush();
    // 到这里为止的变化，下面这一问都看得到
    _more = false;
    if (_net.login == null) return;
    final g = _net.gen;
    final List<CloudDevice> all;
    try {
      all = await _cloud.devices();
    } on CloudFail {
      return;
    }
    if (g != _net.gen) return;
    _askedAt = _k.now();
    final old = _book.devices;
    _book.devices = all;
    if (jsonEncode(old) != jsonEncode(all)) {
      await _book.saveSoft();
      _changed();
    }
    await _judge(all);
    await _tickets();
  }

  Future<void> _judge(List<CloudDevice> all) async {
    final h = _mine;
    if (h == null) return;
    // 换手机的登记还没报上去，云端说的是旧话
    if (_book.renewed?.dev == h.dev) return;
    if (_book.owed.any((o) => o.path == devicePath(h.dev, 'bind-confirm'))) return;
    final d = all.where((d) => d.id == h.dev).firstOrNull;
    // 要解绑的命令只从心跳拿：那个接口只给现成的，不会因为问了一声就把背夹标成解绑
    if (d == null || d.state == CloudDevice.pending) {
      if (!_beating) await _beat();
      return;
    }
    _setUnknown(false);
    final tail = h.dev.split('-').last, away = !_k.clip.ready.value;
    if (away && d.state == CloudDevice.reclaim) {
      await _once('list', 'reclaim ${h.dev}', '背夹 $tail 恢复过出厂', '让它靠近手机，会问你是不是本人操作的。', null);
    } else if (away && d.phoneId != _book.phoneNow) {
      final where = d.phone.isEmpty ? '另一部手机' : '「${d.phone}」';
      await _once(
        'list',
        'moved ${h.dev} ${d.phoneId}',
        '背夹换到$where上用了',
        '这部手机不再连它。要换回来，点「换到这台手机」。',
        '/device/swap',
      );
    } else {
      await _calm('list');
    }
  }

  /// 同一件事只提醒一次，重启以后也记得。
  Future<void> _once(String from, String key, String title, String text, String? route) async {
    if (_book.said[from] == key) return;
    _book.said = {..._book.said, from: key};
    await _book.saveSoft();
    _tell(title, text, level: Level.warn, route: route);
  }

  /// 好了。以后再出这样的事，重新提醒。
  Future<void> _calm(String from) async {
    if (!_book.said.containsKey(from)) return;
    _book.said = {..._book.said}..remove(from);
    await _book.saveSoft();
  }

  /* ---------------- 放开申请 ---------------- */

  /// 客服审完没有。
  Future<void> _tickets() async {
    for (final t in _book.tickets) {
      final me = _net.login;
      if (me == null) return;
      if (t.account != me.account) continue;
      Map<String, dynamic> r;
      try {
        r = await _net.call('GET', '/v1/release-tickets/${t.id}', again: true);
      } on CloudFail catch (e) {
        if (e.later) return;
        r = const {'status': 'gone'};
      }
      final st = r['status'];
      if (!const {'approved', 'rejected', 'gone'}.contains(st) || !_book.tickets.contains(t)) continue;
      _book.tickets = [
        for (final x in _book.tickets)
          if (x != t) x,
      ];
      await _book.saveSoft();
      final why = r['note'] is String ? cut(r['note'] as String, kSayMax) : '';
      if (st == 'approved') {
        _tell('背夹放开了', '客服审过了，${t.dev} 现在可以添加。', level: Level.ok, route: '/device/add');
      } else if (st == 'rejected') {
        _tell(
          '放开申请没通过',
          '${why.isEmpty ? '' : '客服说：${full(why)}'}说明里写上在哪买的、订单号，再申请一次。',
          level: Level.warn,
          route: '/account',
        );
      }
    }
  }
}

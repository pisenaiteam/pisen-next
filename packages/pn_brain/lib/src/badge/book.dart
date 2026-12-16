/// 名片存盘的样子：我的一张、名片网页现在怎么样、收来的几张。还有几条纯粹的规则：怎么检查、怎么算同一个人、
/// 云端和手机上不一样时听谁的。
library;

import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import '../live.dart';

/// 各项最多多少字节：背夹（docs/02a 的 badge、peer）、云端（cloud/docs/接口.md 第 4 节）取同一套。
const int kNameBytes = 48;
const int kOrgBytes = 96;
const int kTitleBytes = 64;
const int kPhoneBytes = 48;
const int kEmailBytes = 96;
const int kNoteBytes = 120;

/// 收来的名片最多留几张（交办时定的）。满了就先不收，不会悄悄丢掉旧的。
const int kPeersMax = 200;

/// 号码、邮箱的样子，和云端的检查一样。不一样的话，这边存好了、那边整张退回来。
final RegExp _phoneOk = RegExp(r'^[0-9+(][0-9 +()转-]{2,47}$');
final RegExp _emailOk = RegExp(r'^[^\s@<>"]+@[^\s@<>"]+\.[^\s@<>".]{2,}$');

/// 看不见、会把后面的字倒过来显示的字符：别人可以拿它们冒充另一个名字。
final RegExp _odd = RegExp(r'[\u0080-\u009f\u200b-\u200f\u2028-\u202e\u2060-\u206f\ufeff]');

/// 编号的写法和背夹的 pn_id_ok 一致。
final RegExp _idOk = RegExp(r'^[0-9A-Za-z_:-][0-9A-Za-z_:.-]{0,31}$');
bool wireIdOk(String id) => _idOk.hasMatch(id);

/* ================= 我的名片 ================= */

/// 用户填的先收拾、再检查。不合适就抛 [BrainError] 说清楚哪里要改，不悄悄截短。
MyBadge checkCard(MyBadge b) {
  String one(String what, String s, int max) {
    final t = cut(s, 1 << 20);
    if (utf8.encode(t).length > max) {
      throw BrainError('「$what」写得太长了，最多 ${max ~/ 3} 个汉字。删短一点再存。', code: 'too_long');
    }
    return t;
  }

  final r = MyBadge(
    name: one('名字', b.name, kNameBytes),
    org: one('公司', b.org, kOrgBytes),
    title: one('职位', b.title, kTitleBytes),
    phone: one('电话', b.phone, kPhoneBytes),
    email: one('邮箱', b.email, kEmailBytes),
    note: one('一句话介绍', b.note, kNoteBytes),
    showPhone: b.showPhone,
    showEmail: b.showEmail,
    until: b.until,
    on: b.on,
  );
  if (r.name.isEmpty) throw const BrainError('名字不能空着。对方先看的就是名字。', code: 'empty_name');
  if (r.phone.isNotEmpty && !_phoneOk.hasMatch(r.phone)) {
    throw const BrainError('电话只能写数字、空格和 + - ( )，分机前面写「转」。', code: 'bad_phone');
  }
  if (r.email.isNotEmpty && !_emailOk.hasMatch(r.email)) {
    throw const BrainError('邮箱的样子不对，例如 name@example.com。', code: 'bad_email');
  }
  return r;
}

MyBadge switched(MyBadge b, bool on) => MyBadge(
  name: b.name,
  org: b.org,
  title: b.title,
  phone: b.phone,
  email: b.email,
  note: b.note,
  showPhone: b.showPhone,
  showEmail: b.showEmail,
  until: b.until,
  on: on,
);

/// 那一天过完才失效。
DateTime _untilEnd(DateTime d) => DateTime(d.year, d.month, d.day + 1);
bool expired(MyBadge b, DateTime now) => b.until != null && !now.isBefore(_untilEnd(b.until!));

/// 离失效还有多久；没设、已经失效返回 null。
Duration? untilOff(MyBadge b, DateTime now) =>
    b.until == null || expired(b, now) ? null : _untilEnd(b.until!).difference(now);

/// 发给云端的。关着的时候什么都不留给它；选了不给看的，也不传上去。
Map<String, dynamic> webBody(MyBadge b) => !b.on
    ? {'on': false}
    : {
        'name': b.name,
        'org': b.org,
        'title': b.title,
        'phone': b.showPhone ? b.phone : '',
        'email': b.showEmail ? b.email : '',
        'note': b.note,
        'show_phone': b.showPhone,
        'show_email': b.showEmail,
        if (b.until != null) 'until': _untilEnd(b.until!).millisecondsSinceEpoch,
        'on': true,
      };

/* ================= 收来的名片 ================= */

/// 一张收来的。内容是对方在网页上自己填的，全不可信，进来之前都过一遍 [Peer.fromCloud]。
final class Peer {
  const Peer({
    required this.id,
    required this.cloudIds,
    required this.name,
    this.org = '',
    this.title = '',
    this.phone = '',
    this.email = '',
    this.note = '',
    required this.at,
    this.eventId,
    this.eventTitle,
    this.told = false,
  });

  /// 云端给的一条。编号、名字不对的返回 null。
  static Peer? fromCloud(Object? j, DateTime now) {
    if (j is! Map<String, dynamic>) return null;
    String s(String key, int max) =>
        j[key] is String ? cut((j[key] as String).replaceAll(_odd, ''), max) : '';
    final cid = j['id'], name = s('name', kNameBytes), phone = s('phone', kPhoneBytes), at = j['at'];
    if (cid is! String || !wireIdOk(cid) || name.isEmpty) return null;
    final email = s('email', kEmailBytes);
    final ms = at is int ? at : 0, today = now.millisecondsSinceEpoch;
    return Peer(
      // 同一张再拉一遍还是同一个编号，背夹认得出。
      id: shortId('pe', cid),
      cloudIds: [cid],
      name: name,
      org: s('org', kOrgBytes),
      title: s('title', kTitleBytes),
      phone: _phoneOk.hasMatch(phone) ? phone : '',
      email: _emailOk.hasMatch(email) ? email : '',
      note: s('note', kNoteBytes),
      // 没有时间、说是以后收到的，都当成刚才。
      at: (ms <= 0 || ms > today ? today : ms) ~/ 1000,
    );
  }

  static Peer? tryParse(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    String s(String key) => j[key] is String ? j[key] as String : '';
    if (!wireIdOk(s('id')) || s('name').isEmpty) return null;
    final ev = s('event_id'), evTitle = s('event');
    return Peer(
      id: s('id'),
      cloudIds: j['cids'] is List ? (j['cids'] as List<dynamic>).whereType<String>().toList() : const [],
      name: s('name'),
      org: s('org'),
      title: s('title'),
      phone: s('phone'),
      email: s('email'),
      note: s('note'),
      at: j['at'] is num ? (j['at'] as num).toInt() : 0,
      eventId: ev.isEmpty ? null : ev,
      eventTitle: evTitle.isEmpty ? null : evTitle,
      told: j['told'] == true,
    );
  }

  /// 手机上的编号，也是发给背夹的。
  final String id;

  /// 云端的编号。同一个人回递过几次就有几个，删的时候一起删。
  final List<String> cloudIds;
  final String name, org, title, phone, email, note;

  /// 什么时候收的，Unix 秒。
  final int at;

  /// 当时正在开的那场会。
  final String? eventId, eventTitle;

  /// 背夹上说过了。
  final bool told;

  Peer copyWith({bool? told}) => Peer(
    id: id,
    cloudIds: cloudIds,
    name: name,
    org: org,
    title: title,
    phone: phone,
    email: email,
    note: note,
    at: at,
    eventId: eventId,
    eventTitle: eventTitle,
    told: told ?? this.told,
  );

  Peer during(String eventId, String eventTitle) => Peer(
    id: id,
    cloudIds: cloudIds,
    name: name,
    org: org,
    title: title,
    phone: phone,
    email: email,
    note: note,
    at: at,
    eventId: eventId,
    eventTitle: eventTitle,
    told: told,
  );

  static String _digits(String s) => s.replaceAll(RegExp(r'[^0-9]'), '');

  /// 同一个人又回递了一次：名字一样，而且电话、邮箱、公司有一样对得上；或者从头到尾都一样。
  /// 光名字一样的不算，可能真是两个人。
  bool samePerson(Peer o) {
    if (name != o.name) return false;
    bool eq(String a, String b) => a.isNotEmpty && a == b;
    return eq(_digits(phone), _digits(o.phone)) ||
        eq(email.toLowerCase(), o.email.toLowerCase()) ||
        eq(org, o.org) ||
        [org, title, phone, email, note].join('\n') == [o.org, o.title, o.phone, o.email, o.note].join('\n');
  }

  /// 把后来的 [n] 并进来：新写的算数，没写的留着原来的。
  Peer merge(Peer n) {
    String pick(String a, String b) => b.isEmpty ? a : b;
    final later = n.at >= at;
    // 会跟着时间走：隔天又回递、那时没在开会的，就别再写上次那场。
    final keep = n.eventTitle == null && (n.at - at).abs() < Duration.secondsPerDay / 2;
    return Peer(
      id: id,
      cloudIds: {...cloudIds, ...n.cloudIds}.toList(),
      name: name,
      org: pick(org, n.org),
      title: pick(title, n.title),
      phone: pick(phone, n.phone),
      email: pick(email, n.email),
      note: pick(note, n.note),
      at: later ? n.at : at,
      eventId: keep ? eventId : n.eventId,
      eventTitle: keep ? eventTitle : n.eventTitle,
    );
  }

  PeerView view() => PeerView(
    id,
    name,
    org: org,
    title: title,
    phone: phone,
    email: email,
    note: note,
    at: fromSec(at),
    eventTitle: eventTitle,
  );

  /// 给背夹看的。电话和邮箱不发过去。
  PeerCard wire() => PeerCard(
    id: id,
    name: name,
    org: org.isEmpty ? null : org,
    title: title.isEmpty ? null : title,
    at: at,
    eventId: eventId != null && wireIdOk(eventId!) ? eventId : null,
  );

  Map<String, dynamic> toJson() => {
    'id': id,
    'cids': cloudIds,
    'name': name,
    if (org.isNotEmpty) 'org': org,
    if (title.isNotEmpty) 'title': title,
    if (phone.isNotEmpty) 'phone': phone,
    if (email.isNotEmpty) 'email': email,
    if (note.isNotEmpty) 'note': note,
    'at': at,
    'event_id': ?eventId,
    'event': ?eventTitle,
    if (told) 'told': true,
  };
}

/* ================= 整份 ================= */

/// 手机上改过、云端还不知道的是哪些。名字会存盘，不能改。
enum Owe {
  nothing,

  /// 改了内容，没动开关。
  words,

  /// 开关也动过：开还是关，以手机为准。
  all,
}

final class BadgeBook {
  const BadgeBook({
    this.mine = const MyBadge(),
    this.owe = Owe.nothing,
    this.live = false,
    this.url,
    this.opened = 0,
    this.openedAt = 0,
    this.openedTold = 0,
    this.peers = const [],
    this.next = 0,
    this.drops = const [],
  });

  /// 只用填的那几项和开关，网页那几项显示时另算。
  final MyBadge mine;
  final Owe owe;

  /// 云端那一页开着没有，上次问到的。
  final bool live;
  final String? url;

  /// 被打开过几次、最近一次什么时候（Unix 秒）、背夹上说到第几次。
  final int opened;
  final int openedAt;
  final int openedTold;

  /// 先收的在前。
  final List<Peer> peers;

  /// 云端给的位置，下次从它后面接着拉。
  final int next;

  /// 手机上删了、还没告诉云端的。
  final List<String> drops;

  /// 对方现在打得开。
  bool reachable(DateTime now) => mine.on && live && url != null && !expired(mine, now);

  BadgeBook copyWith({
    MyBadge? mine,
    Owe? owe,
    bool? live,
    int? opened,
    int? openedAt,
    int? openedTold,
    List<Peer>? peers,
    int? next,
    List<String>? drops,
  }) => BadgeBook(
    mine: mine ?? this.mine,
    owe: owe ?? this.owe,
    live: live ?? this.live,
    url: url,
    opened: opened ?? this.opened,
    openedAt: openedAt ?? this.openedAt,
    openedTold: openedTold ?? this.openedTold,
    peers: peers ?? this.peers,
    next: next ?? this.next,
    drops: drops ?? this.drops,
  );

  /// 云端说那一页现在是 [c]，null = 没有。
  ///
  /// 手机上改过的以手机为准；没改过的以云端为准：多半是在另一部手机上改的，或者换了一个账号。
  /// 光改了内容、没动过开关的，开还是关也听云端的：不能因为登录了另一个账号，就自己把网页开起来。
  BadgeBook onWeb(WebCard? c) {
    final on = c?.card.on ?? false;
    final next = switch (owe) {
      Owe.nothing => on ? c!.over(mine) : (mine.on ? switched(mine, false) : mine),
      Owe.words => mine.on == on ? mine : switched(mine, on),
      Owe.all => mine,
    };
    return _web(c, next, owe);
  }

  /// 云端收下了 [sent]。[c] 是 null：网页没开过，用不着告诉它。等回话的时候又改过的，还欠着。
  BadgeBook onTold(MyBadge sent, WebCard? c) {
    final left = identical(mine, sent) ? Owe.nothing : owe;
    return c == null ? copyWith(owe: left) : _web(c, mine, left);
  }

  /// 换好了链接。
  BadgeBook onRenew(WebCard c) => _web(c, mine, owe);

  BadgeBook _web(WebCard? c, MyBadge mine, Owe owe) {
    // 链接不是原来那个了：次数从头数；收名片也从头对一遍（可能是另一个账号），收过的按编号认得出来。
    final moved = c?.url != url;
    return BadgeBook(
      mine: mine,
      owe: owe,
      live: c?.card.on ?? false,
      url: c?.url,
      opened: c?.opened ?? 0,
      openedAt: c?.openedAt ?? 0,
      openedTold: moved ? 0 : openedTold,
      peers: peers,
      next: moved ? 0 : next,
      drops: drops,
    );
  }

  /// 解绑了：收过的不用再跟下一台背夹说。
  BadgeBook forgetClip() =>
      copyWith(openedTold: opened, peers: [for (final p in peers) p.told ? p : p.copyWith(told: true)]);

  Map<String, dynamic> toJson() => {
    'v': 1,
    'name': mine.name,
    'org': mine.org,
    'title': mine.title,
    'phone': mine.phone,
    'email': mine.email,
    'note': mine.note,
    'show_phone': mine.showPhone,
    'show_email': mine.showEmail,
    // 只存日子：换了时区还是那一天。
    if (mine.until case final d?) 'until': [d.year, d.month, d.day],
    'on': mine.on,
    if (owe != Owe.nothing) 'owe': owe.name,
    'live': live,
    'url': ?url,
    'opened': opened,
    'opened_at': openedAt,
    'opened_told': openedTold,
    'next': next,
    if (drops.isNotEmpty) 'drops': drops,
    'peers': [for (final p in peers) p.toJson()],
  };

  factory BadgeBook.fromJson(Map<String, dynamic> j) {
    String s(String key) => j[key] is String ? j[key] as String : '';
    int n(String key) => j[key] is num ? (j[key] as num).toInt() : 0;
    final d = j['until'], url = s('url');
    return BadgeBook(
      mine: MyBadge(
        name: s('name'),
        org: s('org'),
        title: s('title'),
        phone: s('phone'),
        email: s('email'),
        note: s('note'),
        showPhone: j['show_phone'] != false,
        showEmail: j['show_email'] != false,
        until: d is List && d.length == 3 && d.every((v) => v is int)
            ? DateTime(d[0] as int, d[1] as int, d[2] as int)
            : null,
        on: j['on'] == true,
      ),
      owe: Owe.values.asNameMap()[j['owe']] ?? Owe.nothing,
      live: j['live'] == true,
      url: url.isEmpty ? null : url,
      opened: n('opened'),
      openedAt: n('opened_at'),
      openedTold: n('opened_told'),
      next: n('next'),
      drops: j['drops'] is List ? (j['drops'] as List<dynamic>).whereType<String>().toList() : const [],
      peers: [
        if (j['peers'] case final List<dynamic> l)
          for (final v in l) ?Peer.tryParse(v),
      ],
    );
  }
}

/* ================= 云端回来的 ================= */

/// 云端那一页。
final class WebCard {
  const WebCard(this.card, this.url, {this.opened = 0, this.openedAt = 0});

  /// [card.on] = 那一页开着。
  final MyBadge card;
  final String url;
  final int opened, openedAt;

  /// 拿云端的内容盖住手机上的 [old]。没传上去的那两样留着手机上的。
  MyBadge over(MyBadge old) => MyBadge(
    name: card.name,
    org: card.org,
    title: card.title,
    phone: card.showPhone ? card.phone : old.phone,
    email: card.showEmail ? card.email : old.email,
    note: card.note,
    showPhone: card.showPhone,
    showEmail: card.showEmail,
    until: card.until,
    on: true,
  );
}

/// 背夹上该有的名片。电话和邮箱不进背夹，只放网页（docs/02a 的 badge）。
///
/// 版本号用内容算出来：一样的内容永远是同一个号，重装 App、换手机以后也不会白发一遍。
/// 0 = 没有名片，助理那边靠它说「先做一张名片」。
BadgeInfo badgeInfo(BadgeBook b, DateTime now) {
  final m = b.mine;
  if (m.name.isEmpty) return const BadgeInfo(rev: 0, ready: false);
  final url = b.reachable(now) ? b.url : null;
  final x = BadgeInfo(
    rev: 0,
    ready: true,
    name: m.name,
    org: m.org.isEmpty ? null : m.org,
    title: m.title.isEmpty ? null : m.title,
    url: url,
    nfc: url == null ? null : true,
  );
  // 背夹那边按有符号数读也读得对，所以只用 31 位。
  final h = crc32(utf8.encode(jsonEncode(x.toJson()))) & 0x7fffffff;
  return x.copyWith(rev: h == 0 ? 1 : h);
}

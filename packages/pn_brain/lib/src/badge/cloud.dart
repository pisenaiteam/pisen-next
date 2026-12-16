/// 云端的名片接口（cloud/docs/接口.md 第 4 节）。路径、字段名只出现在这里；回来的内容先检查再交出去。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'names.dart';

/// 拉回递一次最多给这么多条（接口.md 第 4 节）。到了这个数，后面可能还有。
const int kPage = 100;

const BrainError _odd = BrainError('云端回的内容看不懂。把 App 更新到最新再试。', code: 'upstream');

/// 拉回来的一页回递，从旧到新。[next] 下次接着拉，[more] 后面可能还有；顺带知道被打开过几次、最近一次（Unix 秒）。
typedef Replies = ({List<Peer> peers, bool more, int next, int opened, int openedAt});

final class BadgeCloud {
  BadgeCloud(this._k);
  final Kernel _k;

  /// 现在是什么样。null = 这个账号没做过。
  Future<WebCard?> look() =>
      _ask(kTraceWeb, () => _k.cloud.get('/v1/badge'), (j) => j['badge'] == null ? null : _card(j));

  /// 整份换成 [body]。再发一遍也是同一个结果。
  Future<WebCard> tell(Map<String, dynamic> body) =>
      _ask(kTraceWeb, () => _k.cloud.post('/v1/badge', body), _card);

  Future<WebCard> renew() => _ask(kTraceWeb, () => _k.cloud.post('/v1/badge/renew', const {}), _card);

  /// [after] 以后的回递。
  Future<Replies> peers(int after) => _ask(
    kTracePeers,
    () => _k.cloud.get('/v1/badge/peers', query: {'after': '$after'}),
    (j) => _page(j, after),
  );

  Replies _page(Map<String, dynamic> j, int after) {
    final l = j['peers'], next = j['next'], now = _k.now();
    if (l is! List<dynamic> || next is! int) throw _odd;
    return (
      peers: [for (final v in l.take(kPage)) ?Peer.fromCloud(v, now)],
      // 位置没往前走还说有，就会一直拉同一页。
      more: l.length >= kPage && next > after,
      next: next > after ? next : after,
      opened: _n(j['opened']),
      openedAt: _n(j['opened_at']) ~/ 1000,
    );
  }

  /// 云端也删掉这一张。删过的再删一次也算成；编号它不认的，再发还是不认，也当删了。
  Future<void> drop(String cloudId) async {
    try {
      await _ask(kTracePeers, () => _k.cloud.post('/v1/badge/peers/delete', {'id': cloudId}), (_) {});
    } on BrainError catch (e) {
      if (e.code != 'badRequest') rethrow;
    }
  }

  static int _n(Object? v) => v is int && v > 0 ? v : 0;

  WebCard _card(Map<String, dynamic> j) {
    final b = j['badge'];
    if (b is! Map<String, dynamic>) throw _odd;
    String s(String key, int max) => b[key] is String ? cut(b[key] as String, max) : '';
    final url = b['url'], until = _n(b['until']), host = _k.host;
    if (url is! String || !_urlOk(url, dev: host is HostCloud && (host as HostCloud).devBuild)) throw _odd;
    final name = s('name', kNameBytes);
    return WebCard(
      MyBadge(
        name: name,
        org: s('org', kOrgBytes),
        title: s('title', kTitleBytes),
        phone: s('phone', kPhoneBytes),
        email: s('email', kEmailBytes),
        note: s('note', kNoteBytes),
        showPhone: b['show_phone'] != false,
        showEmail: b['show_email'] != false,
        // 云端记的是失效的那一刻，也就是那天过完；往回一点就是那一天。
        until: until == 0 ? null : _day(DateTime.fromMillisecondsSinceEpoch(until - 1)),
        on: b['on'] == true && name.isNotEmpty,
      ),
      url,
      opened: _n(b['opened']),
      openedAt: _n(b['opened_at']) ~/ 1000,
    );
  }

  static DateTime _day(DateTime d) => DateTime(d.year, d.month, d.day);

  /// 要写进二维码和 NFC 标签给别人扫，比一般的链接查得严。背夹最多收 128 字节。
  static bool _urlOk(String s, {required bool dev}) {
    final u = Uri.tryParse(s);
    return u != null &&
        s.length <= 128 &&
        RegExp(r'^[\x21-\x7e]+$').hasMatch(s) &&
        (u.isScheme('https') || (dev && u.isScheme('http'))) &&
        u.host.isNotEmpty &&
        u.userInfo.isEmpty;
  }

  /// 问一次，再用 [read] 看懂应答：看不懂也算没办成。
  Future<T> _ask<T>(
    String step,
    Future<Map<String, dynamic>> Function() f,
    T Function(Map<String, dynamic> j) read,
  ) async {
    final t0 = _k.now();
    int ms() => _k.now().difference(t0).inMilliseconds;
    try {
      final r = read(await f());
      if (step != kTracePeers) _k.trace(step, a: ms());
      return r;
    } on Object catch (x) {
      // [read] 碰上没见过的内容，抛的什么都可能。
      final e = x is BrainError ? x : _odd;
      final layer = switch (e.code) {
        'offline' => ELayer.network,
        'no_login' || 'no_cloud' || 'denied' => ELayer.config,
        'badRequest' => ELayer.app,
        _ => ELayer.cloud,
      };
      _k.trace(step, ok: false, layer: layer, a: ms(), s: e.code);
      throw e;
    }
  }
}

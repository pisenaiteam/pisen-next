/// 名片测试共用：装好真名片模块的假世界，加一个照 cloud/docs/接口.md 第 4 节行事的假云端、
/// 一台照 docs/02 行事的假背夹。
library;

import 'dart:convert';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/badge/badge.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

/// 一个账号在云端存的名片和回递。
class Account {
  Map<String, dynamic>? card;
  bool on = false;
  int? until, openedAt;
  int opened = 0;
  String slug = '';
  final peers = <Map<String, dynamic>>[];
}

/// 假云端。检查、应答照 cloud/lib/src/badge.dart 写；网络上的毛病由测试挑。
class Web implements CloudPort {
  Web(this.now);

  /// App 重启后换成新的那只钟。
  DateTime Function() now;

  Account me = Account();
  int _slugs = 0, _seq = 0;

  /// 登录没有，登录的是谁。变了要喊一声，真的账号模块也会。
  bool _on = false;
  String who = '138****0001';
  void Function() tell = () {};
  @override
  bool get on => _on;
  set on(bool v) {
    _on = v;
    tell();
  }

  /// 到了的请求，和它带的内容。
  final log = <(String, Map<String, dynamic>)>[];

  /// 每个请求都这么失败；[lose]：事情办了，回话丢了。
  BrainError? down;
  bool lose = false;

  /// 应答在发回来之前再改一改：演云端出错。
  Map<String, dynamic> Function(String key, Map<String, dynamic> rsp) twist = (_, r) => r;
  Duration took = const Duration(milliseconds: 100);

  static const offline = BrainError('手机现在没网。连上网再试一次。', fix: Fix.retry, code: 'offline');
  static const silent = BrainError('云端没有回音，说不准这次办成没有。过一会儿先看看结果，别急着再来一次。', code: 'timeout', maybeDone: true);

  String get url => 'https://next.example.com/c/${me.slug}';
  Iterable<Map<String, dynamic>> calls(String key) => log.where((e) => e.$1 == key).map((e) => e.$2);

  /// 对方现在打开链接看得到什么；打不开是 null。
  Map<String, dynamic>? visit(String link) {
    final ms = now().millisecondsSinceEpoch;
    if (link != url || !me.on || (me.until != null && ms >= me.until!)) return null;
    me
      ..opened += 1
      ..openedAt = ms;
    return me.card;
  }

  /// 有人回递一张。
  String reply(String name, {Map<String, dynamic> more = const {}, DateTime? at}) {
    final id = 'p${++_seq}x';
    me.peers.add({
      'seq': _seq,
      'id': id,
      'name': name,
      'org': '',
      'title': '',
      'phone': '',
      'email': '',
      'note': '',
      'at': (at ?? now()).millisecondsSinceEpoch,
      ...more,
    });
    return id;
  }

  Map<String, dynamic>? get _view => me.card == null
      ? null
      : {
          ...me.card!,
          'until': me.until,
          'on': me.on,
          'url': url,
          'opened': me.opened,
          'opened_at': me.openedAt,
        };

  static const _sizes = {'name': 48, 'org': 96, 'title': 64, 'phone': 48, 'email': 96, 'note': 120};

  Map<String, dynamic> _do(String key, Map<String, dynamic> b) {
    switch (key) {
      case 'GET /v1/badge':
        return {'badge': _view};
      case 'POST /v1/badge':
        for (final e in _sizes.entries) {
          if (utf8.encode(b[e.key] as String? ?? '').length > e.value) throw _bad;
        }
        if (!RegExp(r'^([0-9+(][0-9 +()转-]{2,47})?$').hasMatch(b['phone'] as String? ?? '')) throw _bad;
        if ((b['on'] as bool? ?? true) && (b['name'] as String? ?? '').isEmpty) throw _bad;
        if (me.card == null) me.slug = _slug();
        me
          ..card = {
            for (final k in _sizes.keys) k: b[k] ?? '',
            'show_phone': b['show_phone'] ?? true,
            'show_email': b['show_email'] ?? true,
          }
          ..until = b['until'] as int?
          ..on = b['on'] as bool? ?? true;
        return {'badge': _view};
      case 'POST /v1/badge/renew':
        if (me.card == null) throw const BrainError('云端没有这一项。把 App 更新到最新再看看。', code: 'notFound');
        me
          ..slug = _slug()
          ..opened = 0
          ..openedAt = null;
        return {'badge': _view};
      case 'GET /v1/badge/peers':
        final after = int.parse(b['after'] as String);
        final l = me.peers.where((p) => (p['seq'] as int) > after).take(100).toList();
        return {
          'peers': [for (final p in l) Map.of(p)..remove('seq')],
          'next': l.isEmpty ? after : l.last['seq'],
          'opened': me.opened,
          'opened_at': me.openedAt,
        };
      case 'POST /v1/badge/peers/delete':
        me.peers.removeWhere((p) => p['id'] == b['id']);
        return {};
    }
    throw StateError('没有这个接口：$key');
  }

  static const expired = BrainError(
    '登录过期了。重新登录一次，背夹不受影响。',
    fix: Fix.configure,
    arg: 'cloud',
    code: 'no_login',
  );
  static const _bad = BrainError('云端没认出手机发的内容。把 App 更新到最新再试。', code: 'badRequest');
  String _slug() => 'slug${'${++_slugs}'.padLeft(6, '0')}';

  Future<Map<String, dynamic>> _ask(String key, Map<String, dynamic> b) async {
    if (!on) throw expired;
    log.add((key, b));
    final account = me;
    await Future<void>.delayed(took);
    if (down != null) throw down!;
    // 走一遍 JSON：发不出去的类型在这里就会露馅。
    final now = me;
    me = account;
    final r = jsonDecode(jsonEncode(_do(key, jsonDecode(jsonEncode(b)) as Map<String, dynamic>)));
    me = now;
    if (lose) throw silent;
    return twist(key, r as Map<String, dynamic>);
  }

  @override
  Future<Map<String, dynamic>> get(String path, {Map<String, String> query = const {}}) =>
      _ask('GET $path', query);
  @override
  Future<Map<String, dynamic>> post(String path, Map<String, dynamic> body) => _ask('POST $path', body);
  @override
  Future<Issuer> issuer() => throw UnimplementedError();
  @override
  Future<Uint8List> download(
    Uri url, {
    void Function(int done, int total)? onProgress,
    CancelToken? cancel,
  }) => throw UnimplementedError();
}

/// 背夹上的名片：一张自己的，最近收到的几张，说过几次「有人打开了」。
class ClipModel {
  BadgeInfo badge = const BadgeInfo(rev: 0, ready: false);
  final peers = <PeerCard>[];
  int opens = 0;

  PushState state() => fakeState(revs: ClipRevs(cal: 0, todo: 0, set: 0, badge: badge.rev, call: 0));
}

class FakeAccount extends BrainModule implements AccountApi {
  FakeAccount(super.k, this.web) {
    web.tell = publish;
    publish();
  }
  final Web web;
  @override
  final Cell<AccountView> view = Cell(const AccountView());
  void publish() => view.value = AccountView(signedIn: web.on, who: web.on ? web.who : '');
  @override
  Object? noSuchMethod(Invocation i) => throw UnimplementedError();
}

class Rig {
  Rig(this.t, {DateTime? at, Rig? from, bool login = false, bool front = true})
    : w = FakeWorld(at: at ?? from?.w.now(), real: {'cloud'}),
      clip = from?.clip ?? ClipModel() {
    web = from == null ? (Web(w.now)..on = login) : (from.web..now = w.now);
    w.host.front = front;
    w.k.cloud = web;
    if (from != null) w.store.files.addAll(from.w.store.files);
    m = BadgeModule(w.k);
    w.k.modules.addAll([FakeAccount(w.k, web), m]);
    w.bus.on_<BadgeSetReq>((r) {
      clip.badge = r.badge;
      return const Ack();
    });
    w.bus.on_<BadgeEvtReq>((r) {
      if (r.opened ?? false) clip.opens++;
      if (r.peer case final p?) {
        clip.peers
          ..removeWhere((x) => x.id == p.id)
          ..add(p);
      }
      return const Ack();
    });
    m.start();
    t.flushMicrotasks();
  }

  final FakeAsync t;
  final FakeWorld w;
  late final Web web;
  final ClipModel clip;
  late final BadgeModule m;

  MyBadge get mine => m.mine.value;
  List<PeerView> get peers => m.peers.value;
  List<String> get names => [for (final p in peers) p.name];
  DateTime get now => w.now();

  /// App 被系统关掉又打开：同一份存盘，云端和背夹还是那两个。
  Rig restart({bool front = true}) {
    m.stop();
    t.flushMicrotasks();
    return Rig(t, from: this, front: front);
  }

  void up() {
    w.bus.up(clip.state());
    wait(1);
  }

  void down() {
    w.bus.down();
    t.flushMicrotasks();
  }

  void wait(int seconds) => t.elapse(Duration(seconds: seconds));

  void front({required bool on}) {
    w.host.front = on;
    w.host.frontC.add(on);
    t.flushMicrotasks();
  }

  /// 背夹上亮出来、收起。
  void show({bool on = true, bool tapped = false}) {
    w.bus.push(PushBadgeShow(on: on, tapped: tapped ? true : null, at: toSec(now)));
    t.flushMicrotasks();
  }

  V run<V>(Future<V> Function() f) {
    V? v;
    Object? err;
    var done = false;
    () async {
      try {
        v = await f();
      } on Object catch (e) {
        err = e;
      }
      done = true;
    }();
    t.flushMicrotasks();
    for (var i = 0; i < 400 && !done; i++) {
      t.elapse(const Duration(milliseconds: 5));
    }
    if (!done) throw StateError('没办完');
    if (err != null) throw err!;
    return v as V;
  }

  BrainError fail(Future<Object?> Function() f) {
    try {
      run(f);
    } on BrainError catch (e) {
      return e;
    }
    throw StateError('应该报错，却成功了');
  }

  void save(MyBadge b) => run(() => m.save(b));

  List<BadgeInfo> get sets => [for (final r in w.bus.sent<BadgeSetReq>()) r.badge];
  List<BadgeEvtReq> get evts => w.bus.sent<BadgeEvtReq>().toList();
  Map<String, dynamic> get disk =>
      jsonDecode(utf8.decode(w.store.files['badge.json']!)) as Map<String, dynamic>;
}

/// 一张填满的名片。
MyBadge card({
  String name = '周宁',
  String org = '晨星科技',
  String title = '产品经理',
  String phone = '138 0000 0000',
  String email = 'ning@example.com',
  String note = '做随身硬件',
  bool showPhone = true,
  bool showEmail = true,
  DateTime? until,
  bool on = false,
}) => MyBadge(
  name: name,
  org: org,
  title: title,
  phone: phone,
  email: email,
  note: note,
  showPhone: showPhone,
  showEmail: showEmail,
  until: until,
  on: on,
);

CalEvent meeting(String id, String title, DateTime start, DateTime end) =>
    CalEvent(id: id, source: 'dingtalk', title: title, start: start, end: end);

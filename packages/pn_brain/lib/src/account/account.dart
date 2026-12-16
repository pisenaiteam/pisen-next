/// 账号和云端：谁来签绑定，登录，替别的模块叫云端。
///
/// 各管一摊，都在同目录：
/// - phone_issuer 手机自己签，cloud_issuer 云端签；
/// - session 登录和令牌，outbox 没报上去的，check 和云端对账；
/// - book 存盘，words 账号页上写什么，errors 出错时说什么；
/// - server 地址能不能用，wire 发请求，download 下文件，consts 全部时限和名字。
///
/// 本机还是云端：背夹绑着的时候，跟着当初签它的那一方走，别人签的它不认；没绑的时候，有云端地址就用云端，
/// 用户选了「只用本机」的除外。所以绑着背夹时不许换，先说清楚要解绑，以及解绑会清掉什么。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart' show Issuer;
import 'package:pn_services/pn_services.dart' show CancelToken;

import '../api.dart';
import '../host.dart';
import '../kernel.dart';
import '../live.dart';
import 'book.dart';
import 'check.dart';
import 'cloud_issuer.dart';
import 'consts.dart';
import 'download.dart';
import 'errors.dart';
import 'outbox.dart';
import 'phone_issuer.dart';
import 'server.dart';
import 'session.dart';
import 'wire.dart';
import 'words.dart';

const BrainError _locked = BrainError('手机重启后还没解锁过，账号读不出来。解锁一次再试。', fix: Fix.retry, code: 'locked');
const BrainError _notSaved = BrainError('手机没存下来。重启一下手机再试。', code: 'not_saved');
const BrainError _moved = BrainError('已取消。', code: 'cancelled');

/// 绑在这部手机上、想改用账号。
const BrainError _unbindForCloud = BrainError('背夹绑在这部手机上。想改用账号，先解绑，登录以后重新添加。$kUnbindCost', code: 'bound');

class AccountModule extends BrainModule implements AccountApi, CloudPort {
  /// [wire] 只有测试要换。
  AccountModule(super.k, {Wire? wire}) : _wire = wire ?? HttpWire();

  final Wire _wire;
  late final Book _book = Book(k);
  late final Session _net = Session(
    k,
    _book,
    _wire,
    server: () => _mode == AccountMode.cloud ? _home : null,
    changed: _netChanged,
    kicked: _kicked,
  );
  late final Outbox _box = Outbox(_book, _net, sent: () => unawaited(_check.ask(now: true)));
  late final CloudIssuer _cloud = CloudIssuer(_book, _net, _box);
  late final PhoneIssuer _phone = PhoneIssuer(_book, now: k.now, cloud: () => _home != null);
  late final Checker _check = Checker(k, _book, _net, _cloud, _box, tell: _tell, changed: _publish);

  final Cell<AccountView> _view = Cell(const AccountView());
  @override
  Live<AccountView> get view => _view;

  final List<StreamSubscription<Object?>> _subs = [];
  Timer? _first, _every, _look, _bannerOff;

  bool _dev = false;

  /// 编译时给的云端地址，检查过的。没给、写错了都是 null，写错了另外记一笔。
  Uri? _built;
  bool _badBuilt = false;
  Just _just = Just.nothing;

  /// 正在注销。这时令牌不认了多半就是注销成了，不弹「登录过期」。
  bool _erasing = false;
  bool _running = false;

  /// 要登录的话去哪台服务器。null = 没有云端。
  Uri? get _home => _book.server ?? _built;

  AccountMode get _mode {
    if (_check.held case final h?) return h.by;
    return _book.alone || _home == null ? AccountMode.local : AccountMode.cloud;
  }

  /* ================= 开始、停下 ================= */

  @override
  Future<void> start() async {
    final Object h = k.host;
    if (h is HostCloud) {
      _dev = h.devBuild;
      if (h.cloudUrl.isNotEmpty) {
        try {
          _built = checkServer(Uri.parse(h.cloudUrl), dev: _dev);
        } on Object {
          _badBuilt = true;
        }
      }
    }
    await _book.load();
    k.clip.onReady(90, (_) => _check.ready());
    if (_check.clip case final c?) _subs.add(c.view.changes.listen((_) => _clipChanged()));
    _subs.add(k.host.opener.foregroundChanges.listen((on) => on ? unawaited(_front()) : null));
    _first = Timer(kAskAfterStart, () => unawaited(_front()));
    _every = Timer.periodic(kOwedEvery, (_) => unawaited(_front()));
    _running = true;
    _publish();
  }

  @override
  Future<void> stop() async {
    _running = false;
    for (final t in [_first, _every, _look, _bannerOff]) {
      t?.cancel();
    }
    for (final s in _subs) {
      unawaited(s.cancel());
    }
    _subs.clear();
    _wire.close();
  }

  @override
  Future<void> wipe() async {
    final l = _book.login;
    _forgetLogin(Just.nothing);
    if (l != null) _net.bye(l);
    try {
      await _book.wipe();
    } finally {
      _publish();
    }
  }

  /// 刚启动、回到前台、每半小时：没办成的再来一遍。
  Future<void> _front() async {
    await _book.unlock();
    _clipChanged();
    await _book.settle();
    await _check.again();
  }

  /// 背夹没了，绑定的记录也就过时了。不放在 [unbound] 里办：没等上一台确认解绑就绑了新的，
  /// 那一下也会叫到，而那时手上记的已经是新的这台。
  void _clipChanged() {
    final p = _check.clip?.view.value.phase;
    if ((p == ClipPhase.none || p == ClipPhase.wasReset) && _book.held != null) {
      _check.unknown = false;
      unawaited(_book.change(() => _book.held = null).catchError((Object _) {}));
    }
    _publish();
  }

  /// 手机没网的时候没有人会再来叫云端，账号页就一直写着「没网」。隔一会儿看一眼，网回来了接着办。
  void _netChanged() {
    _net.offline ? _lookIn(kNetLook) : _look?.cancel();
    _publish();
  }

  /// 系统说有网、云端还是找不到（连着没接外网的 Wi-Fi 就这样），再看就隔得越来越久。
  void _lookIn(Duration wait) {
    _look?.cancel();
    if (!_running) return;
    _look = Timer(wait, () async {
      final on = await k.host.net.online();
      if (on) await _check.again(now: true);
      final next = on ? wait * 2 : kNetLook;
      if (_net.offline) _lookIn(next < kOwedEvery ? next : kOwedEvery);
    });
  }

  void _publish() {
    final v = viewOf(
      mode: _mode,
      server: _home,
      locked: _book.locked,
      badBuilt: _badBuilt,
      offline: _net.offline,
      unknownHere: _check.unknown,
      just: _just,
      login: _net.login,
      held: _check.held,
      devices: _book.devices,
      phoneId: _book.phoneNow,
    );
    if (!sameView(v, _view.value)) _view.value = v;
  }

  void _tell(String title, String text, {Level level = Level.plain, String? route}) {
    final b = AppBanner(title, text, level: level, route: route);
    k.banner.value = b;
    _bannerOff?.cancel();
    _bannerOff = Timer(kBannerStay, () {
      if (identical(k.banner.value, b)) k.banner.value = null;
    });
  }

  /* ================= 登录、退出 ================= */

  static String _digits(String s) => s
      .replaceAllMapped(RegExp('[０-９]'), (m) => String.fromCharCode(m[0]!.codeUnitAt(0) - 0xFEE0))
      .replaceAll(RegExp(r'[\s\-－—()（）]'), '');

  /// 11 位手机号。带 +86、空格、横线的都认。
  static String _phoneNo(String s) {
    final d = _digits(s).replaceFirst(RegExp(r'^(\+|＋|00)?86(?=1\d{10}$)'), '');
    if (!RegExp(r'^1[3-9]\d{9}$').hasMatch(d)) throw const BrainError('手机号要 11 位数字，再看一下。', code: 'bad_phone');
    return d;
  }

  /// 去哪台服务器登录。现在不能登录就说清楚为什么。
  Future<Uri> _door() async {
    if (!await _book.unlock()) throw _locked;
    final at = _home;
    if (at == null) {
      throw BrainError(
        _badBuilt ? '这个版本的云端地址不对，登录不了。把 App 更新到最新再试。' : '这个版本还没有接云端，登录不了。不登录也能用，绑定信息只存在这部手机上。',
        code: 'no_cloud',
      );
    }
    if (_mode == AccountMode.local && _check.tied) throw _unbindForCloud;
    return at;
  }

  /// 登录前那两步出错时怎么说。用户自己填的地址，连不上时先怀疑填错了。
  BrainError _doorWhy(CloudFail e) {
    final why = brainOf(e);
    if (_book.server == null) return why;
    return switch (e.code) {
      CloudFail.odd ||
      'not_found' ||
      'bad_method' => const BrainError('这个地址上没有找到 PISEN 云端服务。看一下服务器地址有没有填错。', code: 'bad_server'),
      CloudFail.offline ||
      CloudFail.silent ||
      CloudFail.broken ||
      CloudFail.tls => BrainError('${why.text}一直这样，就看一下服务器地址有没有填错。', fix: why.fix, code: why.code),
      _ => why,
    };
  }

  @override
  Future<void> sendCode(String phone) async {
    final no = _phoneNo(phone), at = await _door();
    try {
      await _net.sendCode(at, no);
    } on CloudFail catch (e) {
      throw e.unsure && e.code != CloudFail.odd
          ? const BrainError('云端没有回音，短信可能已经发出。等一分钟，没收到再重新发。', code: 'timeout', maybeDone: true)
          : _doorWhy(e);
    }
  }

  @override
  Future<void> signIn(String phone, String code) async {
    final no = _phoneNo(phone), c = _digits(code);
    if (!RegExp(r'^\d{6}$').hasMatch(c)) throw const BrainError('验证码是 6 位数字，再看一下短信。', code: 'bad_code');
    final at = await _door(), g = _net.gen;
    final Login l;
    try {
      // 报给云端的手机编号，第一次用时才生成，要先存好
      await _book.phone();
      l = await _net.enter(at, no, c);
    } on CloudFail catch (e) {
      throw e.unsure && e.code != CloudFail.odd
          ? const BrainError('云端没有回音。再点一次「登录」；还不行就重新发一条验证码。', fix: Fix.retry, code: 'timeout')
          : _doorWhy(e);
    } on Object {
      throw _notSaved;
    }
    // 等的时候用户又退出了、改成只用本机了，听后来的
    if (g != _net.gen) {
      _net.bye(l);
      throw _moved;
    }
    final old = _book.login;
    try {
      if (_book.alone) await _book.change(() => _book.alone = false);
      await _book.signIn(l);
    } on Object {
      _net.bye(l);
      throw _notSaved;
    }
    // 存的那一会儿又退出了：刚存进去的要拿出来
    if (g != _net.gen) {
      await _leave(Just.signedOut);
      throw _moved;
    }
    _forgetLogin(Just.nothing);
    // 同一部手机、同一个账号重新登录，服务器自己会把上一次的作废
    if (old != null && old.account != l.account) _net.bye(old);
    await _book.saveSoft();
    _publish();
    unawaited(_check.again(now: true));
  }

  /// 上一次登录问来的东西都不要了。路上的应答回来，看到 gen 变了就自己丢掉。
  void _forgetLogin(Just why) {
    _net.gen++;
    _just = why;
    _book
      ..devices = const []
      ..said = const {};
    _check.reset();
  }

  /// 退出登录。先删手机上的再跟服务器说：没网也要能退出。
  Future<void> _leave(Just why) async {
    // 正在登录的也算数：那一次回来会发现变了
    _net.gen++;
    final l = _book.login;
    if (l == null) return;
    try {
      await _book.dropLogin();
    } on Object {
      throw const BrainError('没退出成，手机里的登录没删掉。重启一下手机再试。', code: 'not_saved');
    }
    _forgetLogin(why);
    _net.bye(l);
    await _book.saveSoft();
    _publish();
  }

  @override
  Future<void> signOut() async {
    if (!await _book.unlock()) throw _locked;
    await _leave(Just.signedOut);
  }

  /// 服务器不认这次登录了。
  void _kicked() {
    _forgetLogin(Just.expired);
    unawaited(_book.saveSoft());
    _publish();
    if (_erasing) return;
    _tell('登录过期了', '太久没用，或者在别处退出过。重新登录一次，背夹不受影响。', level: Level.warn, route: '/login');
  }

  @override
  Future<void> deleteAccount() async {
    await _needOn('先登录要注销的那个账号。');
    if (_check.tied) throw const BrainError('先解绑背夹，再注销账号。不然背夹会一直锁在这个账号下。$kUnbindCost', code: 'bound');
    _erasing = true;
    try {
      await _erase();
    } finally {
      _erasing = false;
    }
    await _net.lose();
    _forgetLogin(Just.deleted);
    _book.tickets = const [];
    await _book.saveSoft();
    _publish();
  }

  /// 返回 = 云端的账号确实没了。
  Future<void> _erase() async {
    try {
      await _net.call('DELETE', '/v1/me', body: const {});
    } on CloudFail catch (e) {
      if (e.code == CloudFail.needLogin) throw needLogin('登录过期了，注销前要重新登录一次。');
      if (e.code == 'bad_code') {
        throw const BrainError('要确认是你本人。先退出登录，再重新登录，$kFreshMinutes 分钟以内来注销。', code: 'stale_login');
      }
      if (e.code == 'has_device') throw await _stillOwns();
      if (!e.unsure) throw brainOf(e);
      await _erased();
    }
  }

  /// 没听到回话，不能猜。账号没了的话，这份登录也就不认了，拿它问一声就知道。
  Future<void> _erased() async {
    try {
      await _cloud.devices();
    } on CloudFail catch (e) {
      if (e.code == CloudFail.needLogin && _book.login == null) return;
      throw const BrainError('云端没有回音，说不准注销成没有。过一会儿回到这里看：还写着「已登录」，就是没成。', code: 'timeout', maybeDone: true);
    }
    throw const BrainError('没注销成，账号还在。过一会儿再试。', fix: Fix.retry, code: 'timeout');
  }

  Future<BrainError> _stillOwns() async {
    await _check.ask(now: true);
    final ids = [
      for (final d in _book.devices)
        if (d.state == CloudDevice.bound) d.id,
    ];
    final which = ids.isEmpty ? '背夹' : '背夹 ${ids.join('、')}';
    return BrainError('云端记着名下还有$which，先解绑再注销。它不在这部手机上的话，先点「换到这台手机」。', code: 'bound');
  }

  /* ================= 换一种账号 ================= */

  @override
  Future<void> useLocal() async {
    if (!await _book.unlock()) throw _locked;
    if (_mode == AccountMode.cloud) {
      if (_check.tied) throw const BrainError('背夹还登记在云端账号下。先解绑，再改成只用本机。$kUnbindCost', code: 'bound');
      await _leave(Just.nothing);
    }
    // 现在就是本机的也记下：以后解绑了，别又变回「还没登录」
    if (!_book.alone) await _set(() => _book.alone = true);
  }

  @override
  Future<void> useCloud(Uri server) async {
    final at = checkServer(server, dev: _dev);
    if (!await _book.unlock()) throw _locked;
    final was = _home;
    if (_mode == AccountMode.cloud && at == was) return;
    if (_check.tied) {
      if (_mode == AccountMode.local) throw _unbindForCloud;
      // 绑在云端、地址却没了（装回了没接云端的版本），填回来是对的，不拦
      if (was != null) {
        throw const BrainError('背夹还登记在原来那台服务器的账号下。先解绑，再换服务器。$kUnbindCost', code: 'bound');
      }
    }
    // 令牌只许发回给发它的那台服务器
    if (_book.login?.server != at) await _leave(Just.nothing);
    await _set(
      () => _book
        ..alone = false
        ..server = at == _built ? null : at,
    );
    unawaited(_check.again(now: true));
  }

  Future<void> _set(void Function() f) async {
    try {
      await _book.change(f);
    } on Object {
      throw _notSaved;
    }
    _just = Just.nothing;
    _publish();
  }

  /* ================= 放开申请 ================= */

  @override
  Future<void> askRelease(String deviceId, String note) async {
    final id = deviceId.trim().toUpperCase();
    if (!RegExp(r'^PSN-[0-9A-F]{4}-[0-9A-F]{4}$').hasMatch(id)) {
      throw const BrainError('设备编号是 PSN- 开头的，印在包装盒和背夹屏幕上。', code: 'bad_id');
    }
    final say = plain(note);
    // 悄悄截断的话，订单号可能正好在后半段
    if (utf8.encode(say).length > kNoteMax) {
      throw const BrainError('说明写得太长了，留 200 个字以内，要紧的写前面。', code: 'bad_note');
    }
    await _needOn('申请放开要先登录，审完了才知道告诉谁。');
    final me = _net.login!;
    final Object? no;
    try {
      no = (await _net.call(
        'POST',
        '/v1/release-tickets',
        body: {'device_id': id, if (say.isNotEmpty) 'note': say},
      ))['ticket_id'];
    } on CloudFail catch (e) {
      throw e.unsure
          ? const BrainError('云端没有回音，不知道交上去没有。过几分钟再交一次，重复的不要紧。', code: 'timeout', maybeDone: true)
          : brainOf(e);
    }
    if (no is String && RegExp(r'^[A-Za-z0-9_-]{1,64}$').hasMatch(no)) {
      final all = [..._book.tickets, (id: no, dev: id, account: me.account)];
      _book.tickets = all.length > kTicketsMax ? all.sublist(all.length - kTicketsMax) : all;
      await _book.saveSoft();
    }
    _tell('申请交上去了', '客服核对购买凭证后会放开，一般要 1–2 个工作日。', level: Level.ok);
  }

  /* ================= 给别的模块 ================= */

  @override
  bool get on => _net.login != null;

  @override
  Future<Issuer> issuer() async {
    if (!await _book.unlock()) throw _locked;
    if (_mode == AccountMode.local) return _phone;
    if (_home == null) {
      throw const BrainError('背夹绑在云端账号下，这个版本的 App 却没有云端。把 App 更新到最新再来。', code: 'no_cloud');
    }
    await _needOn(switch (_check.held) {
      final h? => '背夹绑在${whoOf(h)}名下。先用这个号登录，再来解绑、换手机。',
      null => '先登录账号，再来添加背夹。不想登录，就到「账号」里改成只用本机。',
    });
    return _cloud;
  }

  /// 没有云端、没登录，各说各的。[first]：没登录时说的话。
  Future<void> _needOn(String first) async {
    if (!await _book.unlock()) throw _locked;
    if (on) return;
    if (_home == null) {
      throw const BrainError('这一项要有云端服务才能用。', fix: Fix.configure, arg: 'cloud', code: 'no_cloud');
    }
    throw needLogin(_just == Just.expired ? '登录过期了。重新登录一次，背夹不受影响。' : first);
  }

  static const String _login = '这一项要登录账号才能用。先登录。';

  @override
  Future<Map<String, dynamic>> get(String path, {Map<String, String> query = const {}}) async {
    await _needOn(_login);
    try {
      return await _net.call('GET', path, query: query, again: true);
    } on CloudFail catch (e) {
      throw brainOf(e);
    }
  }

  /// 办没办成说不准的不重发，交给调用方去查（[BrainError.maybeDone]）。
  @override
  Future<Map<String, dynamic>> post(String path, Map<String, dynamic> body) async {
    await _needOn(_login);
    try {
      return await _net.call('POST', path, body: body);
    } on CloudFail catch (e) {
      throw brainOf(e, write: true);
    }
  }

  @override
  Future<Uint8List> download(
    Uri url, {
    void Function(int done, int total)? onProgress,
    CancelToken? cancel,
  }) async {
    await _needOn(_login);
    return fetchFile(
      _wire,
      url,
      dev: _dev,
      online: k.host.net.online,
      onProgress: onProgress,
      cancel: cancel,
    );
  }
}

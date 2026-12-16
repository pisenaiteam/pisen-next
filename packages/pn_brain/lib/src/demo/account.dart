/// 演示的账号：云端已登录、只用本机两种。验证码不真发，什么 6 位数都认。
library;

import '../account/server.dart' show checkServer;
import '../account/words.dart' show kUnbindCost;
import '../api.dart';
import '../live.dart';
import 'clip.dart';
import 'scene.dart';
import 'world.dart';

/// 原型的账号。中间四位打了星，打不通。
const String kDemoWho = '138****6688';

final Uri _kServer = Uri.parse('https://cloud.pisen.example');

final class DemoAccount implements AccountApi {
  DemoAccount(this.w) {
    if (w.scene != DemoScene.empty) view.value = _cloud(kDemoWho);
  }

  final DemoWorld w;

  static const AccountView _local = AccountView(text: '没有登录，绑定信息只存在这部手机上。');

  /// 自己填过服务器的，登录以后还是那一台。
  AccountView _cloud(String who) => AccountView(
    mode: AccountMode.cloud,
    server: view.value.server ?? _kServer,
    signedIn: true,
    who: who,
    level: w.online ? Level.ok : Level.warn,
    text: w.online ? '已登录' : '手机没网，登录状态先用本机记的。',
  );

  @override
  final Cell<AccountView> view = Cell(_local);

  /// 「账号绑定」那一层写什么。
  String get bindText {
    final v = view.value;
    if (v.mode == AccountMode.local) return '只登记在这部手机上';
    return v.signedIn ? '${v.who} · 云端登记' : '云端登记 · 手机上已退出登录';
  }

  /// 背夹绑上、解绑、恢复出厂以后，名下那一行跟着变。
  void publish() => view.value = _with(view.value);

  AccountView _with(AccountView v) => AccountView(
    mode: v.mode,
    server: v.server,
    signedIn: v.signedIn,
    who: v.who,
    level: v.level,
    text: v.text,
    devices: v.signedIn ? _devices() : const [],
  );

  /// 名下的背夹，说法照 account/words.dart。
  List<AccountDevice> _devices() {
    final c = w.clip;
    if (c.elsewhere) {
      return [
        AccountDevice(
          id: kClipId,
          here: false,
          phone: kOldPhone,
          seenAt: w.plan.at(-1, 21, 40),
          text: '配对的是「$kOldPhone」',
        ),
      ];
    }
    if (!c.bound) return const [];
    final (level, text) = switch (c.phase) {
      ClipPhase.unbinding => (Level.warn, '等背夹确认解绑'),
      ClipPhase.wasReset => (Level.warn, '恢复过出厂，等你确认是不是本人操作的'),
      _ => (Level.ok, '配对的是这部手机'),
    };
    return [
      AccountDevice(
        id: kClipId,
        here: true,
        phone: kPhone,
        seenAt: c.view.value.stateAt,
        level: level,
        text: text,
      ),
    ];
  }

  void _set(AccountView v) {
    view.value = _with(v);
    w.clip.publish();
    w.connect.publish();
    w.badge.publish();
    w.ota.publish();
  }

  @override
  Future<void> useLocal() async {
    if (view.value.mode == AccountMode.local) return;
    if (w.clip.bound) {
      throw const BrainError('背夹还登记在云端账号下。先解绑，再改成只用本机。$kUnbindCost', code: 'bound');
    }
    _set(_local);
  }

  /// 背夹认的是原来那一种账号，绑着的时候不能换。
  void _needFree() {
    if (view.value.mode == AccountMode.local && w.clip.bound) {
      throw const BrainError('背夹绑在这部手机上。想改用账号，先解绑，登录以后重新添加。$kUnbindCost', code: 'bound');
    }
  }

  @override
  Future<void> useCloud(Uri server) async {
    final at = checkServer(server, dev: false), was = view.value;
    // 没改就点了保存：什么都不动，别把他踢下线。
    if (was.mode == AccountMode.cloud && was.server == at) return;
    _needFree();
    if (w.clip.bound) {
      throw const BrainError('背夹还登记在原来那台服务器的账号下。先解绑，再换服务器。$kUnbindCost', code: 'bound');
    }
    w.needNet();
    await w.pause(kOverNet);
    _set(AccountView(mode: AccountMode.cloud, server: at, text: '还没登录。'));
  }

  static String _digits(String phone) {
    final d = phone.replaceAll(RegExp(r'[\s-]'), '').replaceFirst(RegExp(r'^\+?86(?=1\d{10}$)'), '');
    if (!RegExp(r'^1\d{10}$').hasMatch(d)) throw const BrainError('手机号要 11 位数字，再看一下。', code: 'bad_phone');
    return d;
  }

  @override
  Future<void> sendCode(String phone) async {
    _digits(phone);
    _needFree();
    w.needNet();
    await w.pause(kOverNet);
    w.say('这是演示', '不会真的发短信，随便填 6 位数字就行。');
  }

  @override
  Future<void> signIn(String phone, String code) async {
    final d = _digits(phone);
    if (!RegExp(r'^\d{6}$').hasMatch(code)) throw const BrainError('验证码是 6 位数字，再看一下短信。', code: 'bad_code');
    _needFree();
    w.needNet();
    await w.pause(kOverNet);
    _set(_cloud('${d.substring(0, 3)}****${d.substring(7)}'));
  }

  @override
  Future<void> signOut() async {
    final v = view.value;
    if (!v.signedIn) return;
    _set(
      AccountView(mode: v.mode, server: v.server, level: Level.warn, text: '已经退出登录。背夹照样能用，升级和名片网页要登录后才有。'),
    );
  }

  void _needIn(String text) {
    if (view.value.signedIn) return;
    throw BrainError(text, fix: Fix.configure, arg: 'cloud', code: 'no_login');
  }

  @override
  Future<void> deleteAccount() async {
    _needIn('先登录要注销的那个账号。');
    if (w.clip.bound) {
      throw const BrainError('先解绑背夹，再注销账号。不然背夹会一直锁在这个账号下。$kUnbindCost', code: 'bound');
    }
    w.needNet();
    await w.pause(kOverNet);
    _set(_local);
  }

  @override
  Future<void> askRelease(String deviceId, String note) async {
    if (!RegExp(r'^PSN-[0-9A-F]{4}-[0-9A-F]{4}$', caseSensitive: false).hasMatch(deviceId.trim())) {
      throw const BrainError('设备编号是 PSN- 开头的，印在包装盒和背夹屏幕上。', code: 'bad_id');
    }
    _needIn('申请放开要先登录，审完了才知道告诉谁。');
    w.needNet();
    await w.pause(kOverNet);
    w.say('申请交上去了', '客服核对购买凭证后会放开，一般要 1–2 个工作日。');
  }

  void wipe() => _set(_local);
}

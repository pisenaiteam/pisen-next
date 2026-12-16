/// 账号页上写什么。纯函数，测试照着一行一行走。
///
/// | 现在 | 写什么 | 颜色 |
/// | --- | --- | --- |
/// | 密钥库还锁着 | 解锁一次就好 | warn |
/// | 只用本机 | 绑定信息只在这部手机上 | plain |
/// | 只用本机，背夹绑着，App 又接了云端 | 想用账号要先做什么 | plain |
/// | 背夹绑在云端，这个版本却没有云端 | 照样能用，要解绑先更新 App | warn |
/// | 用云端，没登录 | 还没登录；背夹绑着的话，写清楚绑在谁名下 | plain、warn |
/// | 刚退出、登录过期、刚注销 | 各说各的 | warn、plain |
/// | 登录着，背夹绑在别的号名下 | 要解绑得换回哪个号 | warn |
/// | 登录着，云端查不到这次绑定 | 还能用，解绑要恢复出厂 | warn |
/// | 登录着，手机没网 | 先用本机记的 | warn |
/// | 登录着 | 已登录 | ok |
library;

import '../api.dart';
import '../live.dart';
import 'book.dart';

/// 刚刚做了什么，重启就忘。
enum Just { nothing, signedOut, expired, deleted }

/// 解绑的代价，凡是叫用户去解绑的地方都要说。
const String kUnbindCost = '解绑会清掉背夹上的录音，要留的先传到手机。';

AccountView viewOf({
  required AccountMode mode,
  Uri? server,
  bool locked = false,
  bool badBuilt = false,
  bool offline = false,
  bool unknownHere = false,
  Just just = Just.nothing,
  Login? login,
  Held? held,
  List<CloudDevice> devices = const [],
  String phoneId = '',
}) {
  final cloudBound = held != null && held.by == AccountMode.cloud;
  final other = cloudBound && login != null && held.signer != login.account;
  final (Level level, String text) = switch (mode) {
    _ when locked => (Level.warn, '手机重启后还没解锁过，账号先读不出来。解锁一次就好。'),
    AccountMode.local when badBuilt => (Level.warn, '这个版本的云端地址不对，先只用本机。把 App 更新到最新就好。'),
    AccountMode.local when held != null && server != null => (
      Level.plain,
      '背夹绑在这部手机上，没有登录账号。想改用账号，先解绑，登录以后重新添加。$kUnbindCost',
    ),
    AccountMode.local => (Level.plain, '没有登录，绑定信息只存在这部手机上。'),
    _ when server == null => (Level.warn, '背夹绑在云端账号下，这个版本的 App 却没有云端。背夹照样能用；要解绑、换手机，先把 App 更新到最新。'),
    _ when login == null => switch (just) {
      Just.expired => (Level.warn, '登录过期了，或者在别处退出了。重新登录一次，背夹不受影响。'),
      Just.signedOut => (Level.warn, '已经退出登录。背夹照样能用，升级和名片网页要登录后才有。'),
      Just.deleted => (Level.plain, '账号注销了，云端的数据都删了。'),
      Just.nothing when cloudBound => (Level.warn, '还没登录。背夹绑在${whoOf(held)}名下，照样能用；要解绑、换手机，先用这个号登录。'),
      Just.nothing => (Level.plain, '还没登录。'),
    },
    _ when other => (Level.warn, '背夹绑在${whoOf(held)}名下，不是现在这个号。要解绑、换手机，先换回那个号登录。'),
    _ when unknownHere => (Level.warn, '云端没有这台背夹的绑定记录。还连得上就照样能用；要解绑、换手机，先在背夹上恢复出厂，再重新添加。'),
    _ when offline => (Level.warn, '手机没网，登录状态先用本机记的。'),
    _ => (Level.ok, '已登录'),
  };
  return AccountView(
    mode: mode,
    server: server,
    signedIn: login != null,
    who: login?.who ?? '',
    level: level,
    text: text,
    devices: login == null ? const [] : [for (final d in devices) _device(d, here: d.phoneId == phoneId)],
  );
}

/// 放进「绑在…名下」里用，号码两边空一格。
String whoOf(Held h) => h.who.isEmpty ? '另一个账号' : ' ${h.who} ';

AccountDevice _device(CloudDevice d, {required bool here}) {
  final (Level level, String text) = switch (d.state) {
    CloudDevice.pending => (Level.warn, '等背夹确认解绑'),
    CloudDevice.reclaim => (Level.warn, '恢复过出厂，等你确认是不是本人操作的'),
    _ when here => (Level.ok, '配对的是这部手机'),
    _ when d.phone.isEmpty => (Level.plain, '配对的是另一部手机'),
    _ => (Level.plain, '配对的是「${d.phone}」'),
  };
  return AccountDevice(id: d.id, here: here, phone: d.phone, seenAt: d.seen, level: level, text: text);
}

/// 两份写的是不是一样，一样就不用再通知界面。
bool sameView(AccountView a, AccountView b) {
  Object key(AccountView v) => (
    v.mode, v.server, v.signedIn, v.who, v.level, v.text, //
    [for (final d in v.devices) '${d.id} ${d.seenAt} ${d.phone} ${d.text}'].join('\n'),
  );
  return key(a) == key(b);
}

/// 手机自己签：没有云端时，绑定、解绑、重新配对都由这部手机说了算。
///
/// 私钥第一次添加背夹时才生成，只放密钥库，丢了谁也补不回来：
/// - 删了 App 重装：iPhone 的钥匙还在，照旧能解绑；安卓的钥匙跟着没了。
/// - 换了一部手机：钥匙在原来那部里。有原来的手机，就在它上面解绑；没有，就在背夹上恢复出厂。
/// 钥匙没了，已经配好的背夹照样能用，只是解不了绑。恢复出厂会清掉背夹上的录音，话里要说到。
library;

import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import 'book.dart';
import 'consts.dart';

/// 背夹绑过、手里又没有能解开的钥匙。可能是别的手机绑的，也可能是这部手机重装以前绑的，背夹分不出来，一起说。
const BindError kBoundElsewhere = BindError(
  'BUSY_BOUND',
  text:
      '这台背夹还认着原来的手机，重装过 App、换过手机也算。在原来的手机上解绑就行；'
      '手机不在了，就到背夹的「设置 › 设备与账号」里恢复出厂，再来添加。恢复出厂会清掉背夹上的录音。',
);

/// 解绑、重新配对都要用绑定时的那把钥匙签。
const BindError kKeyLost = BindError(
  'KEY_LOST',
  text:
      '这台背夹认的钥匙不在这部手机里了，重装 App、换手机都会这样。'
      '到背夹的「设置 › 设备与账号」里恢复出厂，再重新添加。恢复出厂会清掉背夹上的录音，要留的先传到手机。',
);

class PhoneIssuer implements Issuer {
  PhoneIssuer(this._book, {required DateTime Function() now, required bool Function() cloud})
    : _now = now,
      _cloud = cloud;
  final Book _book;
  final DateTime Function() _now;

  /// 这个 App 接了云端，用户还没用。
  final bool Function() _cloud;

  LocalIssuer _with(P256KeyPair key) => LocalIssuer(key, acctMask: kLocalName, now: _now);

  static String _mark(P256KeyPair k) => hexEncode(sha256(k.publicKey).sublist(0, 8));

  /// 当初绑这台背夹的那把。没有了、换过了，签出来背夹也不认，当场说清楚。
  Future<LocalIssuer> _mine(String deviceId) async {
    final k = await _book.key(), h = _book.held;
    if (k == null || (h != null && h.dev == deviceId && h.signer != _mark(k))) throw kKeyLost;
    return _with(k);
  }

  @override
  Future<Precheck> precheck(DevInfo info) async {
    if (!info.localIssuer) {
      throw BindError(
        BindError.noLocal,
        text: _cloud() ? null : '这台背夹要登录账号才能绑定，这个版本的 App 还不能登录。更新 App 再来添加。',
      );
    }
    if (info.st == EBindSt.bound) throw kBoundElsewhere;
    return const Precheck(BindVerdict.ok);
  }

  @override
  Future<SignedCmd> bindToken(DevInfo info, {required String phoneId}) async =>
      _with(await _book.keyOrNew()).bindToken(info, phoneId: phoneId);

  /// 背夹认了。把这次绑定和钥匙的指纹记下来，以后钥匙没了、换过了都看得出来。
  @override
  Future<void> bindConfirm({
    required String deviceId,
    required Uint8List bindId,
    required Uint8List proof,
    required String fw,
  }) async {
    final k = await _book.key() ?? (throw kKeyLost);
    await _book.change(() {
      _book.held = Held(dev: deviceId, bid: hexEncode(bindId), by: AccountMode.local, signer: _mark(k));
    });
  }

  @override
  Future<SignedCmd> unbind(String deviceId, Uint8List bindId) async =>
      (await _mine(deviceId)).unbind(deviceId, bindId);

  @override
  Future<SignedCmd> renew(DevInfo info, {required int typ, required String phoneId}) async =>
      (await _mine(info.deviceId)).renew(info, typ: typ, phoneId: phoneId);

  // 没有别人要告诉。以前在云端绑过的也不用补：背夹一直带着结束的证明，下次有人用账号添加它时云端就知道了
  @override
  Future<void> unbindAck(String deviceId, {required Uint8List cmdId, required Uint8List proof}) async {}
  @override
  Future<void> endReport(String deviceId, EndedProof ended) async {}
}

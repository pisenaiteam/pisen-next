/// 绑定、换手机、换会话密钥、解绑。流程见 docs/02-协议.md 第 5 节，文案来自调研 02 第 1.8 节。
library;

import 'dart:typed_data';

import 'bytes.dart';
import 'client.dart';
import 'crypto.dart';
import 'dev_info.dart';
import 'errors.dart';
import 'gen/messages.g.dart' show EBindSt, EndedProof;
import 'link.dart';
import 'sign.dart';

/// 走到哪一步了，给界面画进度用。
enum BindStep {
  /// 读背夹的设备信息。
  info,

  /// 问签发方：是不是正品、有没有主人。
  check,

  /// 领绑定令牌或换手机的命令。
  token,

  /// 两边比对六位数。
  pair,

  /// 写给背夹，等它验完存好。
  write,

  /// 告诉签发方：背夹认了。
  confirm,

  /// 让背夹把「待提交」改成已绑定。
  commit,
  done,
}

/// 绑定没成。[code] 是 docs/02-协议.md 5.4 的错误码，或下表里手机这边加的。
class BindError implements Exception {
  const BindError(this.code, {this.step, this.text, this.detail});

  final String code;
  final BindStep? step;

  /// 签发方自己带了说法时用它的。
  final String? text;

  /// 只进日志。
  final String? detail;

  static const String linkLost = 'LINK_LOST',
      staleBond = 'STALE_BOND',
      noReply = 'NO_REPLY',
      pairNo = 'PAIR_NO',
      netDown = 'NET_DOWN',
      taken = 'TAKEN',
      cleaning = 'CLEANING',
      unbindNoAck = 'UNBIND_NO_ACK',
      noLocal = 'NO_LOCAL';

  String get userText => text ?? _text[code] ?? '没绑成，再试一次';

  @override
  String toString() => 'BindError($code${step == null ? '' : ' @${step!.name}'}${detail == null ? '' : ' $detail'})';

  static const Map<String, String> _text = {
    'TOKEN_EXPIRED': '这次添加超时了，再点一次「添加设备」',
    'TOKEN_REPLAY': '这次添加超时了，再点一次「添加设备」',
    'SIG_BAD': '背夹没认出这次绑定，请更新 App 再试',
    'BUSY_BOUND': '这台背夹已经绑在别的手机上，要先在那台手机上解绑',
    'LOW_BATT': '背夹电量太低，先充一会儿',
    'NOT_BOUND': '这台背夹现在没有绑定',
    'STORE_FAIL': '背夹没存下来，再试一次',
    'USER_NO': '配对码不一致，已取消。可能连到了别人的背夹，请靠近再试一次',
    pairNo: '没有配对成功。看清两边的六位数一样，再试一次',
    'PAIR_TIMEOUT': '配对超时，再试一次',
    linkLost: '背夹断开了，靠近一点再试',
    staleBond: '先在手机的「设置 › 蓝牙」里忽略这台背夹，再重新添加',
    noReply: '背夹没回应，靠近一点再试',
    netDown: '现在连不上网，绑定要联网一次',
    taken: '没法添加，这台背夹绑在别的账号上',
    'RECLAIM_OTHER': '还不能添加，这台背夹还登记在原来的账号下',
    'UNKNOWN_DEVICE': '这台设备没有登记，可能不是正品。把设备 ID 发给客服',
    'BLOCKED': '这台背夹被停用了，请联系客服',
    'NOT_OWNER': '这台背夹不在你的账号名下',
    'RATE_LIMIT': '试得太频繁了，过一分钟再来',
    cleaning: '背夹正在清掉上一位主人的内容，清好后再点一次「添加设备」',
    unbindNoAck: '已标记解绑，等背夹确认',
    noLocal: '这台背夹要先登录账号才能绑定',
  };
}

/// 一条签过名的命令或令牌，[bytes] 的内容见 [SignedContent]。
class SignedCmd {
  SignedCmd(this.bytes, this.sig, {this.pub});
  final Uint8List bytes, sig;

  /// 本机签发才有：交给背夹记住，以后的命令都用它验。
  final Uint8List? pub;

  late final SignedContent content =
      SignedContent.parse(bytes) ?? (throw const BindError('SIG_BAD', detail: '签发方给的内容不合格式'));

  Map<String, Object?> toJson() => {
    't': hexEncode(bytes),
    's': hexEncode(sig),
    if (pub != null) 'pub': hexEncode(pub!),
  };
}

enum BindVerdict { ok, taken, unbindPending, reclaimMine, reclaimOther, unknown, blocked }

class Precheck {
  const Precheck(this.verdict, {this.cmd});
  final BindVerdict verdict;

  /// 背夹还留着上一位主人的绑定时，签发方顺手给的解绑命令。
  final SignedCmd? cmd;
}

/// 谁来签绑定、解绑、换手机的命令。云端的实现在 pn_brain，没有云端时用 [LocalIssuer]。
/// 办不成抛 [BindError]，连不上网用 [BindError.netDown]。
abstract interface class Issuer {
  /// 绑定前先问。[DevInfo.auth] 给它判断真伪，[DevInfo.ended] 是上一次绑定结束的证明。
  Future<Precheck> precheck(DevInfo info);
  Future<SignedCmd> bindToken(DevInfo info, {required String phoneId});

  /// 背夹认了。[proof] 是它用设备密钥算的证明。绑定、换手机、换密钥都用它。
  Future<void> bindConfirm({
    required String deviceId,
    required Uint8List bindId,
    required Uint8List proof,
    required String fw,
  });

  /// [bindId] 是手机记着的当前绑定。
  Future<SignedCmd> unbind(String deviceId, Uint8List bindId);
  Future<void> unbindAck(String deviceId, {required Uint8List cmdId, required Uint8List proof});

  /// [typ]：[SignTyp.swap] 或 [SignTyp.rekey]。
  Future<SignedCmd> renew(DevInfo info, {required int typ, required String phoneId});
  Future<void> endReport(String deviceId, EndedProof ended);
}

/// 手机自己当签发方。没有防抢绑，也验不了背夹的证明（手里没有设备密钥）。
/// 背夹要打开 `CONFIG_PN_ALLOW_LOCAL_ISSUER` 才认；给别人用的版本必须关掉。
class LocalIssuer implements Issuer {
  /// [acctMask] 显示在背夹的「设备与账号」里。
  LocalIssuer(this.key, {required this.acctMask, DateTime Function()? now}) : _now = now ?? DateTime.now;

  /// 私钥由调用方存进密钥库。丢了就解不了绑，只能恢复出厂。
  final P256KeyPair key;
  final String acctMask;
  final DateTime Function() _now;

  int get _iat => _now().millisecondsSinceEpoch ~/ 1000;
  SignedCmd _sign(Uint8List b, {Uint8List? pub}) => SignedCmd(b, key.sign(b), pub: pub);

  @override
  Future<Precheck> precheck(DevInfo info) async {
    if (!info.localIssuer) throw const BindError(BindError.noLocal);
    return const Precheck(BindVerdict.ok);
  }

  @override
  Future<SignedCmd> bindToken(DevInfo info, {required String phoneId}) async => _sign(
    SignBytes.token(
      kid: Kid.local,
      deviceId: info.deviceId,
      bindId: randomBytes(16),
      accountTag: sha256(key.publicKey).sublist(0, 8),
      chal: info.chal,
      iat: _iat,
      acctMask: acctMask,
    ),
    pub: key.publicKey,
  );

  @override
  Future<SignedCmd> unbind(String deviceId, Uint8List bindId) async => _sign(
    SignBytes.unbind(kid: Kid.local, deviceId: deviceId, bindId: bindId, cmdId: randomBytes(16), iat: _iat),
  );

  @override
  Future<SignedCmd> renew(DevInfo info, {required int typ, required String phoneId}) async => _sign(
    SignBytes.renew(
      typ: typ,
      kid: Kid.local,
      deviceId: info.deviceId,
      bindId: info.bindId ?? (throw const BindError('NOT_BOUND')),
      chal: info.chal,
      newBindId: randomBytes(16),
      iat: _iat,
    ),
  );

  @override
  Future<void> bindConfirm({
    required String deviceId,
    required Uint8List bindId,
    required Uint8List proof,
    required String fw,
  }) async {}
  @override
  Future<void> unbindAck(String deviceId, {required Uint8List cmdId, required Uint8List proof}) async {}
  @override
  Future<void> endReport(String deviceId, EndedProof ended) async {}
}

/// 手机这边的绑定记录。[bindKey] 是会话密钥，只能存进密钥库，不进日志。
class BindRecord {
  const BindRecord({
    required this.deviceId,
    required this.bindId,
    required this.bindKey,
    this.proof,
    this.committed = false,
  });

  factory BindRecord.fromJson(Map<String, dynamic> j) => BindRecord(
    deviceId: j['device_id'] as String,
    bindId: hexDecode(j['bind_id'] as String),
    bindKey: hexDecode(j['bind_key'] as String),
    proof: hexTryDecode(j['proof'], length: 32),
    committed: j['committed'] == true,
  );

  final String deviceId;
  final Uint8List bindId, bindKey;

  /// 背夹的绑定证明。签发方登记时要用，没登记成就先留着。
  final Uint8List? proof;

  /// 背夹那边已经算数。false = 写过去了、还没最后确认，下次连上接着办。
  final bool committed;

  BindRecord _with({Uint8List? proof, bool? committed}) => BindRecord(
    deviceId: deviceId,
    bindId: bindId,
    bindKey: bindKey,
    proof: proof ?? this.proof,
    committed: committed ?? this.committed,
  );

  Map<String, dynamic> toJson() => {
    'device_id': deviceId,
    'bind_id': hexEncode(bindId),
    'bind_key': hexEncode(bindKey),
    if (proof != null) 'proof': hexEncode(proof!),
    'committed': committed,
  };

  @override
  String toString() => 'BindRecord($deviceId${committed ? '' : ' 待提交'})';
}

/// 一次绑定动作。失败一律抛 [BindError]，背夹那边留下的半截由它自己 10 分钟后清掉。
class BindFlow {
  BindFlow({
    required this.client,
    required this.issuer,
    required this.phoneId,
    required this.phoneName,
    required this.save,
    this.onStep,
    this.onNumber,
  });

  final ClipClient client;
  final Issuer issuer;

  /// 这台手机的编号，App 装好时生成，固定不变。
  final String phoneId;
  final String phoneName;

  /// 把记录存好再返回。写给背夹之前先存一次：万一背夹存好了、回话丢了，靠它认得出来。
  /// 失败时不用删，下次绑定会盖掉。
  final Future<void> Function(BindRecord rec) save;
  final void Function(BindStep step)? onStep;

  /// 六位数出来了，提示用户和背夹上的比对。手机系统自己弹窗时不会调。
  final void Function(int code)? onNumber;

  BindStep _step = BindStep.info;
  void _at(BindStep s) {
    _step = s;
    onStep?.call(s);
  }

  /// 首次绑定。[unfinished]：上次存下的、`committed` 为 false 的记录，对得上就接着办完，不用重新配对码。
  Future<BindRecord> bind({BindRecord? unfinished}) => _run(() async {
    final info = await _info();
    if (unfinished != null && unfinished.proof != null && _same(info, unfinished)) {
      return _commit(unfinished, info);
    }
    _at(BindStep.check);
    final pre = await issuer.precheck(info);
    switch (pre.verdict) {
      case BindVerdict.ok || BindVerdict.reclaimMine:
        break;
      case BindVerdict.unbindPending:
        if (info.st != EBindSt.unbound) {
          if (pre.cmd == null) throw const BindError(BindError.taken);
          await _relay(pre.cmd!);
          throw const BindError(BindError.cleaning);
        }
      case BindVerdict.taken:
        throw const BindError(BindError.taken);
      case BindVerdict.reclaimOther:
        throw const BindError('RECLAIM_OTHER');
      case BindVerdict.unknown:
        throw const BindError('UNKNOWN_DEVICE');
      case BindVerdict.blocked:
        throw const BindError('BLOCKED');
    }
    if (info.st == EBindSt.bound) throw const BindError('BUSY_BOUND');
    if (info.st == EBindSt.unbinding) throw const BindError(BindError.cleaning);
    // 先领令牌再配对：领不到就别让用户白白比对一次数字
    _at(BindStep.token);
    final tok = await issuer.bindToken(info, phoneId: phoneId);
    final bindId = _expect(tok, SignTyp.token, info.deviceId).bindId!;
    await _pair();
    _at(BindStep.write);
    final rec = BindRecord(deviceId: info.deviceId, bindId: bindId, bindKey: randomBytes(32));
    await save(rec);
    final evt = await _write(Chan.bindReq, {...tok.toJson(), ..._phone(rec)}, 'bind');
    final held = rec._with(proof: _proofOf(evt, rec));
    await save(held);
    return _commit(held, info);
  });

  /// 换手机，或这台手机在系统里忘了背夹：背夹保留内容，只换手机和会话密钥。
  Future<BindRecord> swap({BindRecord? unfinished}) => _renew(SignTyp.swap, 'swap', unfinished);

  /// 换会话密钥。撤回「待解绑」时用，旧的解绑命令会跟着失效。
  Future<BindRecord> rekey({BindRecord? unfinished}) => _renew(SignTyp.rekey, 'rekey', unfinished);

  Future<BindRecord> _renew(int typ, String op, BindRecord? unfinished) => _run(() async {
    final info = await _info();
    // 背夹已经存好了，只是上次没听到回话
    if (unfinished != null && _same(info, unfinished)) return _settled(unfinished, info);
    if (info.st != EBindSt.bound) throw const BindError('NOT_BOUND');
    _at(BindStep.token);
    final cmd = await issuer.renew(info, typ: typ, phoneId: phoneId);
    final nb = _expect(cmd, typ, info.deviceId).newBindId!;
    // 先写命令：背夹验过签名才打开 60 秒窗口，窗口外它拒绝配对
    await _write(Chan.signedCmd, cmd.toJson(), op);
    await _pair();
    _at(BindStep.write);
    final rec = BindRecord(deviceId: info.deviceId, bindId: nb, bindKey: randomBytes(32));
    await save(rec);
    final evt = await _write(Chan.bindReq, {..._phone(rec), 'nb': hexEncode(nb)}, op);
    return _settled(rec._with(proof: _proofOf(evt, rec)), info);
  });

  /// 背夹在身边时解绑。背夹回了证明才开始清，清完会断开。
  Future<void> unbind(BindRecord rec) => _run(() async {
    _at(BindStep.token);
    final cmd = await issuer.unbind(rec.deviceId, rec.bindId);
    await _relay(cmd);
    _at(BindStep.done);
  });

  /// 转交一条签发方给的解绑命令。对账发现背夹该清掉时用，不要求这台手机是主人。
  Future<void> relayUnbind(SignedCmd cmd) => _run(() => _relay(cmd));

  Future<void> _relay(SignedCmd cmd) async {
    _at(BindStep.write);
    final BindEvt evt;
    try {
      evt = await _write(Chan.signedCmd, cmd.toJson(), 'unbind');
    } on ClipError catch (e) {
      throw BindError(BindError.unbindNoAck, step: _step, detail: '$e');
    }
    final proof = evt.mac ?? (throw BindError(BindError.unbindNoAck, step: _step, detail: '没带证明'));
    _at(BindStep.confirm);
    await issuer.unbindAck(cmd.content.deviceId, cmdId: cmd.content.cmdId!, proof: proof);
  }

  Future<BindRecord> _commit(BindRecord rec, DevInfo info) async {
    _at(BindStep.confirm);
    await issuer.bindConfirm(deviceId: rec.deviceId, bindId: rec.bindId, proof: rec.proof!, fw: info.fw);
    if (info.st != EBindSt.bound) {
      await _pair();
      _at(BindStep.commit);
      await _write(Chan.bindReq, {'commit': hexEncode(rec.bindId)}, 'commit');
    }
    return _done(rec);
  }

  /// 换手机、换密钥：背夹存好就生效。先把记录落盘，签发方登记失败也不至于丢了钥匙。
  Future<BindRecord> _settled(BindRecord rec, DevInfo info) async {
    final held = rec._with(committed: true);
    await save(held);
    _at(BindStep.confirm);
    // 回话丢了就没有证明，登记交给下次连上时的对账
    if (held.proof case final Uint8List p) {
      await issuer.bindConfirm(deviceId: held.deviceId, bindId: held.bindId, proof: p, fw: info.fw);
    }
    _at(BindStep.done);
    return held;
  }

  Future<BindRecord> _done(BindRecord rec) async {
    final r = rec._with(committed: true);
    await save(r);
    _at(BindStep.done);
    return r;
  }

  /* ---------------- 小步骤 ---------------- */

  Future<DevInfo> _info() {
    _at(BindStep.info);
    return client.readDevInfo();
  }

  bool _same(DevInfo info, BindRecord r) =>
      info.deviceId == r.deviceId && info.bindId != null && bytesEqual(info.bindId!, r.bindId);

  Map<String, Object?> _phone(BindRecord r) => {'k': hexEncode(r.bindKey), 'pid': phoneId, 'pn': phoneName};

  Future<void> _pair() async {
    if (client.link.state.encrypted) return;
    _at(BindStep.pair);
    final link = client.link;
    if (await link.secure(onNumber: onNumber)) return;
    final why = link.state.reason;
    // 手机系统只说「没成」，不说是谁没点
    throw BindError(_codes.contains(why) ? why! : BindError.pairNo, step: _step, detail: why);
  }

  static const Set<String> _codes = {'USER_NO', 'PAIR_TIMEOUT', 'BUSY_BOUND', 'NOT_BOUND', 'LOW_BATT'};

  SignedContent _expect(SignedCmd cmd, int typ, String deviceId) {
    final c = cmd.content;
    if (c.typ != typ || c.deviceId != deviceId) {
      throw BindError('SIG_BAD', step: _step, detail: '签发方给错了：typ ${c.typ}');
    }
    return c;
  }

  Future<BindEvt> _write(int chan, Map<String, Object?> body, String op) async {
    final evt = await client.bindWrite(chan, body, op: op);
    if (!evt.ok) throw BindError(evt.code, step: _step);
    return evt;
  }

  Uint8List _proofOf(BindEvt evt, BindRecord rec) {
    final mac = evt.mac, bid = evt.bindId;
    if (mac == null || bid == null || !bytesEqual(bid, rec.bindId)) {
      throw BindError(BindError.noReply, step: _step, detail: 'bind_evt 缺 bid 或 mac');
    }
    return mac;
  }

  Future<T> _run<T>(Future<T> Function() f) async {
    try {
      return await f();
    } on BindError catch (e) {
      if (e.step != null) rethrow;
      throw BindError(e.code, step: _step, text: e.text, detail: e.detail);
    } on ClipError catch (e) {
      throw BindError(
        e.kind == ClipErrKind.closed ? _lost(e.detail) : BindError.noReply,
        step: _step,
        detail: '$e',
      );
    } on LinkClosed catch (e) {
      throw BindError(_lost(e.reason), step: _step, detail: e.reason);
    }
  }

  /// 蓝牙线路用 `stale_bond` 表示手机里的旧配对和背夹对不上。
  static String _lost(String? reason) => reason == 'stale_bond' ? BindError.staleBond : BindError.linkLost;
}

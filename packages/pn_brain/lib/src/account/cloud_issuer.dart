/// 云端签：一个方法对一个接口，路径和字段照 cloud/docs/接口.md 第 3 节。
///
/// 手机编号一律用登录时报的那个，不用 link 传进来的：云端拿它认「现在配对的是哪部手机」，
/// 两处不一样的话，名下设备那一栏就没有手机名。传进来的那个只有背夹自己记着看。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import 'book.dart';
import 'consts.dart';
import 'errors.dart';
import 'outbox.dart';
import 'session.dart';

String devicePath(String deviceId, String what) => '/v1/devices/$deviceId/$what';

/// 云端给的 `{"t":…, "s":…}`。样子不对返回 null。
SignedCmd? readCmd(Object? j) => j is Map<String, dynamic> ? _signed(j['t'], j['s']) : null;

SignedCmd? _signed(Object? t, Object? s) {
  final bytes = hexTryDecode(t), sig = hexTryDecode(s, length: 64);
  return bytes == null || sig == null || SignedContent.parse(bytes) == null ? null : SignedCmd(bytes, sig);
}

/// 背夹已经换到别的手机上用了。这部手机不用、也不许再叫它解绑，自己忘掉它就行。
const String kMoved = 'MOVED';

/// 云端给的东西对不上这台背夹。背夹也会验，这里先挡住，免得白白配一次对。
const BindError _odd = BindError('CLOUD_FAIL', text: '云端回的内容对不上，过一会儿再试。一直这样就把 App 更新到最新。');

class CloudIssuer implements Issuer {
  CloudIssuer(this._book, this._net, this._box);
  final Book _book;
  final Session _net;
  final Outbox _box;

  /// 云端已经要求解绑、正等着转交给背夹的命令。只在叫 link 解绑的那一会儿有。
  SignedCmd? relay;

  Future<Map<String, dynamic>> _ask(String dev, String what, Map<String, Object?> body) async {
    // 编号是背夹报的，要拼进地址
    if (!deviceIdOk(dev)) throw const BindError('UNKNOWN_DEVICE');
    try {
      return await _net.call('POST', devicePath(dev, what), body: body, again: true);
    } on CloudFail catch (e) {
      throw bindOf(e);
    }
  }

  static String? _bid(DevInfo i) => i.bindId == null ? null : hexEncode(i.bindId!);

  static const Map<Object?, BindVerdict> _verdicts = {
    'ok': BindVerdict.ok,
    'taken': BindVerdict.taken,
    'unbind_pending': BindVerdict.unbindPending,
    'reclaim_mine': BindVerdict.reclaimMine,
    'reclaim_other': BindVerdict.reclaimOther,
    'unknown': BindVerdict.unknown,
    'blocked': BindVerdict.blocked,
  };

  @override
  Future<Precheck> precheck(DevInfo info) async {
    final e = info.ended;
    final j = await _ask(info.deviceId, 'precheck', {
      'challenge': hexEncode(info.chal),
      'auth': hexEncode(info.auth),
      'st': info.st.wire,
      'bind_id': ?_bid(info),
      if (e != null && e.why != EEndedWhy.none) 'ended': e.toJson(),
    });
    return Precheck(_verdicts[j['verdict']] ?? (throw _odd), cmd: readCmd(j['cmd']));
  }

  @override
  Future<SignedCmd> bindToken(DevInfo info, {required String phoneId}) async {
    final j = await _ask(info.deviceId, 'bind-token', {
      'challenge': hexEncode(info.chal),
      'phone_id': await _book.phone(),
    });
    final t = _signed(j['token'], j['sig']), c = t?.content;
    if (t == null ||
        c!.typ != SignTyp.token ||
        c.deviceId != info.deviceId ||
        !bytesEqual(c.chal!, info.chal)) {
      throw _odd;
    }
    return t;
  }

  @override
  Future<void> bindConfirm({
    required String deviceId,
    required Uint8List bindId,
    required Uint8List proof,
    required String fw,
  }) async {
    final me = _net.login, bid = hexEncode(bindId);
    if (me == null) throw const BindError(BindError.netDown);
    final body = {'bind_id': bid, 'mac': hexEncode(proof), 'fw': cut(fw, kVerMax)};
    if (_book.renewed?.bid == bid) {
      // 换手机、重新配对：背夹已经换过来了，退不回去。登记没说成也算办成了，存着以后补。
      try {
        await [
          _held(deviceId, bid, me),
          _box.add(devicePath(deviceId, 'bind-confirm'), body, account: me.account),
        ].wait;
      } on Object {
        // 手机没存下也算换好了。云端晚一步知道而已：下次心跳、解绑都会对上（接口.md 第 3 节）
      }
      return;
    }
    // 第一次添加：背夹还在等我们说「提交」。云端没登记上就不能提交，不然背夹绑着、云端不认，以后解绑都办不了。
    try {
      await _ask(deviceId, 'bind-confirm', body);
    } on BindError catch (e) {
      // 说不准的都算没网：link 会把这份留着，连上网接着办，背夹那边等 10 分钟
      throw const {BindError.noLocal, CloudFail.rate, 'CLOUD_FAIL'}.contains(e.code)
          ? BindError(BindError.netDown, detail: e.detail)
          : e;
    }
    await _held(deviceId, bid, me);
  }

  Future<void> _held(String dev, String bid, Login me) => _book.change(() {
    _book
      ..renewed = null
      ..held = Held(dev: dev, bid: bid, by: AccountMode.cloud, signer: me.account, who: me.who);
  });

  /// 名下的背夹，云端现在怎么记的。
  Future<List<CloudDevice>> devices() async {
    final l = (await _net.call('GET', '/v1/me/devices', again: true))['devices'];
    if (l is! List) throw const CloudFail(CloudFail.odd);
    return [for (final d in l.take(kDevicesMax)) ?CloudDevice.read(d)];
  }

  @override
  Future<SignedCmd> unbind(String deviceId, Uint8List bindId) async {
    final bid = hexEncode(bindId);
    // 背夹身上现在是哪个编号，link 说的最准：换手机换成了、登记那一步丢了时，这里记的会差一个
    if (_book.held case final h? when h.dev == deviceId && h.bid != bid) {
      await _book.change(() => _book.held = h.at(bid));
    }
    if (relay case final c?) {
      // 只转交这一条。对不上就算了，不能因此去要一条新的：用户没有在这里点过解绑
      if (c.content.deviceId == deviceId && hexEncode(c.content.bindId!) == bid) return c;
      throw const BindError('NOT_BOUND');
    }
    if (!deviceIdOk(deviceId)) throw const BindError('UNKNOWN_DEVICE');
    final Map<String, dynamic> j;
    try {
      await _stillHere(deviceId);
      j = await _net.call('POST', devicePath(deviceId, 'unbind'), body: {'bind_id': bid}, again: true);
    } on CloudFail catch (e) {
      // 云端可能已经记下了，那样背夹下次连上就会清空，得让用户知道
      if (e.unsure) {
        throw const BindError('CLOUD_FAIL', text: '云端没有回音，这次解绑可能已经记下了。过一会儿再点一次「解绑」。背夹上要留的录音，先传到手机。');
      }
      throw switch (e.code) {
        CloudFail.notOwner => BindError(CloudFail.notOwner, text: _notMine(deviceId)),
        'NOT_BOUND' => const BindError('NOT_BOUND', text: '云端记着这台背夹恢复过出厂，不用解绑了。让它靠近手机，会问你是不是本人操作的。'),
        _ => bindOf(e),
      };
    }
    final cmd = readCmd(j['cmd']), c = cmd?.content;
    if (cmd == null || c!.typ != SignTyp.unbind || c.deviceId != deviceId || !bytesEqual(c.bindId!, bindId)) {
      throw _odd;
    }
    return cmd;
  }

  String _notMine(String dev) {
    final h = _book.held;
    final who = h != null && h.dev == dev && h.signer != _net.login?.account ? h.who : '';
    return who.isEmpty
        ? '云端没有这台背夹的绑定，解不了。要清干净，就在背夹的「设置 › 设备与账号」里恢复出厂，背夹上的录音会一起清掉。'
        : '这台背夹绑在 $who 名下。换这个号登录，再来解绑。';
  }

  /// 背夹可能已经换到另一部手机上用了。这时在旧手机上点解绑，云端会照办，把正在用的背夹清空，录音也没了。
  /// 所以先问清楚它现在跟着谁。
  Future<void> _stillHere(String deviceId) async {
    final List<CloudDevice> all;
    try {
      all = await devices();
    } on CloudFail catch (e) {
      // 只是问一声，没办成什么
      throw CloudFail(e.code, wait: e.wait);
    }
    final me = await _book.phone();
    for (final d in all) {
      if (d.id != deviceId || d.state != CloudDevice.bound || d.phoneId == me) continue;
      final where = d.phone.isEmpty ? '另一部手机' : '「${d.phone}」';
      throw BindError(kMoved, text: '这台背夹已经换到$where上用了，要解绑去那部手机上点。想在这部手机上办，先点「换到这台手机」。');
    }
  }

  @override
  Future<SignedCmd> renew(DevInfo info, {required int typ, required String phoneId}) async {
    final j = await _ask(info.deviceId, 'swap', {
      'challenge': hexEncode(info.chal),
      'phone_id': await _book.phone(),
      'op': typ == SignTyp.rekey ? 'rekey' : 'swap',
      'bind_id': ?_bid(info),
    });
    final cmd = readCmd(j['cmd']), c = cmd?.content;
    if (cmd == null || c!.typ != typ || c.deviceId != info.deviceId || !bytesEqual(c.chal!, info.chal)) {
      throw _odd;
    }
    // 背夹收下就换了，回话可能听不到，所以给它之前先记下
    await _book.change(() => _book.renewed = (dev: info.deviceId, bid: hexEncode(c.newBindId!)));
    return cmd;
  }

  @override
  Future<void> unbindAck(String deviceId, {required Uint8List cmdId, required Uint8List proof}) =>
      _report(deviceId, 'unbind-ack', {'cmd_id': hexEncode(cmdId), 'mac': hexEncode(proof)});

  @override
  Future<void> endReport(String deviceId, EndedProof ended) async {
    if (ended.why != EEndedWhy.none) await _report(deviceId, 'end-report', ended.toJson());
  }

  /// 这两样是背夹给的证明，谁登录着都能说（接口.md 第 3 节）。
  Future<void> _report(String dev, String what, Map<String, Object?> body) async {
    if (deviceIdOk(dev)) await _box.add(devicePath(dev, what), body);
  }
}

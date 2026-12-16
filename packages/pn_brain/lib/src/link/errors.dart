/// 协议包、线路、绑定抛的错，换成给用户看的一句话和埋点里的原因码。
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../live.dart';

/// 协议包的话不带句号，界面上要成句。
String sentence(String s) => s.isEmpty || RegExp(r'[。！？]$').hasMatch(s) ? s : '$s。';

BrainError brainOf(ClipError e) => BrainError(
  sentence(e.userText),
  fix: switch (e.code) {
    ClipError.linkLost || ClipErr.noSession || ClipError.badClip => Fix.connect,
    ClipErr.timeout || ClipErr.busy || ClipErr.io || ClipErr.internal || ClipErr.badHash => Fix.retry,
    ClipErr.badJson || ClipErr.badOp || ClipErr.badField || ClipError.badReply => Fix.upgrade,
    ClipErr.needScreen => Fix.onClip,
    _ => Fix.none,
  },
  code: e.code,
  // 断线也一样说不准：请求可能已经送到，只是应答没回来。
  maybeDone: e.kind == ClipErrKind.timeout || e.kind == ClipErrKind.closed,
);

/// 连接、核对身份时的任何失败，归成埋点的 ble 原因码（protocol/events.json 的 codes.ble）。
int bleWhy(Object e) {
  final r = switch (e) {
    final LinkClosed x => x.reason ?? '',
    final ClipError x when x.kind == ClipErrKind.closed => x.detail ?? '',
    final ClipError x when x.kind == ClipErrKind.timeout => 'timeout',
    _ => '$e',
  };
  if (r.startsWith('lost') || r == 'closed') return TraceWhy.bleLost;
  return switch (r) {
    'radio_off' => TraceWhy.bleOff,
    'unauthorized' => TraceWhy.bleDenied,
    'timeout' || 'stuck' => TraceWhy.bleTimeout,
    'stale_bond' => TraceWhy.bleNoBond,
    'not_clip' => TraceWhy.bleNoService,
    _ when e is ClipError => TraceWhy.bleLost,
    _ => TraceWhy.bleRefused,
  };
}

/// 系统给的断开原因是 `lost:19` 这样的，取出那个数字。
int? lostCode(String? reason) => int.tryParse(RegExp(r'^lost:(\d+)$').firstMatch(reason ?? '')?[1] ?? '');

/// 绑定错误码 → 埋点的 bind 原因码。1–9 对应 docs/02 §5.4，10、11 是手机自己判的；别的没有号，留空。
int? bindWhy(String code) => const {
  'TOKEN_EXPIRED': TraceWhy.bindTokenExpired,
  'TOKEN_REPLAY': TraceWhy.bindTokenReplay,
  'SIG_BAD': TraceWhy.bindSigBad,
  'BUSY_BOUND': TraceWhy.bindBusyBound,
  'LOW_BATT': TraceWhy.bindLowBatt,
  'NOT_BOUND': TraceWhy.bindNotBound,
  'STORE_FAIL': TraceWhy.bindStoreFail,
  'USER_NO': TraceWhy.bindUserNo,
  'PAIR_TIMEOUT': TraceWhy.bindPairTimeout,
  BindError.noReply: TraceWhy.bindNoReply,
  BindError.linkLost: TraceWhy.bindLinkLost,
  BindError.staleBond: TraceWhy.bindLinkLost,
}[code];

/// 绑定失败：哪一种、怎么说、按钮做什么。每一种都要说清下一步。
BindProgress bindFailed(BindError e, {String? deviceId}) {
  final (fail, text, fix) = switch (e.code) {
    BindError.netDown => (BindFail.net, '手机连不上网，绑定要联网一次。连上网再添加。', Fix.retry),
    BindError.taken => (BindFail.taken, '这台背夹绑在别的账号上。要先由原账号在 App 里解绑，你才能添加。', Fix.none),
    'BUSY_BOUND' => (BindFail.taken, '这台背夹绑在别的手机上。先在那部手机上解绑，或在背夹上恢复出厂，再来添加。', Fix.none),
    'NOT_OWNER' => (BindFail.taken, '这台背夹不在你的账号名下。换成原来的账号登录，再试一次。', Fix.none),
    'RECLAIM_OTHER' => (BindFail.waitClaim, '还不能添加，这台背夹还登记在原来的账号下。请原来的主人在 App 里选「释放给别人」。', Fix.none),
    'UNKNOWN_DEVICE' => (BindFail.unknownDevice, '这台设备没有登记，可能不是正品。把设备 ID 发给客服问一下。', Fix.none),
    'BLOCKED' => (BindFail.unknownDevice, '这台背夹被停用了，请联系客服。', Fix.none),
    'TOKEN_EXPIRED' || 'TOKEN_REPLAY' => (BindFail.expired, '这次添加超时了，再点一次「添加设备」。', Fix.retry),
    'SIG_BAD' => (BindFail.badSign, '背夹没认出这次绑定。把 App 更新到最新再试。', Fix.upgrade),
    'PAIR_TIMEOUT' => (BindFail.pairTimeout, '配对超时了。再试一次，出现六位数以后 30 秒内在两边都确认。', Fix.retry),
    'USER_NO' => (BindFail.codeMismatch, '配对码不一致，已取消。可能连到了别人的背夹，请靠近再试一次。', Fix.retry),
    BindError.pairNo => (BindFail.pairRejected, '没有配对成功。看清两边的六位数一样，再试一次。', Fix.retry),
    BindError.linkLost => (BindFail.linkLost, '背夹断开了，靠近一点再试。', Fix.retry),
    BindError.noReply => (BindFail.linkLost, '背夹没回应，靠近一点再试。', Fix.retry),
    BindError.staleBond => (
      BindFail.staleBond,
      '手机里还留着这台背夹的旧配对。先在手机的「设置 › 蓝牙」里找到 PISEN 背夹，点「忽略此设备」，再来添加。',
      Fix.open,
    ),
    'LOW_BATT' => (BindFail.lowBatt, '背夹电量太低，先充一会儿再添加。', Fix.retry),
    BindError.noLocal => (BindFail.other, '这台背夹要先登录账号才能绑定。去「账号」里登录，再来添加。', Fix.configure),
    _ => (BindFail.other, sentence(e.userText), Fix.retry),
  };
  // 签发方自己带了说法的，比我们的笼统说法准。
  return BindProgress(
    BindStage.failed,
    deviceId: deviceId,
    fail: fail,
    text: e.text == null ? text : sentence(e.text!),
    fix: fix,
  );
}

/// 手机这边连都没连上。
BindProgress bindLinkFailed(Object e, {String? deviceId}) {
  final reason = e is LinkClosed ? e.reason : null;
  final (fail, text, fix) = switch (reason) {
    'radio_off' => (BindFail.btOff, '手机蓝牙没开。打开以后再添加一次。', Fix.open),
    'unauthorized' => (BindFail.btDenied, 'PISEN 还没有蓝牙权限。在手机设置里允许以后再添加。', Fix.permission),
    'location_off' => (BindFail.other, '手机的定位服务没开，安卓要开着它才能找到背夹。打开以后再添加一次。', Fix.open),
    'stale_bond' => (
      BindFail.staleBond,
      '手机里还留着这台背夹的旧配对。先在手机的「设置 › 蓝牙」里找到 PISEN 背夹，点「忽略此设备」，再来添加。',
      Fix.open,
    ),
    'not_clip' => (BindFail.unknownDevice, '这不是 PISEN 背夹，或者它的版本太旧。换一台再试。', Fix.retry),
    _ => (BindFail.linkLost, '没连上背夹。让它靠近手机、亮着屏，再试一次。', Fix.retry),
  };
  return BindProgress(BindStage.failed, deviceId: deviceId, fail: fail, text: text, fix: fix);
}

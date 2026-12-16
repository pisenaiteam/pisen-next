/// 演示的升级：查、下、传、验、装、试运行，每一步都有进度；背夹真的会「重启」一下再连回来。
/// 每一步的说法和真的一样（ota/ota.dart）。
library;

import 'dart:async';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../fmt.dart';
import '../live.dart';
import 'world.dart';

const String _kNext = '1.1.0';
const int _kBytes = 13002342;
const String _kNotes =
    '· 会议纪要多了「谁说的」\n'
    '· 录音盘快满时提前一小时提醒\n'
    '· 蓝牙断开后重连更快\n'
    '· 修了名片页偶尔点不开的问题';

/// 低于这个电量又没接电源就不让开始（docs/03 的 Q01）。
const int _kMinBatt = 30;

const String _kNoCloud = '没有云端，查不了新版本。有升级包的话，点「选升级包」直接装。';

/// 真的传一遍要多久、加上重启要多久，算法和真的一样：一秒约 40 KB，重启两分钟。
const Duration _kSendSpan = Duration(seconds: _kBytes ~/ (40 * 1024));
const Duration _kBootSpan = Duration(minutes: 2);

/// 真的会自己等背夹回来接着传；演示里停在这儿，好看见没升成是什么样。
const String _kLost = '背夹断开了，没有传完。背夹现在的版本不受影响，照常能用。把背夹放在手机旁边，再点一次「升级」。';

/* 真实要好几分钟（events.json 的 ota 链），演示里压到几秒。 */
const int _kTicks = 20;
const int _kGetMs = 150;
const int _kSendMs = 300;
const int _kCheckMs = 1200;
const int _kVerifyMs = 1500;
const int _kReadyMs = 1200;
const int _kTrialMs = 2500;

final class DemoOta implements OtaApi {
  DemoOta(this.w) {
    view.value = _rest();
  }

  final DemoWorld w;

  @override
  final Cell<OtaView> view = Cell(const OtaView());

  FwVersions? get _now => w.clip.state?.fw;

  OtaView _v(OtaPhase p, String text, {int pct = 0}) => OtaView(
    phase: p,
    pct: pct,
    now: _now,
    next: p == OtaPhase.upToDate || p == OtaPhase.idle ? '' : _kNext,
    notes: p == OtaPhase.upToDate || p == OtaPhase.idle ? '' : _kNotes,
    text: text,
    bytes: p == OtaPhase.upToDate || p == OtaPhase.idle ? 0 : _kBytes,
  );

  /// 没在升级时该显示什么。
  OtaView _rest() {
    if (!w.clip.bound) return _v(OtaPhase.idle, '还没有背夹。绑好以后在这里升级。');
    if (!w.account.view.value.signedIn) return _v(OtaPhase.idle, _kNoCloud);
    if (_now?.p4 == _kNext) return _v(OtaPhase.upToDate, '已经是最新的了。');
    return _v(
      OtaPhase.available,
      '有新版本 $_kNext。${fmtKb(_kBytes ~/ 1024)}，大约 ${fmtSpan(_kSendSpan + _kBootSpan)}。'
      '传的时候背夹照常能用，最后会自己重启；手机和背夹放近一点，别关 App。',
    );
  }

  bool get _busy => const {
    OtaPhase.checking,
    OtaPhase.downloading,
    OtaPhase.sending,
    OtaPhase.verifying,
    OtaPhase.ready,
    OtaPhase.applying,
    OtaPhase.trial,
  }.contains(view.value.phase);

  /// 绑上、解绑以后重新算一遍。正在升级的不打断，除非背夹已经不是他的了。
  void publish() {
    if (!w.clip.bound) {
      w.cancel(_next);
    } else if (_busy) {
      return;
    }
    view.value = _rest();
  }

  @override
  Future<void> check() async {
    if (_busy) return;
    if (!w.clip.bound) throw const BrainError('还没有背夹。先添加一台，再查新版本。', code: 'no_device');
    // 没有云端不算出错，用升级包文件照样能升。
    if (!w.account.view.value.signedIn) return publish();
    w.needNet();
    view.value = _v(OtaPhase.checking, '正在看有没有新版本。');
    await w.pause(ms(_kCheckMs));
    view.value = _rest();
  }

  @override
  Future<void> useFile(Uint8List pack) async {
    throw const BrainError('演示里不装真的升级包。连上真的背夹再来选。', code: 'demo');
  }

  @override
  Future<void> start() async {
    if (_busy) return;
    if (!w.clip.linked) throw BrainError.noClip;
    if (view.value.phase != OtaPhase.available && view.value.phase != OtaPhase.failed) {
      throw const BrainError('先点「检查新版本」，或者选一个升级包。', code: 'badRequest');
    }
    w.needNet();
    final s = w.clip.state!;
    if (s.batt < _kMinBatt && !s.extPower) {
      throw BrainError('背夹电量只有 ${s.batt}%。接上电源，或者充到 $_kMinBatt% 再升级。', code: ClipErr.lowBatt);
    }
    if (w.records.live.value != null) throw const BrainError('背夹正在录音，录完再升级。', code: ClipErr.recording);
    if (w.calls.busy) throw const BrainError('正在通话，挂断以后再升级。', code: ClipErr.inCall);
    _step(OtaPhase.downloading, (_) => '正在下载升级包。', _kGetMs, 0, () {
      _step(OtaPhase.sending, _sending, _kSendMs, 0, _verify);
    });
  }

  Timer? _next;

  /// 还要多久照真的速度写，界面才看得到这句话平时有多长。
  static String _sending(int at) {
    final rest = _kSendSpan * (_kTicks - at) ~/ _kTicks;
    final left = rest < const Duration(minutes: 1) ? '快好了' : '还要大约 ${fmtSpan(rest)}';
    return '正在传给背夹，$left。手机和背夹放近一点，别关 App。';
  }

  void _step(OtaPhase p, String Function(int at) text, int tick, int at, void Function() done) {
    view.value = _v(p, text(at), pct: at * 100 ~/ _kTicks);
    _next = w.after(ms(tick), () {
      if (p == OtaPhase.sending && !w.clip.linked) {
        view.value = _v(OtaPhase.failed, _kLost, pct: at * 100 ~/ _kTicks);
        return;
      }
      at + 1 >= _kTicks ? done() : _step(p, text, tick, at + 1, done);
    });
  }

  void _verify() {
    view.value = _v(OtaPhase.verifying, '传完了，背夹正在核对。', pct: 100);
    _next = w.after(ms(_kVerifyMs), () {
      view.value = _v(OtaPhase.ready, '升级包都传好了，马上装。', pct: 100);
      _next = w.after(ms(_kReadyMs), () => unawaited(_apply()));
    });
  }

  Future<void> _apply() async {
    if (!w.clip.linked) {
      view.value = _v(OtaPhase.failed, _kLost, pct: 100);
      return;
    }
    view.value = _v(OtaPhase.applying, '背夹正在装新版本，会自己重启一次，大约一分钟。别关机，别拿远。', pct: 100);
    await w.clip.rebootInto(const FwVersions(p4: _kNext, c6: _kNext, res: '13', core: _kNext));
    if (!w.clip.connected || _now?.p4 != _kNext) {
      // 重启的时候用户点了解绑、重新配对。装没装好没看到，不说装好了。
      view.value = _rest();
      return;
    }
    view.value = _v(OtaPhase.trial, '新版本起来了，背夹正在检查自己。', pct: 100);
    await w.pause(ms(_kTrialMs));
    view.value = _v(OtaPhase.done, '升级好了，现在是 $_kNext。', pct: 100);
    w.say('背夹升级好了', '现在是 $_kNext，可以接着用了。', level: Level.ok, route: '/device/firmware');
  }

  @override
  Future<void> cancel() async {
    switch (view.value.phase) {
      case OtaPhase.downloading || OtaPhase.sending:
        w.cancel(_next);
        view.value = _rest();
      case OtaPhase.verifying || OtaPhase.ready || OtaPhase.applying || OtaPhase.trial:
        throw const BrainError('背夹已经在装了，这时停下来反而不好。等它重启完，大约一分钟。', code: 'busy');
      default:
        return;
    }
  }
}

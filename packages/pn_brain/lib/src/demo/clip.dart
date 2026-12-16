/// 演示的背夹：连接、添加、解绑、换手机、设置、Wi-Fi。
/// 添加和解绑的节奏照原型（phone.js 的 phPick、phUnbind、phSwap）。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../host.dart';
import '../ids.dart';
import '../link/errors.dart' show bindFailed, bindLinkFailed;
import '../link/words.dart';
import '../live.dart';
import 'scene.dart';
import 'world.dart';

const String kClipId = 'PSN-4E1A-07C2';
const String _kTail = '4E1A';

/// 原型里的配对码。
const int _kCode = 482913;

/// 真手机上六位数由系统弹窗显示，App 拿不到，所以真的只有这句话；演示没有弹窗，把数字也给出来。
const String _kSame = '看一下手机和背夹上的六位数是不是一样，一样就两边都确认。';

/// 现在这部手机，和换手机的场景里背夹还配着的那部。
const String kPhone = 'iPhone 15 Pro';
const String kOldPhone = 'iPhone 13';

/* 添加：原型 600 毫秒认出正品，1500 毫秒查完主人，再过 500 毫秒出配对码，后面每步 750 毫秒。 */
const int _kScanMs = 1100;
const int _kGenuineMs = 600;
const int _kOwnerMs = 900;
const int _kReadyMs = 500;
const int _kStepMs = 750;

/// 演示里没人按键，两边的确认自己往下走，各留够看清六位数的时间。
const int _kClipOkMs = 1400;
const int _kPhoneOkMs = 1000;

/// 等用户在 iPhone 上点「允许」，演示替他点。
const int _kNotifyMs = 1600;

/// 测试通知从发出到背夹显示出来，原型 2000 毫秒。
const int _kTestMs = 2000;

/* 解绑：手机两步各 600 毫秒，背夹清四样东西各 650 毫秒。 */
const int _kTellMs = 600;
const int _kWipeMs = 4 * 650;

/// 不是我们的码、没人开机时，最多找这么久（api.dart 里写的 30 秒）。
const Duration _kFindByCode = Duration(seconds: 30);

const int _kMaxWifi = 5;

/// WPA 密码最短 8 位，802.11 规定的。
const int _kMinPsk = 8;

/// Wi-Fi 名字最长 32 字节，也是 802.11 规定的。
const int _kSsidBytes = 32;

/// 连一个 Wi-Fi 要多久。真实 2–5 秒，取快的一头。
const int _kJoinMs = 2000;

/// 找一遍附近的 Wi-Fi 要多久，待样机定。
const int _kLookMs = 1800;

/// 开机到能用约 4 秒（events.json 的 boot 链：按键之后几步加起来）。
const Duration _kBoot = Duration(seconds: 4);

final class DemoClip implements ClipApi {
  DemoClip(this.w) {
    _phase = switch (w.scene) {
      DemoScene.empty || DemoScene.newPhone => ClipPhase.none,
      DemoScene.btOff => ClipPhase.btOff,
      DemoScene.btDenied => ClipPhase.btDenied,
      DemoScene.away => ClipPhase.away,
      DemoScene.unpaired => ClipPhase.unpaired,
      DemoScene.wasReset => ClipPhase.wasReset,
      DemoScene.unbinding => ClipPhase.unbinding,
      DemoScene.tooOld => ClipPhase.tooOld,
      _ => ClipPhase.ready,
    };
    if (w.scene.hasClip) {
      settings.value = _set;
      _state = _freshState();
      // 没连着时显示的是上一次的样子，所以时间要旧一些。
      _stateAt = linked ? w.now() : w.now().subtract(kLastSeen);
      _wifi = _homeWifi();
    }
    publish();
  }

  final DemoWorld w;

  ClipPhase _phase = ClipPhase.none;
  PushState? _state;
  DateTime? _stateAt;

  /// 名下那台还配着旧手机，换过来以后就不是了。
  late bool elsewhere = w.scene == DemoScene.newPhone;

  /// 用户说过「不是我操作的」。
  bool _locked = false;
  bool _rebooting = false;

  /// 用户在手机上点了关机。
  bool _turnedOff = false;

  @override
  final Cell<ClipView> view = Cell(const ClipView());

  /// 没绑过时全是空的，和真的一样。
  @override
  final Cell<ClipSettings> settings = Cell(const ClipSettings());

  static const ClipSettings _set = ClipSettings(
    rev: 12,
    bri: 70,
    vol: 60,
    callVol: 70,
    dnd: false,
    night: true,
    nightFrom: 23 * 60,
    nightTo: 7 * 60,
    aod: false,
    autoOff: true,
    offHomeS: 15,
    offPageS: 30,
    reduce: false,
    haptic: true,
    sayReply: true,
    recSync: true,
    caption: true,
    cloudOk: true,
    autoClean: false,
    pushJoin: true,
    pushRide: true,
    pushPrice: true,
    pushTodo: true,
    joinBeforeMin: 5,
    wifiOn: true,
    lang: 'zh',
  );

  WifiView _wifi = const WifiView();
  @override
  final Cell<WifiView> wifi = Cell(const WifiView());

  bool get connected => _phase == ClipPhase.ready;

  /// 蓝牙是通的。版本差太多时也通，只是除了升级什么都不让做（docs/02 第 12 节）。
  bool get linked => connected || _phase == ClipPhase.tooOld;
  bool get bound => _phase != ClipPhase.none;
  ClipPhase get phase => _phase;
  PushState? get state => _state;

  void needClip() {
    if (_phase == ClipPhase.tooOld) {
      throw const BrainError('背夹版本太旧，这件事还办不了。先升级背夹。', fix: Fix.upgrade, code: 'too_old');
    }
    if (!connected) throw BrainError.noClip;
  }

  /* ---------------- 显示 ---------------- */

  PushState _freshState() {
    final low = w.scene == DemoScene.lowBatt;
    final old = w.scene == DemoScene.tooOld;
    return PushState(
      bootId: 41,
      bootWhy: EBootWhy.powerOn,
      upS: 26 * 3600,
      batt: low ? 12 : 76,
      battMv: low ? 3480 : 3920,
      extPower: false,
      low: low,
      temp: 31,
      screen: true,
      net: const WifiNet(st: EWifiSt.up, ssid: 'Office-5G', rssi: -52, ip: '192.168.1.23'),
      fs: const FsInfo(
        st: EFsState.ok,
        total: 0,
        free: 0,
        rec: 0,
        text: 0,
        trash: 0,
        export: 0,
        log: 0,
        freeMin: 0,
        unsynced: 0,
        cleanable: 0,
      ),
      fw: old
          ? const FwVersions(p4: '0.8.0', c6: '0.8.0', res: '8', core: '0.8.0')
          : const FwVersions(p4: '1.0.3', c6: '1.0.3', res: '12', core: '1.0.3'),
      ancs: true,
      timeOk: true,
      revs: const ClipRevs(cal: 31, todo: 58, set: 12, badge: 4, call: 9),
      pending: 0,
    );
  }

  WifiView _homeWifi() => WifiView(
    net: _state?.net,
    saved: const [
      WifiAp(ssid: 'Office-5G', rssi: -52, lock: true, saved: true, up: true),
      WifiAp(ssid: 'Home-5G', lock: true, saved: true),
    ],
  );

  /// 每种状态怎么说、按钮干什么，直接用真模块那张表（link/words.dart），不另写一份。
  Facts get _facts => Facts(
    bound: !const {ClipPhase.none, ClipPhase.wasReset, ClipPhase.unbinding}.contains(_phase),
    unbinding: _phase == ClipPhase.unbinding,
    reset: _phase == ClipPhase.wasReset,
    locked: _locked,
    radio: switch (_phase) {
      ClipPhase.btOff => RadioState.off,
      ClipPhase.btDenied => RadioState.unauthorized,
      _ => RadioState.on,
    },
    wire: switch (_phase) {
      ClipPhase.connecting => Wire.connecting,
      ClipPhase.checking => Wire.checking,
      ClipPhase.ready => Wire.ready,
      ClipPhase.tooOld => Wire.old,
      _ => Wire.away,
    },
    stuck: _phase == ClipPhase.unpaired ? Stuck.bond : Stuck.none,
    rebooting: _rebooting,
    turnedOff: _turnedOff,
    cloud: w.account.view.value.signedIn,
    ancs: _state?.ancs ?? false,
    acct: w.account.bindText,
    phone: kPhone,
    state: _state,
  );

  void publish() {
    final f = _facts;
    final (title, hint, fix) = f.words;
    view.value = ClipView(
      phase: f.phase,
      deviceId: bound ? kClipId : null,
      // 每个场景都写着「演示」，别让人把假数据当真。
      title: '演示 · $title',
      hint: hint,
      fix: fix,
      state: _state,
      stateAt: _stateAt,
      line: linked ? LineKind.ble : null,
      account: f.accountLayer,
      pairing: f.pairingLayer,
      notify: f.notifyLayer,
      strangers: w.scene == DemoScene.lowBatt ? 2 : 0,
    );
    wifi.value = _wifi;
  }

  /// 换掉整机状态里的几项。
  void patch(PushState Function(PushState s) f) {
    final s = _state;
    if (s == null) return;
    _state = f(s);
    if (connected) _stateAt = w.now();
    publish();
  }

  /// [PushState.copyWith] 清不掉「正在录的那场」，要重新拼一份。
  void setRecording(String? id) => patch((s) {
    final j = s.toJson()..remove('rec');
    if (id != null) j['rec'] = id;
    return PushState.fromJson(j);
  });

  void _go(ClipPhase p) {
    final was = connected;
    _phase = p;
    if (connected) {
      _rebooting = _turnedOff = false;
      _stateAt = w.now();
    }
    publish();
    w.account.publish();
    w.calls.publish();
    w.ota.publish();
    if (connected == was) return;
    w.records.recheck();
    if (connected) {
      // 没连着时改过开关的，还有连到一半断开的，连上以后照现在的开关重新来。
      if (_wifiLate || _wifi.net?.st == EWifiSt.connecting) _switchWifi(settings.value.wifiOn != false);
      w.todos.flush();
      w.files.publish();
    }
  }

  /* ---------------- 添加 ---------------- */

  /// 自己那台。还配着旧手机时，它不在配对模式，写着「已绑定」。
  ClipAdv _adv() => ClipAdv(
    remoteId: 'demo-$_kTail',
    name: 'PISEN $_kTail',
    proto: 1,
    pairing: !elsewhere,
    bound: elsewhere,
    hasEnded: false,
    lowBatt: false,
    tail: _kTail,
    rssi: -48,
  );

  /// 旁边还有一台别人的，点了会看到「没法添加」。
  static const ClipAdv _taken = ClipAdv(
    remoteId: 'demo-7B30',
    name: 'PISEN 7B30',
    proto: 1,
    pairing: false,
    bound: true,
    hasEnded: false,
    lowBatt: false,
    tail: '7B30',
    rssi: -71,
  );

  bool get _canFind => !bound && w.scene != DemoScene.btOff && w.scene != DemoScene.btDenied;

  @override
  Stream<List<ClipAdv>> scan() => w.flow((f) {
    // 绑过的背夹不会进配对模式，所以已经有背夹时什么都找不到。
    f.then(ms(_kScanMs), () => f.add(_canFind ? [_adv()] : const []));
    f.then(ms(_kScanMs), () => f.add(_canFind ? [_adv(), _taken] : const []));
  });

  @override
  Future<ClipAdv?> findByCode(String qr) async {
    final m = RegExp(r'PSN-([0-9A-F]{4})-[0-9A-F]{4}$', caseSensitive: false).firstMatch(qr.trim());
    if (m == null) throw const BrainError('这不是 PISEN 背夹上的码。扫背夹屏幕或包装盒上的那一个。', code: 'bad_qr');
    final here = _canFind && m.group(1)!.toUpperCase() == _kTail;
    await w.pause(here ? ms(_kScanMs) : _kFindByCode);
    return here ? _adv() : null;
  }

  static void _fail(DemoFlow<BindProgress> f, String text, [Fix fix = Fix.none]) =>
      f.end(BindProgress(BindStage.failed, fail: BindFail.other, text: text, fix: fix));

  static void _failed(DemoFlow<BindProgress> f, String code) => f.end(bindFailed(BindError(code)));

  /// 蓝牙用不了时，这几件事一步都走不了。
  bool _noBluetooth(DemoFlow<BindProgress> f) {
    final why = switch (_phase) {
      ClipPhase.btOff => 'radio_off',
      ClipPhase.btDenied => 'unauthorized',
      _ => null,
    };
    if (why != null) f.end(bindLinkFailed(LinkClosed(why)));
    return why != null;
  }

  @override
  Stream<BindProgress> bind(ClipAdv adv) => w.flow((f) {
    if (_noBluetooth(f)) return;
    final mine = adv.tail == _kTail;
    if (bound && !mine) return _fail(f, '这部手机已经绑着一台背夹了。先把原来那台解绑，再添加新的。');
    f.add(const BindProgress(BindStage.genuine));
    f.then(ms(_kGenuineMs), () => f.add(const BindProgress(BindStage.owner, deviceId: kClipId)));
    final no = !w.online
        ? BindError.netDown
        : !adv.bound
        ? null
        : mine
        ? 'BUSY_BOUND'
        : BindError.taken;
    if (no != null) {
      f.then(ms(_kOwnerMs), () => _failed(f, no));
      return;
    }
    f.then(
      ms(_kOwnerMs),
      () => f.add(const BindProgress(BindStage.ready, deviceId: kClipId, text: '这次添加 5 分钟内有效。')),
    );
    _pairAndCommit(f, withNotify: true);
  });

  /// 从核对六位数到绑好，添加、换手机、重新配对都走这一段。
  void _pairAndCommit(DemoFlow<BindProgress> f, {required bool withNotify, String done = ''}) {
    for (final (gap, ok) in const [(_kReadyMs, false), (_kClipOkMs, true)]) {
      f.then(
        ms(gap),
        () => f.add(BindProgress(BindStage.code, code: _kCode, clipOk: ok, deviceId: kClipId, text: _kSame)),
      );
    }
    f.then(ms(_kPhoneOkMs), () => f.add(const BindProgress(BindStage.secure, deviceId: kClipId)));
    f.then(ms(_kStepMs), () => f.add(const BindProgress(BindStage.verify, deviceId: kClipId)));
    f.then(ms(_kStepMs), () => f.add(const BindProgress(BindStage.commit, deviceId: kClipId)));
    if (withNotify) {
      f.then(
        ms(_kGenuineMs),
        () => f.add(
          const BindProgress(
            BindStage.notify,
            deviceId: kClipId,
            text: 'iPhone 会问要不要共享通知，点「允许」，来电和消息才会显示在背夹上。',
          ),
        ),
      );
      f.then(ms(_kNotifyMs), () => f.add(const BindProgress(BindStage.test, deviceId: kClipId)));
    }
    f.then(ms(withNotify ? _kTestMs : _kGenuineMs), () {
      _bound();
      f.end(BindProgress(BindStage.done, deviceId: kClipId, text: done));
    });
  }

  void _bound() {
    _locked = elsewhere = false;
    if (_state == null) {
      settings.value = _set;
      _state = _freshState().copyWith(net: const WifiNet(st: EWifiSt.off));
      _wifi = WifiView(net: _state!.net);
      w.files.attach();
      // 新背夹的设置里同意过上云，原来停着等的接着办。
      w.records.resume();
    }
    _go(ClipPhase.ready);
  }

  @override
  Stream<BindProgress> swapHere() => w.flow((f) {
    if (_noBluetooth(f)) return;
    if (!bound && !w.account.view.value.signedIn) {
      return _fail(f, '还没有登录账号，背夹只认原来那部手机。先在旧手机上解绑，或者在背夹上恢复出厂，再点「添加设备」。');
    }
    f.add(const BindProgress(BindStage.owner, deviceId: kClipId, text: '正在核对是你的账号。'));
    if (!w.online) {
      f.then(ms(_kGenuineMs), () => _failed(f, BindError.netDown));
      return;
    }
    if (!bound && !elsewhere) {
      f.then(ms(2 * _kScanMs), () => _fail(f, '附近没找到你账号下的背夹。让它亮着屏、靠近手机，再试一次。', Fix.retry));
      return;
    }
    f.then(
      ms(_kGenuineMs),
      () => f.add(const BindProgress(BindStage.ready, deviceId: kClipId, text: '找到了，正在换成用这部手机。')),
    );
    _pairAndCommit(f, withNotify: true, done: '背夹只认这部手机了。旧手机上，记得在蓝牙设置里忽略 PISEN 背夹。');
  });

  @override
  Stream<BindProgress> repair() => w.flow((f) {
    if (_noBluetooth(f)) return;
    if (!bound) return _fail(f, '还没有背夹，不用重新配对。先添加一台。');
    f.add(const BindProgress(BindStage.ready, deviceId: kClipId, text: '让背夹靠近手机。'));
    _pairAndCommit(f, withNotify: false, done: '配对好了，账号和数据都还在。');
  });

  /* ---------------- 解绑 ---------------- */

  @override
  Stream<UnbindProgress> unbind() => w.flow((f) {
    if (!bound) return f.end(const UnbindProgress(UnbindStage.failed, text: '还没有绑背夹，不用解绑。'));
    f.add(const UnbindProgress(UnbindStage.check));
    if (!w.online) {
      f.then(ms(_kTellMs), () => f.end(const UnbindProgress(UnbindStage.failed, text: '要联网才能解绑。连上网再试一次。')));
      return;
    }
    if (_phase == ClipPhase.wasReset) {
      // 背夹早就清空了，没什么要它确认的，释放掉就是解绑。
      f.then(ms(_kTellMs), () {
        _wiped();
        f.end(const UnbindProgress(UnbindStage.done));
      });
      return;
    }
    // 版本差太多的，线路也是通的，当场就能清。
    if (!linked) {
      f.then(ms(_kTellMs), () {
        _go(ClipPhase.unbinding);
        f.end(
          const UnbindProgress(UnbindStage.pending, text: '背夹不在身边，先记下了。它下次连上手机时，会自己清掉配对和账号；在那之前，别的账号也绑不了。'),
        );
      });
      return;
    }
    f.then(ms(_kTellMs), () => f.add(const UnbindProgress(UnbindStage.tell)));
    f.then(ms(_kTellMs), () {
      // 先把正在录的停好存下，再清背夹。
      w.records.stopNow();
      f.add(const UnbindProgress(UnbindStage.wipe, text: '正在清掉配对、账号、设置和背夹上的录音。'));
    });
    f.then(ms(_kWipeMs), () {
      _wiped();
      f.end(const UnbindProgress(UnbindStage.done, needForget: true, text: _kForget));
    });
  });

  static const String _kForget = '还差一步：在 iPhone 的「设置 › 蓝牙」里找到 PISEN 背夹，点「忽略此设备」。不清掉，下次配对可能连不上。';

  /// 背夹清干净了，或者不等它了。手机里的纪要、待办留着。
  void forget() => _wiped();

  void _wiped() {
    _state = null;
    _stateAt = null;
    settings.value = const ClipSettings();
    _wifi = const WifiView();
    _wifiLate = false;
    _go(ClipPhase.none);
    // 「同意上云」是跟着背夹设置走的，解绑就没有了。
    w.records.hold();
    w.files.detach();
    w.diag.detach();
    w.todos.publish();
  }

  @override
  Future<void> answerReset(ResetAnswer a) async {
    if (_phase != ClipPhase.wasReset) return;
    switch (a) {
      case ResetAnswer.mine:
        _wiped();
        w.say('可以重新绑定了', '让背夹靠近手机，点「添加设备」。');
      case ResetAnswer.release:
        _wiped();
        w.say('已经释放', '这台背夹可以被别的账号添加了。');
      case ResetAnswer.notMe:
        _locked = true;
        publish();
        w.say('保持锁定', '别人添加这台背夹时会被拦下。');
    }
  }

  /* ---------------- 连接 ---------------- */

  @override
  Future<void> reconnect() async {
    switch (_phase) {
      case ClipPhase.ready || ClipPhase.connecting || ClipPhase.checking || ClipPhase.tooOld:
        return;
      case ClipPhase.none || ClipPhase.wasReset:
        throw const BrainError('还没有背夹。先添加一台。', code: 'no_device');
      case ClipPhase.btOff:
        throw const BrainError('手机蓝牙没开。打开蓝牙，背夹会自己连上。', fix: Fix.open, code: 'bt_off');
      case ClipPhase.btDenied:
        throw const BrainError(
          'PISEN 还没有蓝牙权限。在手机设置里允许以后再连。',
          fix: Fix.permission,
          arg: 'bluetooth',
          code: 'bt_denied',
        );
      case ClipPhase.unpaired:
        throw const BrainError('手机里的配对没了。先重新配对一次。', fix: Fix.connect, code: 'unpaired');
      case ClipPhase.unbinding:
        _go(ClipPhase.connecting);
        await w.pause(ms(_kScanMs + _kWipeMs));
        _wiped();
        w.say('已经解绑', '背夹回来后自己清干净了。$_kForget');
      case ClipPhase.away:
        // 正在重启的，开好机自己会连上来。
        if (!_rebooting) await _comeBack();
    }
  }

  Future<void> _comeBack() async {
    // 等它回来的工夫里，用户可能已经点了解绑。
    if (_phase != ClipPhase.away && _phase != ClipPhase.btOff) return;
    _go(ClipPhase.connecting);
    await w.pause(ms(_kScanMs));
    if (_phase != ClipPhase.connecting) return;
    _go(ClipPhase.checking);
    await w.pause(ms(_kGenuineMs));
    if (_phase == ClipPhase.checking) _go(ClipPhase.ready);
  }

  @override
  Future<void> openBluetoothSettings() async {
    w.say('这是演示', '真的用起来，这里会打开手机的蓝牙设置。');
    if (_phase != ClipPhase.btOff) return;
    // 当作用户已经打开了蓝牙。
    await w.pause(ms(_kNotifyMs));
    if (_phase == ClipPhase.btOff) await _comeBack();
  }

  @override
  Future<void> locate(bool on) async {
    needClip();
    if (on) w.say('背夹在振动、亮灯', '最多 30 秒，找到后按一下背夹上的键就停。');
  }

  @override
  Future<void> power({required bool reboot}) async {
    needClip();
    // 关机前先把录音存好，不丢。
    w.records.stopNow();
    _rebooting = reboot;
    _turnedOff = !reboot;
    _go(ClipPhase.away);
    if (!reboot) return;
    w.after(_kBoot, () => unawaited(_comeBack()));
  }

  /// 装完新版本重启回来。
  Future<void> rebootInto(FwVersions fw) async {
    _rebooting = true;
    _go(ClipPhase.away);
    await w.pause(_kBoot);
    if (_phase != ClipPhase.away) return;
    _state = _state?.copyWith(fw: fw, bootWhy: EBootWhy.ota, upS: 4);
    await _comeBack();
  }

  /* ---------------- 设置 ---------------- */

  @override
  Future<void> setSettings(ClipSettings patch) async {
    if (!bound) throw const BrainError('还没有背夹。先添加一台。', code: 'no_device');
    final old = settings.value;
    // 没连上也照样记下，连上后会补发，所以不查有没有连着。
    settings.value = ClipSettings.fromJson({...old.toJson(), ...patch.toJson(), 'rev': (old.rev ?? 0) + 1});
    if (patch.cloudOk case final ok?) ok ? w.records.resume() : w.records.hold();
    if (patch.recSync != null) w.records.recheck();
    final wifi = patch.wifiOn;
    if (wifi != null && wifi != old.wifiOn) connected ? _switchWifi(wifi) : _wifiLate = true;
  }

  /// 没连着的时候改过 Wi-Fi 开关，连上再生效。
  bool _wifiLate = false;

  /* ---------------- Wi-Fi ---------------- */

  void _net(WifiNet net) {
    _wifi = WifiView(
      net: net,
      saved: [
        for (final a in _wifi.saved)
          WifiAp(
            ssid: a.ssid,
            rssi: a.rssi,
            lock: a.lock,
            saved: true,
            up: net.st == EWifiSt.up && a.ssid == net.ssid,
          ),
      ],
      found: _wifi.found,
      scanning: _wifi.scanning,
    );
    patch((s) => s.copyWith(net: net));
  }

  /// 关了就断开；再打开，接着连记住的第一个。
  void _switchWifi(bool on) {
    _wifiLate = false;
    final home = _wifi.saved.firstOrNull;
    if (!on || home == null) return _net(WifiNet(st: on ? EWifiSt.idle : EWifiSt.off));
    _net(WifiNet(st: EWifiSt.connecting, ssid: home.ssid));
    w.after(ms(_kJoinMs), () {
      final now = _wifi.net;
      if (now?.st == EWifiSt.connecting && now?.ssid == home.ssid) _joined(home.ssid, home.rssi);
    });
  }

  void _joined(String ssid, int? rssi) =>
      _net(WifiNet(st: EWifiSt.up, ssid: ssid, rssi: rssi ?? -58, ip: '192.168.1.23'));

  @override
  Future<void> scanWifi() async {
    needClip();
    if (_wifi.scanning) return;
    _wifi = WifiView(net: _wifi.net, saved: _wifi.saved, found: _wifi.found, scanning: true);
    publish();
    await w.pause(ms(_kLookMs));
    if (!connected) {
      _wifi = WifiView(net: _wifi.net, saved: _wifi.saved);
      return publish();
    }
    _wifi = WifiView(
      net: _wifi.net,
      saved: _wifi.saved,
      found: const [
        WifiAp(ssid: 'Office-5G', rssi: -52, lock: true),
        WifiAp(ssid: 'Pinsheng-Guest', rssi: -60, lock: false),
        WifiAp(ssid: 'Alex 的 iPhone', rssi: -66, lock: true),
        WifiAp(ssid: '会议室投屏', rssi: -74, lock: true),
        // 正好 32 字节，最长的名字就这么长。
        WifiAp(ssid: 'Meeting-Room-3F-Extra-Long-ID-5G', rssi: -81, lock: true),
      ],
    );
    publish();
  }

  @override
  Future<void> setWifi(String ssid, {String? password, bool hidden = false}) async {
    needClip();
    final name = cut(ssid, _kSsidBytes);
    if (name.isEmpty) throw const BrainError('先选一个 Wi-Fi，或填上它的名字。', code: 'bad_ssid');
    final known = _wifi.saved.any((a) => a.ssid == name);
    final open = _wifi.found.any((a) => a.ssid == name && a.lock == false);
    if (!known && !open && (password ?? '').length < _kMinPsk) {
      throw const BrainError('Wi-Fi 密码至少 8 位，再看一下有没有漏。', code: 'bad_psk');
    }
    if (!known && _wifi.saved.length >= _kMaxWifi) {
      throw const BrainError('背夹最多记 $_kMaxWifi 个 Wi-Fi。先删掉一个不用的。', code: 'wifi_full');
    }
    _net(WifiNet(st: EWifiSt.connecting, ssid: name));
    await w.pause(ms(_kJoinMs));
    needClip();
    // 这一个故意连不上，好看出连不上是什么样。
    if (name == 'Alex 的 iPhone') {
      _net(WifiNet(st: EWifiSt.failed, ssid: name, err: '密码不对，或对方关了热点'));
      throw const BrainError('没连上「Alex 的 iPhone」。看看密码对不对、对方的热点还开着没有。', fix: Fix.retry, code: 'wifi_join');
    }
    if (!known) {
      _wifi = WifiView(
        net: _wifi.net,
        saved: [
          WifiAp(ssid: name, rssi: -58, lock: !open, saved: true),
          ..._wifi.saved,
        ],
        found: _wifi.found,
      );
    }
    _joined(name, null);
  }

  @override
  Future<void> removeWifi(String ssid) async {
    needClip();
    _wifi = WifiView(
      net: _wifi.net,
      saved: [
        for (final a in _wifi.saved)
          if (a.ssid != ssid) a,
      ],
      found: _wifi.found,
    );
    _net(
      _wifi.net?.ssid == ssid ? const WifiNet(st: EWifiSt.idle) : _wifi.net ?? const WifiNet(st: EWifiSt.off),
    );
  }
}

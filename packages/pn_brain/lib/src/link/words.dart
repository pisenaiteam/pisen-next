/// 连接状态表：每种状态叫什么、下一步做什么、按钮干什么。界面照着念，别处不要另写一份。
///
/// | 状态 | 什么时候 | 还在连吗 | 怎么出去 |
/// | --- | --- | --- | --- |
/// | none | 没绑过、解绑完了 | 不连 | 添加设备 |
/// | btOff / btDenied | 手机蓝牙关了 / 没给权限 | 不连 | 系统说蓝牙好了，自己接着连 |
/// | connecting | 刚启动、刚断开、用户点了连接，15 秒内 | 连 | 连上 → checking，15 秒没连上 → away |
/// | checking | 连上了，在核对身份 | — | ready / unpaired / wasReset / tooOld / away |
/// | ready | 互相证明过 | — | 断开 → connecting |
/// | away | 连不上 | 一直在等 | 连上 → checking |
/// | unpaired | 手机里的配对没了、钥匙对不上、背夹认了别的手机 | 不连 | 重新配对 |
/// | wasReset | 背夹没有绑定了，带着恢复出厂的证明 | 不连 | 用户回答是不是本人 |
/// | unbinding | 拿到了解绑命令，背夹还没清 | 一直在等 | 连上 → 转交命令 → none |
/// | tooOld | 两边协议版本对不上 | 留着线路，只能升级 | 升级后重连 |
library;

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../host.dart';
import '../live.dart';
import 'consts.dart';

/// 线路这一层走到哪了。绑定关系另算。
enum Wire {
  idle,
  connecting,
  checking,
  ready,

  /// 连着，但只能升级。
  old,
  away,
}

/// 停下来不连、等用户处理的原因。
enum Stuck {
  none,

  /// 手机系统里的配对没了，或背夹不认手里的钥匙。
  bond,

  /// 手机留着旧配对，背夹那边已经没有了：要先「忽略此设备」。
  staleBond,

  /// 背夹现在认的是另一部手机。
  otherPhone,
}

/// 算界面要的全部东西。纯函数，测试照着状态表一行一行走。
class Facts {
  const Facts({
    this.bound = false,
    this.resuming = false,
    this.unbinding = false,
    this.reset = false,
    this.locked = false,
    this.radio = RadioState.on,
    this.locationOff = false,
    this.wire = Wire.idle,
    this.stuck = Stuck.none,
    this.appOld = false,
    this.rebooting = false,
    this.turnedOff = false,
    this.cloud = false,
    this.iphone = true,
    this.ancs = false,
    this.acct = '',
    this.phone = '',
    this.state,
  });

  /// 有一台归这部手机管；[resuming] 是添加到一半、还没提交的。
  final bool bound, resuming, unbinding, reset, locked;
  final RadioState radio;
  final bool locationOff;
  final Wire wire;
  final Stuck stuck;

  /// 版本对不上时，旧的是手机这边。
  final bool appOld;
  final bool rebooting, turnedOff;

  /// 配了云端账号。没有的话，换手机只能先解绑。
  final bool cloud;
  final bool iphone, ancs;
  final String acct, phone;
  final PushState? state;

  ClipPhase get phase {
    if (reset) return ClipPhase.wasReset;
    if (!bound && !resuming && !unbinding) return ClipPhase.none;
    if (radio == RadioState.unauthorized) return ClipPhase.btDenied;
    if (radio == RadioState.off) return ClipPhase.btOff;
    if (unbinding) return ClipPhase.unbinding;
    if (stuck != Stuck.none) return ClipPhase.unpaired;
    return switch (wire) {
      Wire.connecting => ClipPhase.connecting,
      Wire.checking => ClipPhase.checking,
      Wire.ready => ClipPhase.ready,
      Wire.old => ClipPhase.tooOld,
      Wire.idle || Wire.away => ClipPhase.away,
    };
  }

  (String title, String? hint, Fix fix) get words {
    final s = state;
    return switch (phase) {
      ClipPhase.none when radio == RadioState.unauthorized => (
        '还没有背夹',
        '在手机设置里允许 PISEN 使用蓝牙，才能找到背夹。',
        Fix.permission,
      ),
      ClipPhase.none when radio == RadioState.off => ('还没有背夹', '打开手机蓝牙，再点「添加设备」。', Fix.open),
      ClipPhase.none when locationOff => ('还没有背夹', '打开手机的定位服务，才能找到背夹。这是安卓的要求，不会记录你的位置。', Fix.open),
      ClipPhase.none => ('还没有背夹', '背夹开机后会进入配对模式，点「添加设备」就能找到它。', Fix.none),
      ClipPhase.btOff => ('手机蓝牙没开', '打开手机蓝牙，背夹会自己连上。', Fix.open),
      ClipPhase.btDenied => ('没有蓝牙权限', '在手机设置里允许 PISEN 使用蓝牙，才能连上背夹。', Fix.permission),
      ClipPhase.connecting when resuming && !bound => ('正在连接', '上次添加到一半，正在接着办。', Fix.none),
      ClipPhase.connecting => ('正在连接', null, Fix.none),
      ClipPhase.checking => ('正在核对身份', null, Fix.none),
      ClipPhase.ready when s != null && s.low && !s.extPower => ('已连接', '电量只剩 ${s.batt}%，先给背夹充电。', Fix.none),
      ClipPhase.ready when s != null && s.fs.st == EFsState.usb => ('已连接', '录音盘正借给电脑用，这时候不能录音。', Fix.none),
      ClipPhase.ready when s != null && s.fs.st == EFsState.fault => ('已连接', '录音盘用不了。去「存储」里修一下。', Fix.none),
      ClipPhase.ready when s != null && s.fs.st == EFsState.ok && s.fs.freeMin <= 0 => (
        '已连接',
        '录音盘满了，录不了音。去「存储」清一清。',
        Fix.none,
      ),
      ClipPhase.ready when s != null && s.fs.st == EFsState.ok && s.fs.freeMin < kLowMinutes => (
        '已连接',
        '录音盘快满了，还能录 ${s.fs.freeMin} 分钟。去「存储」清一清。',
        Fix.none,
      ),
      ClipPhase.ready => ('已连接', null, Fix.none),
      ClipPhase.away when resuming && !bound => ('没连上', '上次添加到一半。让背夹靠近手机会接着办，也可以重新添加。', Fix.connect),
      ClipPhase.away when rebooting => ('正在重启', '大约要几秒，连上后会自己刷新。', Fix.none),
      ClipPhase.away when turnedOff => ('背夹关机了', '按住左键 2.2 秒开机，开机后会自己连上。', Fix.connect),
      ClipPhase.away => ('没连上', '背夹不在身边、没电或关机了。靠近手机会自动连上。', Fix.connect),
      ClipPhase.unpaired => switch (stuck) {
        Stuck.staleBond => ('要重新配对', '手机里的旧配对用不了了。先在「设置 › 蓝牙」里忽略 PISEN 背夹，再重新配对一次。', Fix.open),
        Stuck.otherPhone when cloud => ('背夹换了手机', '它现在只认另一部手机。要换回这部，点「换到这台手机」。', Fix.connect),
        Stuck.otherPhone => ('背夹换了手机', '它现在只认另一部手机。先在那部手机上解绑，或在背夹上恢复出厂，再重新添加。', Fix.none),
        _ => ('要重新配对', '手机里的配对没了。重新配对一次就好，账号和数据都还在。', Fix.connect),
      },
      ClipPhase.wasReset when locked => (
        '背夹保持锁定',
        cloud ? '别人添加这台背夹时会被拦下。要接着用，点「是我，重新绑定」。' : '要接着用，点「是我，重新绑定」。没有登录账号，拦不住别人添加它。',
        Fix.none,
      ),
      ClipPhase.wasReset => ('背夹恢复了出厂', '是你本人操作的吗？', Fix.none),
      ClipPhase.unbinding => ('等背夹确认解绑', '背夹不在身边。它下次连上手机时，会自己清掉配对和账号。', Fix.connect),
      ClipPhase.tooOld when appOld => ('手机 App 版本太旧', '先更新手机上的 PISEN，才能接着用这台背夹。', Fix.upgrade),
      ClipPhase.tooOld => ('背夹版本太旧', '先升级背夹，别的功能才能接着用。', Fix.upgrade),
    };
  }

  BindLayer get accountLayer => switch (phase) {
    ClipPhase.none => const BindLayer(Level.plain, '—'),
    ClipPhase.wasReset => const BindLayer(Level.warn, '还登记在你名下'),
    _ when unbinding => const BindLayer(Level.warn, '待解绑 · 等背夹确认'),
    _ when !bound => const BindLayer(Level.warn, '还没绑完'),
    _ when stuck == Stuck.otherPhone => const BindLayer(Level.warn, '绑在另一部手机上'),
    _ => BindLayer(Level.ok, acct.isEmpty ? '已绑定' : acct),
  };

  BindLayer get pairingLayer => switch (phase) {
    ClipPhase.none || ClipPhase.wasReset || ClipPhase.unbinding => const BindLayer(Level.plain, '—'),
    ClipPhase.unpaired when stuck == Stuck.otherPhone => const BindLayer(Level.bad, '背夹只认另一部手机'),
    ClipPhase.unpaired => const BindLayer(Level.bad, '手机里的配对没了'),
    ClipPhase.ready || ClipPhase.tooOld => BindLayer(Level.ok, '$phone · 加密'),
    _ => BindLayer(Level.plain, '$phone · 没连上'),
  };

  BindLayer get notifyLayer => switch (phase) {
    ClipPhase.none || ClipPhase.wasReset || ClipPhase.unbinding => const BindLayer(Level.plain, '—'),
    _ when !iphone => const BindLayer(Level.plain, '只有 iPhone 用得上'),
    _ when ancs => const BindLayer(Level.ok, '已允许'),
    _ => const BindLayer(Level.warn, '没开 · $kAncsWhere'),
  };
}

/// 通知共享以后在哪打开。iOS 17 起在「设置 › 蓝牙」里点背夹右边的 ⓘ。【待实机】
const String kAncsWhere = '可以在 iPhone 的「设置 › 蓝牙」里打开';
const String kAncsWhereLong = '以后在 iPhone 的「设置 › 蓝牙」里，点 PISEN 背夹右边的 ⓘ，打开「共享系统通知」。';

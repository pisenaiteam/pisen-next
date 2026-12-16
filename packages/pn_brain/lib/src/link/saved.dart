/// 绑定关系和背夹上次的样子，存在 clip.json；会话密钥和签过名的解绑命令存在密钥库。
///
/// 手机随时会被系统杀掉，所以每一步先写这里、写完再往下走。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'consts.dart';

const String kClipFile = 'clip.json';

/// 密钥库里的两项。第一项是 [BindRecord]（带会话密钥），第二项是还没送到的解绑命令。
const String kVaultBind = 'pn.link.bind';
const String kVaultUnbind = 'pn.link.unbind';

/// 背夹恢复过出厂，等用户说是不是本人弄的。
class ResetMark {
  const ResetMark(this.at, {this.locked = false});
  final int at;

  /// 用户答过「不是我操作的」。
  final bool locked;
}

/// 背夹回了解绑证明、还没告诉签发方。
class UnbindAck {
  const UnbindAck(this.deviceId, this.cmdId, this.proof);
  final String deviceId, cmdId, proof;
}

class LinkBook {
  LinkBook(this._k);
  final Kernel _k;

  /// 存盘的读出来了没有。没读出来之前谁都不许改：空的不等于没有。
  bool loaded = false;

  /// 这台手机的编号，第一次用时生成，以后不变（调研 02 §3.2 的 phone_id）。
  String phoneId = '';

  /// 绑着哪一台。正在添加、还没提交完的也算。
  String? deviceId;

  /// 系统给的连接编号。换过蓝牙地址就会变，所以认背夹只认 [deviceId]。
  String? remoteId;

  /// 现在用的绑定，和写给背夹了还没确定成没成的那一份。两份都在，才分得清背夹认的是哪一份。
  BindRecord? cur, next;

  /// 已经向签发方要到解绑命令，背夹还没清。
  SignedCmd? unbindCmd;

  PushState? state;
  int stateAt = 0;
  Set<String> caps = {};
  ClipSettings settings = const ClipSettings();

  /// 上次和背夹对过的设置版本；null = 没对过。
  int? setRev;

  /// 在手机上改了、背夹还没收下的设置。
  Map<String, dynamic> pending = {};

  String acct = '';

  /// iPhone 允许把通知共享给背夹了。绑定时要等它变，所以是会变的值。
  final Cell<bool> ancs = Cell(false);
  ResetMark? reset;

  /// 背夹已经清完了，手机这边还没清完。中途被杀，重启后接着清。
  bool gone = false;

  /// 没等到上一台确认解绑就换了一台，别的模块手里还是上一台的同步进度。告诉过它们才清掉。
  bool swapped = false;
  int strangers = 0, strangersAt = 0;
  List<WifiAp> wifi = const [];

  /// 还没报给签发方的：绑定结束的证明、解绑回执。
  List<({String deviceId, EndedProof proof})> ended = [];
  List<UnbindAck> acks = [];

  /// 最后报成功的那一份。背夹在重新绑定之前一直带着它，不用每次连上都报。
  String told = '';

  bool get unbinding => unbindCmd != null;

  /// 绑好了的、或者待办完的，都要去连。
  BindRecord? get record => cur ?? next;

  /// 有一台背夹归这部手机管。恢复过出厂、等用户回答的不算。
  bool get bound => cur != null && reset == null;

  /// 没读出来就不办。
  void needLoaded() {
    if (loaded) return;
    throw const BrainError('手机重启后还没解锁过，背夹的绑定读不出来。解锁一次，过几秒再试。', fix: Fix.retry, code: 'locked');
  }

  /// iPhone 重启后没解锁过时，钥匙和文件都读不出来，这里会抛错；过一会儿再读一次就好。
  Future<void> load() async {
    final j = await _k.store.json(kClipFile) ?? const {};
    phoneId = _str(j['phone']);
    deviceId = _strOrNull(j['dev']);
    remoteId = _strOrNull(j['rid']);
    state = _obj(j['state'], PushState.fromJson);
    stateAt = _int(j['state_at']);
    caps = {
      for (final c in _list(j['caps']))
        if (c is String) c,
    };
    settings = _obj(j['set'], ClipSettings.fromJson) ?? const ClipSettings();
    setRev = j['set_rev'] is int ? j['set_rev'] as int : null;
    pending = j['pending'] is Map<String, dynamic> ? j['pending'] as Map<String, dynamic> : {};
    acct = _str(j['acct']);
    ancs.value = j['ancs'] == true;
    gone = j['gone'] == true;
    swapped = j['swapped'] == true;
    final r = j['reset'];
    reset = r is Map<String, dynamic> ? ResetMark(_int(r['at']), locked: r['locked'] == true) : null;
    strangers = _int(j['strangers']);
    strangersAt = _int(j['strangers_at']);
    wifi = [for (final a in _list(j['wifi'])) ?_obj(a, WifiAp.fromJson)];
    ended = [
      for (final e in _list(j['ended']))
        if (e is Map<String, dynamic> && e['dev'] is String)
          (deviceId: e['dev'] as String, proof: EndedProof.fromJson(e)),
    ];
    acks = [
      for (final a in _list(j['acks']))
        if (a is Map<String, dynamic>) UnbindAck(_str(a['dev']), _str(a['cmd']), _str(a['proof'])),
    ];
    told = _str(j['told']);
    await _loadVault();
    if (phoneId.isEmpty) phoneId = newId('ph');
    loaded = true;
  }

  Future<void> _loadVault() async {
    final b = _decode(await _k.host.vault.read(kVaultBind));
    cur = _record(b?['cur']);
    next = _record(b?['next']);
    unbindCmd = _cmd(_decode(await _k.host.vault.read(kVaultUnbind)));
    // 忘到一半被杀，只剩这条命令：已经没有背夹要解绑了
    if (cur == null && unbindCmd != null) await holdUnbind(null);
    // 钥匙说了算。App 删了重装时 iPhone 的钥匙串还在、文件没了：背夹仍然认这部手机，按设备编号接回来，
    // 不然那台背夹就锁在一把丢掉的钥匙上了。换绑到一半被杀、文件先写了新的那台，也走这里。
    if (record case final BindRecord r when r.deviceId != deviceId) {
      deviceId = r.deviceId;
      remoteId = null;
    }
  }

  Map<String, dynamic> toJson() => {
    'v': 1,
    'phone': phoneId,
    'dev': ?deviceId,
    'rid': ?remoteId,
    'state': ?state?.toJson(),
    'state_at': stateAt,
    'caps': caps.toList(),
    'set': settings.toJson(),
    'set_rev': ?setRev,
    if (pending.isNotEmpty) 'pending': pending,
    'acct': acct,
    'ancs': ancs.value,
    if (gone) 'gone': true,
    if (swapped) 'swapped': true,
    if (reset case final ResetMark r) 'reset': {'at': r.at, 'locked': r.locked},
    if (strangers > 0) 'strangers': strangers,
    if (strangers > 0) 'strangers_at': strangersAt,
    if (wifi.isNotEmpty) 'wifi': [for (final a in wifi) a.toJson()],
    if (ended.isNotEmpty)
      'ended': [
        for (final e in ended) {'dev': e.deviceId, ...e.proof.toJson()},
      ],
    if (told.isNotEmpty) 'told': told,
    if (acks.isNotEmpty)
      'acks': [
        for (final a in acks) {'dev': a.deviceId, 'cmd': a.cmdId, 'proof': a.proof},
      ],
  };

  /// 写不进去（手机存满了）要让调用方知道：绑定这种事不能假装存好了。
  Future<void> save() => _k.store.putJson(kClipFile, toJson());

  /// 丢了也能从背夹再要一次的东西用它：存盘失败不该让推送处理跟着失败。
  Future<void> saveSoft() async {
    try {
      await save();
    } on Object {
      return;
    }
  }

  /// 绑定记录落盘。BindFlow 每走一步都会叫，返回以后它才往下走。
  Future<void> hold({BindRecord? cur, BindRecord? next}) async {
    this.cur = cur;
    this.next = next;
    if (cur == null && next == null) {
      await _k.host.vault.delete(kVaultBind);
    } else {
      await _k.host.vault.write(kVaultBind, jsonEncode({'cur': ?cur?.toJson(), 'next': ?next?.toJson()}));
    }
  }

  Future<void> holdUnbind(SignedCmd? cmd) async {
    unbindCmd = cmd;
    cmd == null
        ? await _k.host.vault.delete(kVaultUnbind)
        : await _k.host.vault.write(kVaultUnbind, jsonEncode(cmd.toJson()));
  }

  /// 开始绑一台新的：旧的那台留下的东西全不要，编号先记下。
  Future<void> begin(String deviceId, String remoteId) async {
    if (cur != null) swapped = true;
    _blank();
    this.deviceId = deviceId;
    this.remoteId = remoteId;
    await save();
  }

  /// 忘掉这台背夹。手机编号、没报上去的证明留着。
  ///
  /// 先改文件再删钥匙：中间被杀掉的话，重启后凭钥匙还认得那台背夹，连上看到它已经清空，会再走到这里一次。
  /// 反过来的话只剩一个没有钥匙的编号，用户会看到「要重新配对」。
  Future<void> forget() async {
    _blank();
    try {
      await save();
    } finally {
      await hold();
      await holdUnbind(null);
    }
  }

  /// 清空手机上的全部数据时用：连手机编号也换新的。文件由 prefs 统一删。
  Future<void> wipe() async {
    _blank();
    swapped = false;
    ended = [];
    acks = [];
    told = '';
    phoneId = newId('ph');
    await hold();
    await holdUnbind(null);
  }

  void _blank() {
    cur = next = null;
    unbindCmd = null;
    deviceId = remoteId = null;
    state = null;
    setRev = null;
    reset = null;
    stateAt = strangers = strangersAt = 0;
    caps = {};
    settings = const ClipSettings();
    pending = {};
    acct = '';
    ancs.value = false;
    gone = false;
    wifi = const [];
  }

  /// 记下一份结束证明。同一份会从两条路来（reset_notify 和下次的 dev_info），只留一份。
  bool addEnded(String deviceId, EndedProof p) {
    if (endedKey(deviceId, p) == told) return false;
    if (ended.any((e) => e.deviceId == deviceId && e.proof.ctr == p.ctr && e.proof.bindId == p.bindId)) {
      return false;
    }
    ended.add((deviceId: deviceId, proof: p));
    if (ended.length > kReportKeep) ended.removeAt(0);
    return true;
  }

  static String endedKey(String deviceId, EndedProof p) => '$deviceId/${p.ctr}/${p.bindId}';

  static Map<String, dynamic>? _decode(String? s) {
    if (s == null) return null;
    try {
      final j = jsonDecode(s);
      return j is Map<String, dynamic> ? j : null;
    } on FormatException {
      return null;
    }
  }

  static BindRecord? _record(Object? j) => _obj(j, BindRecord.fromJson);

  static SignedCmd? _cmd(Map<String, dynamic>? j) {
    final t = hexTryDecode(j?['t']), s = hexTryDecode(j?['s'], length: 64);
    return t == null || s == null ? null : SignedCmd(t, s);
  }

  /// 存盘的内容可能是旧版本写的、写坏的：读不出来就当没有，不许因为它起不来。
  static T? _obj<T>(Object? j, T Function(Map<String, dynamic>) f) {
    if (j is! Map<String, dynamic>) return null;
    try {
      return f(j);
    } on Object {
      return null;
    }
  }

  static List<Object?> _list(Object? v) => v is List ? v : const [];
  static String _str(Object? v) => v is String ? v : '';
  static String? _strOrNull(Object? v) => v is String && v.isNotEmpty ? v : null;
  static int _int(Object? v) => v is int ? v : 0;
}

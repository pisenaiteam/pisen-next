/// 业务要用到的手机能力。App 给真实现，端到端测试给假实现。
library;

import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart' show ClipLink;
import 'package:pn_services/pn_services.dart' show CalEvent, Place, SecretVault;

/// 扫到的背夹。广播格式见 docs/02-协议.md 第 1.1 节。
class ClipAdv {
  const ClipAdv({required this.remoteId, required this.name, required this.proto, required this.pairing, required this.bound, required this.hasEnded, required this.lowBatt, required this.tail, required this.rssi});

  /// 系统给的连接编号（iOS 是随机 UUID，安卓是地址）。只在这台手机上有意义。
  final String remoteId;
  final String name;
  final int proto;
  final bool pairing;
  final bool bound;

  /// 有「已结束绑定」的证明等着上报。
  final bool hasEnded;
  final bool lowBatt;

  /// 设备编号中间四位，如 '4E1A'。
  final String tail;
  final int rssi;
}

enum RadioState { unknown, off, unauthorized, on }

abstract interface class HostLinks {
  RadioState get radio;
  Stream<RadioState> get radioChanges;
  Stream<ClipAdv> scan();

  /// 连上就返回；超时、被拒抛异常。
  Future<ClipLink> connect(String remoteId, {Duration timeout = const Duration(seconds: 15)});

  /// 手机系统里还留着的配对。iOS 不给查，返回 null。
  Future<bool?> isBonded(String remoteId);

  /// 打开系统的蓝牙设置，让用户自己「忽略此设备」。
  Future<void> openBluetoothSettings();
}

abstract interface class HostPlaces {
  /// 没授权、超时返回 null。坐标系 wgs84。
  Future<Place?> here();
}

abstract interface class HostCalendar {
  /// 没授权返回 null。
  Future<List<CalEvent>?> list(DateTime from, DateTime to);
}

enum NoteKind { confirm, arrive, result, missed, system }

abstract interface class HostNotifier {
  /// 在手机上弹一条通知。[route] 点开后去 App 的哪一页。
  Future<void> show(String id, NoteKind kind, String title, String body, {String? route});
  Future<void> cancel(String id);
}

abstract interface class HostOpener {
  /// 打开网址或别的 App。返回 false = 没装或被系统拦下。
  /// iPhone 在后台时打不开，实现要改成弹一条通知并返回 false。
  Future<bool> open(Uri uri, {Uri? fallback});

  /// 在系统浏览器弹层里让用户授权（钉钉、途牛），等它跳回 `[scheme]://…`，返回带 code 的完整地址。
  /// 用户关掉弹层返回 null。
  Future<Uri?> authorize(Uri page, {String scheme = 'pisennext'});
  bool get foreground;
  Stream<bool> get foregroundChanges;
  Future<void> copy(String text);
}

/// 手机能对电话做什么。能力位含义见 docs/02-协议.md 第 10 节。
class PhoneCaps {
  const PhoneCaps({this.see = false, this.answer = false, this.reject = false, this.sms = false, this.hangup = false, this.dial = false});
  final bool see;
  final bool answer;
  final bool reject;
  final bool sms;
  final bool hangup;
  final bool dial;
}

enum PhonePhase { ringing, active, ended, missed }

class PhoneEvent {
  const PhoneEvent(this.phase, {this.number, this.name, this.at});
  final PhonePhase phase;
  final String? number;
  final String? name;
  final DateTime? at;
}

abstract interface class HostPhone {
  PhoneCaps get caps;
  Stream<PhoneEvent> get events;
  Future<bool> answer();
  Future<bool> reject({String? sms});
  Future<bool> hangup();

  /// 打开拨号盘，不直接拨出。
  Future<bool> dialPad(String number);
}

abstract interface class HostAudio {
  /// 在手机上放一段 Ogg Opus 或 m4a。
  Future<void> play(Uint8List data, {String mime = 'audio/ogg'});
  Future<void> stop();
  Stream<Duration> get position;
}

abstract interface class HostNet {
  Future<bool> online();

  /// 当前 Wi-Fi 的名字；拿不到返回 null。
  Future<String?> wifiName();
}

/// 版本，写进诊断报告。[Host] 的实现顺手实现它就行；没实现，报告里就没有这两项。
abstract interface class HostVersions {
  /// 「0.1.0 (1)」
  String get appVersion;

  /// 「iOS 18.1」
  String get osVersion;
}

/// 编译时定下来的两样（docs/13-发布.md）。[Host] 的实现顺手实现它就行；没实现就当没有云端、是正式版。
abstract interface class HostCloud {
  /// 编译参数 PN_CLOUD 的原文，空 = 没有云端。写得对不对由 account 模块检查。
  String get cloudUrl;

  /// 开发版。只有开发版才许连本机和局域网里的 http 地址。
  bool get devBuild;
}

/// 全部手机能力。
abstract interface class Host {
  /// 存业务数据的目录，末尾不带斜杠。
  String get dataDir;

  /// 「iPhone 15 Pro」，给背夹显示用。
  String get phoneModel;

  /// 'ios' 'android' 'macos' 'test'
  String get platform;
  SecretVault get vault;
  HostLinks get links;
  HostPlaces get places;
  HostCalendar get calendar;
  HostNotifier get notifier;
  HostOpener get opener;
  HostPhone get phone;
  HostAudio get audio;
  HostNet get net;

  /// 测试里可以快进。
  DateTime now();
}

/// 升级包和升级清单：长什么样、收之前查什么。只有纯函数，不碰背夹和网络。
///
/// 一次发布是配好的一套：主控（p4）、无线芯片（c6）、字库和图片（res）。三块各有版本，要配着用
/// （调研 07 §8.5：两颗芯片的固件一起发布、一起退回），`set` 写明这一套各是什么版本。
///
/// 文件（`.pnpk`，由 tools/pn_pack.py 生成）：
/// ```
/// "PNPK" ‖ 头有多长 u32 小端 ‖ 头（UTF-8 的 JSON）‖ 各块内容，按 parts 的先后紧挨着放
/// ```
/// 头：
/// ```
/// {"v":1, "product":"pisen-next", "ver":"0.2.0", "notes":"改了什么",
///  "proto":[1,1],                                   新固件听得懂的协议版本，最低和最高
///  "set":{"p4":"0.2.0","c6":"0.2.0","res":"2"},
///  "parts":[{"target":"c6","ver":"0.2.0","size":1234,"sha256":"<hex>","kid":3,"sig":"<hex>"}]}
/// ```
/// 云端的清单是同一份头，每块多一个 `url`（必须是 https）。没变的那一块可以不带，但 `set` 里照写：背夹上不是那个版本就不许装。
/// 签名按 docs/02 §5.2 的 typ 5，由背夹验；手机只核对长度和哈希。
library;

import 'dart:convert';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

import '../live.dart';

const String kOtaMagic = 'PNPK';
const String kOtaProduct = 'pisen-next';

/// 问云端要哪一种背夹的固件。这个 App 现在只配这一款、这一版板子（docs/02 §5.1 的 model、hw）。
const String kOtaModel = 'PN1', kOtaHw = 'V3';

/// 每一块最多多大：P4 一个应用槽、C6 一个应用槽、字库分区（firmware/p4/partitions.csv、firmware/c6/partitions.csv）。
const Map<EOtaTarget, int> kOtaMaxSize = {
  EOtaTarget.p4: 0x480000,
  EOtaTarget.c6: 0x1E0000,
  EOtaTarget.res: 0x300000,
};

/// 头最多 64 KB。正常不到 2 KB，再大就不是我们的文件。
const int kOtaMaxHead = 64 * 1024;

/// 更新说明最多显示多少字节。
const int kOtaNotesMax = 2000;

/// 芯片编号在固件第 12 字节（IDF esp_app_format.h）。装反了会让那颗芯片起不来，手机上先挡一道。
const Map<EOtaTarget, int> _chipId = {EOtaTarget.p4: 0x12, EOtaTarget.c6: 0x0D};

/// 先传无线芯片，再传主控：新主控开机时要在暂存区里找到配套的那份，才能把无线芯片一起换好（调研 07 §8.5）。
const List<EOtaTarget> _order = [EOtaTarget.c6, EOtaTarget.p4, EOtaTarget.res];

final RegExp _verOk = RegExp(r'^[0-9A-Za-z][0-9A-Za-z.+_-]{0,23}$');

/// 给用户看的名字。
String otaName(EOtaTarget t) => switch (t) {
  EOtaTarget.p4 => '主控',
  EOtaTarget.c6 => '无线芯片',
  EOtaTarget.res => '字库',
};

extension FwOf on FwVersions {
  String of(EOtaTarget t) => switch (t) {
    EOtaTarget.p4 => p4,
    EOtaTarget.c6 => c6,
    EOtaTarget.res => res,
  };
}

/// 包或清单不能用。[text] 是给用户看的。
BrainError otaBad(String text) => BrainError(text, code: 'badRequest');

class OtaPart {
  const OtaPart({
    required this.target,
    required this.ver,
    required this.size,
    required this.sha,
    required this.kid,
    required this.sig,
    this.url,
  });
  final EOtaTarget target;
  final String ver;
  final int size;

  /// 小写十六进制。
  final String sha;
  final int kid;
  final String sig;
  final Uri? url;

  /// 在手机上存成什么名字。按内容起名：下过的不用再下，换了包也不会拿错。
  String get file => 'ota/${sha.substring(0, 24)}.bin';

  Map<String, dynamic> toJson() => {
    'target': target.wire,
    'ver': ver,
    'size': size,
    'sha256': sha,
    'kid': kid,
    'sig': sig,
    if (url != null) 'url': '$url',
  };
}

class OtaRelease {
  const OtaRelease({
    required this.ver,
    required this.notes,
    required this.proto,
    required this.set,
    required this.parts,
  });

  /// 内容不可信：一项不对就整份不要。[needUrl] = 云端清单，每块都要有下载地址。
  factory OtaRelease.parse(Map<String, dynamic> j, {bool needUrl = false}) {
    Never broken() => throw otaBad(needUrl ? '云端给的升级清单看不懂。过一会儿再试，还不行就更新 App。' : '这个升级包看不懂，可能没下载完整。重新要一份再选。');
    String ver(Object? v) => v is String && _verOk.hasMatch(v) ? v : broken();
    int num_(Object? v) => v is int && v >= 0 ? v : broken();

    if (j['v'] != 1) throw otaBad('这个升级包是更新的格式。先更新手机 App，再来升级背夹。');
    if (j['product'] != kOtaProduct) needUrl ? broken() : throw otaBad('这个升级包不是给 PISEN Next 用的，没有装。换一个包。');
    final proto = j['proto'], set = j['set'], parts = j['parts'];
    if (proto is! List || proto.length != 2 || set is! Map || parts is! List || parts.isEmpty) broken();
    final out = OtaRelease(
      ver: ver(j['ver']),
      notes: _notes(j['notes']),
      proto: (num_(proto[0]), num_(proto[1])),
      set: {for (final t in EOtaTarget.values) t: ver(set[t.wire])},
      parts: [
        for (final p in parts)
          if (p is Map)
            OtaPart(
              target: EOtaTarget.values.where((t) => t.wire == p['target']).firstOrNull ?? broken(),
              ver: ver(p['ver']),
              size: num_(p['size']),
              sha: hexEncode(hexTryDecode(p['sha256'], length: 32) ?? broken()),
              kid: num_(p['kid']),
              sig: hexEncode(hexTryDecode(p['sig'], length: 64) ?? broken()),
              url: needUrl ? _https(p['url']) ?? broken() : null,
            ),
      ],
    );
    if (out.parts.map((p) => p.target).toSet().length != parts.length) broken();
    for (final p in out.parts) {
      if (p.ver != out.set[p.target] || p.size == 0 || p.size > kOtaMaxSize[p.target]! || p.kid > 255) {
        broken();
      }
    }
    return out;
  }

  final String ver;
  final String notes;

  /// 新固件听得懂的协议版本，最低和最高。
  final (int, int) proto;
  final Map<EOtaTarget, String> set;
  final List<OtaPart> parts;

  static Uri? _https(Object? v) {
    final u = v is String && v.length <= 2000 ? Uri.tryParse(v) : null;
    return u != null && u.isScheme('https') && u.host.isNotEmpty ? u : null;
  }

  /// 换行留着，别的控制符去掉。
  static String _notes(Object? v) {
    if (v is! String) return '';
    final t = v.replaceAll(RegExp(r'[\x00-\x09\x0b-\x1f\x7f]+'), ' ').trim();
    return t.length <= kOtaNotesMax ? t : String.fromCharCodes(t.runes.take(kOtaNotesMax ~/ 4));
  }

  OtaPart? part(EOtaTarget t) => parts.where((p) => p.target == t).firstOrNull;

  /// 背夹上和这一套不一样的是哪几块，按装的先后。
  List<EOtaTarget> needed(FwVersions fw) => _order.where((t) => fw.of(t) != set[t]).toList();

  /// 该换、包里却没有的。
  List<EOtaTarget> missing(FwVersions fw) => needed(fw).where((t) => part(t) == null).toList();

  /// 下一轮装哪几块。两颗芯片一起换、一起退；字库最后单独一轮：它只有一份、原地覆盖、退不回来，
  /// 所以等新固件站稳了再写，万一新固件退回旧版，旧字库还在。
  List<EOtaTarget> round(FwVersions fw) {
    final n = needed(fw), chips = n.where((t) => t != EOtaTarget.res).toList();
    return chips.isEmpty ? n : chips;
  }

  /// 要传多少字节。还不知道背夹上是什么版本时按全部算。
  int bytes(FwVersions? fw) {
    final n = fw == null ? null : needed(fw);
    return parts.fold(0, (s, p) => n == null || n.contains(p.target) ? s + p.size : s);
  }

  /// 配不上现在这个 App 的协议就给出原因；null = 配得上。
  String? get protoProblem => kProtoVersion < proto.$1
      ? '这个版本要配新的 App。先更新手机 App，再来升级背夹。'
      : kProtoVersion > proto.$2
      ? '这个升级包太旧，和现在的 App 配不上。换一个新的升级包。'
      : null;

  Map<String, dynamic> toJson() => {
    'v': 1,
    'product': kOtaProduct,
    'ver': ver,
    'notes': notes,
    'proto': [proto.$1, proto.$2],
    'set': {for (final e in set.entries) e.key.wire: e.value},
    'parts': [for (final p in parts) p.toJson()],
  };
}

/// 拆开一个升级包文件。长度在这里核对，哈希要算一会儿，由调用方用 [otaCheckPart] 逐块核对。
({OtaRelease head, Map<EOtaTarget, Uint8List> body}) readOtaPack(Uint8List f) {
  const cutOff = '这个升级包不完整，可能没下载完。重新要一份再选。';
  if (f.length < 8 || String.fromCharCodes(f, 0, 4) != kOtaMagic) throw otaBad('这不是升级包。升级包的文件名以 .pnpk 结尾。');
  final n = ByteData.sublistView(f, 4, 8).getUint32(0, Endian.little);
  if (n > kOtaMaxHead || 8 + n > f.length) throw otaBad(cutOff);
  final OtaRelease head;
  try {
    head = OtaRelease.parse(
      jsonDecode(utf8.decode(Uint8List.sublistView(f, 8, 8 + n))) as Map<String, dynamic>,
    );
  } on BrainError {
    rethrow;
  } on Object {
    throw otaBad(cutOff);
  }
  var at = 8 + n;
  final body = <EOtaTarget, Uint8List>{};
  for (final p in head.parts) {
    if (at + p.size > f.length) throw otaBad(cutOff);
    body[p.target] = Uint8List.sublistView(f, at, at += p.size);
  }
  if (at != f.length) throw otaBad(cutOff);
  return (head: head, body: body);
}

/// 每算这么多就让一下界面，免得算几 MB 的哈希时画面卡住。
const int _hashSlice = 256 * 1024;

/// 这一块的内容对不对：长度、哈希、是不是给这颗芯片的。没问题返回 null。
Future<String?> otaCheckPart(OtaPart p, Uint8List b) async {
  if (b.length != p.size) return '「${otaName(p.target)}」没下载完整。';
  final h = Sha256();
  for (var i = 0; i < b.length; i += _hashSlice) {
    h.add(Uint8List.sublistView(b, i, (i + _hashSlice).clamp(0, b.length)));
    await Future<void>.delayed(Duration.zero);
  }
  if (hexEncode(h.finish()) != p.sha) return '「${otaName(p.target)}」的内容和校验值对不上。';
  final chip = _chipId[p.target];
  if (chip != null && (b.length < 24 || b[0] != 0xE9 || (b[12] | b[13] << 8) != chip)) {
    return '「${otaName(p.target)}」里装的不是这颗芯片的程序。';
  }
  return null;
}

/// a 比 b 旧返回负数。逐段比数字；不是数字的按字母比。
int compareVer(String a, String b) {
  final x = a.split(RegExp(r'[.+_-]')), y = b.split(RegExp(r'[.+_-]'));
  for (var i = 0; i < x.length || i < y.length; i++) {
    final p = i < x.length ? x[i] : '0', q = i < y.length ? y[i] : '0';
    final m = int.tryParse(p), n = int.tryParse(q);
    final c = m != null && n != null ? m.compareTo(n) : p.compareTo(q);
    if (c != 0) return c;
  }
  return 0;
}

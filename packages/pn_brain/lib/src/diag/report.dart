/// 诊断报告：发给客服或工程师看的一个 JSON，最前面是几句人话。
///
/// 只放白名单里的东西：数字、枚举、版本号、表里写死的话。背夹和外部服务给的文字一律不抄进来，
/// 因为分不清是编号还是内容；对象编号换成报告里自己的 #1、#2，够看出「是不是同一个」，又对不上原来的数据。
/// 时间一律是毫秒（cloud/docs/接口.md 第 1 节），给人看的写法只在 summary 里。
library;

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../host.dart';
import '../live.dart';
import 'selftest.dart';
import 'trace_log.dart';

/// 报告里要的东西。
class ReportInput {
  const ReportInput({
    required this.now,
    required this.host,
    required this.connected,
    required this.evts,
    required this.log,
    required this.chains,
    this.state,
    this.items = const {},
    this.suite,
    this.testedAt,
    this.crash,
    this.services = const {},
  });
  final DateTime now;
  final Host host;
  final bool connected;
  final PushState? state;

  /// 换算过时间的时间线，旧的在前。
  final List<TraceEvt> evts;
  final TraceLog log;
  final List<ChainView> chains;
  final Map<String, DiagItem> items;
  final EDiagSuite? suite;
  final DateTime? testedAt;
  final CrashGetRsp? crash;
  final Map<ServiceId, ServiceState> services;
}

/// 用户自己要的完整报告。
Map<String, dynamic> buildReport(ReportInput i) {
  // 表里没有的项只剩一个名字可写，而那个名字是背夹给的，不可信：结论里不算它，列表里写 other。
  final verdict = judgeSelfTest(i.items.values.where((x) => diagDef(x.id) != null));
  final broken = [
    for (final c in i.chains)
      if (c.level == Level.bad || c.level == Level.warn) c,
  ];
  return {
    ..._head(i),
    'summary': [
      '生成时间：${_t(i.now)}。',
      i.state == null
          ? '背夹：从没连上过。'
          : '背夹：固件 ${_ver(i.state!.fw.p4)}，电量 ${i.state!.batt}%，${i.connected ? '现在连着' : '现在没连着，下面是上次的'}。',
      i.items.isEmpty
          ? '自检：还没跑过。'
          : '自检（${i.testedAt == null ? '时间不详' : fmtWhen(i.testedAt!, i.now)}）：${verdict.text}',
      if (broken.isEmpty) '业务：没有断着的。',
      for (final c in broken) '${c.title}：${c.text}',
      if (i.crash?.found ?? false) '背夹死机过，摘要见 crash。',
    ],
    'selftest': {
      if (i.suite != null) 'suite': i.suite!.wire,
      if (i.testedAt != null) 'at': i.testedAt!.millisecondsSinceEpoch,
      'roots': verdict.roots,
      'items': [for (final r in diagRows(i.items)) _item(r.item)],
    },
    'chains': [
      for (final c in i.chains)
        {
          'id': c.id,
          'title': c.title,
          'level': c.level.name,
          'text': c.text,
          if (c.at != null) 'at': c.at!.millisecondsSinceEpoch,
          'steps': [
            for (final s in c.steps)
              if (s.st != StepSt.todo)
                {'name': s.name, 'st': s.st.name, 'layer': s.layer.wire, if (s.ms != null) 'ms': s.ms},
          ],
        },
    ],
    if (i.crash != null) 'crash': _crash(i.crash!),
    'services': [
      for (final e in i.services.entries)
        {
          'id': e.key.name,
          'phase': e.value.phase.name,
          if (e.value.lastOk != null) 'last_ok': e.value.lastOk!.millisecondsSinceEpoch,
          if (e.value.usedToday != null) 'used': e.value.usedToday,
          if (e.value.limitToday != null) 'limit': e.value.limitToday,
        },
    ],
    ..._trace(i),
  };
}

/// 用户同意后自动发的那份：只有埋点和版本（Prefs.sendTrace 的原话就是「把埋点发给我们」），自检、服务状态都不带。
Map<String, dynamic> buildTraceReport(ReportInput i) => {..._head(i), ..._trace(i)};

Map<String, dynamic> _head(ReportInput i) {
  final s = i.state, h = i.host;
  return {
    'schema': 'pisen.diag/1',
    'about': 'PISEN Next 诊断报告。不含日程、人名、号码、地址、说的话和密钥。',
    'made_at': i.now.millisecondsSinceEpoch,
    'phone': {
      'platform': h.platform,
      'model': _model(h.phoneModel),
      if (h is HostVersions) 'os': _ver((h as HostVersions).osVersion),
      if (h is HostVersions) 'app': _ver((h as HostVersions).appVersion),
      'proto': kProtoVersion,
    },
    if (s != null)
      'clip': {
        'connected': i.connected,
        'fw': {'p4': _ver(s.fw.p4), 'c6': _ver(s.fw.c6), 'res': _ver(s.fw.res), 'core': _ver(s.fw.core)},
        'boot_id': s.bootId,
        'boot_why': s.bootWhy.wire,
        'up_s': s.upS,
        'batt': s.batt,
        'batt_mv': s.battMv,
        'ext_power': s.extPower,
        if (s.temp != null) 'temp': s.temp,
        'screen': s.screen,
        'recording': s.rec != null,
        'ancs': s.ancs,
        'time_ok': s.timeOk,
        'pending': s.pending,
        // Wi-Fi 的名字和地址不带。
        'wifi': {'st': s.net.st.wire, if (s.net.rssi != null) 'rssi': s.net.rssi},
        'fs': {
          'st': s.fs.st.wire,
          'total': s.fs.total,
          'free': s.fs.free,
          'rec': s.fs.rec,
          'unsynced': s.fs.unsynced,
        },
      },
  };
}

Map<String, dynamic> _trace(ReportInput i) {
  final alias = <String, String>{};
  return {
    'trace_info': {'clip_seen': i.log.fwSeen, 'clip_lost': i.log.lost},
    'trace': [for (final e in i.evts) _evt(e, alias)],
  };
}

Map<String, dynamic> _evt(TraceEvt e, Map<String, String> alias) {
  final st = traceStep(e.n);
  final s = e.s;
  return {
    't': e.t,
    if (e.up > 0) 'up': e.up,
    // 名字只认表里有的：别的模块万一把内容当名字传进来，也漏不出去。
    'n': st == null ? 'other' : e.n,
    if (e.ok == false) 'ok': false,
    if (e.layer != null && e.layer != ELayer.none) 'layer': e.layer!.wire,
    if (e.a != null) 'a': e.a,
    if (e.b != null) 'b': e.b,
    if (e.c != null) 'c': e.c,
    if (s != null)
      's': e.ok == false && (kTraceCodes[st?.codes]?.containsKey(s) ?? false)
          ? s
          : alias[s] ??= '#${alias.length + 1}',
  };
}

Map<String, dynamic> _item(DiagItem i) {
  final def = diagDef(i.id);
  final raw = {for (final m in _pair.allMatches(i.extra ?? '')) m[1]!: m[2]!};
  return {
    'id': def == null ? 'other' : i.id,
    'st': i.st.wire,
    if (i.val != null) 'val': i.val,
    if (i.lo != null) 'lo': i.lo,
    if (i.hi != null) 'hi': i.hi,
    if (def != null && def.unit.isNotEmpty) 'unit': def.unit,
    if (def?.basis == DiagBasis.tbd) 'tbd': true,
    if (i.ms != null) 'ms': i.ms,
    'layer': layerOf(i).wire,
    if (raw.isNotEmpty) 'raw': raw,
  };
}

/// 原始测量值里只要「名字=数字」的。超过 10 位的数不要，免得把号码带出来。
final RegExp _pair = RegExp(
  r'\b([a-z][a-z0-9_]{0,11})=(-?\d{1,10}(?:\.\d{1,4})?)(?![\d.])',
  caseSensitive: false,
);

Map<String, dynamic> _crash(CrashGetRsp c) => {
  'found': c.found,
  if (c.pc != null && RegExp(r'^(0x)?[0-9a-fA-F]{1,16}$').hasMatch(c.pc!)) 'pc': c.pc,
  if (c.task != null && RegExp(r'^[a-z0-9_]{1,24}$').hasMatch(c.task!)) 'task': c.task,
  if (c.ver != null) 'ver': _ver(c.ver!),
  if (c.at != null && c.at! > 0) 'at': c.at! * 1000,
  if (c.size != null) 'size': c.size,
};

/// 版本号只许这些字符，别的一律当「看不懂」。
String _ver(String v) => RegExp(r'^[A-Za-z0-9.+\-_ ()]{1,40}$').hasMatch(v) ? v : '?';

/// 机型名是系统给的；有人把手机改名成「某某的 iPhone」，那种不要。
String _model(String m) => RegExp(r'^[A-Za-z0-9 ,.+\-_()]{1,40}$').hasMatch(m) ? m : '?';

/// 本地时间带时区，看的人不用猜。
String _t(DateTime t) {
  final l = t.toLocal(), z = l.timeZoneOffset;
  String two(int v) => v.toString().padLeft(2, '0');
  return '${l.year}-${two(l.month)}-${two(l.day)} ${two(l.hour)}:${two(l.minute)}:${two(l.second)}'
      ' ${z.isNegative ? '-' : '+'}${two(z.inMinutes.abs() ~/ 60)}:${two(z.inMinutes.abs() % 60)}';
}

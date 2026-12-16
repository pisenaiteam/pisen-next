/// 背夹上的 Wi-Fi。密码只从这里过一下手：不存、不进日志、不进错误文字。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../live.dart';
import 'consts.dart';
import 'core.dart';

class WifiRoom {
  WifiRoom(this._core);
  final LinkCore _core;
  final Cell<WifiView> cell = Cell(const WifiView());

  List<WifiAp> _found = const [];
  bool _scanning = false;

  /// 正在等结果的那一次连接。
  Completer<WifiNet>? _join;
  String _joining = '';

  void refresh() => cell.value = WifiView(
    net: _core.book.state?.net,
    saved: _core.book.wifi,
    found: _found,
    scanning: _scanning,
  );

  /// 解绑了，或者断线了：扫到的那些不作数了。
  void lost() {
    _found = const [];
    _scanning = false;
    if (_join case final c? when !c.isCompleted) c.completeError(BrainError.noClip);
    refresh();
  }

  /// 连上以后问一遍存着哪几个。
  Future<void> sync() async {
    if (!_core.book.caps.contains('wifi')) return;
    final r = await _core.call(const WifiListReq());
    _core.book.wifi = _tidy(r.saved);
    await _core.book.saveSoft();
    net(r.net);
  }

  /// 状态、wifi_evt 里都带着现在连得怎么样。
  void net(WifiNet n) {
    final b = _core.book;
    b.state = b.state?.copyWith(net: n);
    final up = n.st == EWifiSt.up ? n.ssid : null;
    b.wifi = [
      for (final a in b.wifi)
        WifiAp(
          ssid: a.ssid,
          rssi: a.ssid == up ? n.rssi : a.rssi,
          lock: a.lock,
          saved: true,
          up: a.ssid == up,
        ),
    ];
    if (_join case final c? when !c.isCompleted && n.ssid == _joining) {
      if (n.st == EWifiSt.up || n.st == EWifiSt.failed || (n.st == EWifiSt.idle && n.err != null)) {
        c.complete(n);
      }
    }
    _core.changed();
  }

  void event(PushWifiEvt e) {
    if (e.scan case final List<WifiAp> l) _found = _tidy(l).take(kWifiFound).toList();
    net(e.net);
  }

  /// 去掉没名字的、名字重复的只留信号最强的，强的在前。名字是路由器起的，长度不可信。
  static List<WifiAp> _tidy(List<WifiAp> l) {
    final best = <String, WifiAp>{};
    for (final a in l) {
      if (a.ssid.trim().isEmpty || utf8.encode(a.ssid).length > kSsidMax) continue;
      final old = best[a.ssid];
      if (old == null || (a.rssi ?? -127) > (old.rssi ?? -127)) best[a.ssid] = a;
    }
    return best.values.toList()..sort((a, b) => (b.rssi ?? -127).compareTo(a.rssi ?? -127));
  }

  Future<void> scan() async {
    if (_scanning) return;
    _needWifi();
    _scanning = true;
    refresh();
    try {
      final r = await _core.call(const WifiScanReq());
      await _core.ops.wait(r.opId, kWifiScan);
    } finally {
      _scanning = false;
      refresh();
    }
  }

  Future<void> set(String ssid, {String? password, bool hidden = false}) async {
    _needWifi();
    // 名字前后的空格是名字的一部分，不能替用户去掉
    final n = utf8.encode(ssid).length;
    if (ssid.trim().isEmpty || n > kSsidMax) {
      throw const BrainError('先选一个 Wi-Fi，或填上它的名字。', code: 'bad_ssid');
    }
    final psk = password ?? '';
    final known = _core.book.wifi.any((a) => a.ssid == ssid);
    final open = _found.any((a) => a.ssid == ssid && a.lock != true);
    if (psk.isEmpty && !known && !open && !hidden) {
      throw const BrainError('填一下 Wi-Fi 密码，再连。', code: 'bad_psk');
    }
    if (psk.isNotEmpty && !_okPsk(psk)) {
      throw const BrainError('Wi-Fi 密码至少 8 位，再看一下有没有漏。', code: 'bad_psk');
    }
    final wait = _join = Completer<WifiNet>();
    wait.future.ignore();
    _joining = ssid;
    try {
      try {
        await _core.call(WifiSetReq(ssid: ssid, psk: psk.isEmpty ? null : psk, hidden: hidden ? true : null));
      } on BrainError catch (e) {
        _core.k.trace(TraceName.wifiSet, ok: false, s: e.code);
        if (e.code == ClipErr.noSpace) {
          throw const BrainError('背夹记的 Wi-Fi 满了。先删掉一个不用的。', code: 'wifi_full');
        }
        rethrow;
      }
      _core.k.trace(TraceName.wifiSet);
      final WifiNet r;
      try {
        r = await wait.future.timeout(kWifiJoin);
      } on TimeoutException {
        throw BrainError('背夹还没连上「$ssid」。让它靠近路由器，过一会儿再看。', fix: Fix.retry, code: 'wifi_join');
      }
      if (r.st != EWifiSt.up) throw BrainError(_why(ssid, r.err), fix: Fix.retry, code: 'wifi_join');
      _core.k.trace(TraceName.wifiOk, a: r.rssi);
      // 背夹已经存下了，重新问一遍列表；问不到也不影响已经连上
      await sync().then((_) {}, onError: (Object _) {});
    } on BrainError catch (e) {
      if (e.code == 'wifi_join') _core.k.trace(TraceName.wifiOk, ok: false, s: e.code);
      rethrow;
    } finally {
      if (identical(_join, wait)) _join = null;
    }
  }

  static bool _okPsk(String p) {
    if (p.length < kPskMin || p.length > kPskMax) return false;
    return p.codeUnits.every((c) => c >= 0x20 && c < 0x7f);
  }

  /// 原因名见 protocol.json 的 net.err。
  static String _why(String ssid, String? err) => switch (err) {
    'psk' => '没连上「$ssid」，密码不对。看一下大小写，再输一遍。',
    'nofound' => '没找到「$ssid」。看看路由器开着没有、离得近不近。背夹只能用 2.4 GHz 的 Wi-Fi，5 GHz 的它看不到。',
    'no_ip' => '连上了「$ssid」，但它没给地址。重启一下路由器，或换一个 Wi-Fi。',
    'lost' => '「$ssid」刚连上又断了。让背夹离路由器近一点，再试一次。',
    'c6' => '背夹的 Wi-Fi 这会儿没准备好。过一会儿再试；还不行就重启背夹。',
    _ => '没连上「$ssid」。看看密码对不对、热点还开着没有，再试一次。',
  };

  Future<void> remove(String ssid) async {
    _needWifi();
    try {
      await _core.call(WifiDelReq(ssid: ssid));
    } on BrainError catch (e) {
      // 背夹上本来就没有，等于已经删了
      if (e.code != ClipErr.notFound) rethrow;
    }
    _core.book.wifi = [
      for (final a in _core.book.wifi)
        if (a.ssid != ssid) a,
    ];
    refresh();
    await _core.book.saveSoft();
  }

  void _needWifi() {
    _core.need();
    if (!_core.book.caps.contains('wifi')) {
      throw const BrainError('这台背夹现在用不了 Wi-Fi。重启背夹再试；还不行就去「硬件自检」查一下。', code: ClipErr.notSupported);
    }
  }
}

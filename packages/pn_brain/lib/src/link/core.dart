/// link 模块各个部分共用的东西：存盘、推送登记表、现在这条连接、发请求。
library;

import 'dart:async';
import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../kernel.dart';
import '../live.dart';
import 'errors.dart';
import 'lan.dart';
import 'line.dart';
import 'ops.dart';
import 'pushes.dart';
import 'saved.dart';

class LinkCore {
  LinkCore(this.k, this.ms) : book = LinkBook(k);
  final Kernel k;
  final LinkBook book;
  late final PushDesk desk = PushDesk(() => k.trace);
  final OpBox ops = OpBox();
  final Cell<bool> ready = Cell(false);

  /// 现在能用的连接。只能升级的（[Line.old]）也在这里，[ready] 仍是假。
  Line? line;

  /// 正在办长活的人。
  final Set<String> busy = {};

  /// 上次局域网连不上是什么时候。跟着手机所在的网络走，不跟着蓝牙连接走，所以断线重连也不清。
  int? lanFailedMs;

  /// 蓝牙断了、还有人在用的那条局域网。
  LanLine? lanLeft;

  /// 有东西变了，重新算界面。由 LinkModule 接上。
  void Function() changed = () {};

  /// 单调时钟，毫秒。手机改时间不影响它。
  final int Function() ms;

  bool get iphone => k.host.platform == 'ios';

  /// 版本对不上时只放行这些（docs/02 第 12 节）。
  static bool _okWhenOld(String op) => op.startsWith('ota_') || op == 'state_get';

  Future<R> call<R>(ClipRequest<R> r) async {
    final l = line;
    if (l == null || !l.client.isUp || (!ready.value && !(l.old && _okWhenOld(r.op)))) {
      throw BrainError.noClip;
    }
    if (l.syncing) l.count(r);
    try {
      return await l.client.request(r);
    } on ClipError catch (e) {
      throw brainOf(e);
    }
  }

  /// 界面上点的操作先过这里：现在办不了就说清楚为什么。
  void need() {
    if (ready.value) return;
    if (line?.old ?? false) {
      throw const BrainError('背夹和手机的版本对不上，这件事还办不了。先去升级。', fix: Fix.upgrade, code: 'too_old');
    }
    throw BrainError.noClip;
  }

  /// 背夹自己连着 Wi-Fi，局域网直连才有可能。
  bool get wifiUp => book.state?.net.st == EWifiSt.up;
}

/// 一次补发一共发了几条、多少字节，给 sess.sync 用。
int bytesOf(ClipRequest<Object?> r) => utf8.encode(jsonEncode(r.toJson())).length;

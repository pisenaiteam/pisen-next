/// 绑定、换手机、重新配对、解绑、恢复出厂以后怎么办。流程见 docs/02 第 5 节，
/// 和背夹来回的那几步由协议包的 [BindFlow] 走，这里管：占用蓝牙、落盘、进度、失败怎么说、断了怎么接着办。
///
/// 哪一步以后不能再当没发生过：
/// - 添加：背夹收下令牌后是「待提交」，10 分钟没提交它自己清掉，所以提交之前都能放弃。
/// - 换手机、重新配对：背夹存下新钥匙就生效，没有「待提交」。所以写之前先落盘，写了就不能丢。
/// - 解绑：签过名的命令一到手就落盘，之后 App 被杀、背夹不在身边都会接着办。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../host.dart';
import '../ids.dart';
import '../live.dart';
import 'adverts.dart';
import 'consts.dart';
import 'core.dart';
import 'dialer.dart';
import 'errors.dart';
import 'line.dart';
import 'saved.dart';
import 'words.dart';

/// 用户走开了。
class _GaveUp implements Exception {
  const _GaveUp();
}

/// 一次添加、换手机或重新配对。
class _Flow {
  _Flow(this._out, this.t0);
  final StreamController<BindProgress> _out;
  final int t0;
  Line? line;
  String? deviceId;
  int? code;

  bool cancelled = false;

  /// 背夹已经认了，或者说不准认没认：用户走开也要在后台办完。
  bool fixed = false;

  /// 用户走开了；这一次全办完了。
  final Completer<void> left = Completer(), over = Completer();

  void emit(BindStage s, {String text = '', bool clipOk = false}) {
    if (cancelled || _out.isClosed) return;
    _out.add(
      BindProgress(
        s,
        code: s == BindStage.code ? code : null,
        clipOk: clipOk,
        deviceId: deviceId,
        text: text,
      ),
    );
  }

  void end(BindProgress p) {
    if (!cancelled && !_out.isClosed) _out.add(p);
    unawaited(_out.close());
  }

  void cancel() {
    if (cancelled || _out.isClosed) return;
    cancelled = true;
    left.complete();
    if (!fixed) unawaited(line?.close());
  }
}

class Binder {
  Binder(this._core, this._dialer, this._adverts);
  final LinkCore _core;
  final Dialer _dialer;
  final Adverts _adverts;

  _Flow? _flow;
  Timer? _reports;
  bool _reporting = false;

  /// 正在忘掉一台背夹。没忘完不能绑新的，不然新绑的会被一起忘掉。
  Future<void>? _leaving;

  LinkBook get _book => _core.book;
  HostLinks get _links => _core.k.host.links;
  Future<Issuer> get _issuer => _core.k.cloud.issuer();

  /// 谁签的：1 云端 2 这台手机。
  int get _signer => _core.k.cloud.on ? 1 : 2;

  void start() {
    _reports = Timer.periodic(kReportEvery, (_) => report());
    // 上次清到一半就被杀了
    if (_book.gone) Timer(kAfterStart, leave);
  }

  Future<void> stop() async {
    _reports?.cancel();
    await quit();
  }

  /// 手上的添加不要了，等它真停下。清空手机数据之前也要叫：用户走开后还在后台办的那种，晚一步会把记录又写回来。
  Future<void> quit() async {
    final f = _flow;
    if (f == null) return;
    f.cancel();
    unawaited(f.line?.close());
    await f.over.future;
  }

  /* ================= 添加、换手机、重新配对 ================= */

  Stream<BindProgress> bind(ClipAdv adv) => _run((f) => _bind(f, adv));
  Stream<BindProgress> repair() => _run((f) => _repair(f, '配对好了，账号和数据都还在。'));
  Stream<BindProgress> swapHere() => _run(_swapHere);

  Stream<BindProgress> _run(Future<BindProgress> Function(_Flow f) body) {
    _Flow? me;
    late final StreamController<BindProgress> out;
    out = StreamController(
      onListen: () async {
        final f = me = _Flow(out, _core.ms());
        // 刚才那次用户已经走开了，只是还没收完尾
        while (_flow?.cancelled ?? false) {
          await _flow!.over.future;
        }
        if (_flow != null) return f.end(_no(BindFail.other, '正在添加另一台，先等它办完。'));
        _flow = f;
        await _leaving;
        BindProgress last;
        try {
          if (f.cancelled) throw const _GaveUp();
          _book.needLoaded();
          _dialer.needRadio();
          _dialer.pause();
          last = await body(f);
        } on Object catch (e) {
          last = await _failed(f, e);
        }
        _flow = null;
        f.over.complete();
        _dialer.resume();
        f.end(last);
      },
      onCancel: () => me?.cancel(),
    );
    return out.stream;
  }

  static BindProgress _no(BindFail why, String text, [Fix fix = Fix.none]) =>
      BindProgress(BindStage.failed, fail: why, text: text, fix: fix);

  /// 说不准背夹收没收下的几种。
  static const Set<String> _unsure = {
    BindError.linkLost,
    BindError.noReply,
    BindError.netDown,
    BindError.staleBond,
  };

  Future<BindProgress> _failed(_Flow f, Object e) async {
    unawaited(f.line?.close());
    _traceFail(f, e);
    // 写过去了、没听到准信：留着，背夹在身边时接着办
    final unsure = e is BindError ? _unsure.contains(e.code) : true;
    final keep = _book.next != null && unsure && (f.fixed || !f.cancelled);
    if (_book.next != null && !keep) {
      try {
        _book.cur == null ? await _book.forget() : await _book.hold(cur: _book.cur);
      } on Object {
        // 删不掉也不要紧：下次连上，看到背夹不认它，会再删一次
      }
    }
    if (f.cancelled) return _no(BindFail.cancelled, '已取消。');
    if (keep && !(e is BindError && e.code == BindError.staleBond)) {
      return BindProgress(
        BindStage.failed,
        deviceId: f.deviceId,
        fail: e is BindError && e.code == BindError.netDown ? BindFail.net : BindFail.linkLost,
        text: e is BindError && e.code == BindError.netDown
            ? '只差最后一步了，可是手机连不上网。连上网、背夹在身边，会自己办完。'
            : '只差最后一步，背夹断开了。让它靠近手机，会自己办完，不用重新添加。',
        fix: Fix.connect,
      );
    }
    return switch (e) {
      final BindError x => bindFailed(x, deviceId: f.deviceId),
      final LinkClosed x => bindLinkFailed(x, deviceId: f.deviceId),
      final ClipError x when x.kind == ClipErrKind.closed => bindLinkFailed(
        LinkClosed(x.detail),
        deviceId: f.deviceId,
      ),
      ClipError() => bindFailed(const BindError(BindError.noReply), deviceId: f.deviceId),
      final BrainError x => BindProgress(
        BindStage.failed,
        deviceId: f.deviceId,
        fail: switch (x.code) {
          'bt_off' => BindFail.btOff,
          'bt_denied' => BindFail.btDenied,
          _ => BindFail.other,
        },
        text: x.text,
        fix: x.fix,
      ),
      _ => _no(BindFail.other, '手机没存下来，多半是空间满了。清一清再添加。', Fix.retry),
    };
  }

  /// 连上一台，连着试 [tries] 次。
  Future<Line> _reach(_Flow f, String remoteId, {int tries = kBindConnTries}) async {
    for (var i = 1; ; i++) {
      try {
        final dial = _links.connect(remoteId);
        final link = await Future.any<ClipLink?>([dial, f.left.future.then((_) => null)]);
        if (link == null || f.cancelled) {
          // 不等它了，晚到的线路当场关掉
          unawaited(dial.then((l) => l.close(), onError: (Object _) {}));
          throw const _GaveUp();
        }
        _core.k.trace(TraceName.bindConn, a: i);
        return f.line = _dialer.open(link, remoteId);
      } on LinkClosed catch (e) {
        if (f.cancelled) throw const _GaveUp();
        final again = e.reason == 'timeout' || (e.reason ?? '').startsWith('lost');
        if (again && i < tries) continue;
        _core.k.trace(TraceName.bindConn, ok: false, a: bleWhy(e));
        rethrow;
      }
    }
  }

  /// 读设备信息，顺便看看它有没有带着上一次绑定结束的证明。
  Future<DevInfo> _info(_Flow f) async {
    final info = await f.line!.client.readDevInfo();
    _core.k.trace(TraceName.bindInfo);
    f.deviceId = info.deviceId;
    await noteEnded(info);
    return info;
  }

  Future<BindFlow> _steps(_Flow f, {required bool renew}) async {
    final l = f.line!;
    return BindFlow(
      client: l.client,
      issuer: await _issuer,
      phoneId: _book.phoneId,
      phoneName: cut(_core.k.host.phoneModel, _kPhoneName),
      save: (r) async {
        // 换手机、重新配对：接下来这一写背夹就认了
        if (renew) f.fixed = true;
        await _keep(r, l.remoteId);
      },
      onStep: (s) => _step(f, s, renew: renew),
      onNumber: (n) {
        f.code = n;
        f.emit(BindStage.code, text: _kSame);
      },
    );
  }

  static const String _kSame = '看一下手机和背夹上的六位数是不是一样，一样就两边都确认。';

  /// 协议包走到哪一步 → 界面上的哪一步、埋点里的哪一步。
  void _step(_Flow f, BindStep s, {required bool renew}) {
    final t = _core.k.trace;
    switch (s) {
      case BindStep.info:
        break;
      case BindStep.check:
        f.emit(BindStage.owner);
      case BindStep.token:
        if (!renew) f.emit(BindStage.ready, text: '这次添加 5 分钟内有效。');
      case BindStep.pair:
        t(TraceName.bindToken, a: _signer);
        // 真手机上六位数由系统弹窗显示，我们拿不到，只能请用户自己对
        f.emit(BindStage.code, text: _kSame);
      case BindStep.write:
        t(TraceName.bindPair);
        f
          ..emit(BindStage.code, clipOk: true)
          ..emit(BindStage.secure)
          ..emit(BindStage.verify);
      case BindStep.confirm:
        t(TraceName.bindOk);
        f.fixed = true;
        f.emit(BindStage.commit);
      case BindStep.commit:
        break;
      case BindStep.done:
        t(TraceName.bindCommit);
    }
  }

  void _traceFail(_Flow f, Object e) {
    if (e is! BindError) return;
    // 用户自己走开的，不算背夹或手机的错
    final user = f.cancelled ? ELayer.user : null;
    void no(String step, {int? a, String? s}) => _core.k.trace(step, ok: false, layer: user, a: a, s: s);
    switch (e.step) {
      case BindStep.info:
        no(TraceName.bindInfo, a: TraceWhy.bleLost);
      case BindStep.check || BindStep.token:
        no(TraceName.bindToken, s: e.code);
      case BindStep.pair:
        no(TraceName.bindPair, a: e.code == BindError.linkLost ? TraceWhy.bleLost : TraceWhy.blePairFail);
      case BindStep.write:
        no(TraceName.bindOk, a: bindWhy(e.code));
      case BindStep.confirm || BindStep.commit:
        no(TraceName.bindCommit, a: bindWhy(e.code));
      case BindStep.done || null:
        break;
    }
  }

  /// 绑定记录落盘。先写是哪一台，再写钥匙：中间被杀，重启后按钥匙认。
  Future<void> _keep(BindRecord r, String remoteId) async {
    final same = _book.record?.deviceId == r.deviceId && !_book.unbinding && _book.reset == null;
    if (!same) {
      await _book.begin(r.deviceId, remoteId);
      await _book.holdUnbind(null);
    }
    if (r.committed) {
      await _book.hold(cur: r);
    } else {
      await _book.hold(cur: _book.cur, next: r);
    }
    if (_book.remoteId != remoteId) {
      _book.remoteId = remoteId;
      await _book.save();
    }
    _core.changed();
  }

  Future<BindProgress> _bind(_Flow f, ClipAdv adv) async {
    final t = _core.k.trace;
    t(TraceName.bindOpen);
    t(TraceName.bindFound, a: adv.rssi);
    final cur = _book.cur;
    final mine = cur != null && _book.reset == null && !_book.unbinding;
    if (mine && tailOf(cur.deviceId) != adv.tail) {
      return _no(BindFail.other, '这部手机已经绑着一台背夹了。先把原来那台解绑，再添加新的。');
    }
    final owed = _book.unbinding ? _book.deviceId : null;
    f.emit(BindStage.genuine);
    final l = await _reach(f, adv.remoteId);
    final info = await _info(f);
    final want = _adverts.expected[adv.remoteId];
    if (want != null && want != info.deviceId) {
      return _no(BindFail.unknownDevice, '附近这台不是你扫的那一台。把要添加的背夹靠近手机，再扫一次。', Fix.retry);
    }
    if (info.proto < kProtoMin) {
      return _no(BindFail.clipOld, '这台背夹的版本太旧，现在的 App 添加不了。把设备 ID 发给客服，帮你升级。');
    }
    if (_book.unbinding && info.deviceId == _book.deviceId && info.st != EBindSt.unbound) {
      return _no(BindFail.other, '这台背夹还在解绑，等它清干净再添加。大约要几秒。', Fix.retry);
    }
    // 在列表里点了自己那台：手机系统里的配对没了，重新配对就好，不用重新绑
    if (mine && info.st == EBindSt.bound && info.bindId != null && bytesEqual(info.bindId!, cur.bindId)) {
      return _renew(f, info, '配对好了，账号和数据都还在。');
    }
    final next = _book.next;
    await (await _steps(f, renew: false)).bind(unfinished: next?.deviceId == info.deviceId ? next : null);
    final left = owed == null || owed == info.deviceId ? '' : '上一台背夹没等到它确认解绑。以后再见到它，在它上面恢复出厂就能重新用。';
    return _welcome(f, l, info, left);
  }

  Future<BindProgress> _repair(_Flow f, String done) async {
    final cur = _book.cur;
    if (cur == null || _book.reset != null) return _no(BindFail.other, '还没有背夹，不用重新配对。先添加一台。');
    if (_book.unbinding) return _no(BindFail.other, '这台背夹正在等着解绑。让它靠近手机，办完以后再重新添加。');
    f.deviceId = cur.deviceId;
    f.emit(BindStage.ready, text: '让背夹靠近手机。');
    await _reachOwn(f, cur.deviceId);
    final info = await _info(f);
    if (info.deviceId != cur.deviceId) {
      return bindLinkFailed(const LinkClosed('timeout'), deviceId: cur.deviceId);
    }
    return _renew(f, info, done);
  }

  /// 先按老编号连；手机「忽略此设备」以后编号可能变了，再按尾号找。
  Future<void> _reachOwn(_Flow f, String deviceId) async {
    final rid = _book.remoteId;
    if (rid != null) {
      try {
        await _reach(f, rid, tries: 1);
        return;
      } on LinkClosed catch (e) {
        if (e.reason == 'radio_off' || e.reason == 'unauthorized') rethrow;
      }
    }
    final a = await _adverts.find((a) => a.tail == tailOf(deviceId) && a.remoteId != rid, kSwapScan);
    if (a == null) throw const LinkClosed('timeout');
    await _reach(f, a.remoteId);
  }

  /// 换手机（typ 3）：背夹上的东西都留着，只换手机和会话密钥。
  Future<BindProgress> _renew(_Flow f, DevInfo info, String done) async {
    if (info.st == EBindSt.unbound) {
      await clipIsEmpty(info);
      return _no(BindFail.other, '这台背夹已经清空过，上面的绑定没了。回到「背夹」页，按提示重新添加。');
    }
    await _swap(await _steps(f, renew: true), _book.next);
    return _welcome(f, f.line!, info, done);
  }

  /// 背夹认了、钥匙也存好了，只是跟签发方登记那一步没成：算办成。
  /// 下次连上时 account 的心跳带着背夹的绑定编号，云端自己对上（cloud/docs/接口.md 第 3 节）。
  Future<void> _swap(BindFlow flow, BindRecord? unfinished) async {
    try {
      await flow.swap(unfinished: unfinished);
    } on BindError catch (e) {
      if (e.step != BindStep.confirm || _book.next != null) rethrow;
      _core.k.trace(TraceName.bindCommit, ok: false, a: bindWhy(e.code));
    }
  }

  Future<BindProgress> _swapHere(_Flow f) async {
    const done = '背夹只认这部手机了。旧手机上，记得在蓝牙设置里忽略 PISEN 背夹。';
    if (_book.cur != null && _book.reset == null) return _repair(f, done);
    if (!_core.k.cloud.on) {
      return _no(BindFail.other, '还没有登录账号，背夹只认原来那部手机。先在旧手机上解绑，或者在背夹上恢复出厂，再点「添加设备」。');
    }
    f.emit(BindStage.owner, text: '正在核对是你的账号。');
    final near = [
      for (final a in await _adverts.around(kSwapScan))
        if (a.bound) a,
    ];
    for (final a in near.take(kSwapMax)) {
      if (f.cancelled) throw const _GaveUp();
      try {
        await _reach(f, a.remoteId, tries: 1);
        final info = await _info(f);
        if (info.st != EBindSt.bound) {
          await f.line?.close();
          continue;
        }
        f.emit(BindStage.ready, text: '找到了，正在换成用这部手机。');
        await _swap(await _steps(f, renew: true), null);
        return await _welcome(f, f.line!, info, done);
      } on LinkClosed {
        if (f.fixed) rethrow;
      } on ClipError {
        if (f.fixed) rethrow;
      } on BindError catch (e) {
        // 别人的背夹，看下一台
        if (f.fixed || !const {'NOT_OWNER', 'UNKNOWN_DEVICE', 'BLOCKED', BindError.taken}.contains(e.code)) {
          rethrow;
        }
      }
      await f.line?.close();
    }
    return _no(BindFail.other, '附近没找到你账号下的背夹。让它亮着屏、靠近手机，再试一次。', Fix.retry);
  }

  /// 背夹认了：接着用这条线路，iPhone 上再请用户允许通知。
  Future<BindProgress> _welcome(_Flow f, Line l, DevInfo info, String done) async {
    BindProgress end(String text) => BindProgress(BindStage.done, deviceId: f.deviceId, text: text);
    _adverts.expected.remove(l.remoteId);
    final ok = await _dialer.adopt(l, info);
    if (!ok) return end('${done.isEmpty ? '绑好了。' : done}背夹刚断开了一下，靠近手机会自己连上。');
    unawaited(
      l.synced.then((_) {
        final up = l.client.isUp;
        _core.k.trace(TraceName.bindDone, ok: up, a: _core.ms() - f.t0, s: up ? null : ClipError.linkLost);
      }),
    );
    if (l.old) return end(_dialer.appOld ? '绑好了。手机 App 版本太旧，先更新 PISEN 再用。' : '绑好了。背夹版本太旧，先升级背夹再用。');
    if (!_core.iphone || f.cancelled) return end(done);
    f.emit(BindStage.notify, text: 'iPhone 会问要不要共享通知，点「允许」，来电和消息才会显示在背夹上。');
    if (!await _ancs(f, l)) {
      const skip = '通知共享还没打开，来电不会显示在背夹上。$kAncsWhereLong';
      return end(done.isEmpty ? skip : '$done$skip');
    }
    f.emit(BindStage.test);
    try {
      // 走 iPhone 自己的通知：背夹显示出来，就说明来电、消息也能显示
      await _core.k.host.notifier.show('link-test', NoteKind.system, 'PISEN', '这是一条测试通知');
      await Future.any([Future<void>.delayed(kTestShow), f.left.future]);
    } on Object {
      // 弹不出来多半是没给通知权限，不影响已经绑好
    }
    return end(done);
  }

  Future<bool> _ancs(_Flow f, Line l) {
    if (_book.ancs.value) return Future.value(true);
    return Future.any<bool>([
      _book.ancs.changes.firstWhere((v) => v, orElse: () => false),
      Future<bool>.delayed(kAncsWait, () => false),
      l.client.closed.then((_) => false),
      f.left.future.then((_) => false),
    ]);
  }

  /* ================= 上次没办完的 ================= */

  /// 连上以后发现有一份写过去、还没确定的。返回 null = 这事了结了，接着往下核对。
  Future<CheckEnd?> finishWrite(Line l, DevInfo info) async {
    final next = _book.next!;
    if (info.bindId == null || !bytesEqual(info.bindId!, next.bindId)) {
      // 没写进去，或者 10 分钟没提交，背夹自己清掉了
      await _drop();
      return _book.cur == null ? CheckEnd.stop : null;
    }
    final flow = BindFlow(
      client: l.client,
      issuer: await _issuer,
      phoneId: _book.phoneId,
      phoneName: cut(_core.k.host.phoneModel, _kPhoneName),
      save: (r) => _keep(r, l.remoteId),
      onStep: (s) {
        if (s == BindStep.done) _core.k.trace(TraceName.bindCommit);
      },
    );
    try {
      // 背夹那边已经算数的，只差我们记下；待提交的接着提交
      info.st == EBindSt.pending ? await flow.bind(unfinished: next) : await _swap(flow, next);
      return null;
    } on BindError catch (e) {
      _core.k.trace(TraceName.bindCommit, ok: false, a: bindWhy(e.code));
      if (_unsure.contains(e.code)) return CheckEnd.retry;
      await _drop();
      _core.k.banner.value = AppBanner('上次没添加成', bindFailed(e).text, level: Level.warn);
      return CheckEnd.stop;
    }
  }

  Future<void> _drop() => _book.cur == null ? _book.forget() : _book.hold(cur: _book.cur);

  /* ================= 解绑 ================= */

  Stream<UnbindProgress> unbind() {
    var left = false;
    late final StreamController<UnbindProgress> out;
    out = StreamController(
      onListen: () async {
        UnbindProgress last;
        try {
          last = await _unbind((p) {
            if (!left) out.add(p);
          }, () => left);
        } on BrainError catch (e) {
          last = UnbindProgress(UnbindStage.failed, text: e.text);
        } on Object {
          last = const UnbindProgress(UnbindStage.failed, text: '手机没存下来，多半是空间满了。清一清再试。');
        }
        if (!left) out.add(last);
        unawaited(out.close());
      },
      onCancel: () {
        left = true;
      },
    );
    return out.stream;
  }

  Future<UnbindProgress> _unbind(void Function(UnbindProgress p) emit, bool Function() left) async {
    UnbindProgress no(String text) => UnbindProgress(UnbindStage.failed, text: text);
    _book.needLoaded();
    if (_flow != null) return no('正在添加背夹，等它办完再解绑。');
    await _leaving;
    final rec = _book.record;
    if (_book.reset != null) {
      // 背夹早就清空了，没什么要它确认的
      await answerReset(ResetAnswer.release);
      return const UnbindProgress(UnbindStage.done);
    }
    if (rec == null) return no('还没有绑背夹，不用解绑。');
    emit(const UnbindProgress(UnbindStage.check));
    final t = _core.k.trace;
    if (_book.cur == null) {
      // 添加到一半的：背夹自己 10 分钟后会清掉
      _dialer.halt();
      await _book.forget();
      _core.changed();
      return const UnbindProgress(UnbindStage.done);
    }
    if (!_book.unbinding) {
      t(TraceName.unbindAsk);
      final SignedCmd cmd;
      try {
        cmd = await (await _issuer).unbind(rec.deviceId, rec.bindId);
      } on BindError catch (e) {
        t(TraceName.unbindGrant, ok: false, s: e.code);
        return no(e.code == BindError.netDown ? '要联网才能解绑。连上网再试一次。' : sentence(e.userText));
      } on BrainError catch (e) {
        t(TraceName.unbindGrant, ok: false, s: e.code);
        return no(e.text);
      }
      if (left()) return no('已取消。');
      t(TraceName.unbindGrant, a: _signer);
      await _book.holdUnbind(cmd);
    }
    final l = _dialer.lend();
    _core.changed();
    if (l == null) {
      _dialer.resume();
      return _later();
    }
    emit(const UnbindProgress(UnbindStage.tell));
    final end = await _relay(
      l,
      () => emit(const UnbindProgress(UnbindStage.wipe, text: '正在清掉配对、账号、设置和背夹上的录音。')),
    );
    switch (end) {
      case null:
        unawaited(l.close());
        _dialer.resume();
        return _later();
      case false:
        _dialer.resume();
        return no(_kRefused);
      case true:
        await leave();
        return UnbindProgress(
          UnbindStage.done,
          needForget: _core.iphone,
          text: _core.iphone ? '还差一步：$_kForget' : '',
        );
    }
  }

  static const String _kForget = '在 iPhone 的「设置 › 蓝牙」里找到 PISEN 背夹，点「忽略此设备」。不清掉，下次配对可能连不上。';
  static const String _kRefused = '背夹没认出这次解绑。在背夹的「设置」里恢复出厂，一样能清干净。';

  UnbindProgress _later() =>
      const UnbindProgress(UnbindStage.pending, text: '背夹不在身边，先记下了。它下次连上手机时，会自己清掉配对和账号；在那之前，别的账号也绑不了。');

  /// 把解绑命令交给背夹。true = 它清完了，false = 它不认，null = 没听到准信，下次再来。
  Future<bool?> _relay(Line l, void Function() onWipe) async {
    final cmd = _book.unbindCmd!, t = _core.k.trace;
    final BindEvt evt;
    try {
      evt = await l.client.bindWrite(Chan.signedCmd, cmd.toJson(), op: 'unbind');
    } on ClipError catch (e) {
      final closed = e.kind == ClipErrKind.closed;
      t(TraceName.unbindSend, ok: false, a: closed ? TraceWhy.bindLinkLost : TraceWhy.bindNoReply);
      return null;
    }
    // 它已经不是绑着的了：上次办成了、回话丢了
    if (evt.code == 'NOT_BOUND') {
      t(TraceName.unbindSend);
      unawaited(l.close());
      return true;
    }
    if (!evt.ok) {
      t(TraceName.unbindSend, ok: false, a: bindWhy(evt.code));
      unawaited(l.close());
      if (evt.code == 'STORE_FAIL') return null;
      await _book.holdUnbind(null);
      _core.changed();
      return false;
    }
    if (evt.mac case final mac?) {
      _book.acks.add(UnbindAck(cmd.content.deviceId, hexEncode(cmd.content.cmdId!), hexEncode(mac)));
      if (_book.acks.length > kReportKeep) _book.acks.removeAt(0);
      await _book.saveSoft();
    }
    t(TraceName.unbindSend);
    onWipe();
    // 清完它自己会断开
    await l.client.closed.timeout(kWipeWait, onTimeout: () => null);
    unawaited(l.close());
    return true;
  }

  /// 等解绑的背夹回来了。
  Future<CheckEnd> deliver(Line l, DevInfo info) async {
    final ours = info.bindId != null && bytesEqual(info.bindId!, _book.cur!.bindId);
    if (info.st == EBindSt.unbinding) return CheckEnd.retry;
    if (info.st == EBindSt.bound && ours) {
      final end = await _relay(l, () {});
      if (end == null) return CheckEnd.retry;
      if (!end) {
        _core.k.banner.value = const AppBanner('没解绑成', _kRefused, level: Level.warn);
        return CheckEnd.retry;
      }
    }
    // 走到这里，它要么刚清完，要么早就空了，或者已经是别人的
    unawaited(
      leave(
        banner: AppBanner(
          '已经解绑',
          _core.iphone ? '背夹回来后自己清干净了。还差一步：$_kForget' : '背夹回来后自己清干净了。',
          level: Level.ok,
        ),
      ),
    );
    return CheckEnd.stop;
  }

  /// 背夹那边已经清完：别的模块挨个清掉只对那台背夹有意义的东西，再忘掉它。
  /// 先记一笔「清到一半」，中途被杀重启后接着清。
  Future<void> leave({AppBanner? banner}) => _leaving ??= _leave(banner).whenComplete(() => _leaving = null);

  Future<void> _leave(AppBanner? banner) async {
    _dialer.halt();
    _book.gone = true;
    await _book.saveSoft();
    _core.changed();
    await _tellModules();
    _book.swapped = false;
    final unbound = _book.reset == null;
    try {
      if (unbound) {
        await _book.forget();
      } else {
        await _book.hold();
        _book.gone = false;
        await _book.save();
      }
      if (unbound) _core.k.trace(TraceName.unbindGone);
    } on Object {
      // 没存成的话，重启后还会再清一次
      if (unbound) _core.k.trace(TraceName.unbindGone, ok: false);
    }
    _dialer.resume();
    if (banner != null) _core.k.banner.value = banner;
    _core.changed();
    unawaited(report());
  }

  Future<void> _tellModules() async {
    for (final m in _core.k.modules) {
      try {
        await m.unbound().timeout(kUnboundLimit);
      } on Object {
        // 一个出错不耽误其余的
      }
    }
  }

  /// 没等到上一台确认解绑就绑了这一台：别的模块先丢掉上一台的同步进度，再和这一台对账。
  Future<void> dropPrevious() async {
    if (!_book.swapped) return;
    await _tellModules();
    _book.swapped = false;
    await _book.saveSoft();
  }

  /* ================= 恢复出厂 ================= */

  /// 手里有钥匙，背夹却说没绑定。
  Future<void> clipIsEmpty(DevInfo info) async {
    final e = info.ended;
    final byUnbind = e != null && e.why == EEndedWhy.unbind && e.bindId == hexEncode(_book.cur!.bindId);
    // 在别处解的绑（账号里、别的手机上），不用问用户是不是本人
    byUnbind
        ? unawaited(leave(banner: const AppBanner('背夹已经解绑', '它不再连这部手机了。要接着用，重新添加一次。')))
        : await _wasReset();
  }

  Future<void> _wasReset() async {
    _book.reset = ResetMark(toSec(_core.k.now()));
    _book.gone = true;
    await _book.saveSoft();
    unawaited(
      leave(banner: AppBanner('你的背夹 ${tailOf(_book.deviceId ?? '')} 恢复了出厂', '是你本人操作的吗？', level: Level.warn)),
    );
  }

  /// 背夹正连着时要清空自己，清之前说一声。它只等 1 秒，所以先记下、先应答，别的随后再做。
  Future<void> resetNotify(Line l, EndedProof e) async {
    final id = _book.deviceId;
    if (id == null) return;
    if (_book.addEnded(id, e)) await _book.save();
    final ours = _book.cur != null && e.bindId == hexEncode(_book.cur!.bindId);
    // 我们自己发起的解绑，那边会收尾
    if (!ours || _book.unbinding || _book.reset != null) return;
    unawaited(
      l.client.closed.timeout(kWipeWait, onTimeout: () => null).then((_) async {
        if (_book.cur == null || _book.reset != null) return;
        e.why == EEndedWhy.reset
            ? await _wasReset()
            : await leave(banner: const AppBanner('背夹已经解绑', '它不再连这部手机了。要接着用，重新添加一次。'));
      }),
    );
  }

  Future<void> answerReset(ResetAnswer a) async {
    await _leaving;
    final r = _book.reset, id = _book.deviceId;
    if (r == null || id == null) return;
    final cloud = _core.k.cloud.on;
    if (cloud) {
      await _core.k.cloud.post(reclaimPath(id), {
        'answer': switch (a) {
          ResetAnswer.mine => 'mine',
          ResetAnswer.release => 'release',
          ResetAnswer.notMe => 'not_me',
        },
      });
    }
    switch (a) {
      case ResetAnswer.mine:
        await _book.forget();
        _core.k.banner.value = const AppBanner('可以重新绑定了', '让背夹靠近手机，点「添加设备」。', level: Level.ok);
      case ResetAnswer.release:
        await _book.forget();
        _core.k.banner.value = const AppBanner('已经释放', '这台背夹可以被别人添加了。', level: Level.ok);
      case ResetAnswer.notMe:
        _book.reset = ResetMark(r.at, locked: true);
        await _book.save();
        _core.k.banner.value = cloud
            ? const AppBanner('保持锁定', '别人添加这台背夹时会被拦下。', level: Level.ok)
            : const AppBanner('记下了', '没有登录账号，拦不住别人添加它。背夹要是丢了，尽快找回来。', level: Level.warn);
    }
    _core.changed();
  }

  /* ================= 报给签发方 ================= */

  /// 绑定结束的证明、解绑回执先落盘，报成了才删。BindFlow 不管这个。
  Future<void> noteEnded(DevInfo info) async {
    final e = info.ended;
    if (e == null || e.why == EEndedWhy.none || !_book.addEnded(info.deviceId, e)) return;
    await _book.saveSoft();
    unawaited(report());
  }

  Future<void> report() async {
    if (_reporting || (_book.ended.isEmpty && _book.acks.isEmpty)) return;
    _reporting = true;
    for (final a in [..._book.acks]) {
      final cmd = hexTryDecode(a.cmdId), proof = hexTryDecode(a.proof);
      await _tell(() async {
        if (cmd != null && proof != null) {
          await (await _issuer).unbindAck(a.deviceId, cmdId: cmd, proof: proof);
        }
        _book.acks.remove(a);
      });
    }
    for (final e in [..._book.ended]) {
      await _tell(() async {
        await (await _issuer).endReport(e.deviceId, e.proof);
        _book.ended.remove(e);
        _book.told = LinkBook.endedKey(e.deviceId, e.proof);
      });
    }
    _reporting = false;
  }

  Future<void> _tell(Future<void> Function() f) async {
    try {
      await f();
      await _book.save();
    } on Object {
      // 没网、没登录：留着，下次连上、回到前台、每半小时再报。一份报不掉不耽误别的
    }
  }
}

/// bind_req 的 pn 最长 32 字节（docs/02 第 5.1 节）。
const int _kPhoneName = 32;

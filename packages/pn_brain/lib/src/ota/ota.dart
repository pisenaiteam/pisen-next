/// 固件升级：查新版本、下载、传给背夹、看着它重启换新、对版本。
///
/// 对界面是 [OtaApi]，从 [OtaModule.api] 拿；背夹上「有新版本」那张卡也归这里。
///
/// 要紧的几条：
/// - 成没成只认背夹报上来的版本号（`state.fw`）和第几次开机（`boot_id`）。`ota_evt` 断线会丢、连上会补推，
///   只拿来显示进度和提前下结论，补推来的旧结果不会被当成新的一次（docs/02 §15）。
/// - 每一步先存盘。App 被杀、背夹断开、背夹断电，回来都从停下的地方接着走。
/// - 已经叫背夹重启以后就不能取消了，只能等它回来。
library;

import 'dart:async';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../fmt.dart';
import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import '../link/consts.dart' show kLoadAgain;
import '../live.dart';
import 'pack.dart';
import 'plan.dart';

/// 升级清单在云端的哪里（cloud/docs/接口.md 第 5 节）。带上现在的版本问，回答就是 pack.dart 开头写的那份；没有新的就没有 `ver`。
const String kOtaManifestPath = '/v1/ota';

/// 多久自动查一次有没有新版本。没查成的隔一小时再来：断断续续连上断开时，别每次都去问。
const Duration kOtaCheckEvery = Duration(hours: 24);
const Duration kOtaCheckRetry = Duration(hours: 1);

/// 电量不到这么多又没接电源就不升（docs/02a `ota_begin`）。背夹自己也会拦，手机先说清楚。
const int kOtaMinBatt = 30;

/// 一时办不了（断开、录音、通话、电量低）时，多久再看一次。连上、状态变了会马上看。
const Duration kOtaRetry = Duration(seconds: 15);

/// 这么久没进展就松手：不再催着重连（那是每几秒连一次），看得也疏一点。待样机定。
const Duration kOtaKeen = Duration(minutes: 10);
const Duration kOtaRetrySlow = Duration(minutes: 1);

/// 停了这么久没进展就不再自己接着传，等用户再点一次：谁也不想昨天的升级突然让背夹重启。
const Duration kOtaGiveUp = Duration(hours: 24);

/// 同一步连着失败几次才放弃。
const int kOtaTries = 3;

/// 同一块最多叫背夹装几次。第二次是给「装的那一刻断了电」留的；它自己说新版本没起来的，不再装。
const int kOtaApplyTries = 2;

/// 背夹核对一块最多等多久（events.json `ota.verify` 的 30 秒，再留一倍）。
const Duration kOtaVerifyWait = Duration(minutes: 1);

/// 没重启、没断开过时，等背夹把无线芯片换完最多多久（events.json `ota.apply` 的 180 秒）。
const Duration kOtaApplyWait = Duration(minutes: 3);

/// 重启回来以后，版本还没换过来的再看多久。无线芯片刚起来时版本可能报得晚一点。待样机定。
const Duration kOtaBackWait = Duration(seconds: 30);

/// 新版本起来后，等它自己说「检查过了」最多多久（events.json `ota.trial` 的 120 秒）。
const Duration kOtaTrialWait = Duration(minutes: 2);

/// 重启这么久还没连回来，就告诉用户去看一眼背夹。
const Duration kOtaLostHint = Duration(minutes: 5);

/// 估时间用：一秒约 40 KB（调研 02 §2.9，没有实机数据），另加两分钟重启。待样机定。
const int _bytesPerSec = 40 * 1024;
const Duration _bootCost = Duration(minutes: 2);

/// 传了这么久才估得准还要多久。
const Duration _rateAfter = Duration(seconds: 5);

/// 卡只在白天弹（和比价卡一样，docs/08 第 4 节），三天没理就收走。
const int _dayFrom = 9, _dayTo = 21;
const Duration _cardLife = Duration(days: 3);

const Duration _bannerShow = Duration(seconds: 8);

const String _file = 'ota.json';
const String _route = '/device/firmware';

const BrainError _full = BrainError('手机存不下了。清出一些空间，再点一次「升级」。', fix: Fix.retry, code: 'phone_store');
const BrainError _locked = BrainError('手机重启后还没解锁过，升级的进度先读不出来。解锁一次，过几秒再试。', fix: Fix.retry, code: 'locked');

/// 做完了更好、没做成也不耽误升级的：弹通知、收卡、叫背夹丢掉半个包。
void _aside(Future<Object?> f) => unawaited(f.then<void>((_) {}, onError: (Object _) {}));

/// 被取消、被清空时从流程里跳出来，不算出错。
class _Halt implements Exception {
  const _Halt();
}

class OtaModule extends BrainModule implements CardOwner {
  OtaModule(super.k);

  late final OtaApi api = _Api(this);
  final Cell<OtaView> _view = Cell(const OtaView());

  OtaRelease? _rel;

  /// 升级包是用户选的文件，不是云端下的：手机上没了就只能让他再选一次。
  bool _fromFile = false;
  OtaPlan? _plan;

  /// 上一次查成、上一次自动去查是什么时候，Unix 毫秒。
  int _checkedAt = 0, _askedAt = 0;

  /// 存盘读出来了。没读出来之前什么都不许写，一写就把没做完的升级冲掉了。
  bool _loaded = false;
  Timer? _again;

  /// 用户说过「以后再说」的版本，不再出卡。
  String _skip = '';

  /// 每次重新开始、取消都加一。等完一件事发现变了，就说明手里这条流程已经作废。
  int _gen = 0;
  CancelToken? _cancel;
  StreamSubscription<bool>? _link;
  Completer<void>? _bell;

  /// 连着失败了几次，一有进展就归零。
  int _bad = 0;

  /// 上一回背夹说从哪接着传。比它大就是有进展。
  int _off = -1;

  // 叫背夹重启以后看到的。只在内存里：App 重开后都按「不知道」算，靠版本号和第几次开机判断。
  final _sure = <EOtaTarget>{};
  final _said = <EOtaTarget>{};
  bool _cutSince = true;

  /// 连回来的时刻、版本对上的时刻，Unix 毫秒。
  int? _backAt, _newAt;

  @override
  Future<void> start() async {
    _link = k.clip.ready.changes.listen((on) {
      if (!on) _cutSince = true;
      _ring();
    });
    k.clip.on<PushOtaEvt>(_onEvt);
    k.clip.on<PushState>((p) async {
      _show();
      _ring();
      _auto();
    });
    k.clip.onReady(90, (_) async {
      _show();
      _ring();
      _auto();
    });
    await _open();
  }

  /// 手机重启后还没解锁过时，文件在、却读不出来，不能当成没有（见 [Store.json]）：隔一会儿再读。
  Future<void> _open() async {
    final Map<String, dynamic>? j;
    try {
      j = await k.store.json(_file);
    } on Object {
      if (_link != null) _again = Timer(kLoadAgain, () => unawaited(_open()));
      return;
    }
    _loaded = true;
    if (j != null) _load(j);
    k.cards.own(ECardKind.ota, this);
    final p = _plan;
    if (p == null) {
      _idle();
    } else if (_stale(p)) {
      await _giveUp();
    } else {
      unawaited(_drive());
    }
  }

  @override
  Future<void> stop() async {
    _halt();
    await _link?.cancel();
    _link = null; // 正在读盘的那次没读成，也不再来了
    _again?.cancel();
  }

  @override
  Future<void> unbound() => _reset();

  @override
  Future<void> wipe() => _reset();

  /// 升级包、查过没有，都是说那台背夹的，一起清掉。
  Future<void> _reset() async {
    _halt();
    _plan = null;
    _rel = null;
    _fromFile = false;
    _skip = '';
    _checkedAt = _askedAt = 0;
    _view.value = const OtaView();
    await k.store.remove('ota/');
    await k.store.remove(_file);
  }

  void _halt() {
    _gen++;
    _cancel?.cancel();
    _cancel = null;
    k.clip.busy('ota', false);
    _ring();
  }

  /* ================= 存盘 ================= */

  void _load(Map<String, dynamic> j) {
    final rel = j['rel'];
    try {
      _fromFile = j['file'] == true;
      if (rel is Map<String, dynamic>) _rel = OtaRelease.parse(rel, needUrl: !_fromFile);
    } on BrainError {
      // App 更新后格式可能变了：当没有，重新查一次就有。
      _rel = null;
    }
    if (_rel != null) _plan = OtaPlan.fromJson(j['plan']);
    final at = j['checked'], skip = j['skip'];
    if (at is int) _checkedAt = at;
    if (skip is String) _skip = skip;
  }

  /// 没存上抛 [_full]。
  Future<void> _save() async {
    try {
      await k.store.putJson(_file, {
        'v': 1,
        if (_rel != null) 'rel': _rel!.toJson(),
        if (_fromFile) 'file': true,
        if (_plan != null) 'plan': _plan!.toJson(),
        'checked': _checkedAt,
        if (_skip.isNotEmpty) 'skip': _skip,
      });
    } on Object {
      throw _full;
    }
  }

  /// 没存上也不耽误的：大不了 App 重开后再查一次。
  Future<void> _keep() => _save().onError<BrainError>((_, _) {});

  /// 这次升级到此为止。没存上就把存盘整个删掉（存不下的时候也删得掉），不然 App 重开后它又自己升起来。
  Future<void> _close() async {
    _plan = null;
    try {
      await _save();
    } on BrainError {
      await k.store.remove(_file).onError<Object>((_, _) {});
    }
  }

  Future<void> _step(OtaPlan p, OtaStage s) {
    p.stage = s;
    _moved(p);
    return _save();
  }

  /// 有进展了。松过手的，重新占上。
  void _moved(OtaPlan p) {
    p.touched = _ms;
    k.clip.busy('ota', true);
  }

  /// 只留 [keep] 里的几块，别的升级包删掉。没删干净的下次再扫。
  Future<void> _sweep([List<OtaPart> keep = const []]) async {
    final names = {for (final p in keep) p.file};
    try {
      for (final f in await k.store.list('ota')) {
        if (!names.contains(f.name)) await k.store.remove(f.name);
      }
    } on Object {
      return;
    }
  }

  /* ================= 给界面看的 ================= */

  int get _ms => k.now().millisecondsSinceEpoch;

  /// 时间往回跳过的，当刚刚发生。
  Duration _since(int ms) => Duration(milliseconds: max(0, _ms - ms));

  /// 开始等的时刻。还没记过就是现在；记下的比现在还晚，是手机时间往回跳了，从现在重新数，不然要把跳掉的那一截再等一遍。
  int _from(int? ms) => ms == null || ms > _ms ? _ms : ms;
  FwVersions? get _fw => k.clip.state?.fw;

  void _say(OtaPhase ph, String text, {int pct = 0}) {
    final r = _rel, fw = _fw, v = _view.value;
    final same = v.now?.p4 == fw?.p4 && v.now?.c6 == fw?.c6 && v.now?.res == fw?.res;
    if (same && v.phase == ph && v.text == text && v.pct == pct && v.next == (r?.ver ?? '')) return;
    _view.value = OtaView(
      phase: ph,
      pct: pct,
      now: fw,
      next: r?.ver ?? '',
      notes: r?.notes ?? '',
      bytes: r?.bytes(fw) ?? 0,
      text: text,
    );
  }

  /// 背夹的状态变了，把「现在是什么版本」跟着换。
  void _show() {
    final v = _view.value;
    if (_plan == null && v.phase == OtaPhase.available) return _idle();
    _say(v.phase, v.text, pct: v.pct);
  }

  /// 没在升级时该显示什么。[note] 接在最前面。
  void _idle([String note = '']) {
    final r = _rel, fw = _fw;
    if (r == null || (fw != null && r.needed(fw).isEmpty)) return _say(OtaPhase.idle, note);
    final bad = r.protoProblem;
    if (bad != null) return _say(OtaPhase.idle, '$note有新版本 ${r.ver}。$bad');
    final old = fw != null && compareVer(r.ver, fw.p4) < 0;
    final bytes = r.bytes(fw);
    final span = fmtSpan(Duration(seconds: bytes ~/ _bytesPerSec) + _bootCost);
    final head = old ? '这个包是 ${r.ver}，比背夹现在的 ${fw.p4} 旧，装上会退回旧版。' : '有新版本 ${r.ver}。';
    _say(
      OtaPhase.available,
      '$note$head${fmtKb(bytes ~/ 1024)}，大约 $span。传的时候背夹照常能用，最后会自己重启；手机和背夹放近一点，别关 App。',
    );
  }

  /* ================= 查新版本、选升级包 ================= */

  /// 到点了就自动查一次。刚连上、背夹报状态时都来看一眼，所以一直连着不断开也会查。
  void _auto() {
    bool within(int ms, Duration d) => (_ms - ms).abs() < d.inMilliseconds;
    if (!_loaded || _plan != null || !k.cloud.on) return;
    if (within(_checkedAt, kOtaCheckEvery) || within(_askedAt, kOtaCheckRetry)) return;
    _askedAt = _ms;
    unawaited(_check(auto: true));
  }

  Future<void> _check({bool auto = false}) async {
    if (!_loaded) throw _locked;
    if (_plan != null) return; // 正在升级，先装完这一个
    if (!k.cloud.on) {
      // 没有云端不算出错，照样能升（docs/06 OTA-10）。
      return _idle(_rel == null ? '没有云端，查不了新版本。有升级包的话，点「选升级包」直接装。' : '');
    }
    final g = _gen, t0 = k.now(), fw = _fw, before = _view.value;
    if (!auto) _say(OtaPhase.checking, '正在看有没有新版本。');
    try {
      final j = await k.cloud.get(
        kOtaManifestPath,
        query: {
          'model': kOtaModel,
          'hw': kOtaHw,
          if (fw != null) ...{'p4': fw.p4, 'c6': fw.c6, 'res': fw.res},
        },
      );
      if (g != _gen || _plan != null) return;
      _checkedAt = _ms;
      final r = j['ver'] == null ? null : OtaRelease.parse(j, needUrl: true);
      // 云端给的比背夹上的旧，不当新版本：多半是清单还没更新。要退回旧版用升级包文件。
      final fresh = r != null && (fw == null || (r.needed(fw).isNotEmpty && compareVer(r.ver, fw.p4) >= 0));
      final ms = k.now().difference(t0).inMilliseconds;
      k.trace(TraceName.otaCheck, a: ms, b: fresh ? 1 : 0);
      if (!fresh) {
        if (!_fromFile) _swap(null);
        await _keep();
        // 用户自己选好的包还留着，别被「没有新的」冲掉
        return _rel == null ? _say(OtaPhase.upToDate, '已经是最新的了。') : _idle();
      }
      _swap(r);
      await _sweep(r.parts);
      await _keep();
      if (g != _gen || _plan != null) return;
      _idle();
      if (auto && fw != null && r.protoProblem == null) _aside(_offer(r, fw));
    } on BrainError catch (e) {
      final ms = k.now().difference(t0).inMilliseconds;
      k.trace(TraceName.otaCheck, ok: false, a: ms, s: e.code);
      // 连点两下的，后一次开始时看到的就是「正在看」，不能恢复成它。
      if (g == _gen && _plan == null) before.phase == OtaPhase.checking ? _idle() : _view.value = before;
      if (!auto) rethrow;
    }
  }

  /// 换成另一版，或者没有了。背夹上说旧版的那张卡按了也办不成，收走。
  void _swap(OtaRelease? r, {bool file = false}) {
    final old = _rel;
    _rel = r;
    _fromFile = file;
    if (old != null && old.ver != r?.ver) _aside(k.cards.del(_cardId(old)));
  }

  Future<void> _useFile(Uint8List f) async {
    if (!_loaded) throw _locked;
    if (_plan != null) throw const BrainError('正在升级，等这一次装完再换别的升级包。', code: 'busy');
    final g = _gen, pack = readOtaPack(f), r = pack.head;
    final bad = r.protoProblem;
    if (bad != null) throw otaBad(bad);
    _say(OtaPhase.checking, '正在核对升级包。');
    try {
      for (final p in r.parts) {
        final why = await otaCheckPart(p, pack.body[p.target]!);
        if (why != null) throw otaBad('$why这个升级包是坏的，没有装。重新要一份再选。');
      }
      // 先写内容再写清单：中途被杀，最多剩几个没人认的文件，下次会扫掉。
      for (final p in r.parts) {
        await _put(
          p.file,
          pack.body[p.target]!,
          const BrainError('手机存不下这个升级包。清出一些空间，再选一次。', code: 'phone_store'),
        );
      }
    } on BrainError {
      if (g == _gen && _plan == null) _idle();
      rethrow;
    }
    if (g != _gen || _plan != null) return;
    _swap(r, file: true);
    await _sweep(r.parts);
    await _keep();
    final fw = _fw;
    if (fw != null && r.needed(fw).isEmpty) {
      _say(OtaPhase.upToDate, '背夹已经是 ${r.ver} 了，不用再装。');
    } else {
      _idle();
    }
  }

  Future<void> _put(String name, Uint8List b, BrainError full) async {
    try {
      await k.store.putBytes(name, b);
    } on Object {
      throw full;
    }
  }

  /* ================= 升级卡 ================= */

  static String _cardId(OtaRelease r) => 'co-${r.ver.toLowerCase().replaceAll(RegExp('[^0-9a-z]'), '-')}';

  /// 自动查到新版本才出卡；用户自己在手机上查的，他已经看见了。
  /// 这一版的卡还在就不动它：天天重发的话，「三天没理就收走」永远到不了。
  Future<void> _offer(OtaRelease r, FwVersions fw) async {
    if (r.ver == _skip || k.cards.get(_cardId(r)) != null) return;
    final now = k.now();
    final at = now.hour < _dayFrom
        ? DateTime(now.year, now.month, now.day, _dayFrom)
        : now.hour >= _dayTo
        ? DateTime(now.year, now.month, now.day + 1, _dayFrom)
        : now;
    final bytes = r.bytes(fw), note = r.notes.split('\n').first;
    await k.cards.put(
      PushCard(
        id: _cardId(r),
        kind: ECardKind.ota,
        pri: 3,
        showAt: toSec(at),
        expireAt: toSec(at.add(_cardLife)),
        pill: '有新版本 ${r.ver}',
        title: '背夹有新版本 ${r.ver}',
        body: cut(note.isEmpty ? '传的时候照常能用，最后会自己重启。' : note, 300),
        facts: '现在是 ${cut(fw.p4, 24)}，约 ${fmtKb(bytes ~/ 1024)}',
        say: '大约 ${fmtSpan(Duration(seconds: bytes ~/ _bytesPerSec) + _bootCost)}，手机放在旁边就行。',
        yes: '升级',
        no: '以后再说',
        doneText: '开始升级，手机放在旁边',
        offText: '连上手机后开始升级',
        rev: 0,
      ),
    );
  }

  @override
  Future<void> onKey(PushCard c, PushCardAck a) async {
    final r = _rel;
    void no(String why) => _aside(k.acts.notify('ota', NoteKind.result, '还没开始升级', why, route: _route));
    if (r == null || c.id != _cardId(r)) {
      // 说的是更早的一版，收走的那句话还在路上他就按了。屏上写着「开始升级」，得告诉他没有。
      if (a.key == ECardKey.yes && _plan == null) no('背夹上那张卡说的是更早的一版，已经换了。点开看看现在的新版本。');
      return;
    }
    if (a.key == ECardKey.no || a.key == ECardKey.expire) {
      _skip = r.ver;
      return _save();
    }
    if (a.key != ECardKey.yes || _plan != null) return;
    // 在推送的处理函数里不能等背夹答话：回了「收到」它才会处理下一条。
    unawaited(_start().onError<BrainError>((e, _) => no(e.text)));
  }

  @override
  Future<CardEdit> onEdit(PushCard c, {String? chip, String? words}) async =>
      const CardEdit(null, '升级没有可改的，按左键就开始。');

  /* ================= 开始、取消 ================= */

  Future<void> _start() async {
    if (!_loaded) throw _locked;
    if (_plan != null) return _ring(); // 已经在升，再点一次就是催一下
    final r = _rel;
    if (r == null) throw const BrainError('先点「检查新版本」，或者选一个升级包。', code: 'badRequest');
    final bad = r.protoProblem;
    if (bad != null) throw otaBad(bad);
    final g = _gen, st = await _state();
    if (g != _gen || _plan != null) return;
    if (r.needed(st.fw).isEmpty) return _say(OtaPhase.upToDate, '背夹已经是 ${r.ver} 了，不用再装。');
    _complete(r, st.fw);
    final now = _ms, p = OtaPlan(run: newId('ot'), at: now, touched: now);
    k.trace(TraceName.otaStart, s: p.run);
    final no = _refuse(st);
    if (no != null) {
      // 手机替背夹先说了不行，记在同一步上，诊断页才说得出「断在背夹同意升级」。
      k.trace(TraceName.otaBegin, ok: false, layer: ELayer.user);
      throw no;
    }
    _plan = p;
    _skip = '';
    try {
      await _save();
    } on BrainError {
      _plan = null; // 没记下来就不算开始：留着的话，再点「升级」只会当成催一下
      rethrow;
    }
    // 上次「没升级成」「还没开始」的通知要是还挂着，已经过时了。
    _aside(k.acts.unnotify('ota'));
    unawaited(_drive());
  }

  /// 包里缺的那一块，背夹上得已经是配套的版本。
  void _complete(OtaRelease r, FwVersions fw) {
    final miss = r.missing(fw);
    if (miss.isEmpty) return;
    throw otaBad('这个升级包不全：还缺「${miss.map(otaName).join('」「')}」。换一个完整的包。');
  }

  /// 现在不能升的原因。背夹自己也会拦，这里先说，免得下完几 MB 才被拒。
  BrainError? _refuse(PushState st) => st.rec != null
      ? const BrainError('背夹正在录音，录完再升级。', code: ClipErr.recording)
      : k.calls.busy
      ? const BrainError('正在通话，挂断以后再升级。', code: ClipErr.inCall)
      : st.batt < kOtaMinBatt && !st.extPower
      ? BrainError('背夹电量只有 ${st.batt}%。接上电源，或者充到 $kOtaMinBatt% 再升级。', code: ClipErr.lowBatt)
      : null;

  Future<void> _stop() async {
    final p = _plan;
    if (p == null) {
      _gen++; // 刚点了升级、查新版本、选升级包，还在等回话的，都不要了
      return _idle();
    }
    if (p.stage == OtaStage.settle) {
      throw const BrainError('背夹已经在装了，这时停下来反而不好。等它重启完，大约一分钟。', code: 'busy');
    }
    _halt();
    k.trace(TraceName.otaDone, ok: false, s: ClipErr.cancelled);
    await _close();
    _idle(p.resDirty ? '停下了。字库只写了一半，背夹屏上会缺字，接着升级就好。' : '');
    // 没连着就算了：背夹那边只是多存着半个包，下次升级会盖掉。
    _aside(k.clip.call(const OtaAbortReq()));
  }

  bool _stale(OtaPlan p) =>
      (p.stage == OtaStage.get || p.stage == OtaStage.send || p.stage == OtaStage.apply) &&
      !p.resDirty &&
      _since(p.touched) > kOtaGiveUp;

  Future<void> _giveUp([String now = '背夹还是原来的版本']) async {
    _halt();
    await _close();
    _idle('上次的升级没做完，$now，照常能用。要接着装就再点一次。');
  }

  /* ================= 往前走 ================= */

  Future<void> _drive() async {
    final g = ++_gen;
    _cancel?.cancel();
    final c = _cancel = CancelToken();
    _bad = 0;
    _off = -1;
    try {
      while (g == _gen) {
        final p = _plan;
        if (p == null) break;
        if (_stale(p)) return await _giveUp();
        k.clip.busy('ota', _keen(p));
        try {
          await switch (p.stage) {
            OtaStage.get => _get(p, g, c),
            OtaStage.send => _send(p, g, c),
            OtaStage.apply => _apply(p, g),
            OtaStage.settle => _settle(p, g),
          };
        } on _Halt {
          rethrow;
        } on Object catch (x) {
          if (g != _gen) return;
          // 程序错了、手机上的文件读不出来。这是在后台跑的，没人替它收场：也要停下来说一声，不能永远停在这一步。
          final e = x is BrainError ? x : const BrainError('升级中途出了错。', code: 'app');
          final text = _passing(p, e);
          if (text == null) return await _fail(p, e);
          final ph = _phaseOf(p.stage);
          _say(ph, text, pct: _view.value.phase == ph ? _view.value.pct : 0);
          await _pause(p);
        }
      }
    } on _Halt {
      // 取消、解绑、清空，或者有新的一条接手了。
    } finally {
      if (g == _gen) k.clip.busy('ota', false);
    }
  }

  static OtaPhase _phaseOf(OtaStage s) => switch (s) {
    OtaStage.get => OtaPhase.downloading,
    OtaStage.send => OtaPhase.sending,
    OtaStage.apply => OtaPhase.ready,
    OtaStage.settle => OtaPhase.applying,
  };

  /// 等完一件事；等的时候流程作废了就跳出去。
  Future<T> _on<T>(int g, Future<T> f) async {
    try {
      final r = await f;
      if (g != _gen) throw const _Halt();
      return r;
    } on BrainError {
      if (g != _gen) throw const _Halt();
      rethrow;
    }
  }

  bool _keen(OtaPlan p) => _since(p.touched) < kOtaKeen;

  Future<void> _pause(OtaPlan p) {
    final b = _bell ??= Completer<void>();
    final t = Timer(_keen(p) ? kOtaRetry : kOtaRetrySlow, _ring);
    return b.future.whenComplete(t.cancel);
  }

  /// 有动静了，别等了：连上或断开、背夹状态变了、用户点了。
  void _ring() {
    final b = _bell;
    _bell = null;
    b?.complete();
  }

  Future<PushState> _state() async {
    final s = await k.clip.call(const StateGetReq());
    if (s.fw.p4.isEmpty) throw const BrainError('背夹没报版本。重启背夹再试。', code: 'bad_reply');
    return s;
  }

  /// 过一会儿自己会好的，返回这段时间显示什么；null = 等也没用，这次升级失败。
  String? _passing(OtaPlan p, BrainError e) {
    final ready = p.stage == OtaStage.apply;
    final head = ready ? '升级包都传好了。' : '', then = ready ? '会自动装上' : '会自动接着升级';
    switch (e.code) {
      case 'no_clip' || ClipError.linkLost || ClipErr.noSession:
        return '$head背夹没连上。把它靠近手机，连上$then。';
      case ClipErr.recording:
        return '$head背夹正在录音，录完$then。';
      case ClipErr.inCall:
        return '$head正在通话，挂断以后$then。';
      case ClipErr.lowBatt:
        return '$head背夹电量不到 $kOtaMinBatt%。接上电源$then。';
      case ClipErr.busy:
        return '$head背夹正在忙别的，等一下$then。';
    }

    // 剩下的可能是信号不好、网不好，也可能真坏了：再试几次。
    // 用户自己取消的不会走到这里；这个 cancelled 是背夹要检查、清空录音盘，先把传输都停了。
    const again = {
      ClipErr.timeout, ClipErr.io, ClipErr.badHash, ClipErr.cancelled, 'offline', 'rateLimit', 'upstream', //
    };
    if (!again.contains(e.code) || ++_bad >= kOtaTries) return null;
    return p.stage == OtaStage.get ? '网络不太好，正在重新下载。' : '没传好，正在重新传。把背夹放近一点。';
  }

  Future<void> _fail(OtaPlan p, BrainError e) async {
    await _close();
    final same = p.resDirty ? '字库只写了一半，背夹屏上会缺字，再点一次「升级」就好。' : '背夹现在的版本不受影响，照常能用。';
    final text = switch (e.code) {
      ClipErr.badSig => '这个升级包不是官方签发的，背夹没有收。$same换一个升级包。',
      ClipErr.tooBig || ClipErr.noSpace => '升级包太大，背夹放不下。$same换一个升级包。',
      ClipErr.badHash ||
      ClipErr.io ||
      ClipErr.cancelled ||
      ClipErr.timeout when p.stage != OtaStage.get => '试了几次都没传好。$same把背夹放在手机旁边，再点一次「升级」。',
      'phone_store' => '手机存不下了。$same清出一些空间，再点一次「升级」，传好的不用重来。',
      'app' => '${e.text}$same再点一次「升级」，传好的不用重来。',
      'offline' => '手机没有网，升级包没下载完。连上网再点一次「升级」，下好的不用重下。',
      'timeout' || 'rateLimit' || 'upstream' => '升级包没下载完。换个网络，再点一次「升级」，下好的不用重下。',
      _ => e.text,
    };
    _say(OtaPhase.failed, text);
    _tell('背夹没升级成', text, Level.warn);
  }

  /// 升级要好几分钟，用户多半已经切走了：不在 App 里弹通知，在别的页面就掉一条横幅。
  void _tell(String title, String text, Level level) {
    if (!k.host.opener.foreground) {
      return _aside(k.acts.notify('ota', NoteKind.result, title, text, route: _route));
    }
    final b = AppBanner(title, text, level: level, route: _route);
    k.banner.value = b;
    Timer(_bannerShow, () {
      if (identical(k.banner.value, b)) k.banner.value = null;
    });
  }

  /* ---------- 1 下载 ---------- */

  Future<void> _get(OtaPlan p, int g, CancelToken c) async {
    final r = _rel!, t0 = k.now(), fw = _fw;
    final want = [
      for (final x in r.parts)
        if (fw == null || r.needed(fw).contains(x.target)) x,
    ];
    final all = want.fold(0, (s, x) => s + x.size);
    var done = 0;
    try {
      for (final x in want) {
        await _fetch(p, x, g, c, (d) => _pct(done + d, all));
        done += x.size;
      }
    } on BrainError catch (e) {
      k.trace(TraceName.otaGet, ok: false, a: k.now().difference(t0).inMilliseconds, s: e.code);
      rethrow;
    }
    k.trace(TraceName.otaGet, a: k.now().difference(t0).inMilliseconds, b: all ~/ 1024, s: p.run);
    await _on(g, _step(p, OtaStage.send));
  }

  /// 让这一块在手机上：有了就不下。核对过才存。
  Future<void> _fetch(OtaPlan p, OtaPart x, int g, CancelToken c, int Function(int done) pct) async {
    if (await _on(g, _have(x))) return;
    if (x.url == null) throw const BrainError('手机上的升级包不见了。重新选一次升级包。', code: 'notFound');
    void show(int d) => _say(OtaPhase.downloading, '正在下载升级包。', pct: pct(d));
    show(0);
    final b = await _on(
      g,
      k.cloud.download(x.url!, cancel: c, onProgress: (d, _) => g == _gen ? show(d) : null),
    );
    final why = await _on(g, otaCheckPart(x, b));
    if (why != null) throw BrainError('$why再点一次「升级」重新下载；还不行就过一会儿再来。', code: 'upstream');
    await _on(g, _put(x.file, b, _full));
    _bad = 0;
    _moved(p);
  }

  /// 存进来之前核对过哈希，名字就是哈希，所以只看在不在、长度对不对。
  Future<bool> _have(OtaPart x) async =>
      (await k.store.list('ota')).any((f) => f.name == x.file && f.bytes == x.size);

  static int _pct(int done, int all) => all <= 0 ? 0 : (done * 100 ~/ all).clamp(0, 100);

  /* ---------- 2 传给背夹 ---------- */

  Future<void> _send(OtaPlan p, int g, CancelToken c) async {
    final r = _rel!, st = await _on(g, _state());
    final round = r.round(st.fw);
    if (round.isEmpty) return _finish(p);
    _complete(r, st.fw);
    if (round.contains(EOtaTarget.p4) && _tried(p, EOtaTarget.p4) >= kOtaApplyTries) throw _rolledBack(st);
    if (p.round.isEmpty) {
      p.round = round;
    } else if (!_same(round, p.round)) {
      p.newRound(round, _ms);
      k.trace(TraceName.otaStart, s: p.run);
      k.trace(TraceName.otaGet, a: 0, b: 0, s: p.run); // 早就下好了
    }
    final no = _refuse(st);
    if (no != null) throw no;
    final all = round.fold(0, (s, t) => s + r.part(t)!.size);
    var done = 0;
    for (final t in round) {
      final x = r.part(t)!;
      if (!p.sent.contains(t)) await _sendPart(p, x, done, all, g, c);
      done += x.size;
    }
    await _on(g, _step(p, OtaStage.apply));
  }

  static bool _same(List<EOtaTarget> a, List<EOtaTarget> b) =>
      a.length == b.length && a.toSet().containsAll(b);

  Future<void> _sendPart(OtaPlan p, OtaPart x, int before, int all, int g, CancelToken c) async {
    await _fetch(p, x, g, c, (d) => _pct(d, x.size));
    final data = await _on(g, k.store.bytes(x.file));
    if (data == null || data.length != x.size) {
      await _on(g, k.store.remove(x.file));
      throw const BrainError('手机上的升级包读不出来。重启 App，再点一次「升级」。', code: 'internal');
    }
    // 不带 off：从背夹已经写好的地方接着来，由它按 sha256 认是不是同一个包（docs/02 §7）。
    final b = await _on(
      g,
      k.clip.call(
        OtaBeginReq(target: x.target, ver: x.ver, size: x.size, sha256: x.sha, kid: x.kid, sig: x.sig),
      ),
    );
    if (b.off < 0 || b.off > x.size) throw const BrainError('背夹回的进度不对。重启背夹，再点一次「升级」。', code: 'bad_reply');
    if (x.target == EOtaTarget.res) p.resDirty = true;
    if (b.off > _off) _bad = 0;
    _off = b.off;
    _moved(p);
    await _on(g, _save());

    final t0 = k.now();
    void show(int d) {
      final took = k.now().difference(t0), sent = d - b.off;
      var left = '';
      if (took >= _rateAfter && sent > 0) {
        final rest = took * ((all - before - d) / sent);
        left = rest < const Duration(minutes: 1) ? '，快好了' : '，还要大约 ${fmtSpan(rest)}';
      }
      final head = p.round.contains(EOtaTarget.res) && p.tries.isNotEmpty ? '固件换好了，还差字库。' : '';
      _say(OtaPhase.sending, '$head正在传给背夹$left。手机和背夹放近一点，别关 App。', pct: _pct(before + d, all));
    }

    show(b.off);
    await _on(
      g,
      k.clip.sendFile(b.xfer, b.off, data, cancel: c, onProgress: (d) => g == _gen ? show(d) : null),
    );
    _say(OtaPhase.verifying, '传完了，背夹正在核对。', pct: _pct(before + x.size, all));
    final e = await _on(g, k.clip.call(OtaEndReq(target: x.target)));
    await _on(g, k.clip.opDone(e.opId, timeout: kOtaVerifyWait));
    p.sent.add(x.target);
    _bad = 0;
    _off = -1;
    await _on(g, _step(p, OtaStage.send));
  }

  /* ---------- 3 叫背夹装 ---------- */

  Future<void> _apply(OtaPlan p, int g) async {
    final st = await _on(g, _state());
    final no = _refuse(st);
    if (no != null) throw no;
    // 先存盘再叫：它一重启，App 可能就再也收不到回话了。
    p
      ..boot = st.bootId
      ..appliedAt = _ms;
    for (final t in p.round) {
      p.tries[t] = (p.tries[t] ?? 0) + 1;
    }
    _sure.clear();
    _said.clear();
    _cutSince = false;
    _backAt = _newAt = null;
    await _on(g, _step(p, OtaStage.settle));
    _say(OtaPhase.applying, _applying);
    try {
      await _on(g, k.clip.call(const OtaApplyReq()));
    } on BrainError catch (e) {
      // 没等到回话：多半已经在重启了，回来看版本。`no_clip` 不在里面：那是还没说出口就断了，不算叫过。
      if (const {ClipError.linkLost, ClipErr.timeout, ClipErr.noSession}.contains(e.code)) return;
      for (final t in p.round) {
        p.tries[t] = _tried(p, t) - 1;
      }
      // 它说没有能装的：中途重启过，忘了核对到哪。重新交一遍，写好的那部分不用重传。
      final forgot = e.code == ClipErr.notFound && ++p.forgot < kOtaTries;
      if (forgot) p.sent.clear();
      await _on(g, _step(p, forgot ? OtaStage.send : OtaStage.apply));
      if (!forgot) rethrow;
    }
  }

  static int _tried(OtaPlan p, EOtaTarget t) => p.tries[t] ?? 0;

  static const String _applying = '背夹正在装新版本，会自己重启一次，大约一分钟。别关机，别拿远。';

  /* ---------- 4 等它回来 ---------- */

  Future<void> _settle(OtaPlan p, int g) async {
    final r = _rel!;
    final PushState st;
    try {
      st = await _on(g, _state());
    } on BrainError {
      _cutSince = true;
      _backAt = _newAt = null;
      _say(
        OtaPhase.applying,
        _since(p.appliedAt) < kOtaLostHint ? _applying : '背夹还没连回来。看一眼它的屏：亮着就把手机靠近一点，黑着就按住左键 3 秒开机。',
      );
      return _on(g, _pause(p));
    }
    if (_newAt == null && _backAt == null) _moved(p); // 连回来了
    final left = r.needed(st.fw).where(p.round.contains).toList();
    final rebooted = st.bootId != p.boot;
    p.appliedAt = _from(p.appliedAt);
    // 隔了太久才回来的，和传到一半停下的一样，不自己再让它重启一回。
    final late = !p.resDirty && _since(p.appliedAt) > kOtaGiveUp;

    if (left.isEmpty) {
      // 版本都对上了。主控还在试运行：它自己检查没过会退回旧版，等它说过了再算数。
      _newAt = _from(_newAt);
      if (p.round.contains(EOtaTarget.p4) &&
          !_sure.contains(EOtaTarget.p4) &&
          _since(_newAt!) < kOtaTrialWait) {
        _say(OtaPhase.trial, '新版本起来了，背夹正在检查自己。');
        return _on(g, _pause(p));
      }
      if (p.round.contains(EOtaTarget.res)) p.resDirty = false;
      k.trace(TraceName.otaDone, a: _since(p.at).inSeconds, s: p.run);
      _bad = 0;
      if (late && r.needed(st.fw).isNotEmpty) return _giveUp('固件已经换好，还差字库');
      return _on(g, _step(p, OtaStage.send));
    }
    _newAt = null;
    // 还有没换过来的。刚连回来时先等一会儿：背夹会补推结果，无线芯片的版本也可能报得晚一点。

    final came = rebooted || _cutSince;
    if (came) _backAt = _from(_backAt);
    final said = left.any(_said.contains) && (rebooted || !_cutSince);
    if (!said && (came ? _since(_backAt!) < kOtaBackWait : _since(p.appliedAt) < kOtaApplyWait)) {
      _say(OtaPhase.applying, _applying);
      return _on(g, _pause(p));
    }
    // 主控重启过、又说没成：新版本没过开机检查，已经退回来了。
    final p4 = left.contains(EOtaTarget.p4);
    if (p4 && rebooted && (said || _tried(p, EOtaTarget.p4) >= kOtaApplyTries)) throw _rolledBack(st);
    if ((p4 && said) || left.any((t) => _tried(p, t) >= kOtaApplyTries)) {
      k.trace(TraceName.otaDone, ok: false, s: ClipErr.internal);
      throw BrainError('「${left.map(otaName).join('」「')}」没装上。背夹照常能用。重启背夹，再点一次「升级」。', code: ClipErr.internal);
    }
    if (late) return _giveUp();
    // 没重启过：「装」那句话没送到，再说一次。重启过：装的那一刻断了电，或者它只换了其中一块，重新交一遍再装。
    final heard = rebooted || said;
    if (heard) p.sent.clear();
    await _on(g, _step(p, heard ? OtaStage.send : OtaStage.apply));
  }

  /// 新版本没通过开机检查，背夹自己退回去了（docs/06 OTA-06）。这一版不再出卡。
  BrainError _rolledBack(PushState st) {
    _skip = _rel!.ver;
    k.trace(TraceName.otaDone, ok: false, s: ClipErr.internal);
    final rest = _plan!.resDirty ? '。字库只写了一半，屏上会缺字，别的照常能用。' : '，照常能用，东西都在。';
    return BrainError('新版本在这台背夹上没启动成功，已经自己退回 ${st.fw.p4}$rest先别再装这一版，导出诊断报告发给客服。', code: ClipErr.internal);
  }

  Future<void> _onEvt(PushOtaEvt e) async {
    final p = _plan, r = _rel;
    // 没在等结果时来的，都是补推的旧结果或进度，不管（docs/08 第 11 节）。
    if (p == null || r == null || p.stage != OtaStage.settle || !p.round.contains(e.target)) return;
    if (e.ver != null && e.ver != r.set[e.target]) return;
    if (e.st == EOtaSt.done) _sure.add(e.target);
    if (e.st == EOtaSt.failed) _said.add(e.target);
    _ring();
  }

  Future<void> _finish(OtaPlan p) async {
    final r = _rel!, id = _cardId(r);
    _rel = null;
    _fromFile = false;
    await _close();
    await _sweep();
    _say(OtaPhase.done, '升级好了，现在是 ${r.ver}。');
    if (k.cards.get(id) != null) _aside(k.cards.del(id, why: 'done_on_phone'));
    _tell('背夹升级好了', '现在是 ${r.ver}，可以接着用了。', Level.ok);
  }
}

/// 和 [BrainModule.start] 重名，所以单独一个壳。
class _Api implements OtaApi {
  _Api(this._m);
  final OtaModule _m;
  @override
  Live<OtaView> get view => _m._view;
  @override
  Future<void> check() => _m._check();
  @override
  Future<void> useFile(Uint8List pack) => _m._useFile(pack);
  @override
  Future<void> start() => _m._start();
  @override
  Future<void> cancel() => _m._stop();
}

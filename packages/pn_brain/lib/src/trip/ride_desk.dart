/// 当前这一单要人点头的几步：估价 → 确认 → 下单，交给手机滴滴，以及中途取消。下单以后由 [RideWatch] 盯着。
///
/// 滴滴的规矩（调研 02 第 4.3 节）决定了这里的写法：
/// - 没有「几点出发」这个参数，确认的那一刻就开始叫车；
/// - 下单没有防重复的编号，所以没回音时只查、不重发；
/// - 估价有时效，过期要重新估，也要人重新点头；
/// - 完单不告诉实付多少，只能写「去滴滴付款」。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../ids.dart';
import '../kernel.dart';
import '../live.dart';
import 'out.dart';
import 'ride_book.dart';
import 'ride_geo.dart';
import 'ride_quote.dart';
import 'ride_text.dart';
import 'ride_watch.dart';
import 'util.dart';

/// 估价最多等多久：背夹等 20 秒（pn_ride.c 的 WAIT_MS），赶在它之前说清楚。
const Duration _kAskMax = Duration(seconds: 18);

/// 下单请求最多等多久。服务包自己 15 秒超时，之后还会查两次，这里是兜底。待样机定。
const Duration _kOrderWait = Duration(seconds: 45);

/// 人等不及要重新叫时，离上次下单至少这么久、又查不到单子，才放行。待样机定。
const Duration _kSureAfter = Duration(minutes: 1);

/// 用户在价格换掉之前按的确认，路上最多走这么久。超过就不是晚到，是背夹的钟不准。
const Duration _kLatePress = Duration(minutes: 1);

/// 「不叫了」之前看一眼他有没有在滴滴里点过「呼叫」，最多等这么久。等不到也照样收，人在等着。待样机定。
const Duration _kLetGoWait = Duration(seconds: 4);

/// 滴滴首页：看已经叫了的车、付款都从这里进。这时不能用叫车链接，那会变成新叫一辆。
/// 这两个地址没在真机上点过，见交接说明。
final Uri kDidiApp = Uri.parse('diditaxi://');
final Uri kDidiWeb = Uri.parse('https://www.didiglobal.com/');

const _silent = ServiceException(ServiceId.didi, ServiceErr.timeout, '滴滴一直没回音', maybeDone: true);
const _stopped = BrainError('已经停了。', code: 'cancelled');
const _noJob = BrainError('手机上没有这份估价了，重新估一次。', code: 'no_quote');

final class RideDesk {
  RideDesk(this.k, this.book, this.watch, RideGeo geo) : _quoter = RideQuoter(k, geo);
  final Kernel k;
  final RideBook book;
  final RideWatch watch;
  final RideQuoter _quoter;

  /// 说的是哪一单：背夹放在 ref，对话里的按钮放在 arg。都没有是空的。
  static String _idOf(PushActDo q) => q.ref ?? q.arg ?? '';

  /* ================= 估价 ================= */

  /// [ask] 从哪来：1 背夹的推送卡 2 说话 3 手机上（埋点用）。
  /// [to] 是人已经挑好的地点；[eventId] 是为哪场日程叫的。
  Future<Out> estimate({
    required int ask,
    String? eventId,
    String? words,
    Place? to,
    DateTime? depart,
    bool? lux,
    String? actId,
    String? cardId,
  }) => watch.line.run(() async {
    final life = book.life, old = book.cur;
    // 同一时间只有一单。
    if (old != null && old.live && !await _neverPlaced(old)) {
      if (life != book.life) throw _stopped;
      await watch.push();
      return old.st == ERideSt.unknown ? stateOut(old) : _busy('已经叫了一辆车', old);
    }
    if (life != book.life) throw _stopped;
    final id = actId ?? newId('ac');
    k.trace(TraceName.rideAsk, a: ask, s: id);
    final svc = _quoter.need();
    final ev = eventId == null ? null : k.agenda.byId(eventId), place = ev?.raw.place ?? '';
    final plan = book.plans[ev?.id];
    final (want, usual) = _quoter.where(words, place);
    final again = _same(old, ev?.id, place, words);
    final known = to ?? usual ?? again ?? (words == null ? plan?.dest : null);
    final card = cardId ?? (ev == null ? cut('cr-$id', 32) : rideCardId(ev.id));
    Future<Out> choose(List<Place> many) async {
      await watch.ask(
        RideAsk(actId: id, cardId: card, eventId: ev?.id, words: want, options: many, at: k.now(), lux: lux),
      );
      return Out(EActSt.needPhone, '去手机上挑一个', '「$want」有 ${many.length} 处都像，在手机上挑一个。');
    }

    final asking = known == null && words == null && plan != null && plan.options.isNotEmpty;
    if (asking) return choose(plan.options);

    // 滴滴里可能已经有一单（用户自己叫的，或者手机换过、记录丢了）。和估价同时查，不多等。
    final open = watch.look(svc, id);
    final Quoted got;
    try {
      got = await _quoter
          .ask(svc, id: id, words: want, raw: words ?? place, known: known, plan: plan)
          .timeout(_kAskMax);
    } on TimeoutException {
      throw const BrainError('滴滴这会儿太慢，没估出来。再试一次。', fix: Fix.retry, code: 'timeout');
    }
    final other = (await open).order;
    if (life != book.life) throw _stopped;
    if (other != null && old != null && old.st == ERideSt.phone && watch.alive(old)) {
      // 上次交给了手机滴滴，他已经在那边点过「呼叫」，就是这一单。
      await watch.seen(old, other);
      return _busy('已经叫了一辆车', old);
    }
    if (other != null) return _adopt(other, id);
    final dest = got.to, quotes = got.quotes;
    if (dest == null) {
      if (got.many.isNotEmpty) return choose(got.many);
      throw BrainError('滴滴里没找到「$want」。说全一点再试，比如加上区名、分店名。', code: 'no_place');
    }
    if (quotes.isEmpty) throw const BrainError('这一段路滴滴没给报价，去手机滴滴里看看。', code: 'no_quote');

    // 没说要哪种车：看出发卡上点没点「专车」；没有卡的，刚才去这里选的是什么车，还按它估。
    final now = k.now(), wantLux = lux ?? plan?.lux ?? (again != null && isLux(old?.quote?.name ?? ''));
    final q = quotes.where((q) => isLux(q.name) == wantLux).firstOrNull ?? plainQuote(quotes);
    final j = RideJob(actId: id, cardId: card, eventId: ev?.id, place: place, st: ERideSt.estimate, stAt: now)
      ..from = got.from.at
      ..to = dest
      ..routeS = got.routeS
      ..distM = got.distM
      ..depart = depart ?? plan?.depart
      ..quotes = quotes
      ..category = q.category
      ..shownAt = now
      ..note = got.from.guess
          ? '没拿到定位，上车点用的是「${got.from.at.name}」'
          : wantLux && !isLux(q.name)
          ? '这里叫不到专车，先按${q.name}估的'
          : '';
    // 卡上「专车」亮没亮要和这个价格一致，不然从卡上再点进来，背夹会以为条件变了又估一遍。
    plan?.lux = isLux(q.name);
    await watch.swap(j);
    await watch.show(j, traced: true);
    final early = depart != null && depart.difference(now) > kCardAhead;
    return Out(
      EActSt.success,
      rideState(j),
      '${rideNext(j, direct: watch.direct)}${early ? '滴滴不能提前订时间，到点再确认。' : ''}',
    );
  });

  /// 上一次估价去的就是这里：同一场日程、地点没改过，或者说的就是那个名字。接着用，不用再问一遍「去哪个」。
  static Place? _same(RideJob? old, String? eventId, String place, String? words) {
    final to = old?.to;
    if (old == null || to == null) return null;
    final again = words == null
        ? eventId != null && old.eventId == eventId && old.place == place
        : words == cut(to.name, 96);
    return again ? to : null;
  }

  /// 已经有一辆车了：说清楚它到哪一步，和什么时候才能再叫。
  static Out _busy(String head, RideJob j) =>
      Out(EActSt.success, '$head · ${rideState(j)}', '这一单走完，或者取消了，才能再叫新的。', yes: openDidi(j));

  /// 滴滴里已经有一单：认下来，它走完之前不再叫。
  Future<Out> _adopt(RideOrder o, String actId) async {
    final j = await watch.adopt(o, actId);
    if (!watch.alive(j)) throw _stopped;
    return _busy('滴滴里已经有一辆车', j);
  }

  /// 上次「不知道叫没叫成」，现在能不能确定其实没叫成。查通了、确实没有、又过了一分钟，才算。
  Future<bool> _neverPlaced(RideJob j) async {
    final svc = watch.svc;
    if (j.st != ERideSt.unknown || svc == null) return false;
    final got = await watch.look(svc, j.actId, traced: true);
    if (!watch.alive(j) || !got.sure) return false;
    final o = got.order;
    if (o == null) return passed(j.sentAt ?? j.stAt, _kSureAfter, k.now());
    await watch.seen(j, o);
    return false;
  }

  /// 换快车、专车。报价时两种都拿到了，不用再问滴滴。没有另一种返回 false。
  Future<bool> setLux(bool want) async {
    final j = book.cur, now = k.now();
    if (j == null || !j.priced) return false;
    if (isLux(j.quote!.name) == want) return true;
    final q = otherQuote(j.quotes, j.category);
    if (q == null) return false;
    j
      ..category = q.category
      ..note = ''
      ..at = now
      ..shownAt = now;
    await watch.show(j);
    return true;
  }

  /* ================= 下单 ================= */

  Future<Out> order(PushActDo q, {required bool fromPhone}) => watch.line.run(() async {
    final j = book.cur, id = _idOf(q);
    final ours = j != null && (id.isEmpty || id == j.actId);
    if (!ours || !(j.live || j.priced || j.st == ERideSt.phone)) return _stale(id, fromPhone);
    // 按了两下、断线后又送来一次：看现在到哪了，不再叫一辆。
    if (j.live) {
      await watch.push();
      return stateOut(j);
    }
    final svc = _quoter.need();
    // 说不清确认的是哪一份价格，就把现在的摆出来再问。
    if (!q.confirmed || id.isEmpty) return confirmOut(j, direct: watch.direct);
    j.via = _via(j, q, fromPhone);
    if (j.st == ERideSt.phone || !svc.canOrder) return _toPhone(j);
    if (passed(j.quote!.at, kQuoteTtl, k.now())) return _requote(j, svc);
    // 确认的必须是眼前这个价格、这种车。
    if (_pressedBefore(j, q) || (!fromPhone && !_sameCar(j, q))) return _again(j, j.note);
    return _submit(j, svc);
  });

  /// 他确认的那份估价手机上没有了（放了太久，或者换过一份）。背夹手上的也清掉，不然他按多少次都是这句。
  Future<Never> _stale(String id, bool fromPhone) async {
    if (!fromPhone) await watch.gone(id, note: _noJob.text, bad: true);
    throw _noJob;
  }

  static Via _via(RideJob j, PushActDo q, bool fromPhone) => fromPhone
      ? Via.phone
      : q.cardId == j.cardId
      ? Via.card
      : Via.clip;

  static bool _pressedBefore(RideJob j, PushActDo q) {
    final shown = j.shownAt;
    if (q.at <= 0 || shown == null) return false;
    final late = toSec(shown) - q.at;
    return late > 0 && late <= _kLatePress.inSeconds;
  }

  /// 他看着的那颗「专车」，和手上这个价格是不是一种车。
  static bool _sameCar(RideJob j, PushActDo q) {
    final chips = q.chips;
    if (chips == null || otherQuote(j.quotes, j.category) == null) return true;
    return chips.contains(kChipLux) == isLux(j.quote!.name);
  }

  /// 他按的不是现在这个价格、这种车：把现在的摆出来，再点一次头。
  /// 背夹要先收到新价格，再听到「要再确认」，所以先发再回（固件 pn_ride.c 的 on_order_act）。
  Future<Out> _again(RideJob j, String note) async {
    final now = k.now();
    j
      ..note = note
      ..shownAt = now
      ..turn(ERideSt.expired, now);
    await watch.show(j);
    return confirmOut(j, direct: watch.direct);
  }

  /// [without] 这会儿叫不到的那种车。
  Future<Out> _requote(RideJob j, RideService svc, {String? without}) async {
    final old = j.quote!;
    final all = await _quoter.again(svc, j);
    if (!watch.alive(j)) throw _stopped;
    final quotes = all.where((q) => q.category != without).toList();
    if (quotes.isEmpty) throw const BrainError('滴滴这会儿没给报价，过一会儿再试。', fix: Fix.retry, code: 'no_quote');
    final q = quotes.where((q) => q.category == old.category).firstOrNull ?? plainQuote(quotes);
    j
      ..quotes = quotes
      ..category = q.category;
    return _again(
      j,
      q.category == old.category
          ? priceDiff(old.priceText, q.priceText)
          : without == null
          ? '换成了${q.name}'
          : '这会儿叫不到${old.name}，换成了${q.name}',
    );
  }

  Future<Out> _submit(RideJob j, RideService svc) async {
    final q = j.quote!, was = j.st, note = j.note, now = k.now();
    k.trace(TraceName.rideYes, s: j.actId);
    j
      ..sentAt = now
      ..note = ''
      ..turn(ERideSt.submit, now);
    // 先记下「要下单了」再下单。记不下来就不下：万一下完 App 没了，没人知道叫过车。
    if (!await book.save()) {
      j
        ..sentAt = null
        ..note = note
        ..turn(was, now);
      throw const BrainError('手机存不进东西，先没有叫车。清出一点空间再试。', code: 'store');
    }
    if (!watch.alive(j)) throw _stopped;
    watch.onChanged();

    RideOrder? o;
    try {
      o = await k.svc(
        TraceName.rideOrder,
        () => svc.order(q).timeout(_kOrderWait, onTimeout: () => throw _silent),
        s: j.actId,
      );
    } on BrainError catch (e) {
      if (!watch.alive(j)) throw _stopped;
      if (!e.maybeDone) return _refused(j, svc, e);
    } on Object {
      // 返回的东西看不懂：车可能已经叫了，按「不知道」办。
    }
    if (!watch.alive(j)) throw _stopped;
    if (o == null) {
      // 没回音。绝不再下一次单：先查有没有没走完的，有就是它；没有就停在「没确认」，隔一会儿再查。
      j.turn(ERideSt.unknown, k.now());
      await book.save();
      o = (await watch.look(svc, j.actId, traced: true)).order;
      if (!watch.alive(j)) throw _stopped;
      if (o != null) k.trace(TraceName.rideOrder, s: j.actId);
    }
    await (o == null ? watch.unsure(j) : watch.placed(j, o));
    if (!watch.alive(j)) throw _stopped;
    return stateOut(j);
  }

  /// 滴滴明确说没叫成。价格还在，说清楚原因，让人决定。
  /// 背夹那边由办事结果告诉它「没有叫成」，这里不给它发状态。
  Future<Out> _refused(RideJob j, RideService svc, BrainError e) async {
    // 说有冲突，多半是滴滴里已经有一单在走。
    final clash = e.code == ServiceErr.conflict.name;
    final other = clash ? (await watch.look(svc, j.actId)).order : null;
    if (!watch.alive(j)) throw _stopped;
    if (other != null) return _adopt(other, j.actId);
    j
      ..sentAt = null
      ..note = cut(e.text, 96).replaceFirst(RegExp(r'[。.！!]$'), '')
      ..turn(ERideSt.estimate, k.now());
    await watch.keep();
    if (!watch.alive(j)) throw _stopped;
    if (e.code == ServiceErr.expired.name) return _requote(j, svc);
    // 这个时段没有这种车：换成别的，重新点头。
    if (e.code == ServiceErr.unsupported.name) return _requote(j, svc, without: j.category);
    return Out(EActSt.failed, '没有叫车', dot(e.text), err: e.code, yes: clash ? openDidi(j) : null);
  }

  /* ================= 交给手机滴滴 ================= */

  /// 没开「直接叫车」：在手机滴滴里把目的地填好，人自己点「呼叫」。
  Future<Out> _toPhone(RideJob j) async {
    Uri? link;
    try {
      link = await watch.svc?.appLink(j.from!, j.to!, category: j.category);
    } on Object {
      // 拿不到填好目的地的链接，只能打开首页，下面说清楚。
    }
    if (!watch.alive(j)) throw _stopped;
    final was = j.st, since = j.stAt, at = j.at, note = j.note;
    j
      ..note = link == null ? '目的地没填上，进去以后自己填「${j.to!.name}」' : ''
      ..turn(ERideSt.phone, k.now());
    watch.next(kPollSlow);
    // 先记下再打开：一切到滴滴，App 就进后台了，随时可能被杀。
    await book.save();
    final EActSt st;
    try {
      st = await k.acts.openOnPhone(
        link ?? kDidiApp,
        fallback: kDidiWeb,
        title: '去滴滴叫车',
        // 通知锁着屏也看得见，不写去哪。
        text: '点一下打开滴滴，在里面点「呼叫」才会叫车。',
      );
    } on BrainError {
      if (watch.alive(j)) {
        j
          ..note = note
          ..turn(was, since)
          ..at = at;
        await watch.keep();
      }
      rethrow;
    }
    if (!watch.alive(j)) throw _stopped;
    await watch.keep();
    await watch.onTaken(j);
    if (was != ERideSt.phone) watch.say(j);
    // 在背夹上按的，它听到办事结果自己会换成「去滴滴里点呼叫」，顺手把卡收好（固件 pn_ride.c 的 to_phone）。
    // 这里再发一份状态，可能抢在结果前头，卡就一直挂着。在手机上点的它不知道，要告诉它。
    if (j.via == Via.phone) await watch.push();
    return Out(st, _opened(st), rideNext(j));
  }

  static String _opened(EActSt st) => st == EActSt.handedOff ? '已在手机上打开滴滴' : '去手机上点一下';

  /// 打开滴滴：只有估价就带着目的地去；已经有单、没有这一单，都只打开首页。
  Future<Out> open(PushActDo q, {required bool fromPhone}) => watch.line.run(() async {
    final j = book.cur, id = _idOf(q);
    final mine = j != null && id == j.actId;
    if (mine && (j.priced || j.st == ERideSt.phone)) {
      j.via = _via(j, q, fromPhone);
      return _toPhone(j);
    }
    // 在背夹上按的「去手机滴滴确认」，可那份估价已经没有了。
    if (!mine && !fromPhone && id.isNotEmpty) return _stale(id, fromPhone);
    const self = '要叫车的话，目的地在滴滴里自己填。';
    final st = await k.acts.openOnPhone(
      kDidiApp,
      fallback: kDidiWeb,
      title: '打开滴滴',
      text: mine ? rideNote(j).title : self,
    );
    return Out(st, _opened(st), mine ? rideState(j) : self);
  });

  /* ================= 取消 ================= */

  Future<Out> cancel(PushActDo q) async {
    const none = Out(EActSt.success, '没有在叫的车', '现在没有要取消的。');
    final j = book.cur, id = _idOf(q);
    if (j == null || (id.isNotEmpty && id != j.actId)) {
      // 背夹记着一单、手机上没有：它没取消成会马上来问，那时再去滴滴认领。
      return id.isEmpty ? none : const Out(EActSt.failed, '没有取消', '手机上还没认出这一单，过几秒再按一次。', err: 'no_order');
    }
    if (j.st == ERideSt.cancelled) return Out(EActSt.success, '已经取消了', rideNext(j));
    if (j.st == ERideSt.trip || j.st == ERideSt.pay) return tooLate(j);
    if (!j.live) {
      // 还没下单，只是把价格收起来，滴滴那边没有东西要取消。
      final phone = j.st == ERideSt.phone;
      // 一看，他刚在滴滴里叫上了：他要取消的不是这辆，对着它再问一次。
      if (!await letGo(j)) return cancel(q.copyWith(confirmed: false));
      return Out(EActSt.success, '好，先不叫了', phone ? '要是已经在滴滴里点过「呼叫」，去滴滴里取消。' : '没有下单，没有产生费用。');
    }
    if (!q.confirmed) return cancelAsk(j);
    final seen = j.st;
    // 正在下单时也能按取消：排队等滴滴回话，知道单号了才取消得掉。
    return watch.line.run(() async {
      if (!watch.alive(j)) return none;
      final svc = _quoter.need();
      // 屏上的状态最多旧 30 秒，取消前先看一眼：他以为还没有司机，其实刚接单，那就可能要付钱了。
      await watch.poll(now: true);
      if (!watch.alive(j)) throw _stopped;
      if (j.st == ERideSt.unknown) return stateOut(j);
      if (j.st == ERideSt.trip || j.st == ERideSt.pay) return tooLate(j);
      if (j.st == ERideSt.cancelled) return Out(EActSt.success, '已经取消了', rideNext(j));
      final free = seen == ERideSt.submit || seen == ERideSt.match || seen == ERideSt.unknown;
      if (free && j.st != ERideSt.match) return cancelAsk(j);
      final order = j.orderId ?? '';
      if (order.isEmpty) {
        return Out(EActSt.failed, '这里取消不了', '滴滴没给单号，去滴滴里取消。', err: 'no_order_id', yes: openDidi(j));
      }
      final fee = j.st != ERideSt.match;
      try {
        await k.svc(
          TraceName.rideCancel,
          () => svc.cancel(order, reason: '行程有变'),
          s: j.actId,
          ok: (_) => (a: null, b: 1, c: null),
        );
      } on BrainError catch (e) {
        if (!watch.alive(j)) throw _stopped;
        if (!e.maybeDone && e.code != ServiceErr.conflict.name) rethrow;
        return await _cancelUnsure(j, svc, e);
      }
      if (!watch.alive(j)) throw _stopped;
      return _cancelled(j, fee: fee);
    });
  }

  /// 「不叫了」：把还没下单的这一份收掉。等他去滴滴里点「呼叫」的，先看一眼是不是已经点过了：点过就接着跟那辆车，
  /// 不替他取消，返回 false。
  Future<bool> letGo(RideJob j) async {
    if (j.st == ERideSt.phone) await watch.poll(now: true).timeout(_kLetGoWait, onTimeout: () => false);
    if (watch.alive(j) && j.live) return false;
    await watch.drop(j);
    return true;
  }

  /// 取消没回音，或者对方说不能取消：看单子现在什么样，照实说。不重发。
  Future<Out> _cancelUnsure(RideJob j, RideService svc, BrainError e) async {
    RideOrder? o;
    var sure = false;
    try {
      o = await k.svc(TraceName.ridePoll, () => svc.query(j.orderId));
      sure = true;
    } on Object {
      // 连查都查不了，下面照样让人去滴滴看。
    }
    if (!watch.alive(j)) throw _stopped;
    if (sure && (o == null || o.phase == RidePhase.cancelled)) return _cancelled(j, fee: true);
    if (o != null) await watch.apply(j, o);
    if (!watch.alive(j)) throw _stopped;
    return Out(
      e.maybeDone ? EActSt.unknown : EActSt.failed,
      e.maybeDone ? '取消没确认' : '没取消成',
      e.maybeDone ? '滴滴没回音，取消有没有成，去滴滴里看看。' : '${dot(e.text)}去滴滴里看看。',
      err: e.code,
      yes: openDidi(j),
    );
  }

  Future<Out> _cancelled(RideJob j, {required bool fee}) async {
    j
      ..byMe = true
      ..note = fee ? '有没有取消费，以滴滴里写的为准' : '没有司机接单，不用付钱'
      ..turn(ERideSt.cancelled, k.now());
    await watch.show(j);
    watch.say(j);
    aside(k.acts.unnotify(j.cardId));
    return Out(EActSt.success, '已取消', rideNext(j));
  }

  /* ================= 再查一次 ================= */

  /// 请手机查一次。查通了才算办成：背夹听到「办成」以后，才会相信「没有这一单」。
  Future<Out> check(PushActDo q) async {
    final id = _idOf(q);
    if (!await watch.asked(id, now: true)) {
      return const Out(EActSt.failed, '没查到', '滴滴没回音，过一会儿会自动再查。先别再叫。', err: 'no_answer');
    }
    final j = book.cur;
    if (j == null || j.priced || (id.isNotEmpty && id != j.actId)) {
      return const Out(EActSt.success, '滴滴里没有这一单', '要用车就重新估一次价。');
    }
    return Out(EActSt.success, rideState(j), rideNext(j));
  }
}

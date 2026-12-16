/// 假背夹里管推送卡的那一块，规则照 firmware/core/src/home/pn_card.c 写：
/// rev 不更新的当重复、拍过板的同一次不再收、放满了回 no_space、过期的不列出来、回执断线时攒着。
/// 只看「发了什么请求」会漏掉「背夹应答收下却不显示」这一类错，所以测试都对着它的状态核对。
library;

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';

class SimClip {
  /// [from]：App 重启了，背夹没变。
  SimClip(this.w, {SimClip? from}) {
    if (from != null) {
      slots.addAll(from.slots);
      done.addAll(from.done);
      outbox.addAll(from.outbox);
      own = from.own;
    }
    w.bus
      ..on_<CardPutReq>(_put)
      ..on_<CardDelReq>(_del)
      ..on_<CardListReq>(
        (_) => CardListRsp(
          ids: [
            for (final c in slots.values)
              if (!_expired(c)) c.id,
          ],
        ),
      );
  }

  final FakeWorld w;
  final slots = <String, PushCard>{};
  final done = <String, ({PushCard card, ECardKey key, int at})>{};

  /// 背夹自己的卡占了几个位置。
  int own = 0;

  /// 断线时攒的回执。
  final outbox = <PushCardAck>[];

  int get now => toSec(w.now());
  bool _expired(PushCard c) => c.expireAt != 0 && now >= c.expireAt;
  static int _day(int s) {
    final t = fromSec(s);
    return DateTime.utc(t.year, t.month, t.day).millisecondsSinceEpoch ~/ 86400000;
  }

  Ack _put(CardPutReq r) {
    final c = r.card;
    void check(bool ok, String field) {
      if (!ok) throw BrainError('卡不对', code: ClipErr.badField, arg: field);
    }

    int bytes(String? s) => s == null ? 0 : utf8Len(s);
    check(RegExp(r'^[0-9A-Za-z_:-][0-9A-Za-z_:.-]{0,31}$').hasMatch(c.id), 'id');
    check(!c.id.startsWith('ck-') && !c.id.startsWith('rm-'), 'id');
    check(bytes(c.title) <= 96 && bytes(c.pill) <= 96 && (c.title.isNotEmpty || c.pill.isNotEmpty), 'title');
    check(bytes(c.body) <= 360 && bytes(c.facts) <= 96 && bytes(c.say) <= 160 && bytes(c.src) <= 48, 'body');
    check(
      bytes(c.yes) <= 24 && bytes(c.no) <= 24 && bytes(c.doneText) <= 48 && bytes(c.offText) <= 120,
      'yes',
    );
    check((c.chips?.length ?? 0) <= 4 && (c.tl?.length ?? 0) <= 3, 'chips');
    // 背夹不收 2025 年以前、400 天以后的时间；0 当没写。
    bool timeOk(int? v) => v == null || v == 0 || v >= 1735689600 && v <= now + 400 * 86400;
    check(timeOk(c.showAt) && timeOk(c.dueAt), 'show_at');
    check(timeOk(c.expireAt) && (c.expireAt == 0 || c.expireAt > c.showAt), 'expire_at');
    final old = slots[c.id];
    if (old != null && c.rev <= old.rev) return const Ack();
    final d = done[c.id];
    if (old == null && d != null) {
      final again =
          c.rev > d.card.rev && c.showAt > d.at && (d.key != ECardKey.no || _day(c.showAt) != _day(d.at));
      if (!again) return const Ack();
      done.remove(c.id);
    }
    if (old == null && slots.length + own >= Lim.cardsMax) {
      final gone = slots.values.where(_expired).firstOrNull;
      if (gone == null) throw const BrainError('背夹放不下了', code: ClipErr.noSpace);
      slots.remove(gone.id);
    }
    slots[c.id] = c;
    return const Ack();
  }

  Ack _del(CardDelReq r) {
    final c = slots.remove(r.id);
    if (c != null && r.why == 'done_on_phone') done[c.id] = (card: c, key: ECardKey.yes, at: now);
    return const Ack();
  }

  /// 眼前能看到的：到点、没过期。
  List<String> get live => [
    for (final c in slots.values)
      if (c.showAt <= now && !_expired(c)) c.id,
  ]..sort();

  /// 用户按了一下。返回这条回执，测重复送达时再推一次。
  Future<PushCardAck> press(String id, ECardKey key, {String? chip, EVia via = EVia.key, int? at}) async {
    final c = slots[id]!;
    final a = PushCardAck(id: id, rev: c.rev, key: key, chip: chip, at: at ?? now, via: via);
    switch (key) {
      case ECardKey.yes || ECardKey.no:
        slots.remove(id);
        done[id] = (card: c, key: key, at: a.at);
      case ECardKey.chip:
        slots[id] = c.copyWith(
          chips: [for (final h in c.chips!) h.key == chip ? h.copyWith(sel: !(h.sel ?? false)) : h],
        );
      case ECardKey.later || ECardKey.expire:
        break;
    }
    await _send(a);
    return a;
  }

  Future<void> _send(PushCardAck a) async {
    // 没连着、或手机没回「收到」，留着下次补。
    if (!w.bus.ready.value || !await w.bus.push(a)) outbox.add(a);
  }

  /// 把攒着的补发出去：背夹在 App 对完账后倒发件箱。
  Future<void> flush() async {
    final l = [...outbox];
    outbox.clear();
    for (final a in l) {
      await _send(a);
    }
  }
}

int utf8Len(String s) => s.runes.fold(
  0,
  (n, r) =>
      n +
      (r < 0x80
          ? 1
          : r < 0x800
          ? 2
          : r < 0x10000
          ? 3
          : 4),
);

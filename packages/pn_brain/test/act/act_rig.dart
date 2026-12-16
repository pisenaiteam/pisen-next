/// 办事模块的测试台：一部手机、一台背夹、可以重启的 App。
library;

import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/act/act.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

final DateTime t0 = DateTime(2026, 11, 26, 14);

/// 真背夹把超长的字截掉、超范围的数字整条不收（pn_proto_gen.c）。假背夹两样都当错报出来，测试里就不会漏。
class SimActs {
  SimActs(this._bus) {
    _bus.on_<ActPutReq>(_put);
  }
  final FakeBus _bus;

  /// 收下的，按先后。
  final got = <ActPutReq>[];

  /// 给了就回这个错，不收。
  BrainError? Function(ActPutReq p)? refuse;

  /// 收下以后还要做什么。
  void Function(ActPutReq p)? then;

  static int _bytes(String? s) => s == null ? 0 : utf8.encode(s).length;

  Ack _put(ActPutReq p) {
    if (refuse?.call(p) case final e?) throw e;
    void check(bool ok, String field) {
      if (!ok) throw BrainError('act_put 的 $field 不对', code: ClipErr.badField, arg: field);
    }

    final id = RegExp(r'^[0-9A-Za-z_:-][0-9A-Za-z_:.-]{0,31}$');
    check(id.hasMatch(p.actId) && (p.cardId == null || id.hasMatch(p.cardId!)), 'id');
    check(_bytes(p.title) <= 96 && _bytes(p.text) <= 240 && _bytes(p.err) <= 48, 'title text err');
    check((p.steps?.length ?? 0) <= 5 && (p.steps ?? const []).every((s) => _bytes(s) <= 24), 'steps');
    check((p.step ?? 0) >= 0 && (p.step ?? 0) <= 255, 'step');
    for (final b in [p.yes, p.no].nonNulls) {
      check(b.label.isNotEmpty && _bytes(b.label) <= 24 && _bytes(b.arg) <= 64, 'btn');
      check(_bytes(b.do_?.label) <= 24 && _bytes(b.do_?.arg) <= 64, 'btn.do');
    }
    got.add(p);
    then?.call(p);
    return const Ack();
  }

  List<EActSt> sts(String actId) => [
    for (final p in got)
      if (p.actId == actId) p.st,
  ];
  ActPutReq? last(String actId) => got.where((p) => p.actId == actId).lastOrNull;
}

/// 一部手机加一台背夹。[old] = App 被杀后重新打开：存盘还在，内存里的没了，背夹重新连。
class ActRig {
  ActRig(this.t, {ActRig? old, FakeWorld? world, Kernel? kernel, void Function(ActRig r)? before}) {
    w = world ?? FakeWorld(at: old?.w.now() ?? t0, real: {'acts'});
    if (old != null) w.store.files.addAll(old.w.store.files);
    clip = SimActs(w.bus);
    final k = kernel ?? w.k;
    m = ActModule(k);
    k.acts = m;
    before?.call(this);
    m.start();
    settle();
  }

  final FakeAsync t;
  late final FakeWorld w;
  late final SimActs clip;
  late final ActModule m;

  void settle([Duration d = const Duration(milliseconds: 20)]) => t.elapse(d);
  void up() {
    w.bus.up();
    settle();
  }

  void down() {
    w.bus.down();
    settle();
  }

  /// 背夹推一条 act_do。返回 App 回没回「收到」。
  bool press(
    ERun run, {
    String id = 'ac-1',
    String? card,
    String? ref,
    String? arg,
    List<String>? chips,
    bool confirmed = true,
    int? at,
  }) {
    bool? ok;
    w.bus
        .push(
          PushActDo(
            actId: id,
            run: run,
            cardId: card,
            ref: ref,
            arg: arg,
            chips: chips,
            confirmed: confirmed,
            at: at ?? toSec(w.now()),
          ),
        )
        .then((v) => ok = v);
    settle();
    return ok!;
  }

  Map<String, dynamic> get saved {
    final b = w.store.files['acts.json'];
    return b == null ? const {} : jsonDecode(utf8.decode(b)) as Map<String, dynamic>;
  }

  /// 存盘里每件事的编号和状态，先来的在前。
  List<(String, String)> get savedActs => [
    for (final a in (saved['acts'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
      (
        (a['req'] as Map<String, dynamic>)['act_id'] as String,
        (a['put'] as Map<String, dynamic>)['st'] as String,
      ),
  ];

  List<(String, bool, String?)> get steps => [for (final s in w.trace.steps) (s.step, s.ok, s.s)];
}

void actTest(String name, void Function(FakeAsync t) body) => test(name, () => fakeAsync(body));

DayEvent event(String id, {String place = '', Reply reply = Reply.none}) => DayEvent(
  id,
  CalEvent(
    id: 'raw-$id',
    source: 'dingtalk',
    title: '产品评审',
    start: t0.add(const Duration(hours: 1)),
    end: t0.add(const Duration(hours: 2)),
    place: place,
    myReply: reply,
  ),
);

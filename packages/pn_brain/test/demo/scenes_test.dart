/// 每个场景建好就是那个样子：数据齐、说法干净、不起定时器，几点打开都对得上。
library;

import 'dart:async';
import 'dart:io';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/demo.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

/// 演示会跳去的几页，照 app/lib/pages/*/routes.dart 抄的。那边改了路径，这里要一起改。
const Set<String> _kPages = {
  '/card/received', '/device/storage', '/records/call', '/records/minutes', '/records/todo', //
  '/services', '/today/event',
};

/// 容易算错日子的几个时刻。
final Map<String, DateTime> _times = {
  '周四下午': kNow,
  '清晨': DateTime(2026, 11, 26, 7, 12),
  '刚过零点': DateTime(2026, 11, 26, 0, 3),
  '周五深夜': DateTime(2026, 11, 27, 23, 41),
  '周六上午': DateTime(2026, 11, 28, 10, 20),
  '周日晚上': DateTime(2026, 11, 29, 19, 30),
  '周一早上': DateTime(2026, 11, 30, 8, 40),
  '跨年': DateTime(2026, 12, 31, 23, 50),
  '二月底': DateTime(2027, 2, 28, 16, 59),
};

void main() {
  for (final MapEntry(key: name, value: at) in _times.entries) {
    group(name, () {
      for (final scene in DemoScene.values) {
        demo('${scene.name}：数据自洽', scene: scene, at: at, (b, t) {
          expect(t.pendingTimers, isEmpty, reason: '没人点，不该有东西在走');
          expect(b.clip.view.value.title, startsWith('演示 · '));
          final told = scene == DemoScene.authExpired;
          expect(b.banner.value?.title, told ? '钉钉暂时用不了' : null, reason: '只有授权过期一打开就有话说');
          expectClean(b, why: scene.name);
          _sound(b, at);
        });
      }
    });
  }

  test('不给参数也能建，用的是真的时间', () async {
    final b = DemoBrain();
    expect(b.scene, DemoScene.normal);
    expect(b.records.rows.value, isNotEmpty);
    await b.close();
    await b.close();
  });

  test('同一个时刻建两次，每一句话都一样，截图才不会变', () {
    final a = DemoBrain(now: () => kNow), b = DemoBrain(now: () => kNow);
    expect(allText(a), allText(b));
    unawaited(a.close());
    unawaited(b.close());
  });

  demo('两个演示互不影响，重新进来就是全新的', (a, t) {
    t.get(a.todos.setDone('td-bom', true));
    t.get(a.records.remove(a.records.rows.value.first.id));
    final b = DemoBrain(now: () => kNow);
    expect(b.todos.items.value.firstWhere((x) => x.todo.id == 'td-bom').todo.state, ETodoState.open);
    expect(b.records.rows.value.length, a.records.rows.value.length + 1);
    unawaited(b.close());
  });

  group('平时', () {
    demo('每一页都有东西看', (b, t) {
      final open = b.todos.items.value.where((x) => x.todo.state == ETodoState.open);
      expect(open.length, greaterThanOrEqualTo(10));
      expect(b.todos.deleted.value, hasLength(2));
      expect(b.records.rows.value.length, greaterThanOrEqualTo(12));
      expect(b.talk.entries.value.length, greaterThanOrEqualTo(6));
      expect(b.badge.peers.value.length, greaterThanOrEqualTo(3));
      expect(b.badge.mine.value.webLevel, Level.ok);
      expect(
        b.today.cards.value.map((c) => c.kind),
        containsAll([TodayKind.price, TodayKind.minutes, TodayKind.todo, TodayKind.badge, TodayKind.call]),
      );
      expect(b.today.tracks.value, hasLength(3));
      expect(b.files.info.value!.freeMin, greaterThan(60));
      expect(b.ota.view.value.phase, OtaPhase.available);
      expect(b.diag.view.value.rows, hasLength(78));
      expect(b.diag.view.value.level, Level.ok);
    });

    demo('日程排满昨天到十四天后，断开哪个日历就少哪些', (b, t) {
      final days = {
        for (final e in b.agenda.events.value) DateTime(e.raw.start.year, e.raw.start.month, e.raw.start.day),
      };
      expect(days.length, greaterThanOrEqualTo(10));
      expect(b.agenda.events.value.any((e) => e.raw.cancelled), isTrue);
      expect(b.agenda.events.value.any((e) => e.raw.allDay), isTrue);
      t.get(b.prefs.save(b.prefs.value.value.copyWith(useDingtalk: false)));
      expect(b.agenda.events.value.map((e) => e.raw.source).toSet(), {'phone'});
      expect(b.agenda.sources.value.first.text, contains('关掉'));
    });

    demo('记录里各种样子都有一条', (b, t) {
      RecordRow row(RecStage s) => b.records.rows.value.firstWhere((r) => r.stage == s);
      expect(row(RecStage.fetching).pct, 60);
      expect(row(RecStage.transcribing).status, '正在转写 3/7');
      expect((row(RecStage.failed).level, row(RecStage.failed).status), (Level.warn, '没整理成，原声在'));
      expect(b.records.detail(row(RecStage.failed).id).value!.fix, Fix.retry);
      final meeting = b.records.detail('r261126-1000-7f3a').value!;
      expect(meeting.lines, hasLength(3));
      expect(meeting.text.length, greaterThanOrEqualTo(10));
      expect(meeting.text.where((x) => x.mark), hasLength(_stars(meeting).length));
      expect(meeting.marks.map((m) => m.kind), contains(EMarkKind.note), reason: '除了标记还有一条随手记');
      expect(meeting.speakers.values, containsAll(['李娜', '我', '张工']));
      expect(meeting.todos.where((x) => !x.added), hasLength(meeting.row.todosLeft));
      expect(meeting.canRedo, isTrue);
      expect(b.records.rows.value.map((r) => r.kind).toSet(), ERecKind.values.toSet());
      expect(b.records.rows.value.last.start, isNull, reason: '没有时间的排最后');
    });
  });

  group('别的场景', () {
    demo('第一次打开：什么都没有，也不说有', scene: DemoScene.empty, (b, t) {
      final v = b.clip.view.value;
      expect(v.phase, ClipPhase.none);
      expect(v.deviceId, isNull);
      expect(v.state, isNull);
      expect(b.clip.settings.value.toJson(), isEmpty, reason: '没绑过就没有设置，页面要受得住空的');
      expect(t.refused(b.clip.setSettings(const ClipSettings(bri: 50))).code, 'no_device');
      expect(b.files.info.value, isNull);
      expect([...b.today.cards.value, ...b.today.tracks.value, ...b.agenda.events.value], isEmpty);
      expect([...b.todos.items.value, ...b.records.rows.value, ...b.talk.entries.value], isEmpty);
      expect(b.connect.services.value, hasLength(ServiceId.values.length));
      expect(b.connect.services.value.every((s) => s.state.phase == ServicePhase.off), isTrue);
      expect(b.agenda.sources.value.map((s) => s.fix), [Fix.configure, Fix.permission]);
      expect(t.refused(b.agenda.refresh()).code, 'no_source');
      expect(b.badge.mine.value.webFix, Fix.configure);
      expect(b.diag.view.value.rows, isEmpty);
      expect(b.account.view.value.signedIn, isFalse);
    });

    for (final (scene, phase, fix) in [
      (DemoScene.btOff, ClipPhase.btOff, Fix.open),
      (DemoScene.btDenied, ClipPhase.btDenied, Fix.permission),
      (DemoScene.away, ClipPhase.away, Fix.connect),
      (DemoScene.unpaired, ClipPhase.unpaired, Fix.connect),
      (DemoScene.wasReset, ClipPhase.wasReset, Fix.none),
      (DemoScene.unbinding, ClipPhase.unbinding, Fix.connect),
    ]) {
      demo('${scene.name}：没连着，数据停在上一次', scene: scene, (b, t) {
        final v = b.clip.view.value;
        expect(v.phase, phase);
        expect(v.fix, fix);
        expect(v.hint, isNotEmpty);
        expect(v.line, isNull);
        expect(v.stateAt!.isBefore(kNow.subtract(const Duration(hours: 1))), isTrue);
        expect(b.files.info.value!.total, greaterThan(0), reason: '没连上时给上次的');
        final memo = b.records.rows.value.firstWhere((r) => r.audio == EAudioWhere.clip);
        expect(memo.stage, RecStage.onClip);
        expect(b.records.detail(memo.id).value!.fix, Fix.connect);
        expect(t.refused(b.files.refresh()).code, BrainError.noClip.code);
        expect(t.refused(b.records.start()).code, BrainError.noClip.code);
        expect(t.refused(b.diag.start(EDiagSuite.quick)).code, BrainError.noClip.code);
      });
    }

    demo('版本太旧：别的都先不让做，只给升级', scene: DemoScene.tooOld, (b, t) {
      expect(b.clip.view.value.fix, Fix.upgrade);
      expect(b.clip.view.value.state!.fw.p4, '0.8.0');
      final e = t.refused(b.records.start());
      expect(e.fix, Fix.upgrade);
      expect(b.ota.view.value.phase, OtaPhase.available);
      expect(b.clip.view.value.title, '演示 · 背夹版本太旧');
      expect(b.ota.view.value.text, startsWith('有新版本 1.1.0。12.4 MB，大约 7 分钟。'));
    });

    demo('电量低：写出还剩多少，有陌生手机想连', scene: DemoScene.lowBatt, (b, t) {
      final v = b.clip.view.value;
      expect(v.hint, contains('12%'));
      expect(v.strangers, 2);
      expect(t.refused(b.ota.start()).text, '背夹电量只有 12%。接上电源，或者充到 30% 再升级。');
    });

    demo('录音盘满了：各项加起来正好是总量，录不了音', scene: DemoScene.storageFull, (b, t) {
      final f = b.files.info.value!;
      expect(f.freeMin, 0);
      expect(f.rec + f.text + f.trash + f.export + f.log + f.free, f.total);
      expect(b.clip.view.value.hint, contains('录音盘满了'));
      expect(b.today.cards.value.first.id, 'fs-disk');
      expect(t.refused(b.records.start()).code, 'storage_full');
      final sd = b.diag.view.value;
      expect(sd.level, isNot(Level.ok));
      expect(b.diag.chains.value.firstWhere((c) => c.id == 'odd').text, contains('满'));
    });

    demo('授权过期：日程停在上次，说清楚去哪重新连', scene: DemoScene.authExpired, (b, t) {
      ServiceState st(ServiceId id) => b.connect.services.value.firstWhere((s) => s.id == id).state;
      expect(st(ServiceId.dingtalk).phase, ServicePhase.needAuth);
      expect(st(ServiceId.didi).phase, ServicePhase.problem);
      expect(st(ServiceId.tuniu).usedToday, st(ServiceId.tuniu).limitToday);
      expect(b.agenda.events.value, isNotEmpty);
      final ding = b.agenda.sources.value.first;
      expect((ding.text, ding.fix, ding.arg), ('钉钉授权过期了 · 上次同步 10:55', Fix.configure, 'dingtalk'));
      expect(b.banner.value!.title, '钉钉暂时用不了');
      expect(b.banner.value!.route, '/services/edit?id=dingtalk');
      t.elapse(const Duration(minutes: 1));
      expect(b.banner.value, isNotNull, reason: '没接好之前一直在，截图才抓得住');
    });

    demo('手机没网：背夹还连着，写着日程是几点的', scene: DemoScene.offline, (b, t) {
      expect(b.clip.view.value.phase, ClipPhase.ready);
      expect(b.agenda.sources.value.map((s) => s.text), ['手机没网 · 上次同步 13:40', '上次同步 14:01']);
      final row = b.records.rows.value.firstWhere((r) => r.stage == RecStage.transcribing);
      expect(row.status, '手机没网，连上后接着转写');
      expect(row.level, Level.warn);
      expect(t.refused(b.ota.check()).code, 'offline');
      expect(b.badge.mine.value.webLevel, Level.warn);
      expect(b.calls.abilities.value.firstWhere((a) => a.key == 'simulate').ok, isFalse);
      expect(t.refused(b.agenda.ride('ev-dinner')).code, 'offline');
      // 手机日历就在本机，没网也读得到，所以不算没更新。
      t.elapse(const Duration(minutes: 10));
      t.get(b.agenda.refresh());
      expect(b.agenda.sources.value.map((s) => s.text), ['手机没网 · 上次同步 13:40', startsWith('上次同步 14:1')]);
      t.get(b.prefs.save(b.prefs.value.value.copyWith(usePhoneCal: false)));
      expect(t.refused(b.agenda.refresh()).text, startsWith('手机没网，日程没更新。现在看到的是 13:40 的。'));
    });
  });

  demo('手机时间往回跳：不崩，也不冒出负的时长', (b, t) {
    // 每次都往回退一分钟。
    var n = 0;
    final back = DemoBrain(now: () => kNow.subtract(Duration(minutes: n++)));
    t.get(back.todos.setDone('td-bom', true));
    t.get(back.records.start(title: '往回跳'));
    t.elapse(sec(9));
    t.get(back.records.stop());
    t.elapse(sec(30));
    final row = back.records.rows.value.firstWhere((r) => r.title == '往回跳');
    expect(row.dur, sec(9));
    expect(row.stage, RecStage.ready);
    for (final text in allText(back).values) {
      expect(text, isNot(matches(RegExp(r'-\d+ (分钟|小时|秒)'))));
    }
    unawaited(back.close());
  });

  test('退出以后：没有定时器，临时文件删掉，正等着的马上返回，不再写新文件', () {
    fakeAsync((t) {
      final b = DemoBrain(now: () => kNow);
      final path = t.get(b.records.export('r261126-1000-7f3a', ExportKind.markdown));
      expect(File(path).existsSync(), isTrue);
      t.get(b.calls.simulate(script: 'friend'));
      t.get(b.records.start());
      t.elapse(sec(2));
      var asked = false;
      Object? late;
      unawaited(b.files.refresh().then((_) => asked = true));
      unawaited(b.prefs.exportAll().then((_) {}, onError: (Object e) => late = e));
      expect(t.pendingTimers, isNotEmpty);
      unawaited(b.close());
      t.flushMicrotasks();
      expect(t.pendingTimers, isEmpty);
      expect(asked, isTrue);
      expect((late! as BrainError).code, 'closed');
      expect(File(path).parent.existsSync(), isFalse);
      // 退出以后再点，不会又跑起来。
      unawaited(b.todos.setDone('td-bom', true));
      t.flushMicrotasks();
      expect(t.pendingTimers, isEmpty);
    });
  });
}

/// 按键打的标记；随手记的一句不算在「几个标记」里。
Iterable<RecMark> _stars(RecordDetail d) => d.marks.where((m) => m.kind == EMarkKind.mark);

/// 编号不重、先后对、没有发生在将来的往事、点得到的地方都在。
void _sound(DemoBrain b, DateTime now) {
  void unique(String what, Iterable<String> ids) =>
      expect(ids.toSet(), hasLength(ids.length), reason: '$what 的编号重了');
  final cards = b.today.cards.value, rows = b.records.rows.value, todos = b.todos.items.value;
  unique('卡片', cards.map((c) => c.id));
  unique('记录', rows.map((r) => r.id));
  unique('待办', todos.map((x) => x.todo.id).followedBy(b.todos.deleted.value.map((x) => x.todo.id)));
  unique('说过的话', b.talk.entries.value.map((e) => e.id));
  unique('日程', b.agenda.events.value.map((e) => e.id));

  for (final r in rows) {
    final end = r.start?.add(r.dur);
    expect(end == null || !end.isAfter(now), isTrue, reason: '${r.title} 在将来');
    final d = b.records.detail(r.id).value!;
    for (final x in d.text) {
      expect(x.at, lessThan(r.dur), reason: '${r.title} 有一句在录音结束以后');
    }
    if (d.marks.isNotEmpty) expect(r.marks, _stars(d).length, reason: r.title);
    expect(r.todosLeft, d.todos.where((x) => !x.added && !x.dropped).length, reason: r.title);
  }
  for (final e in b.talk.entries.value) {
    expect(e.at.isAfter(now), isFalse, reason: e.heard);
  }
  for (final p in b.badge.peers.value) {
    expect(p.at.isAfter(now), isFalse, reason: p.name);
  }
  for (final x in todos) {
    expect((x.todo.doneAt ?? 0) * 1000, lessThanOrEqualTo(now.millisecondsSinceEpoch), reason: x.todo.title);
  }
  final starts = [for (final e in b.agenda.events.value) e.raw.start];
  expect(starts, [...starts]..sort());
  final midnight = DateTime(now.year, now.month, now.day);
  for (final s in starts) {
    expect(s.isBefore(DateTime(now.year, now.month, now.day - 1)), isFalse);
    expect(s.difference(midnight).inHours / 24, lessThan(15));
  }

  for (final (id, arg) in _targets(b)) {
    final there = id.startsWith('td-') || id.startsWith('mt-')
        ? todos.any((x) => x.todo.id == id)
        : id.startsWith('ev-')
        ? b.agenda.events.value.any((e) => e.id == id)
        : rows.any((r) => r.id == id);
    expect(there, isTrue, reason: '$arg 指向的东西不在');
  }
}

/// 所有点过去要打开某一条的地址。
Iterable<(String, String)> _targets(DemoBrain b) sync* {
  for (final route in [
    for (final c in b.today.cards.value) c.route,
    for (final x in b.todos.items.value) x.fromRoute,
  ]) {
    if (route == null) continue;
    final to = Uri.parse(route), id = to.queryParameters['id'];
    expect(_kPages, contains(to.path), reason: 'App 里没有这一页');
    if (id != null) yield (id, route);
  }
}

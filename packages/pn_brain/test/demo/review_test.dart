/// 复核时补的：两件事交错、办到一半被打断、说出来的和做的对不上。
/// 每一条都先在改之前的代码上看着它失败，再去修。
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/demo.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

const String _ride = 'cr-dinner';

/// 一场里最多分几个人，和真的一样（rec/consts.dart 的 kSpeakersMax）。
const int _kSpeakers = 8;

void main() {
  group('叫车', () {
    demo('车已经叫了，说一声「取消」只是问；按了「确认取消」才取消', (b, t) {
      t.get(b.agenda.ride('ev-dinner'));
      t.get(b.today.run(_ride, 'order'));
      t.elapse(sec(4));
      final asked = _ask(b, t, '取消刚才叫的车');
      expect((asked.st, asked.head), (TalkSt.needConfirm, '取消这趟车？'));
      expect(asked.buttons.map((x) => x.label), ['确认取消', '先不取消']);
      expect(asked.buttons.first.run, ERun.rideCancel);
      expect(asked.body, contains('取消费'), reason: '司机已经接单，取消可能要付钱，按之前就要说');
      t.elapse(sec(1));
      expect(_card(b, _ride)!.title, startsWith('司机已接单'), reason: '还没按，车照常来');

      t.get(b.talk.press(asked.id, 1));
      t.elapse(sec(1));
      expect(_entry(b, asked.id).st, isNot(TalkSt.needConfirm));
      expect(_card(b, _ride)!.title, startsWith('司机已接单'));

      final again = _ask(b, t, '不打车了，取消叫车');
      t.get(b.talk.press(again.id, 0));
      expect(_card(b, _ride)!.title, '这趟车取消了');
      expect(_entry(b, again.id).head, '车取消了');
    });

    demo('「确认取消」按得晚了，不会把后来叫的那辆取消掉', (b, t) {
      void call() {
        t.get(b.agenda.ride('ev-dinner'));
        t.get(b.today.run(_ride, 'order'));
        t.elapse(sec(2));
      }

      call();
      final old = _ask(b, t, '取消叫车');
      t.get(b.today.run(_ride, 'cancel'));
      call();
      t.get(b.talk.press(old.id, 0));
      expect(_card(b, _ride)!.title, '正在叫车');
      expect(_entry(b, old.id).head, isNot('车取消了'));
    });

    demo('在「今天」里叫上车以后，再点对话里那条旧的「先不叫」，车还在', (b, t) {
      final old = _ask(b, t, '打车去吃饭');
      t.get(b.today.run(_ride, 'order'));
      t.elapse(sec(2));
      t.get(b.talk.press(old.id, 1));
      expect(_card(b, _ride)?.title, '正在叫车');
      expect(_entry(b, old.id).head, isNot('没有叫车'), reason: '明明叫着一辆');
      expect(t.refused(b.agenda.ride('ev-dinner')).code, 'ride_busy', reason: '不能叫出第二辆');
      t.elapse(sec(2));
      expect(_card(b, _ride)!.title, startsWith('司机已接单'));
    });

    demo('又点了一次「叫车」，价还没估回来就下了单：晚回来的估价不盖掉这一单', (b, t) {
      t.get(b.agenda.ride('ev-dinner'));
      final late = b.agenda.ride('ev-dinner');
      t.elapse(ms(200));
      t.get(b.today.run(_ride, 'order'));
      expect(t.refused(late).code, 'ride_busy');
      expect(_card(b, _ride)!.title, '正在下单');
      t.elapse(sec(4));
      expect(_card(b, _ride)!.title, startsWith('司机已接单'));
    });

    demo('「叫车结果没确认」那张卡划掉以后，再叫车会把它放回来，照样能再查一次', (b, t) {
      t.get(b.agenda.ride('ev-dinner'));
      t.get(b.today.run(_ride, 'lux'));
      t.get(b.today.run(_ride, 'order'));
      t.elapse(sec(5));
      expect(_card(b, _ride)!.title, '叫车结果没确认');
      t.get(b.today.dismiss(_ride));
      expect(_card(b, _ride), isNull);

      final no = t.refused(b.agenda.ride('ev-dinner'));
      expect(no.code, 'ride_unknown');
      expect(no.text, contains('再查一次'));
      // 话里叫他点「再查一次」，就得有地方点。
      t.get(b.today.run(_ride, 'check'));
      expect(_card(b, _ride)!.title, '正在叫车');
    });
  });

  group('说过的话', () {
    demo('还在想的时候把那条删了，就不替他办', (b, t) {
      final before = b.todos.items.value.length;
      t.get(b.talk.remove(t.get(b.talk.ask('明天九点提醒我带样机'))));
      t.get(b.talk.remove(t.get(b.talk.ask('开始录音'))));
      t.elapse(sec(3));
      expect(b.todos.items.value, hasLength(before));
      expect(b.records.live.value, isNull);
    });

    demo('几点、星期几听得准；说的时间已经过了就照实说，不记一个过去的时间', (b, t) {
      DateTime? due(String title) {
        final s = b.todos.items.value.firstWhere((x) => x.todo.title == title).todo.due;
        return s == null ? null : DateTime.fromMillisecondsSinceEpoch(s * 1000);
      }

      for (final (said, title, at) in [
        ('中午 1 点提醒我吃药', '吃药', DateTime(2026, 11, 27, 13)),
        ('晚上 12 点提醒我关灯', '关灯', DateTime(2026, 11, 27)),
        ('周五下午三点提醒我交报告', '交报告', DateTime(2026, 11, 27, 15)),
        ('下周一上午 10 点提醒我交周报', '交周报', DateTime(2026, 11, 30, 10)),
      ]) {
        expect(_ask(b, t, said).body, startsWith('$title · '), reason: said);
        expect(due(title), at, reason: said);
      }
      expect(_ask(b, t, '今天下午 1 点提醒我开会').body, contains('已经过了'));
      expect(due('开会'), isNull);

      // 「记个待办」后面带了时间的，也要听出来，不能说他没说时间。
      expect(_ask(b, t, '记个待办，明天下午三点交报价').body, '交报价 · 明天 15:00');
      expect(due('交报价'), DateTime(2026, 11, 27, 15));
      _ask(b, t, '每天早上 8 点提醒我喝水');
      expect(b.todos.items.value.firstWhere((x) => x.todo.title == '喝水').todo.repeat, ERepeat.daily);
    });

    demo('没办成的那条再试一次：留在原来的地方，时间还是从新到旧；办成了的不能原样再办一遍', (b, t) {
      final old = b.talk.entries.value.firstWhere((e) => e.canAgain);
      t.get(b.talk.again(old.id));
      t.elapse(sec(3));
      expect(_entry(b, old.id).st, isNot(TalkSt.failed));
      expect(_entry(b, old.id).onPhone, old.onPhone, reason: '在背夹上说的，不会变成手机上打的字');
      final at = [for (final e in b.talk.entries.value) e.at];
      expect(at, [...at]..sort((x, y) => y.compareTo(x)));

      final done = _ask(b, t, '明天九点提醒我带样机');
      expect(done.canAgain, isFalse);
      final n = b.todos.items.value.length;
      expect(t.refused(b.talk.again(done.id)).code, 'no_again');
      t.elapse(sec(3));
      expect(b.todos.items.value, hasLength(n));
    });

    demo('说要去机场：照实说只认得一处，不估一趟去吃饭的车', (b, t) {
      final e = _ask(b, t, '叫个车去机场');
      expect(e.st, TalkSt.failed);
      expect(e.body, contains('去「机场」的没有叫'));
      expect(_ask(b, t, '我要去深圳北站，帮我叫个车').body, contains('去「深圳北站」的没有叫'));
      expect(_card(b, _ride), isNull);
      expect(_ask(b, t, '叫个车去鹿港小镇').st, TalkSt.needConfirm);
    });

    demo('说「先不要录音」「不用叫车了」，不会反着做', (b, t) {
      _ask(b, t, '先不要录音');
      expect(b.records.live.value, isNull);
      expect(_ask(b, t, '不用叫车了').st, isNot(TalkSt.needConfirm));
      expect(_card(b, _ride), isNull);
    });

    demo('说完以后改了「允许直接叫车」：写着「去滴滴确认」的按钮不会直接下单，说的和做的是一回事', (b, t) {
      void allow(bool on) => t.get(b.connect.save(ServiceId.didi, {'allow_order': '$on'}));
      for (final (was, label) in [(false, '去手机滴滴确认'), (true, '确认叫车')]) {
        allow(was);
        final e = _ask(b, t, '打车去吃饭');
        expect(e.buttons.first.label, label);
        allow(!was);
        t.get(b.talk.press(e.id, 0));
        expect(_card(b, _ride)!.title, '等你在滴滴里点「呼叫」', reason: label);
        expect(_entry(b, e.id).head, '等你在滴滴里点「呼叫」', reason: label);
        _ask(b, t, '不叫车了');
        expect(_card(b, _ride), isNull);
      }
    });
  });

  group('存储', () {
    String first(DemoBrain b, FakeAsync t, EFsKind k) => t.get(b.files.list(k)).items.first.id;
    Iterable<String> ids(DemoBrain b, FakeAsync t, EFsKind k) =>
        t.get(b.files.list(k)).items.map((f) => f.id);

    demo('删除连点两下，「最近删除」里还是一份', (b, t) {
      final id = first(b, t, EFsKind.rec);
      final gone = b.files.info.value!.trash;
      unawaited(b.files.remove(EFsKind.rec, [id]));
      _ignore(b.files.remove(EFsKind.rec, [id]));
      t.elapse(sec(2));
      expect(ids(b, t, EFsKind.trash).where((x) => x == id), hasLength(1));
      final f = b.files.info.value!;
      expect(f.trash, greaterThan(gone));
      expect(f.rec + f.text + f.trash + f.export + f.log + f.free, f.total);
    });

    demo('找回连点两下，文件还是一个，也不会冒出一条假的记录', (b, t) {
      final rows = b.records.rows.value.length;
      t.get(b.files.remove(EFsKind.export, ['x-1']));
      unawaited(b.files.restore(['x-1']));
      _ignore(b.files.restore(['x-1']));
      t.elapse(sec(2));
      expect(b.records.rows.value, hasLength(rows));
      expect(ids(b, t, EFsKind.export).where((x) => x == 'x-1'), hasLength(1));
    });

    demo('清理连点两下，腾出来的地方只报一遍', (b, t) {
      final out = <int>[];
      unawaited(b.files.clean().then((r) => out.add(r.kb)));
      unawaited(b.files.clean().then((r) => out.add(r.kb)));
      t.elapse(sec(2));
      expect(out.first, greaterThan(0));
      expect(out.last, 0);
    });
  });

  group('录音发不发出去，听他的', () {
    RecordRow row(DemoBrain b, String id) => b.records.rows.value.firstWhere((r) => r.id == id);

    /// 录一段，返回编号。
    String taped(DemoBrain b, FakeAsync t) {
      t.get(b.records.start(title: '刚录的'));
      final id = b.records.live.value!.id;
      t.elapse(sec(8));
      t.get(b.records.stop());
      return id;
    }

    demo('没同意：整理好的也不能重新整理，说清楚去哪打开', (b, t) {
      final id = b.records.rows.value
          .firstWhere((r) => r.kind == ERecKind.meeting && r.stage == RecStage.ready)
          .id;
      t.get(b.clip.setSettings(const ClipSettings(cloudOk: false)));
      final no = t.refused(b.records.redo(id, speakers: 3));
      expect((no.code, no.arg), ('cloud_ok', 'cloud_ok'));
      expect(no.text, contains('隐私'));
      t.elapse(sec(5));
      expect(row(b, id).stage, RecStage.ready);
    });

    demo('正在转写时收回同意：当场停下，不会照样整理出来；再同意就接着办', (b, t) {
      final id = taped(b, t);
      t.elapse(sec(3));
      expect(row(b, id).stage, RecStage.transcribing);
      t.get(b.clip.setSettings(const ClipSettings(cloudOk: false)));
      for (var i = 0; i < 2; i++) {
        expect(row(b, id).stage, RecStage.transcribing);
        expect(row(b, id).status, '等你同意把录音发去转写');
        expect(b.records.detail(id).value!.lines, isEmpty);
        t.elapse(sec(20));
      }
      t.get(b.clip.setSettings(const ClipSettings(cloudOk: true)));
      t.elapse(sec(10));
      expect(row(b, id).stage, RecStage.ready);
    });

    demo('填了多得离谱的人数：最多分到背夹放得下的那么多', (b, t) {
      final id = b.records.rows.value
          .firstWhere((r) => r.kind == ERecKind.meeting && r.stage == RecStage.ready)
          .id;
      t.get(b.records.redo(id, speakers: 5000));
      t.elapse(sec(5));
      expect(b.records.detail(id).value!.speakers.length, lessThanOrEqualTo(_kSpeakers));
    });
  });

  group('还在背夹上的录音', () {
    RecordRow row(DemoBrain b, String id) => b.records.rows.value.firstWhere((r) => r.id == id);

    demo('录音盘借给电脑：照实写传不了，不装作在传；弹出以后自己接着传', (b, t) {
      final id = b.records.rows.value.firstWhere((r) => r.stage == RecStage.fetching).id;
      t.get(b.files.usbDrive(true));
      for (final f in [b.records.fetchAudio, b.records.retry]) {
        final r = row(b, id);
        expect((r.stage, r.status, r.level), (RecStage.onClip, '录音盘正借给电脑用，弹出后接着传', Level.warn));
        t.get(f(id));
        t.elapse(sec(5));
      }
      final no = t.refused(b.records.play(id));
      expect(no.code, ClipErr.busy);
      expect(no.text, contains('借给电脑'));
      expect(b.records.player.value, isNull);
      t.get(b.files.usbDrive(false));
      t.elapse(sec(15));
      expect(row(b, id).stage, RecStage.ready);
    });

    demo('下载到一半录音盘借给了电脑：停着等，弹出以后接着下', (b, t) {
      final lent = b.files.usbDrive(true);
      t.elapse(ms(1500));
      final file = b.files.download(EFsKind.export, 'x-2');
      t.get(lent);
      t.elapse(sec(5));
      expect(b.files.transfers.value.single.err, '录音盘正借给电脑用，弹出后自动接着传。');
      t.get(b.files.usbDrive(false));
      expect(t.get(file), endsWith('.txt'));
      expect(b.files.transfers.value, isEmpty);
    });

    demo('关着自动传、自己点了要传，半路断开：连上以后接着传，不用再点一次', (b, t) {
      t.get(b.clip.setSettings(const ClipSettings(recSync: false)));
      t.get(b.records.start(title: '先不传'));
      final id = b.records.live.value!.id;
      t.elapse(sec(8));
      t.get(b.records.stop());
      t.get(b.records.retry(id));
      t.elapse(ms(500));
      expect(row(b, id).stage, RecStage.fetching);
      t.get(b.clip.power(reboot: true));
      expect(row(b, id).status, '还在背夹上，连上后自动传');
      t.elapse(sec(20));
      expect(row(b, id).stage, RecStage.ready);
    });

    demo('在「存储」里下载了它：不再写「还在背夹上」，接着往下整理', (b, t) {
      t.get(b.clip.setSettings(const ClipSettings(recSync: false)));
      t.get(b.records.start(title: '先不传'));
      final id = b.records.live.value!.id;
      t.elapse(sec(8));
      t.get(b.records.stop());
      t.elapse(sec(2));
      expect(row(b, id).stage, RecStage.onClip);
      t.get(b.files.download(EFsKind.rec, id));
      expect(row(b, id).audio, EAudioWhere.both);
      expect(row(b, id).status, isNot(contains('还在背夹上')));
      t.elapse(sec(10));
      expect(row(b, id).stage, RecStage.ready);
    });
  });

  group('清空手机上的数据', () {
    demo('办到一半的事停在那儿，清完不会又冒出来', (b, t) {
      Steps(b.clip.unbind());
      t.elapse(sec(5));
      final erase = b.prefs.eraseAll();
      t.elapse(ms(500));
      final ends = <String, Object?>{};
      void late(String what, Future<Object?> f) =>
          unawaited(f.then((_) => ends[what] = null, onError: (Object e) => ends[what] = e));
      late('叫车', b.agenda.ride('ev-dinner'));
      late('入会', b.agenda.join('ev-review'));
      late('授权', b.connect.authorize(ServiceId.dingtalk));
      late('导出', b.prefs.exportAll());
      late('登录', b.account.signIn(['138', '0000', '6688'].join(), '123456'));
      t.get(erase);
      t.elapse(sec(5));
      expect(b.today.cards.value, isEmpty);
      expect(b.today.tracks.value, isEmpty);
      expect(b.agenda.events.value, isEmpty);
      expect(
        b.connect.services.value.where((s) => s.state.phase != ServicePhase.off).map((s) => s.name),
        isEmpty,
      );
      expect(b.account.view.value.signedIn, isFalse);
      expect(ends, hasLength(5), reason: '不许让谁一直等着');
      for (final MapEntry(key: what, value: e) in ends.entries) {
        expect(e, isA<BrainError>(), reason: what);
        expect((e! as BrainError).text, contains('清空'), reason: what);
      }
    });

    demo('连点两下，两下都算清好了', (b, t) {
      Steps(b.clip.unbind());
      t.elapse(sec(5));
      final one = b.prefs.eraseAll();
      t.elapse(ms(300));
      final two = b.prefs.eraseAll();
      t.get(one);
      t.get(two);
      expect(b.records.rows.value, isEmpty);
    });
  });

  group('导出、清空、偏好', () {
    demo('导出的真的是全部：对话的回答、名片、来电设置、偏好都在，还是不带 key', (b, t) {
      final text = File(t.get(b.prefs.exportAll())).readAsStringSync();
      for (final (what, word) in [
        ('对话的回答', b.talk.entries.value.firstWhere((e) => e.body.length > 10).body),
        ('我的名片', b.badge.mine.value.email),
        ('收来的名片', b.badge.peers.value.last.name),
        ('常备指令', b.calls.setup.value.rules.first.say),
        ('常用地点', b.prefs.value.value.office!.address),
        ('最近删除的待办', b.todos.deleted.value.first.todo.title),
        ('日程', '产品评审'),
      ]) {
        expect(text, contains(word), reason: what);
      }
      expect(text, isNot(contains('····')));
    });

    for (final (scene, code, says) in [
      (DemoScene.unbinding, 'unbinding', '背夹还没收到解绑。'),
      (DemoScene.wasReset, 'was_reset', '背夹恢复了出厂，可还登记在你名下'),
    ]) {
      demo('解绑不了当场办完的（${scene.name}）：第一次说清眼下该做哪一步，还要清的再点一次就清', scene: scene, (b, t) {
        final no = t.refused(b.prefs.eraseAll());
        expect((no.code, no.fix), (code, Fix.none));
        expect(no.text, startsWith(says));
        expect(no.text, contains('再点一次清空'));
        expect(b.records.rows.value, isNotEmpty);
        t.get(b.prefs.eraseAll());
        expect(b.records.rows.value, isEmpty);
        expect((b.clip.view.value.phase, b.account.view.value.signedIn), (ClipPhase.none, false));
      });
    }

    demo('蓝牙没开：先叫他打开蓝牙，不然「先解绑」也办不到', scene: DemoScene.btOff, (b, t) {
      final no = t.refused(b.prefs.eraseAll());
      expect((no.code, no.fix), ('bt_off', Fix.open));
      expect(no.text, startsWith('手机蓝牙没开'));
    });

    demo('清完以后，横幅上也不留着刚才那场会的名字', (b, t) {
      Steps(b.clip.unbind());
      t.elapse(sec(5));
      final done = b.prefs.eraseAll();
      t.elapse(ms(500));
      b.records.start().ignore();
      expect(t.refused(b.agenda.join('ev-review')).code, 'erased');
      t.get(done);
      expect(b.banner.value, isNull);
    });

    demo('还没做的选项不能装作存好了：待办另存到「提醒事项」', (b, t) {
      final p = b.prefs.value.value;
      expect(t.refused(b.prefs.save(p.copyWith(todoWriter: TodoWriter.reminders))).text, contains('提醒事项'));
      expect(b.prefs.value.value.todoWriter, p.todoWriter);
    });
  });

  group('账号', () {
    final mine = Uri.parse('https://cloud.own.example/pn');
    void signIn(DemoBrain b, FakeAsync t) =>
        t.get(b.account.signIn(['138', '0000', '6688'].join(), '123456'));

    demo('自己填的服务器，登录以后还是那一台', scene: DemoScene.empty, (b, t) {
      t.get(b.account.useCloud(mine));
      signIn(b, t);
      expect((b.account.view.value.server, b.account.view.value.signedIn), (mine, true));
    });

    demo('服务器没改就点保存：不会把他踢下线；背夹绑着时不许换', (b, t) {
      t.get(b.account.useCloud(b.account.view.value.server!));
      expect(b.account.view.value.signedIn, isTrue);
      final no = t.refused(b.account.useCloud(mine));
      expect(no.code, 'bound');
      expect(no.text, contains('先解绑'));
      expect(b.account.view.value.signedIn, isTrue);
    });

    demo('没登录：注销和申请放开都先叫他登录', scene: DemoScene.empty, (b, t) {
      for (final f in [b.account.deleteAccount, () => b.account.askRelease('PSN-4E1A-07C2', '')]) {
        final no = t.refused(f());
        expect((no.code, no.fix), ('no_login', Fix.configure));
      }
    });
  });

  group('背夹', () {
    demo('版本太旧也连着：解绑当场就清，不说「不在身边」', scene: DemoScene.tooOld, (b, t) {
      final s = Steps(b.clip.unbind());
      t.elapse(sec(5));
      expect(s.got.last.stage, UnbindStage.done);
      expect(b.clip.view.value.phase, ClipPhase.none);
    });

    demo('下载升级包的时候解绑了：升级页说「还没有背夹」，不叫他把背夹放近一点', (b, t) {
      t.get(b.ota.start());
      Steps(b.clip.unbind());
      t.elapse(sec(20));
      expect(b.clip.view.value.phase, ClipPhase.none);
      final v = b.ota.view.value;
      expect((v.phase, v.next), (OtaPhase.idle, ''));
      expect(v.text, startsWith('还没有背夹'));
    });

    demo('搜到的 Wi-Fi 名字都在 32 字节以内，连上哪个，哪个就写着连上了', (b, t) {
      t.get(b.clip.scanWifi());
      final found = b.clip.wifi.value.found;
      for (final a in found) {
        expect(utf8.encode(a.ssid).length, lessThanOrEqualTo(32), reason: a.ssid);
      }
      final long = found.map((a) => a.ssid).reduce((a, b) => a.length > b.length ? a : b);
      t.get(b.clip.setWifi(long, password: 'demo-only-pass'));
      expect(b.clip.wifi.value.net!.ssid, long);
      expect(b.clip.wifi.value.saved.where((a) => a.up ?? false).map((a) => a.ssid), [long]);
    });

    demo('连 Wi-Fi 的时候背夹重启了：回来以后自己连回记住的那个，不会一直写「正在连」', (b, t) {
      _ignore(b.clip.setWifi('会议室投屏', password: 'demo-only-pass'));
      t.elapse(ms(500));
      t.get(b.clip.power(reboot: true));
      t.elapse(sec(12));
      expect(b.clip.view.value.phase, ClipPhase.ready);
      expect((b.clip.wifi.value.net!.st, b.clip.wifi.value.net!.ssid), (EWifiSt.up, 'Office-5G'));
    });

    demo('没连着的时候关了 Wi-Fi：连上以后真的关', scene: DemoScene.away, (b, t) {
      t.get(b.clip.setSettings(const ClipSettings(wifiOn: false)));
      t.get(b.clip.reconnect());
      expect(b.clip.view.value.phase, ClipPhase.ready);
      expect(b.clip.wifi.value.net!.st, EWifiSt.off);
    });

    demo('恢复过出厂的再点解绑：背夹早就空了，当场就算解绑', scene: DemoScene.wasReset, (b, t) {
      final s = Steps(b.clip.unbind());
      t.elapse(sec(5));
      expect(s.got.last.stage, UnbindStage.done);
      expect(b.clip.view.value.phase, ClipPhase.none);
    });

    demo('背夹回来才解绑完的：也要说还差一步，去蓝牙设置里忽略它', scene: DemoScene.unbinding, (b, t) {
      t.get(b.clip.reconnect());
      expect(b.banner.value!.title, '已经解绑');
      expect(b.banner.value!.text, contains('忽略此设备'));
    });

    demo('断开钉钉以后，「授权过期」那条横幅也收走', scene: DemoScene.authExpired, (b, t) {
      expect(b.banner.value!.title, '钉钉暂时用不了');
      t.get(b.connect.remove(ServiceId.dingtalk));
      expect(b.banner.value, isNull);
    });
  });

  test('演示退出以后才订阅的流程：马上结束，不让页面一直转', () {
    fakeAsync((t) {
      final b = DemoBrain(now: () => kNow);
      unawaited(b.close());
      t.flushMicrotasks();
      final bind = Steps(b.clip.unbind()), test = Steps(b.connect.test(ServiceId.amap));
      t.elapse(sec(5));
      expect((bind.done, test.done), (true, true));
      expect(t.pendingTimers, isEmpty);
    });
  });

  group('放声音', () {
    demo('点了另一条，可那条要从背夹取、背夹又不在身边：原来那条照样往下放', scene: DemoScene.away, (b, t) {
      final rows = b.records.rows.value;
      final here = rows.firstWhere((r) => r.audio == EAudioWhere.phone || r.audio == EAudioWhere.both);
      final there = rows.firstWhere((r) => r.audio == EAudioWhere.clip);
      t.get(b.records.play(here.id));
      t.elapse(sec(3));
      expect(t.refused(b.records.play(there.id)).code, BrainError.noClip.code);
      final at = b.records.player.value!;
      expect((at.id, at.playing), (here.id, true));
      t.elapse(sec(2));
      expect(b.records.player.value!.pos, at.pos + sec(2), reason: '写着在放，就得真的在走');
    });

    demo('正等着从背夹取声音，那条在背夹上被删了：不会一直转圈', (b, t) {
      final r = b.records.rows.value.firstWhere((r) => r.stage == RecStage.fetching);
      t.get(b.records.play(r.id));
      expect(b.records.player.value!.loading, isTrue);
      t.get(b.files.remove(r.kind == ERecKind.memo ? EFsKind.memo : EFsKind.rec, [r.id]));
      t.elapse(sec(10));
      expect(b.records.player.value, isNull);
    });
  });

  group('模拟来电', () {
    demo('替对方说的话里有表情，先出来的半句不会切成坏字', (b, t) {
      t.get(b.calls.simulate());
      t.get(b.calls.cmd(ECallCmd.handoff));
      t.elapse(sec(2));
      final seen = watch(b.calls.live);
      const said = ['😀', '好😀好', '收到👌'];
      for (final s in said) {
        t.get(b.calls.peerSay(s));
        t.elapse(sec(6));
      }
      final texts = {for (final c in seen) ...?c?.lines.map((l) => l.text)};
      expect(texts, containsAll(said));
      for (final s in texts) {
        // 落单的半个字，Flutter 一画就崩。
        expect(s.runes.where((r) => r >= 0xD800 && r <= 0xDFFF), isEmpty, reason: '$texts');
      }
    });

    demo('照剧本走的时候插一句话，对方不会把刚说过的再说一遍', (b, t) {
      t.get(b.calls.simulate(script: 'sales'));
      t.get(b.calls.cmd(ECallCmd.handoff));
      final seen = watch(b.calls.live);
      t.elapse(sec(4));
      t.get(b.calls.peerSay('喂，听得见吗'));
      t.elapse(sec(60));
      final last = seen.lastWhere((c) => c != null && c.lines.isNotEmpty)!;
      final peer = [
        for (final l in last.lines)
          if (l.who == ECallWho.peer) l.text,
      ];
      expect(peer, contains('喂，听得见吗'));
      expect(peer.toSet(), hasLength(peer.length), reason: '$peer');
    });

    demo('刚挂断就补一句口述、改个标题，整理好以后都还在', (b, t) {
      t.get(b.calls.simulate(script: 'delivery'));
      t.get(b.calls.cmd(ECallCmd.handoff));
      t.elapse(sec(5));
      final id = b.calls.live.value!.id;
      t.get(b.calls.cmd(ECallCmd.hangup));
      t.get(b.calls.cmd(ECallCmd.note, text: '让他下次先打给门卫'));
      t.get(b.records.rename(id, '外卖那通'));
      t.elapse(sec(4));
      final d = b.records.detail(id).value!;
      expect(d.row.stage, RecStage.ready);
      expect(d.body, contains('让他下次先打给门卫'));
      expect(d.row.title, '外卖那通');
      expect(d.row.line, isNotEmpty);
    });
  });
}

TalkEntry _ask(DemoBrain b, FakeAsync t, String said) {
  final id = t.get(b.talk.ask(said));
  t.elapse(sec(2));
  return _entry(b, id);
}

TalkEntry _entry(DemoBrain b, String id) => b.talk.entries.value.firstWhere((e) => e.id == id);

TodayCard? _card(DemoBrain b, String id) => b.today.cards.value.where((c) => c.id == id).firstOrNull;

/// 连点的第二下：成了还是被拒都行，只看最后剩下什么。
void _ignore(Future<Object?> f) => unawaited(f.then((_) {}, onError: (Object _) {}));

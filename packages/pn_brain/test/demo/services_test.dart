/// 连接与授权、账号、偏好与隐私、名片。
library;

import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/demo.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

ServiceView _svc(DemoBrain b, ServiceId id) => b.connect.services.value.firstWhere((s) => s.id == id);
CallAbility _ability(DemoBrain b, String key) => b.calls.abilities.value.firstWhere((a) => a.key == key);
Uint8List _file(Object json) => Uint8List.fromList(utf8.encode(jsonEncode(json)));

/// 解绑，等它清完。
void _unbind(DemoBrain b, FakeAsync t) {
  Steps(b.clip.unbind());
  t.elapse(sec(5));
  expect(b.clip.view.value.phase, ClipPhase.none);
}

void main() {
  group('连接与授权', () {
    demo('填 key：先写「还没测试过」，测过才是「可用」；只留后四位，原文哪都找不到', scene: DemoScene.empty, (b, t) {
      ServiceState st() => _svc(b, ServiceId.bailian).state;
      t.get(b.connect.save(ServiceId.bailian, {'api_key': ' sk-abcdef0123456789-3456 '}));
      expect((st().phase, st().text, st().tail), (ServicePhase.ok, '填好了，还没测试过', '3456'));
      expect(_svc(b, ServiceId.bailian).fields.first.value, '····3456');
      expect(allText(b).values.where((x) => x.contains('abcdef')), isEmpty);
      expect(b.banner.value!.text, contains('没有存下来'));
      expect(_ability(b, 'simulate').ok, isTrue, reason: '填好马上就能模拟来电');

      final run = Steps(b.connect.test(ServiceId.bailian));
      t.flushMicrotasks();
      expect((st().phase, st().text), (ServicePhase.testing, '正在测试…'));
      expect(_ability(b, 'simulate').ok, isTrue, reason: '正在测试不耽误用');
      t.elapse(sec(2));
      expect(run.got.map((x) => (x.name, x.ok)), [('对话', true), ('听懂要办的事', true), ('听写', true)]);
      expect((st().phase, st().text), (ServicePhase.ok, '可用'));
      expect(st().lastOk, isNotNull);
    });

    demo('贴错了地方：肯定不对的不收；只是看着不像的拦一次，再点一次就收', scene: DemoScene.empty, (b, t) {
      final wrong = t.refused(b.connect.save(ServiceId.bailian, {'api_key': 'sk-ant-demo-not-real'}));
      expect(wrong.text, contains('Claude'));
      const odd = {'api_key': 'demo-not-real-1234'};
      final once = t.refused(b.connect.save(ServiceId.bailian, odd));
      expect(once.code, 'field:api_key');
      expect(once.text, contains('再点一次「保存」'));
      expect(_svc(b, ServiceId.bailian).state.phase, ServicePhase.off);
      t.get(b.connect.save(ServiceId.bailian, odd));
      expect(_svc(b, ServiceId.bailian).state.tail, '1234');
    });

    demo('少填一项、地址不对：不存，说清楚差什么', (b, t) {
      void no(ServiceId id, Map<String, String> v, String said) =>
          expect(t.refused(b.connect.save(id, v)).text, contains(said));
      no(ServiceId.llm, {}, '先填「用哪一家」');
      no(ServiceId.llm, {'model': 'x'}, '还差「用哪一家」');
      no(ServiceId.llm, {'preset': 'custom', 'model': 'x'}, '还差「地址」');
      no(ServiceId.llm, {'preset': 'custom', 'model': 'x', 'base_url': 'http://a.example'}, 'https:// 开头');
      no(ServiceId.dingtalk, {'calendar_url': 'https://a.example/cal?key=1'}, '不是钉钉给的地址');
      no(ServiceId.dingtalk, {'calendar_url': 'https://mcp-gw.dingtalk.com/server/demo'}, '问号后面');
      no(ServiceId.cloud, {'key': 'x'}, '「账号」里登录');
      expect(_svc(b, ServiceId.llm).state.text, '没单独设置，用百炼的');
      expect(_svc(b, ServiceId.dingtalk).fields.map((f) => f.value), everyElement(isEmpty));
    });

    demo('对话模型换一家：要填哪几项跟着变；换回百炼，原来那家的就不要了', (b, t) {
      String value(String key) => _svc(b, ServiceId.llm).fields.firstWhere((f) => f.key == key).value;
      t.get(
        b.connect.save(ServiceId.llm, {
          'preset': 'deepseek',
          'api_key': 'sk-demo-not-real-8e21',
          'model': 'demo-model',
        }),
      );
      final s = _svc(b, ServiceId.llm);
      expect((s.state.tail, s.console!.host), ('8e21', 'platform.deepseek.com'));
      expect(s.fields.firstWhere((f) => f.key == 'api_key').required, isTrue);
      expect((value('preset'), value('model')), ('deepseek', 'demo-model'));
      t.get(b.connect.save(ServiceId.llm, {'preset': 'bailian'}));
      expect((value('api_key'), value('model')), ('', ''));
      expect(_svc(b, ServiceId.llm).state.tail, '9f2c', reason: '没填自己的，借的是百炼那一把');
    });

    demo('换朗读的声音：存进偏好，别处改了这里也跟着变', (b, t) {
      CredField voice() => _svc(b, ServiceId.bailian).fields.firstWhere((f) => f.key == 'voice');
      expect(voice().choices, hasLength(greaterThan(2)));
      final other = voice().choices.keys.firstWhere((k) => k != voice().value);
      t.get(b.connect.save(ServiceId.bailian, {'voice': other}));
      expect((b.prefs.value.value.voice, voice().value), (other, other));
      expect(_svc(b, ServiceId.bailian).state.text, '可用', reason: '没动 key，测过的还算数');
      t.get(b.prefs.save(b.prefs.value.value.copyWith(voice: voice().choices.keys.first)));
      expect(voice().value, voice().choices.keys.first);
    });

    demo('只改开关，不用重填 key，测过的还算数', (b, t) {
      expect(_svc(b, ServiceId.didi).fields.last.value, 'true');
      t.get(b.connect.save(ServiceId.didi, {'allow_order': 'false'}));
      final s = _svc(b, ServiceId.didi);
      expect(s.fields.map((f) => f.value), ['····03bd', 'false']);
      expect((s.state.tail, s.state.text), ('03bd', '可用'));
    });

    demo('测一下：配好的一步步都过，没配的说先填', (b, t) {
      for (final id in ServiceId.values) {
        final on = _svc(b, id).state.phase == ServicePhase.ok;
        final s = Steps(b.connect.test(id));
        t.elapse(sec(4));
        expect(s.done, isTrue, reason: id.name);
        if (on) {
          expect(s.got.every((x) => x.ok && x.detail.isNotEmpty), isTrue, reason: id.name);
        } else {
          expect(s.got.single.ok, isFalse, reason: id.name);
          expect(s.got.single.detail, contains('先填上'), reason: id.name);
        }
      }
    });

    demo('测到一半不看了：后面不再动，那一行也不再写「正在测试」', (b, t) {
      final s = Steps(b.connect.test(ServiceId.dingtalk));
      t.elapse(ms(600));
      expect(_svc(b, ServiceId.dingtalk).state.phase, ServicePhase.testing);
      s.giveUp();
      t.flushMicrotasks();
      expect(t.pendingTimers, isEmpty);
      expect(s.got, hasLength(1));
      expect(_svc(b, ServiceId.dingtalk).state.text, '可用');
    });

    demo('授权过期：五块都不通，靠它们的几步不用试；重新授权以后，日程接着更新', scene: DemoScene.authExpired, (b, t) {
      final s = Steps(b.connect.test(ServiceId.dingtalk));
      t.elapse(sec(4));
      expect(s.got.map((x) => x.name), ['日历', '待办', '会议', '听记', '通讯录']);
      expect(s.got.map((x) => x.detail), everyElement(contains('授权过期')));
      expect(s.got.any((x) => x.ok), isFalse);
      expect(_svc(b, ServiceId.dingtalk).state.phase, ServicePhase.needAuth);
      expect(_svc(b, ServiceId.dingtalk).without, startsWith('恢复之前'));
      t.get(b.connect.authorize(ServiceId.dingtalk));
      expect(_svc(b, ServiceId.dingtalk).state.phase, ServicePhase.ok);
      t.get(b.agenda.refresh());
      expect(b.agenda.sources.value.first.text, startsWith('上次同步 14:0'));
      expect(t.refused(b.connect.authorize(ServiceId.amap)).code, 'no_oauth');

      // key 失效和次数用完，各说各的办法。
      for (final (id, said) in [(ServiceId.didi, '重新复制'), (ServiceId.tuniu, '次数用完')]) {
        final one = Steps(b.connect.test(id));
        t.elapse(sec(2));
        expect(one.got.single.detail, contains(said));
      }
      t.get(b.connect.save(ServiceId.didi, {'key': 'demo-not-real-77aa'}));
      expect(_svc(b, ServiceId.didi).state.text, '填好了，还没测试过', reason: '换了一把，旧的毛病不算数');
    });

    demo('手机没网：平时照旧写「可用」，测过没通才说；要联网的当场拦下', scene: DemoScene.offline, (b, t) {
      expect(_svc(b, ServiceId.amap).state.text, '可用');
      final s = Steps(b.connect.test(ServiceId.amap));
      t.elapse(sec(1));
      expect(s.got.single.ok, isFalse);
      expect(s.got.single.detail, startsWith('手机连不上网。连上网'));
      final st = _svc(b, ServiceId.amap).state;
      expect((st.phase, st.text), (ServicePhase.problem, '手机连不上网'));
      expect(t.refused(b.connect.authorize(ServiceId.dingtalk)).code, 'offline');
    });

    demo('断开百炼：说话、模拟来电、录音整理都说清楚去哪填；填回来接着整理', (b, t) {
      t.get(b.connect.remove(ServiceId.bailian));
      expect(_svc(b, ServiceId.bailian).state.phase, ServicePhase.off);
      expect((_ability(b, 'simulate').ok, _ability(b, 'simulate').fix), (false, Fix.configure));
      expect(t.refused(b.talk.ask('下一场会')).fix, Fix.configure);

      t.get(b.records.start(title: '没接服务时的会'));
      t.elapse(sec(12));
      t.get(b.records.stop());
      t.elapse(sec(5));
      RecordRow row() => b.records.rows.value.firstWhere((r) => r.title == '没接服务时的会');
      expect((row().stage, row().status), (RecStage.failed, '还没接上语音服务，原声在'));
      t.get(b.connect.save(ServiceId.bailian, {'api_key': 'sk-demo-not-real-0001'}));
      t.elapse(sec(10));
      expect(row().stage, RecStage.ready, reason: '填好以后自己接着整理');
    });

    demo('断开钉钉：日程只剩手机日历，待办先留在手机里', (b, t) {
      t.get(b.connect.remove(ServiceId.dingtalk));
      expect(b.agenda.events.value.map((e) => e.raw.source).toSet(), {'phone'});
      expect(b.agenda.sources.value.first.fix, Fix.configure);
      final id = t.get(b.todos.add(const TodoDraft('顺路买牛奶')));
      expect(b.todos.items.value.firstWhere((x) => x.todo.id == id).remoteText, '还没连钉钉，先留在手机里');
    });

    group('导入配置文件', () {
      final file = _file({
        'schema': 'pisen-next.provision/1',
        'bailian': {'api_key': 'sk-demo-secret-1111', 'extra': 1},
        'dingtalk': {
          'urls': {
            'calendar': 'https://mcp-gw.dingtalk.com/server/demo?key=demo-secret-2222',
            'todo': 'https://a.example/todo?key=1',
          },
        },
        'amap': {'key': ''},
        'didi': {'allow_order': false},
        'llm': {'model': 'x'},
        'badge': {'name': '林先生', 'title': '产品经理'},
        'places': {'home_city': '深圳', 'office': '科技园'},
        'weather': {'key': 'x'},
      });

      demo('先看一眼：写清楚会改哪几项，什么都不动', scene: DemoScene.empty, (b, t) {
        final r = t.get(b.connect.previewImport(file));
        expect(r.applied, hasLength(5));
        expect(r.applied.first, allOf(startsWith('语音和对话 · 百炼'), contains('····1111')));
        expect(r.applied.last, allOf(startsWith('常用地点'), contains('深圳')));
        expect(r.applied.join(), isNot(contains('secret')));
        expect(r.skipped.map((x) => x.split('：').first), ['地图 · 高德', '打车 · 滴滴']);
        expect(r.problems.join(), allOf(contains('「extra」'), contains('「weather」')));
        expect(b.connect.services.value.every((s) => s.state.phase == ServicePhase.off), isTrue);
        expect(b.badge.mine.value.name, isEmpty);
      });

      demo('导入：认得的填上，有错的说出来，不连累别的；原文哪都找不到', scene: DemoScene.empty, (b, t) {
        final r = t.get(b.connect.importFile(file));
        expect(r.applied, ['语音和对话 · 百炼', '钉钉', '名片']);
        for (final said in ['钉钉：这不是钉钉给的地址', '对话模型换一家：还差「用哪一家」', '常用地点：搜地点要先接上地图']) {
          expect(r.problems.where((x) => x.startsWith(said)), hasLength(1), reason: said);
        }
        expect(_svc(b, ServiceId.bailian).state.tail, '1111');
        expect(_svc(b, ServiceId.dingtalk).state.phase, ServicePhase.ok);
        expect(_svc(b, ServiceId.dingtalk).fields.first.value, 'https://mcp-gw.dingtalk.com/····2222');
        expect((b.badge.mine.value.name, b.badge.mine.value.title), ('林先生', '产品经理'));
        expect(b.prefs.value.value.homeCity, '深圳');
        expect(b.banner.value!.title, '导入好了');
        expect(b.banner.value!.text, contains('把它删掉'));
        expect(allText(b).values.where((x) => x.contains('secret')), isEmpty);
      });

      demo('接着地图时，常用地点照着地址搜；和现在一样的不动', (b, t) {
        final r = t.get(
          b.connect.importFile(
            _file({
              'schema': 'pisen-next.provision/1',
              'didi': {'allow_order': true},
              'places': {'home': '示例花园'},
            }),
          ),
        );
        expect(r.applied, ['常用地点']);
        expect(r.skipped.single, contains('和现在的一样'));
        expect(b.prefs.value.value.home!.name, '家');
        expect(b.prefs.value.value.office!.name, '公司', reason: '文件里没写的不动');
      });

      demo('不是这种文件：一句话说清楚，什么都没动', (b, t) {
        final before = [for (final s in b.connect.services.value) s.state.tail];
        for (final bytes in [
          Uint8List(0),
          Uint8List.fromList([0xff, 0xfe, 0x00, 0x80]),
          Uint8List.fromList(utf8.encode('{"schema":')),
          _file(['pisen-next.provision/1']),
          _file({'schema': 'other/1', 'bailian': <String, Object>{}}),
          Uint8List(80 * 1024),
        ]) {
          expect(t.refused(b.connect.previewImport(bytes)).code, 'bad_file');
          expect(t.refused(b.connect.importFile(bytes)).code, 'bad_file');
        }
        expect([for (final s in b.connect.services.value) s.state.tail], before);
      });
    });
  });

  group('账号', () {
    demo('登录：号码、验证码不对当场说；登上以后只显示打了星的号码', scene: DemoScene.empty, (b, t) {
      expect(t.refused(b.account.sendCode('12345')).code, 'bad_phone');
      expect(t.refused(b.account.useCloud(Uri.parse('http://cloud.example'))).code, 'bad_server');
      t.get(b.account.useCloud(Uri.parse('https://cloud.pisen.example')));
      expect((b.account.view.value.mode, b.account.view.value.signedIn), (AccountMode.cloud, false));
      final phone = ['138', '0000', '6688'];
      t.get(b.account.sendCode('+86 ${phone.join('-')}'));
      expect(b.banner.value!.text, contains('不会真的发短信'));
      expect(t.refused(b.account.signIn(phone.join(), '12')).code, 'bad_code');
      t.get(b.account.signIn(phone.join(), '123456'));
      expect((b.account.view.value.signedIn, b.account.view.value.who), (true, '138****6688'));
      expect(_svc(b, ServiceId.cloud).state.phase, ServicePhase.ok);
      expect(b.ota.view.value.text, startsWith('还没有背夹'));
    });

    demo('退出登录：背夹照样能用，名片网页和升级说清楚为什么没有', (b, t) {
      t.get(b.account.signOut());
      expect(b.clip.view.value.phase, ClipPhase.ready);
      expect(b.clip.view.value.account.text, contains('已退出登录'));
      expect((b.badge.mine.value.on, b.badge.mine.value.webFix), (false, Fix.configure));
      expect((b.ota.view.value.phase, b.ota.view.value.next), (OtaPhase.idle, ''));
      expect(_svc(b, ServiceId.cloud).state.phase, ServicePhase.needAuth);
      expect(t.refused(b.diag.upload()).code, 'no_cloud');
    });

    demo('绑着背夹不许注销、不许改成只用本机；解绑以后可以', (b, t) {
      expect(t.refused(b.account.deleteAccount()).code, 'bound');
      expect(t.refused(b.account.useLocal()).code, 'bound');
      expect(b.account.view.value.signedIn, isTrue);
      _unbind(b, t);
      t.get(b.account.deleteAccount());
      expect((b.account.view.value.mode, b.account.view.value.who), (AccountMode.local, ''));
    });

    demo('申诉：设备编号不对不交', (b, t) {
      expect(t.refused(b.account.askRelease('4E1A', '')).code, 'bad_id');
      t.get(b.account.askRelease(' psn-4e1a-07c2 ', '买的二手'));
      expect(b.banner.value!.title, '申请交上去了');
    });
  });

  group('偏好与隐私', () {
    demo('存偏好：太长的截短、空词不留；关掉手机日历，日程马上少', (b, t) {
      final p = b.prefs.value.value;
      final tooMany = p.copyWith(hotwords: [for (var i = 0; i < 80; i++) '词$i']);
      expect(t.refused(b.prefs.save(tooMany)).code, 'too_many');
      expect(b.prefs.value.value, same(p));
      t.get(
        b.prefs.save(
          p.copyWith(
            homeCity: '深' * 40,
            hotwords: [' ', for (var i = 0; i < 49; i++) '词$i'],
            usePhoneCal: false,
          ),
        ),
      );
      final now = b.prefs.value.value;
      expect(now.homeCity.runes.length, 16);
      expect((now.hotwords.length, now.hotwords.first), (49, '词0'));
      expect(b.agenda.events.value.map((e) => e.raw.source).toSet(), {'dingtalk'});
      expect(now.office!.name, '公司', reason: '没改的还在');
    });

    demo('搜地点：按名字、地址、城市都找得到；没接地图时说去哪填', (b, t) {
      expect(t.get(b.prefs.searchPlace(' 虹桥 ')).map((p) => p.name), ['上海虹桥站', '虹桥国际机场']);
      expect(t.get(b.prefs.searchPlace('')), isEmpty);
      expect(t.get(b.prefs.searchPlace('火星')), isEmpty);
      t.get(b.connect.remove(ServiceId.amap));
      t.get(b.connect.remove(ServiceId.didi));
      final e = t.refused(b.prefs.searchPlace('虹桥'));
      expect((e.fix, e.arg), (Fix.configure, 'amap'));
    });

    demo('导出全部：能读回来，写明是演示和哪些是 AI 写的，不带密钥', (b, t) {
      final path = t.get(b.prefs.exportAll());
      final text = File(path).readAsStringSync();
      final j = jsonDecode(text) as Map<String, dynamic>;
      expect((j['schema'], j['demo'], j['ai']), ('pisen-next.export/1', true, kAiMark));
      expect(j['todos'], hasLength(b.todos.items.value.length));
      expect(j['records'], hasLength(b.records.rows.value.length));
      expect(j['talk'], hasLength(b.talk.entries.value.length));
      expect(text, isNot(contains('····')));
      expect(text, isNot(contains('api_key')));
    });

    demo('清空：绑着不许；解绑以后，哪一页都不剩', (b, t) {
      expect(t.refused(b.prefs.eraseAll()).code, 'bound');
      _unbind(b, t);
      t.get(b.calls.simulate(script: 'sales'));
      t.get(b.prefs.eraseAll());
      expect(b.records.rows.value, isEmpty);
      expect([...b.todos.items.value, ...b.todos.deleted.value], isEmpty);
      expect(b.today.cards.value, isEmpty);
      expect(b.today.tracks.value, isEmpty);
      expect(b.agenda.events.value, isEmpty);
      expect(b.talk.entries.value, isEmpty);
      expect(b.badge.peers.value, isEmpty);
      expect((b.badge.mine.value.name, b.badge.mine.value.url), ('', null));
      expect(b.calls.live.value, isNull);
      expect(b.calls.setup.value.owner, '');
      expect(b.prefs.value.value.office, isNull);
      expect(b.account.view.value.signedIn, isFalse);
      expect(b.connect.services.value.every((s) => s.state.phase == ServicePhase.off), isTrue);
      expect(b.connect.services.value.expand((s) => s.fields).every((f) => f.value.length < 6), isTrue);
      expect(t.get(b.diag.events()), isEmpty);
      t.elapse(const Duration(minutes: 5));
      expect(b.records.rows.value, isEmpty, reason: '清空前正在做的事不会又写回来');
      expect(b.today.cards.value, isEmpty);
      expect(b.agenda.sources.value.last.text, '还没同步过，下拉刷新一下');
      expectClean(b);
      // 手机自己的日历不归我们删，用户再刷新就又读到了；钉钉断开了，不会有。
      t.get(b.agenda.refresh());
      expect(b.agenda.events.value.map((e) => e.raw.source).toSet(), {'phone'});
    });
  });

  group('名片', () {
    demo('存名片：名字不能空，太长的截到背夹放得下的长度', (b, t) {
      expect(t.refused(b.badge.save(const MyBadge(name: '  '))).code, 'empty_name');
      t.get(b.badge.save(MyBadge(name: '林' * 40, org: '司' * 60, title: '职' * 60, note: '话' * 90, on: true)));
      final m = b.badge.mine.value;
      int bytes(String s) => utf8.encode(s).length;
      expect([bytes(m.name), bytes(m.org), bytes(m.title), bytes(m.note)], [48, 96, 63, 120]);
      expect(m.url, isNotNull, reason: '改内容不换链接');
      expect(m.opened, 3);
    });

    demo('换链接：新的一串，打开次数从头数', (b, t) {
      final old = b.badge.mine.value.url;
      t.get(b.badge.renew());
      expect(b.badge.mine.value.url, isNot(old));
      expect('${b.badge.mine.value.url}', startsWith('https://card.pisen.example/c/'));
      expect(b.badge.mine.value.opened, 0);
    });

    demo('过了设的日子，网页自己关掉；当天还开着', (b, t) {
      final m = b.badge.mine.value;
      MyBadge until(DateTime d) =>
          MyBadge(name: m.name, org: m.org, title: m.title, on: true, until: d, url: m.url);
      t.get(b.badge.save(until(DateTime(2026, 11, 26))));
      expect(b.badge.mine.value.webLevel, Level.ok);
      t.get(b.badge.save(until(DateTime(2026, 11, 25))));
      expect((b.badge.mine.value.webLevel, b.badge.mine.value.webText), (Level.warn, '过了你设的日子，网页已经自己关掉。'));
    });

    demo('没有云端：名片照样存，只说没有网页', scene: DemoScene.empty, (b, t) {
      t.get(b.badge.save(const MyBadge(name: '林先生', on: true)));
      expect((b.badge.mine.value.name, b.badge.mine.value.on, b.badge.mine.value.url), ('林先生', false, null));
      expect(b.banner.value!.text, contains('背夹上照样能亮出来'));
      expect(t.refused(b.badge.renew()).code, 'no_cloud');
    });

    demo('收来的名片：存进通讯录的文件格式对；删掉以后「今天」的卡也收走', (b, t) {
      final path = t.get(b.badge.peerCard('pe-long'));
      final lines = File(path).readAsStringSync().split('\r\n');
      expect(lines.first, 'BEGIN:VCARD');
      expect(lines[lines.length - 2], 'END:VCARD');
      expect(lines, contains('FN:亚历山大·欧阳明月'));
      expect(lines.firstWhere((l) => l.startsWith('NOTE:')), contains('演示数据'));
      expect(lines.every((l) => !l.contains(RegExp(r'[\n\r]'))), isTrue);

      final card = b.today.cards.value.firstWhere((c) => c.kind == TodayKind.badge);
      final id = card.id.substring(3);
      t.get(b.badge.removePeer(id));
      expect(b.badge.peers.value.any((p) => p.id == id), isFalse);
      expect(b.today.cards.value.any((c) => c.id == card.id), isFalse);
      expect(t.refused(b.badge.peerCard(id)).code, 'gone');
    });
  });
}

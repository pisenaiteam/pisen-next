import 'dart:async';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/connect/catalog.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

void main() {
  group('每一行', () {
    test('一把 Key 都没填：八行都在，写清楚能干什么、不填会怎样、去哪申请', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        final rows = r.m.services.value;
        expect(rows.map((s) => s.id), ServiceId.values);
        for (final s in rows) {
          expect(s.state.phase, ServicePhase.off, reason: s.name);
          expect(s.gives, isNotEmpty);
          expect(s.without, isNotEmpty);
        }
        expect(rows.where((s) => s.must).map((s) => s.id), [ServiceId.bailian], reason: '只有百炼必填');
        expect(rows.where((s) => s.oauth).map((s) => s.id), [ServiceId.dingtalk, ServiceId.tuniu]);
        expect(r.row(ServiceId.bailian).console!.host, 'bailian.console.aliyun.com');
        expect(r.row(ServiceId.relay).console, isNull, reason: '中转是自己架的，没处申请');
        expect(r.row(ServiceId.cloud).state.text, '没接云端');
      });
    });

    test('要填的项和服务包的一一对应，是不是密钥也一致', () {
      for (final MapEntry(key: id, value: want) in serviceFields.entries) {
        for (final preset in [null, ...ChatVendor.values.map((v) => v.name)]) {
          final fields = fieldsOf(id, {'preset': ?preset});
          expect(fields.map((f) => f.key), unorderedEquals(want.keys), reason: id.name);
          for (final f in fields) {
            expect(f.kind == FieldKind.secret, want[f.key], reason: '${id.name}.${f.key}');
          }
        }
      }
      expect(kServices.keys, unorderedEquals(ServiceId.values));
    });

    test('说的都是现在的叫法（调研 01 第 0.4 节的换词表，docs/08 第 12 节）', () {
      final words = [
        for (final MapEntry(key: id, value: s) in kServices.entries) ...[
          s.name,
          s.gives,
          s.without,
          s.down,
          if (id != ServiceId.cloud)
            for (final preset in ChatVendor.values)
              for (final f in fieldsOf(id, {'preset': preset.name})) ...[
                f.label,
                f.hint,
                ...f.choices.values,
              ],
        ],
      ].join('\n');
      for (final old in ['小光', '工牌', '约车', 'AI 代接', '首屏', '首页', '圆键', '长条键', '亮出工牌']) {
        expect(words, isNot(contains(old)));
      }
    });

    test('对话模型：选了哪一家，必填项、默认值、去哪拿 Key 跟着变', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        expect(r.field(ServiceId.llm, 'preset').choices, {
          'bailian': '百炼',
          'deepseek': 'DeepSeek',
          'openai': 'OpenAI',
          'kimi': 'Kimi',
          'custom': '自定义',
        });
        expect(r.field(ServiceId.llm, 'depth').choices.keys, ChatDepth.values.map((d) => d.name));
        expect(r.field(ServiceId.llm, 'depth').value, 'off');
        expect(r.row(ServiceId.llm).console, isNull);

        r.save(ServiceId.llm, {'preset': 'deepseek', 'api_key': kDeepseekKey});
        expect(r.row(ServiceId.llm).console!.host, 'platform.deepseek.com');
        expect(r.field(ServiceId.llm, 'api_key').required, isTrue);
        expect(r.field(ServiceId.llm, 'base_url').advanced, isTrue);
        expect(r.field(ServiceId.llm, 'base_url').hint, contains(ChatVendor.deepseek.baseUrl));
        expect(r.field(ServiceId.llm, 'model').hint, contains(ChatVendor.deepseek.fast));

        r.save(ServiceId.llm, {'preset': 'custom', 'base_url': 'llm.example.com/v1/', 'model': ' my-model '});
        expect(r.stored(ServiceId.llm), {
          'preset': 'custom',
          'base_url': 'https://llm.example.com/v1',
          'model': 'my-model',
        }, reason: '换了一家，原来那家的 Key 不能留着');
        expect(r.field(ServiceId.llm, 'base_url').required, isTrue);
        expect(r.field(ServiceId.llm, 'base_url').advanced, isFalse);
      });
    });

    test('今天用了几次每次读都是新的，服务包不为它发通知', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        ServiceState used(int n) => ServiceState(ServicePhase.ok, text: '可用', usedToday: n, limitToday: 50);
        hub.states[ServiceId.tuniu] = used(3);
        expect(r.row(ServiceId.tuniu).state.usedToday, 3);
        hub.states[ServiceId.tuniu] = used(4);
        expect(r.row(ServiceId.tuniu).state.usedToday, 4);
        expect(r.row(ServiceId.tuniu).state.limitToday, 50);
      });
    });

    test('服务坏了，写的是「恢复之前会怎样」', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        hub.become(ServiceId.llm, ServicePhase.problem, 'DeepSeek 的 Key 不对');
        t.flushMicrotasks();
        expect(r.row(ServiceId.llm).without, '恢复之前，对话和总结用不了。断开这一项就会改用百炼。');
        hub.become(ServiceId.llm, ServicePhase.ok, '可用');
        expect(r.row(ServiceId.llm).without, '用百炼那把 Key，不影响使用。');
      });
    });

    test('云端那一行跟着「账号」走，不能在这里填', () {
      fakeAsync((t) {
        late FakeAccount account;
        final r = Rig.real(t, friends: (k) => [account = FakeAccount(k)]);
        expect(r.row(ServiceId.cloud).state.text, '没接云端');
        final told = r.told;
        account.view.value = const AccountView(mode: AccountMode.cloud);
        t.flushMicrotasks();
        expect(r.told, greaterThan(told));
        expect(r.row(ServiceId.cloud).state.phase, ServicePhase.needAuth);
        account.view.value = const AccountView(mode: AccountMode.cloud, signedIn: true, who: '138****6688');
        expect(r.row(ServiceId.cloud).state.phase, ServicePhase.ok);
        expect(r.row(ServiceId.cloud).state.tail, '138****6688');
        account.view.value = const AccountView(
          mode: AccountMode.cloud,
          signedIn: true,
          level: Level.bad,
          text: '登录过期了',
        );
        expect(r.row(ServiceId.cloud).state.phase, ServicePhase.problem);
        expect(r.row(ServiceId.cloud).state.text, '登录过期了');

        for (final go in [() => r.m.save(ServiceId.cloud, const {}), () => r.m.remove(ServiceId.cloud)]) {
          expect(failed(t, go()).text, '云端在「账号」里登录和退出，不在这里设置。');
        }
      });
    });

    test('服务包还没装好也不崩，存的时候说清楚', () {
      fakeAsync((t) {
        final r = Rig(t, FakeHub());
        expect(r.m.services.value, hasLength(ServiceId.values.length));
        expect(r.refused(ServiceId.bailian, {'api_key': kBailianKey}).text, contains('把 App 关掉再打开'));
      });
    });
  });

  group('存', () {
    test('带着「Bearer 」和换行贴进来：存的是干净的，马上能用，界面上只有后 4 位', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        expect(r.k.hub.stt, isNull);
        r.save(ServiceId.bailian, {'api_key': 'Bearer $kBailianKey\n', 'workspace_id': ''});
        expect(r.stored(ServiceId.bailian), {'api_key': kBailianKey});
        expect(r.k.hub.stt, isNotNull, reason: '填完就能用，不用重启');
        expect(r.told, greaterThan(0));

        final s = r.row(ServiceId.bailian);
        expect(s.state.phase, ServicePhase.ok);
        expect(s.state.text, '填好了，还没测试过');
        expect(s.state.tail, '9f2c');
        expect(r.shown(ServiceId.bailian), {'api_key': '····9f2c', 'workspace_id': ''});
        expect(r.row(ServiceId.llm).state.text, '没单独设置，用百炼的');
      });
    });

    test('整把 Key 从哪个接口都读不出来', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        r.save(ServiceId.bailian, {'api_key': kBailianKey});
        r.save(ServiceId.didi, {'key': kDidiKey, 'allow_order': 'true'});
        r.save(ServiceId.dingtalk, {'calendar_url': kDingUrl});
        r.save(ServiceId.relay, {'base_url': 'https://relay.example.com/secretpath0123456789'});
        for (final s in r.m.services.value) {
          final all = [s.state.text, s.state.tail, for (final f in s.fields) f.value].join('|');
          for (final secret in [kBailianKey, kDidiKey, 'fakekey0123456789ab51d0', 'secretpath']) {
            expect(all, isNot(contains(secret)), reason: s.name);
          }
        }
        expect(r.field(ServiceId.relay, 'base_url').value, 'https://relay.example.com/····6789');
        expect(r.w.store.files.values.map(String.fromCharCodes).join(), isNot(contains('sk-')));
      });
    });

    test('空着的、后 4 位原样没动的：都不改', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        r.save(ServiceId.didi, {'key': kDidiKey, 'allow_order': 'false'});
        r.save(ServiceId.didi, {'key': '', 'allow_order': 'true'});
        expect(r.stored(ServiceId.didi), {'key': kDidiKey, 'allow_order': 'true'});
        // 界面把看到的整行原样交回来。
        r.save(ServiceId.didi, r.shown(ServiceId.didi));
        expect(r.stored(ServiceId.didi), {'key': kDidiKey, 'allow_order': 'true'});
        expect(r.refused(ServiceId.didi, {'key': '····03b'}).code, 'field:key');
        expect(r.stored(ServiceId.didi)!['key'], kDidiKey);
      });
    });

    test('什么都没填就点保存：说先填哪一项', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        final e = r.refused(ServiceId.amap, const {'key': ' '});
        expect(e.text, '还什么都没填。先填「Key」，再点「保存」。');
        expect(e.code, 'field:key');
        expect(r.refused(ServiceId.dingtalk, const {}).text, '还什么都没填。点「连接」最省事；要自己填，先填「日历地址」，再点「保存」。');
        // 已经填过的，什么都不改不算错。
        r.save(ServiceId.amap, {'key': kAmapKey});
        r.save(ServiceId.amap, const {'key': ''});
        expect(r.stored(ServiceId.amap), {'key': kAmapKey});
      });
    });

    test('缺必填的、格式不对的：说哪一项、怎么改，一个字都不存', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        for (final (id, values, field, text) in [
          (ServiceId.bailian, {'workspace_id': 'ws-1'}, 'api_key', '还没填百炼的 Key。'),
          (ServiceId.llm, {'api_key': kDeepseekKey}, 'preset', '先选对话模型是哪一家。'),
          (ServiceId.llm, {'preset': 'bailian'}, 'api_key', '先填上百炼的 Key。'),
          (ServiceId.llm, {'preset': 'custom', 'model': 'm'}, 'base_url', '选了自定义，还要填地址。'),
          (
            ServiceId.dingtalk,
            {'calendar_url': 'https://mcp-gw.dingtalk.com/server/x'},
            'calendar_url',
            '地址没复制完整，要带上问号后面那一段。',
          ),
          (
            ServiceId.dingtalk,
            {'todo_url': 'https://evil.example.com/server/x?key=1'},
            'todo_url',
            '这不是钉钉给的地址，去钉钉重新复制一次。',
          ),
          (ServiceId.bailian, {'api_key': 'sk-密钥123'}, 'api_key', 'Key 里有空格或中文，重新复制一次。'),
          (
            ServiceId.bailian,
            {'api_key': kBailianKey, 'workspace_id': 'ws_1/2'},
            'workspace_id',
            '业务空间 ID 只有字母和数字，重新复制一次。',
          ),
          (
            ServiceId.relay,
            {'base_url': 'http://relay.example.com/x'},
            'base_url',
            '地址要以 https:// 开头，再看一下有没有复制错。',
          ),
        ]) {
          final e = r.refused(id, values);
          expect(e.text, text);
          expect(e.code, 'field:$field', reason: text);
          expect(r.stored(id), isNull, reason: text);
        }
      });
    });

    test('看着不像的拦一次，原样再点一次就存：我们不认识不等于用不了', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        const odd = 'bl-2027-newstyle-0123456789';
        final e = r.refused(ServiceId.bailian, {'api_key': odd});
        expect(e.text, endsWith('确定没贴错，就再点一次「保存」。'));
        expect(e.code, 'field:api_key');
        expect(r.stored(ServiceId.bailian), isNull);
        // 换了一把，重新问。
        r.refused(ServiceId.bailian, {'api_key': '${odd}x'});
        r.save(ServiceId.bailian, {'api_key': odd});
        expect(r.stored(ServiceId.bailian), {'api_key': odd});
      });
    });

    test('同一把 DeepSeek 的 Key 又贴进百炼：说清楚和哪一行重了', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        r.save(ServiceId.llm, {'preset': 'deepseek', 'api_key': kDeepseekKey});
        final e = r.refused(ServiceId.bailian, {'api_key': kDeepseekKey});
        expect(e.text, contains('「对话模型换一家」（DeepSeek）里的那把是同一把'));
        expect(r.stored(ServiceId.bailian), isNull);
      });
    });

    test('对话模型也选百炼、贴同一把：一次就存上', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        r.save(ServiceId.bailian, {'api_key': kBailianKey});
        r.save(ServiceId.llm, {'preset': 'bailian', 'api_key': kBailianKey, 'depth': 'high'});
        expect(r.stored(ServiceId.llm), {'preset': 'bailian', 'api_key': kBailianKey, 'depth': 'high'});
      });
    });

    test('肯定用不了的，点几次都不收', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        for (var i = 0; i < 3; i++) {
          final e = r.refused(ServiceId.bailian, {'api_key': 'sk-ant-api03-${'a' * 40}'});
          expect(e.text, contains('这是 Claude 的 Key'));
        }
        expect(r.stored(ServiceId.bailian), isNull);
      });
    });

    test('两次保存挨着来，谁也不把谁盖掉', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        r.save(ServiceId.didi, {'key': kDidiKey});
        unawaited(r.m.save(ServiceId.didi, const {'allow_order': 'true'}));
        done(t, r.m.save(ServiceId.didi, const {'key': 'DIDIfakeNEW0123456789abcdef99'}));
        expect(r.stored(ServiceId.didi), {'key': 'DIDIfakeNEW0123456789abcdef99', 'allow_order': 'true'});
      });
    });

    test('钥匙串写不进去：报错，原来那把还在；再点一次就好', () {
      fakeAsync((t) {
        final w = FakeWorld(), vault = _Broken(w.host.vault);
        final hub = done(t, DefaultServiceHub.open(vault, now: w.now));
        final r = Rig(t, hub, world: w);
        r.save(ServiceId.amap, {'key': kAmapKey});
        vault.broken = true;
        final e = r.refused(ServiceId.amap, {'key': 'ffff456789abcdef0123456789ab0000'});
        expect(e.text, '没存下来，再试一次。');
        expect(r.field(ServiceId.amap, 'key').value, '····a71e');
        expect(failed(t, r.m.remove(ServiceId.amap)).text, '没删干净，再点一次「断开」。');
        vault.broken = false;
        done(t, r.m.remove(ServiceId.amap));
        expect(r.stored(ServiceId.amap), isNull);
      });
    });

    test('App 被杀掉又打开：都还在，不用重填', () {
      fakeAsync((t) {
        final a = Rig.real(t);
        a.save(ServiceId.bailian, {'api_key': kBailianKey});
        a.save(ServiceId.didi, {'key': kDidiKey, 'allow_order': 'true'});
        final b = Rig.real(t, world: a.w);
        expect(b.shown(ServiceId.bailian)['api_key'], '····9f2c');
        expect(b.shown(ServiceId.didi), {'key': '····03bd', 'allow_order': 'true'});
        expect(b.k.hub.stt, isNotNull);
        expect(b.banners, isEmpty);
      });
    });
  });

  group('朗读的声音', () {
    test('填了百炼、偏好模块在，才给选；选了存进偏好', () {
      fakeAsync((t) {
        late FakePrefs prefs;
        final r = Rig.real(t, friends: (k) => [prefs = FakePrefs(k)]);
        expect(r.shown(ServiceId.bailian).keys, isNot(contains('voice')), reason: '没填百炼，没有声音可选');
        r.save(ServiceId.bailian, {'api_key': kBailianKey});
        final f = r.field(ServiceId.bailian, 'voice');
        final voices = r.k.hub.tts!.voices;
        expect(f.advanced, isTrue);
        expect(f.value, voices.first.id, reason: '没选过就是第一个');
        expect(f.choices.keys, voices.map((v) => v.id));
        expect(f.choices.values.first, contains(voices.first.name));

        r.save(ServiceId.bailian, {'api_key': '····9f2c', 'voice': voices.first.id});
        expect(prefs.saves, 0, reason: '没换就不存');
        r.save(ServiceId.bailian, {'api_key': '', 'voice': voices[2].id});
        expect(r.k.prefs.value.voice, voices[2].id);
        expect(r.field(ServiceId.bailian, 'voice').value, voices[2].id);
        expect(r.stored(ServiceId.bailian), {'api_key': kBailianKey}, reason: '声音不进服务包');
        expect(r.refused(ServiceId.bailian, const {'voice': '没有这个'}).text, '这个声音已经没有了，换一个。');
      });
    });

    test('以前选的声音官方下架了：界面停在第一个上，不会空着', () {
      fakeAsync((t) {
        final r = Rig.real(t, friends: (k) => [FakePrefs(k)]);
        r.save(ServiceId.bailian, {'api_key': kBailianKey});
        r.k.prefs.value = const Prefs(voice: 'gone_v1');
        expect(r.field(ServiceId.bailian, 'voice').value, r.k.hub.tts!.voices.first.id);
      });
    });
  });

  group('断开、清空', () {
    test('断开以后钥匙串里什么都不剩，马上用不了', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        r.save(ServiceId.bailian, {'api_key': kBailianKey});
        r.save(ServiceId.amap, {'key': kAmapKey});
        done(t, r.m.remove(ServiceId.bailian));
        expect(r.w.host.vault.m.keys.where((k) => k.contains('bailian')), isEmpty);
        expect(r.w.host.vault.m.values.join(), isNot(contains(kBailianKey)));
        expect(r.k.hub.stt, isNull);
        expect(r.row(ServiceId.bailian).state.phase, ServicePhase.off);
        expect(r.stored(ServiceId.amap), isNotNull, reason: '别家的不动');
      });
    });

    test('清空：每一家都删，过后不会又写回来，之后还能重新填', () {
      fakeAsync((t) {
        final r = Rig.real(t);
        r.save(ServiceId.bailian, {'api_key': kBailianKey});
        r.save(ServiceId.didi, {'key': kDidiKey});
        r.save(ServiceId.dingtalk, {'calendar_url': kDingUrl});
        done(t, r.m.wipe());
        done(t, r.w.store.wipe()); // 文件由 prefs 统一删
        t.elapse(const Duration(hours: 1));
        expect(r.w.host.vault.m, isEmpty);
        expect(r.w.store.files, isEmpty);
        expect(r.m.services.value.map((s) => s.state.phase).toSet(), {ServicePhase.off});
        r.save(ServiceId.bailian, {'api_key': kBailianKey});
        expect(r.k.hub.stt, isNotNull);
      });
    });

    test('存声音要等 prefs，prefs 正等着我们清空：不会互相等死', () {
      fakeAsync((t) {
        late FakePrefs prefs;
        final r = Rig.real(t, friends: (k) => [prefs = FakePrefs(k)]);
        r.save(ServiceId.bailian, {'api_key': kBailianKey});
        final erasing = Completer<void>();
        prefs.busy = erasing.future;
        r.m.save(ServiceId.bailian, {'voice': r.k.hub.tts!.voices[1].id}).ignore();
        t.flushMicrotasks();
        done(t, r.m.wipe());
        erasing.complete();
        t.flushMicrotasks();
        expect(r.w.host.vault.m, isEmpty);
      });
    });

    test('清空时钥匙串有一家删不掉：别家照删，最后说出来', () {
      fakeAsync((t) {
        final w = FakeWorld(), vault = _Broken(w.host.vault);
        final r = Rig(t, done(t, DefaultServiceHub.open(vault, now: w.now)), world: w);
        r.save(ServiceId.bailian, {'api_key': kBailianKey});
        r.save(ServiceId.didi, {'key': kDidiKey});
        vault.stuck = 'pn.svc.bailian';
        expect(failed(t, r.m.wipe()).text, '有的 Key 没从钥匙串里删掉，再清空一次。');
        expect(w.host.vault.m.keys, everyElement(startsWith('pn.svc.bailian')));
        vault.stuck = null;
        done(t, r.m.wipe());
        expect(w.host.vault.m, isEmpty);
      });
    });
  });
}

/// 写不进去的钥匙串。[stuck] 是删不掉的那一条。
class _Broken implements SecretVault {
  _Broken(this.real);
  final SecretVault real;
  bool broken = false;
  String? stuck;

  @override
  Future<String?> read(String key) => real.read(key);

  @override
  Future<void> write(String key, String value) async {
    if (broken) throw StateError('钥匙串锁着');
    await real.write(key, value);
  }

  @override
  Future<void> delete(String key) async {
    if (broken || key == stuck) throw StateError('钥匙串锁着');
    await real.delete(key);
  }
}

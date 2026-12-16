/// 诊断报告：里面不许有标题、姓名、号码、地址、Wi-Fi 名、密钥；没同意不自动发。
library;

import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/diag/diag.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

/// 往每一个能塞字的地方都塞上这些，报告里一个都不许出现。
const secrets = {
  '标题': '华东区续约评审',
  '姓名': '王晓明',
  '拼音姓名': 'wangxiaoming',
  '手机号': '13800138000',
  '座机': '0755-26001234',
  '地址': '科苑南路 2666 号',
  'Wi-Fi 名': 'WangHome_5G',
  'Wi-Fi 地址': '192.168.31.77',
  '密钥': 'sk-live9f2c7b1e55aa',
  '密钥尾巴': '····55aa',
  '账号': 'wxm@example.com',
  '原话': '我明天九点到虹桥',
  '录音编号': 'r261126-1400-7f3a',
  '卡片编号': 'cj-9f2c00112233aabb',
  '文件名': '供应链周会_终稿.md',
};

void main() {
  late FakeWorld w;
  late DiagModule m;

  void open(FakeAsync t) {
    w = FakeWorld(real: {'trace'});
    m = DiagModule(w.k);
    w.k.trace = m;
    m.start();
    t.flushMicrotasks();
  }

  Object? run(FakeAsync t, Future<Object?> f) {
    Object? out = '还没有结果';
    f.then((v) => out = v, onError: (Object e) => out = e);
    t.elapse(const Duration(milliseconds: 50));
    return out;
  }

  /// 把每个入口都灌上脏东西。
  void poison(FakeAsync t) {
    final all = secrets.values.join(' ');
    w.host.phoneModel = '${secrets['姓名']}的 iPhone';
    for (final s in ServiceId.values) {
      w.hub.states[s] = ServiceState(
        ServicePhase.ok,
        text: all,
        tail: secrets['密钥尾巴'],
        lastOk: DateTime(2026, 11, 26, 13),
        usedToday: 12,
        limitToday: 50,
      );
    }
    // 手机上别的模块写错了，把内容当编号、当原因、当步骤名传进来。
    for (final s in secrets.values) {
      w.k.trace(TraceName.cardMake, s: s);
      w.k.trace(TraceName.cardPut, ok: false, s: s);
      w.k.trace(s);
    }
    w.k.trace('wangxiaoming', ok: false, s: 'wangxiaoming');

    final st = fakeState(rec: secrets['录音编号']);
    w.bus.on_<EvtPullReq>(
      (r) => EvtPullRsp(
        items: r.since > 0
            ? const []
            : [
                for (final s in secrets.values) TraceEvt(t: 0, up: 5, n: s, s: s),
                for (final s in secrets.values) TraceEvt(t: 0, up: 5, n: 'card.recv', ok: false, a: -6, s: s),
              ],
        next: secrets.length * 2,
        lost: 0,
      ),
    );
    w.bus.on_<CrashGetReq>(
      (_) => CrashGetRsp(
        found: true,
        why: all,
        task: secrets['Wi-Fi 名'],
        pc: secrets['拼音姓名'],
        ver: secrets['地址'],
        at: toSec(w.k.now()),
        size: 4096,
      ),
    );
    w.bus.on_<DiagStartReq>((_) => const DiagStartRsp(run: 7, n: 3));
    w.bus.up(
      st.copyWith(
        net: WifiNet(st: EWifiSt.up, ssid: secrets['Wi-Fi 名'], ip: secrets['Wi-Fi 地址'], rssi: -61, err: all),
        fs: st.fs.copyWith(err: all),
        fw: FwVersions(p4: '0.2.0', c6: '0.2.0', res: secrets['姓名']!, core: '0.2.0'),
      ),
    );
    t.elapse(const Duration(seconds: 1));
    expect(run(t, m.api.start(EDiagSuite.storage)), isNull);
    for (final id in ['sd.mount', 'conn.wifi', secrets['姓名']!]) {
      w.bus.push(
        PushDiagItem(
          run: 7,
          i: 0,
          n: 3,
          item: DiagItem(
            id: id,
            st: EDiagSt.fail,
            val: 1,
            unit: secrets['姓名'],
            why: all,
            ask: all,
            extra: 'lines=4 khz=20000 ssid=${secrets['Wi-Fi 名']} tel=${secrets['手机号']} $all',
          ),
        ),
      );
    }
    w.bus.push(const PushDiagDone(run: 7, pass: 0, fail: 3, absent: 0, skip: 0, human: 0, ms: 5));
    t.elapse(const Duration(seconds: 3));
  }

  void clean(String text) {
    for (final e in secrets.entries) {
      expect(text, isNot(contains(e.value)), reason: '${e.key}漏出来了');
    }
    expect(text, isNot(matches(RegExp(r'(?<!\d)1\d{10}(?!\d)'))), reason: '像手机号的数');
  }

  test('到处都塞了姓名、号码、地址、密钥，报告里一个都没有；该有的都有', () {
    fakeAsync((t) {
      open(t);
      poison(t);
      final path = run(t, m.api.report());
      expect(path, 'mem:/诊断报告_20261126-1400.json');
      final text = utf8.decode(w.store.exported.values.single);
      clean(text);

      final j = jsonDecode(text) as Map<String, dynamic>;
      expect(j['schema'], 'pisen.diag/1');
      expect(j['phone'], {
        'platform': 'test',
        'model': '?',
        'os': 'iOS 18.1',
        'app': '0.1.0 (1)',
        'proto': 1,
      });
      final clip = j['clip'] as Map;
      expect(clip['fw'], {'p4': '0.2.0', 'c6': '0.2.0', 'res': '?', 'core': '0.2.0'});
      expect(clip['wifi'], {'st': 'up', 'rssi': -61});
      expect(clip['recording'], isTrue);

      final items = (j['selftest'] as Map)['items'] as List;
      expect([for (final i in items) (i as Map)['id']], ['sd.mount', 'conn.wifi', 'other']);
      expect((items.first as Map)['raw'], {'lines': '4', 'khz': '20000'});
      expect((j['selftest'] as Map)['roots'], contains('sd.mount'));

      expect(j['crash'], {'found': true, 'ver': '?', 'at': isA<int>(), 'size': 4096});
      expect(j['made_at'], closeTo(w.k.now().millisecondsSinceEpoch, 1000), reason: '时间是毫秒，和云端约定的一样');
      final svc = (j['services'] as List).cast<Map<String, dynamic>>();
      expect(svc, hasLength(ServiceId.values.length));
      expect(svc.first.keys, ['id', 'phase', 'last_ok', 'used', 'limit']);

      final trace = (j['trace'] as List).cast<Map<String, dynamic>>();
      expect(trace.where((e) => e['n'] == 'card.recv'), hasLength(secrets.length), reason: '背夹的也在');
      expect(trace.where((e) => e['n'] == 'card.make'), hasLength(secrets.length), reason: '手机的也在');
      expect([for (final s in j['summary'] as List) s].join('\n'), contains('录音盘：「录音盘在不在」没通过'));
    });
  });

  test('同一张卡在报告里还是同一个代号，看得出是不是一件事；原因名照写', () {
    fakeAsync((t) {
      open(t);
      w.k.trace(TraceName.cardMake, s: 'cj-aa00');
      w.k.trace(TraceName.cardMake, s: 'cr-bb11');
      w.k.trace(TraceName.cardPut, s: 'cj-aa00');
      w.k.trace(TraceName.cardPut, ok: false, s: 'link_lost');
      run(t, m.api.report());
      final j = jsonDecode(utf8.decode(w.store.exported.values.single)) as Map<String, dynamic>;
      expect([for (final e in j['trace'] as List) (e as Map)['s']], ['#1', '#2', '#1', 'link_lost']);
    });
  });

  test('从没连过背夹、什么都没测过，也导得出来', () {
    fakeAsync((t) {
      open(t);
      run(t, m.api.report());
      final j = jsonDecode(utf8.decode(w.store.exported.values.single)) as Map<String, dynamic>;
      expect(j['summary'], [startsWith('生成时间：2026-11-26 14:00:00'), '背夹：从没连上过。', '自检：还没跑过。', '业务：没有断着的。']);
      expect(j.containsKey('clip'), isFalse);
    });
  });

  test('没有云端：说清楚改成自己发文件', () {
    fakeAsync((t) {
      open(t);
      final e = run(t, m.api.upload())! as BrainError;
      expect(e.text, '现在没有云端，发不过去。点「导出报告」，把文件发给客服。');
    });
  });

  test('点「发给客服」：发的是同一份干净的报告', () {
    fakeAsync((t) {
      open(t);
      poison(t);
      w.cloud
        ..on = true
        ..rsp['POST /v1/diag'] = {'id': 'D-7F3A'};
      expect(run(t, m.api.upload()), isNull);
      final (_, body) = w.cloud.log.singleWhere((x) => x.$1 == 'POST /v1/diag');
      expect(m.api.view.value.sent, 'D-7F3A', reason: '找客服时要报这个编号');
      expect(body.keys, containsAll(['selftest', 'trace', 'services']));
      clean(jsonEncode(body));
    });
  });

  test('没同意就不自动发；同意后一天一次，只发埋点；没发成一小时后再试', () {
    fakeAsync((t) {
      open(t);
      List<(String, Map<String, dynamic>)> sent() => [
        for (final x in w.cloud.log)
          if (x.$1 == 'POST /v1/diag') x,
      ];
      w.cloud
        ..on = true
        ..rsp['POST /v1/diag'] = const BrainError('云端忙', code: 'upstream');
      t.elapse(const Duration(days: 2));
      expect(sent(), isEmpty);

      w.k.prefs.value = const Prefs(sendTrace: true);
      t.elapse(const Duration(minutes: 59));
      expect(sent(), hasLength(1));
      w.cloud.rsp['POST /v1/diag'] = <String, dynamic>{};
      t.elapse(const Duration(minutes: 5));
      expect(sent(), hasLength(2));
      expect(sent().last.$2.keys, isNot(contains('selftest')));
      expect(sent().last.$2.keys, isNot(contains('services')));
      expect(sent().last.$2, contains('trace'));
      t.elapse(const Duration(hours: 23));
      expect(sent(), hasLength(2));
      t.elapse(const Duration(hours: 2));
      expect(sent(), hasLength(3));

      w.k.prefs.value = const Prefs();
      t.elapse(const Duration(days: 3));
      expect(sent(), hasLength(3), reason: '撤回同意就不再发');
    });
  });
}

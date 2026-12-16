import 'dart:async';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/connect/remind.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

const ding = ServiceId.dingtalk, bailian = ServiceId.bailian, amap = ServiceId.amap;
const expired = '钉钉授权过期了，点一下重新连接', owes = '百炼账号欠费了，充值后恢复';

void main() {
  /// 用着用着坏了。
  void breaks(FakeAsync t, ScriptHub hub, ServiceId id, String text) {
    final expired = text.contains('授权过期');
    hub.become(id, expired ? ServicePhase.needAuth : ServicePhase.problem, text);
    t.flushMicrotasks();
  }

  test('授权过期：弹一条，说清影响什么，点了去那一页，8 秒后自己收掉', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      breaks(t, hub, ding, expired);
      final b = r.k.banner.value!;
      expect(b.title, '钉钉暂时用不了');
      expect(b.text, '钉钉授权过期了，点一下重新连接。恢复之前，没有会前提醒，待办只留在 App 里。');
      expect(b.level, Level.warn);
      expect(b.route, '/services/edit?id=dingtalk');
      t.elapse(kBannerStay - const Duration(seconds: 1));
      expect(r.k.banner.value, same(b));
      t.elapse(const Duration(seconds: 1));
      expect(r.k.banner.value, isNull);
    });
  });

  test('同一件事一天最多一次，第二天还没好再说一次', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      // 从下午 2 点到晚上 11 点，每 10 分钟碰一次钉子。
      for (var i = 0; i < 54; i++) {
        breaks(t, hub, ding, expired);
        t.elapse(const Duration(minutes: 10));
      }
      expect(r.banners, hasLength(1));
      t.elapse(const Duration(hours: 10));
      breaks(t, hub, ding, expired);
      expect(r.banners, hasLength(2));
    });
  });

  test('过了一夜什么都没发生，早上打开 App 也会再说一次', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      breaks(t, hub, ding, expired);
      r.w.host.front = false;
      t.elapse(const Duration(hours: 18));
      expect(r.banners, hasLength(1));
      r.w.host.front = true;
      r.w.host.frontC.add(true);
      t.flushMicrotasks();
      expect(r.banners, hasLength(2));
    });
  });

  test('App 杀掉又打开，当天不再说；手机时间往回拨也不会说个没完', () {
    fakeAsync((t) {
      final hub = ScriptHub(), a = Rig(t, hub);
      breaks(t, hub, ding, expired);
      expect(a.banners, hasLength(1));
      final b = Rig(t, hub, world: a.w);
      t.elapse(const Duration(minutes: 1));
      expect(b.banners, isEmpty);
      a.w.skew = const Duration(days: -3);
      for (var i = 0; i < 20; i++) {
        breaks(t, hub, ding, expired);
        t.elapse(const Duration(minutes: 1));
      }
      expect(b.banners, hasLength(1), reason: '到了「另一天」，说一次');
    });
  });

  test('存不下来也不会反复弹', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      r.w.store.broken = true;
      for (var i = 0; i < 5; i++) {
        breaks(t, hub, ding, expired);
        t.elapse(const Duration(minutes: 1));
      }
      expect(r.banners, hasLength(1));
    });
  });

  test('额度用完也说；同一家换了一件事，算另一件', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      breaks(t, hub, bailian, owes);
      expect(r.k.banner.value!.text, '百炼账号欠费了，充值后恢复。恢复之前，录音只存原声，按住 AI 键说话也听不懂。');
      t.elapse(const Duration(minutes: 1));
      breaks(t, hub, bailian, '百炼的 Key 不对');
      expect(r.banners.map((b) => b.text), [startsWith('百炼账号欠费了'), startsWith('百炼的 Key 不对。')]);
    });
  });

  test('钉钉只坏了一块：说是哪一块，别说成整个用不了；另一块坏了算另一件事', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      breaks(t, hub, ding, '「听记」这个地址被重置过，去钉钉重新复制一次');
      final b = r.k.banner.value!;
      expect(b.title, '钉钉的「听记」暂时用不了');
      expect(b.text, '这个地址被重置过，去钉钉重新复制一次。恢复之前，钉钉的别的功能照常用。');
      expect(r.row(ding).without, '恢复之前，钉钉的别的功能照常用。');
      t.elapse(const Duration(minutes: 1));
      breaks(t, hub, ding, '「听记」这个地址被重置过，去钉钉重新复制一次');
      breaks(t, hub, ding, '「日历」这个地址被重置过，去钉钉重新复制一次');
      expect(r.banners.map((b) => b.title), ['钉钉的「听记」暂时用不了', '钉钉的「日历」暂时用不了']);
    });
  });

  test('自己会好的、没配置的：不打扰', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      for (final text in ['百炼没回应，过一会儿再试', '手机连不上网', '这把 Key 没开通 qwen 模型', '一种新毛病']) {
        breaks(t, hub, bailian, text);
        t.elapse(const Duration(minutes: 1));
      }
      hub.become(bailian, ServicePhase.off, '没配置');
      t.elapse(const Duration(minutes: 1));
      expect(r.banners, isEmpty);
      expect(r.w.store.files, isEmpty, reason: '没说过就没有要记的');
    });
  });

  test('在后台先不弹，回到前台再说', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      r.w.host.front = false;
      breaks(t, hub, ding, expired);
      t.elapse(const Duration(minutes: 5));
      expect(r.banners, isEmpty);
      r.w.host.front = true;
      r.w.host.frontC.add(true);
      t.flushMicrotasks();
      expect(r.banners, hasLength(1));
    });
  });

  test('一开 App 就是坏的：也说', () {
    fakeAsync((t) {
      final hub = ScriptHub()..states[ding] = const ServiceState(ServicePhase.needAuth, text: expired);
      expect(Rig(t, hub).banners, hasLength(1));
    });
  });

  test('两家一起坏：一条一条来，不会一闪而过', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      breaks(t, hub, ding, expired);
      breaks(t, hub, amap, '今天的次数用完了，明天恢复');
      expect(r.banners.map((b) => b.title), ['钉钉暂时用不了']);
      t.elapse(kBannerStay);
      expect(r.k.banner.value!.title, '高德暂时用不了');
      t.elapse(kBannerStay);
      expect(r.k.banner.value, isNull);
      expect(r.banners, hasLength(2));
    });
  });

  group('别人的横幅正显示着', () {
    const other = AppBanner('录音传好了', '');

    test('等它显示完再说', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        r.k.banner.value = other;
        breaks(t, hub, ding, expired);
        expect(r.k.banner.value, same(other));
        t.elapse(const Duration(seconds: 5));
        r.k.banner.value = null;
        t.elapse(const Duration(seconds: 3));
        expect(r.k.banner.value!.title, '钉钉暂时用不了');
      });
    });

    test('它一直不收：等过一轮就不等了', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        r.k.banner.value = other;
        breaks(t, hub, ding, expired);
        t.elapse(kBannerStay);
        expect(r.k.banner.value!.title, '钉钉暂时用不了');
      });
    });

    test('同一条横幅又来一次，照样让它先显示完', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        r.k.banner.value = other;
        breaks(t, hub, ding, expired);
        t.elapse(kBannerStay * 2);
        r.k.banner.value = other;
        breaks(t, hub, amap, '今天的次数用完了，明天恢复');
        expect(r.k.banner.value, same(other));
        t.elapse(kBannerStay);
        expect(r.k.banner.value!.title, '高德暂时用不了');
      });
    });

    test('我们的被别人换掉了：收的时候不碰别人的', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        breaks(t, hub, ding, expired);
        r.k.banner.value = other;
        t.elapse(const Duration(minutes: 1));
        expect(r.k.banner.value, same(other));
      });
    });
  });

  group('用户自己正看着结果：不用再弹，也算今天说过了', () {
    test('刚点过「测试」', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        hub.onTest = (_) => Stream.value(const TestStep('对话', false, detail: owes));
        r.m.test(bailian).listen((_) {});
        breaks(t, hub, bailian, owes);
        t.elapse(const Duration(hours: 1));
        breaks(t, hub, bailian, owes);
        expect(r.banners, isEmpty);
        t.elapse(const Duration(days: 1));
        breaks(t, hub, bailian, owes);
        expect(r.banners, hasLength(1), reason: '第二天还没处理，说一次');
      });
    });

    test('只管他动过的那一家', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        hub.onTest = (_) => const Stream.empty();
        r.m.test(bailian).listen((_) {});
        breaks(t, hub, ding, expired);
        expect(r.banners, hasLength(1));
      });
    });
  });

  test('清空：收掉自己的横幅，删的过程里不再弹；之后从头来', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      breaks(t, hub, ding, expired);
      hub.states[amap] = const ServiceState(ServicePhase.problem, text: '今天的次数用完了，明天恢复');
      done(t, r.m.wipe());
      done(t, r.w.store.wipe());
      expect(hub.did.map((d) => d.$1).toSet(), {'disconnect'});
      expect(r.k.banner.value, isNull);
      expect(t.pendingTimers, isEmpty);
      t.elapse(const Duration(hours: 1));
      expect(r.banners, hasLength(1));
      expect(r.w.store.files, isEmpty);
      breaks(t, hub, ding, expired);
      expect(r.banners, hasLength(2));
    });
  });

  test('盘写得慢：清空要等排着的那次写完，不然删完了又冒出一个文件', () {
    fakeAsync((t) {
      final hub = ScriptHub(), w = FakeWorld(), disk = Completer<void>();
      final r = Rig(t, hub, world: w, store: SlowStore(w.store, disk.future));
      breaks(t, hub, ding, expired);
      // 和 prefs 的清空一样：模块都收拾完了才删文件。
      var erased = false;
      r.m.wipe().then((_) => w.store.wipe()).then((_) => erased = true);
      t.flushMicrotasks();
      expect(erased, isFalse);
      disk.complete();
      t.flushMicrotasks();
      expect(erased, isTrue);
      t.elapse(const Duration(minutes: 1));
      expect(w.store.files, isEmpty);
    });
  });

  test('停下来：收掉自己的横幅，以后不再弹，也不留计时器', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      breaks(t, hub, amap, '今天的次数用完了，明天恢复');
      done(t, r.m.stop());
      expect(r.k.banner.value, isNull);
      expect(t.pendingTimers, isEmpty);
      breaks(t, hub, ding, expired);
      t.elapse(const Duration(minutes: 1));
      expect(r.banners, hasLength(1));
    });
  });
}

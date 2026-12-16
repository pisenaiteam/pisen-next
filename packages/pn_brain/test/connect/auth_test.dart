import 'dart:async';
import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/connect/auth.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

const ding = ServiceId.dingtalk;

ServiceException err(ServiceErr kind, String text, {String? code, String? next, ServiceId id = ding}) =>
    ServiceException(id, kind, text, code: code, next: next);

/// 存盘里的样子。没有要记的时候连文件都没有。
Map<String, dynamic> saved(Rig r) {
  final b = r.w.store.files['connect.json'];
  return b == null ? const {} : jsonDecode(utf8.decode(b)) as Map<String, dynamic>;
}

void main() {
  test('连上了：先记下再开浏览器，办完把记号擦掉', () {
    fakeAsync((t) {
      final hub = ScriptHub(), r = Rig(t, hub);
      final user = Completer<void>();
      hub.onConnect = (_, _) => user.future;
      var ok = false;
      r.m.authorize(ding).then((_) => ok = true);
      t.flushMicrotasks();
      expect(saved(r)['open'], {'id': 'dingtalk', 'at': toSec(r.k.now())});
      expect(ok, isFalse);
      hub.become(ding, ServicePhase.ok, '可用');
      user.complete();
      t.flushMicrotasks();
      expect(ok, isTrue);
      expect(saved(r).containsKey('open'), isFalse);
      expect(r.row(ding).state.phase, ServicePhase.ok);
      expect(r.banners, isEmpty);
    });
  });

  group('没连上，各有各的说法', () {
    for (final (what, e, text, fix) in [
      (
        '用户关掉了授权页',
        err(ServiceErr.cancelled, '没有连上，要用时再连一次', code: 'closed'),
        '没连上：授权页关掉了。要用时再点一次「连接」。要是页面上写着组织不允许，得先找公司的钉钉管理员开通。',
        Fix.retry,
      ),
      (
        '用户点了不同意',
        err(ServiceErr.denied, '你没有同意授权，要用时再连一次', code: 'access_denied', next: 'reauth'),
        '你没有同意授权，要用时再连一次。',
        Fix.retry,
      ),
      (
        '授权完发现组织没放行',
        err(ServiceErr.denied, '钉钉没有给这项权限', code: 'http:403', next: 'open_console'),
        '授权成功了，但钉钉没有给这项权限。要公司的钉钉管理员开通，或者换一个组织再连。没开通前，日程先用手机自带的日历。',
        Fix.none,
      ),
      (
        '刚授权完令牌就不认',
        err(ServiceErr.auth, '钉钉授权过期了，点一下重新连接', code: 'invalid_grant', next: 'reauth'),
        '钉钉给的授权没生效。再点一次「连接」。',
        Fix.retry,
      ),
      (
        '回跳不是我们发起的那次',
        err(ServiceErr.auth, '这次授权对不上，重新连接一次', code: 'state', next: 'reauth'),
        '钉钉给的授权没生效。再点一次「连接」。',
        Fix.retry,
      ),
      ('没网', err(ServiceErr.offline, '手机连不上网', code: 'net:dns', next: 'retry'), '手机连不上网。连上网再来一次。', Fix.retry),
      (
        '对方不收自动注册',
        err(ServiceErr.unsupported, '钉钉不收自动注册，连不上', code: 'no_registration'),
        '钉钉没有接受这个 App，一键连接用不了。改用贴地址的办法：去钉钉里点开「日历」这个服务，复制它给的地址，贴到「日历地址」那一栏。',
        Fix.configure,
      ),
      (
        '浏览器没打开',
        err(ServiceErr.unknown, '授权页面没打开，再试一次', code: 'browser:StateError', next: 'retry'),
        '授权页面没打开，再试一次。',
        Fix.retry,
      ),
      (
        '令牌存不进钥匙串',
        err(ServiceErr.unknown, '没存下来，再试一次', code: 'StateError', next: 'retry'),
        '没存下来，再试一次。',
        Fix.retry,
      ),
    ]) {
      test(what, () {
        fakeAsync((t) {
          final hub = ScriptHub(), r = Rig(t, hub);
          hub.onConnect = (_, _) async => throw e;
          final got = failed(t, r.m.authorize(ding));
          expect(got.text, text);
          expect(got.fix, fix);
          expect(got.arg, 'dingtalk');
          expect(saved(r).containsKey('open'), isFalse, reason: '办完了就不算「到一半」');
        });
      });
    }

    test('途牛走不通就改填 Key', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        hub.onConnect = (id, _) async =>
            throw err(ServiceErr.unsupported, '途牛的授权方式这个版本还不支持', code: 'pkce', id: id);
        expect(
          failed(t, r.m.authorize(ServiceId.tuniu)).text,
          '途牛没有接受这个 App，一键连接用不了。改用填 Key 的办法：去途牛开放平台拿一把，贴到「API Key」那一栏。',
        );
      });
    });

    test('对方给的错误码又长又怪：话照说，怪东西不往外带', () {
      fakeAsync((t) {
        final junk = '<script>${'x' * 500}';
        final e = err(ServiceErr.auth, '授权没有完成，重新连接一次', code: junk, next: 'reauth');
        final r = Rig(t, ScriptHub()..onConnect = (_, _) async => throw e);
        final got = failed(t, r.m.authorize(ding));
        expect(got.text, '钉钉给的授权没生效。再点一次「连接」。');
        expect(got.code, 'auth');
      });
    });

    test('冒出没想到的错，也是一句人话', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        hub.onConnect = (_, _) async => throw const FormatException('https://x?code=secret');
        final e = failed(t, r.m.authorize(ding));
        expect(e.text, '没连上。再点一次「连接」。');
        expect('${e.code}${e.text}', isNot(contains('secret')));
      });
    });

    test('只有钉钉和途牛能一键连接', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        expect(failed(t, r.m.authorize(ServiceId.amap)).text, '高德没有一键连接，要自己填 Key。');
        expect(failed(t, r.m.authorize(ServiceId.cloud)).text, '云端在「账号」里登录和退出，不在这里设置。');
        expect(hub.did, isEmpty);
        expect(r.w.store.files, isEmpty);
      });
    });
  });

  group('重复点', () {
    test('同一家连着点：还是那一次，不会开两个浏览器', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        final user = Completer<void>();
        hub.onConnect = (_, _) => user.future;
        var n = 0;
        r.m.authorize(ding).then((_) => n++);
        r.m.authorize(ding).then((_) => n++);
        t.flushMicrotasks();
        expect(hub.did, [('connect', ding)]);
        user.complete();
        t.flushMicrotasks();
        expect(n, 2);
        // 办完以后再点，是新的一次。
        hub.onConnect = (_, _) async {};
        done(t, r.m.authorize(ding));
        expect(hub.did, hasLength(2));
      });
    });

    test('一家没连完又点另一家：说清楚先办完哪个', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        hub.onConnect = (_, _) => Completer<void>().future;
        r.m.authorize(ding).ignore();
        t.flushMicrotasks();
        expect(failed(t, r.m.authorize(ServiceId.tuniu)).text, '正在连钉钉。先在浏览器里点完，再来连这个。');
        expect(hub.did, [('connect', ding)]);
      });
    });

    test('一直没结果：到点放手，能再来一次', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub);
        hub.onConnect = (_, _) => Completer<void>().future;
        BrainError? e;
        r.m
            .authorize(ding)
            .then(
              (_) {},
              onError: (Object x) {
                e = x as BrainError;
              },
            );
        t.elapse(kAuthMax - const Duration(seconds: 1));
        expect(e, isNull);
        t.elapse(const Duration(seconds: 2));
        expect(e!.text, '等了 10 分钟没等到结果。再点一次「连接」。');
        hub.onConnect = (_, _) async {};
        done(t, r.m.authorize(ding));
      });
    });
  });

  group('授权到一半 App 被系统收走', () {
    /// 开着浏览器的时候没了：新开的 App 只剩存盘和钥匙串。
    Rig killed(FakeAsync t, Duration later, {ScriptHub? hub}) {
      final first = ScriptHub()..onConnect = (_, _) => Completer<void>().future;
      final a = Rig(t, first);
      a.m.authorize(ding).ignore();
      t.flushMicrotasks();
      // 收走以后它什么也写不了：盘上停在这一刻。
      final disk = Map.of(a.w.store.files);
      t.elapse(later);
      a.w.store.files
        ..clear()
        ..addAll(disk);
      return Rig(t, hub ?? ScriptHub(), world: a.w);
    }

    test('马上又打开：弹一条，点了去那一页；那一行也写着', () {
      fakeAsync((t) {
        final r = killed(t, const Duration(minutes: 2));
        final b = r.banners.single;
        expect(b.title, '钉钉还没连上');
        expect(b.text, '刚才授权到一半，App 被系统关掉了。再点一次「连接」就好。');
        expect(b.route, '/services/edit?id=dingtalk');
        expect(r.row(ding).state.text, '上次没连完，再点一次「连接」');
        t.elapse(const Duration(seconds: 9));
        expect(r.k.banner.value, isNull);
        expect(saved(r).containsKey('open'), isFalse);
        // 再打开一次就不提了。
        expect(Rig(t, ScriptHub(), world: r.w).banners, isEmpty);
      });
    });

    test('隔了很久才打开：不弹，只在那一行写着；再点一次就清掉', () {
      fakeAsync((t) {
        final hub = ScriptHub()
          ..onConnect = (_, _) async => throw err(ServiceErr.cancelled, '', code: 'closed');
        final r = killed(t, const Duration(hours: 5), hub: hub);
        expect(r.banners, isEmpty);
        expect(r.row(ding).state.text, '上次没连完，再点一次「连接」');
        failed(t, r.m.authorize(ding));
        expect(r.row(ding).state.text, isEmpty);
      });
    });

    test('不想连了，点「断开」：那句话也没了', () {
      fakeAsync((t) {
        final r = killed(t, const Duration(minutes: 2));
        expect(r.row(ding).state.text, isNotEmpty);
        done(t, r.m.remove(ding));
        expect(r.row(ding).state.text, isEmpty);
      });
    });

    test('其实已经连上了（最后一步才被收走）：什么都不说', () {
      fakeAsync((t) {
        final hub = ScriptHub()..states[ding] = const ServiceState(ServicePhase.ok, text: '可用');
        final r = killed(t, const Duration(minutes: 1), hub: hub);
        expect(r.banners, isEmpty);
        expect(r.row(ding).state.text, '可用');
      });
    });

    test('手机时间往回拨过、存盘坏了：照样能打开', () {
      fakeAsync((t) {
        final first = ScriptHub()..onConnect = (_, _) => Completer<void>().future;
        final a = Rig(t, first);
        a.m.authorize(ding).ignore();
        t.flushMicrotasks();
        a.w.skew = const Duration(days: -400);
        final b = Rig(t, ScriptHub(), world: a.w);
        expect(b.banners, isEmpty);
        expect(b.row(ding).state.text, '上次没连完，再点一次「连接」');
        for (final junk in ['不是 json', '{"open": 3, "told": []}', '{"open": {"id": "nobody", "at": 1}}']) {
          b.w.store.files['connect.json'] = utf8.encode(junk);
          expect(Rig(t, ScriptHub(), world: b.w).m.services.value, hasLength(8), reason: junk);
        }
      });
    });
  });

  group('浏览器还开着，手机就清空了', () {
    for (final (what, error, text) in [
      ('令牌后来到了', null, '手机上的数据刚清空过，这次连接不算。要用时再点一次「连接」。'),
      ('令牌存下了，最后敲门没过', err(ServiceErr.offline, '手机连不上网', code: 'net:dns'), '手机连不上网。连上网再来一次。'),
    ]) {
      test('$what：删掉，不留给下一个用这部手机的人', () {
        fakeAsync((t) {
          final hub = ScriptHub(), r = Rig(t, hub), user = Completer<void>();
          hub.onConnect = (_, _) async {
            await user.future;
            hub.become(ding, ServicePhase.ok, '可用');
            if (error != null) throw error;
          };
          BrainError? e;
          r.m
              .authorize(ding)
              .then(
                (_) {},
                onError: (Object x) {
                  e = x as BrainError;
                },
              );
          t.flushMicrotasks();
          done(t, r.m.wipe());
          done(t, r.w.store.wipe());
          hub.did.clear();

          user.complete();
          t.flushMicrotasks();
          expect(hub.did, [('disconnect', ding)]);
          expect(r.row(ding).state.phase, ServicePhase.off);
          expect(e!.text, text);
          expect(r.w.store.files, isEmpty);
        });
      });
    }

    test('清空以后马上能重新连；旧的那次晚到，碰不到新的', () {
      fakeAsync((t) {
        final hub = ScriptHub(), r = Rig(t, hub), old = Completer<void>(), fresh = Completer<void>();
        hub.onConnect = (_, _) => old.future;
        r.m.authorize(ding).ignore();
        t.flushMicrotasks();
        done(t, r.m.wipe());
        hub.did.clear();

        hub.onConnect = (_, _) => fresh.future;
        r.m.authorize(ding).ignore();
        t.flushMicrotasks();
        old.completeError(err(ServiceErr.cancelled, '没有连上', code: 'closed'));
        t.flushMicrotasks();
        expect(saved(r)['open'], isNotNull, reason: '新的这次还开着浏览器');
        final again = r.m.authorize(ding);
        hub.become(ding, ServicePhase.ok, '可用');
        fresh.complete();
        done(t, again);
        expect(hub.did.where((d) => d.$1 == 'connect'), hasLength(1), reason: '再点还是新的这次，不会又开一个浏览器');
        expect(r.row(ding).state.phase, ServicePhase.ok);
      });
    });
  });

  group('对方不收 pisennext:// 这种回跳地址', () {
    final refused = err(ServiceErr.denied, '钉钉没有接受这个 App，连不上', code: 'register:invalid_redirect_uri');

    // 要真的开一个本机网页，走真时间。
    test('换成本机网址再来一次，用完关掉', () async {
      final w = FakeWorld();
      final hub = ScriptHub();
      final k = Kernel(host: w.host, hub: hub, store: w.store)
        ..trace = w.trace
        ..cloud = w.cloud;
      final auth = Authorizer(k, () async {});
      final tried = <Uri?>[];
      hub.onConnect = (_, redirect) async {
        tried.add(redirect);
        if (redirect == null) throw refused;
      };
      await auth.run(hub, ding);
      expect(tried, hasLength(2));
      expect(tried.first, isNull, reason: '先用 App 自己的地址');
      expect(tried.last!.host, '127.0.0.1');
      expect(tried.last!.scheme, 'http');
      await expectLater(knock(tried.last!), throwsA(anything), reason: '办完就关掉，不留着门');
    });

    test('换了本机网址还是不收：也说清楚，对方给的怪错误码不往外带', () async {
      final e = err(ServiceErr.denied, '钉钉没有接受这个 App，连不上', code: 'register:<script>${'x' * 500}');
      final w = FakeWorld(), hub = ScriptHub()..onConnect = (_, _) async => throw e;
      final auth = Authorizer(Kernel(host: w.host, hub: hub, store: w.store), () async {});
      await expectLater(
        auth.run(hub, ding),
        throwsA(
          isA<BrainError>()
              .having((e) => e.text, 'text', startsWith('钉钉没有接受这个 App，一键连接用不了。改用贴地址的办法'))
              .having((e) => e.code, 'code', 'denied'),
        ),
      );
      expect(hub.did, hasLength(2), reason: '只多试一次');
    });
  });
}

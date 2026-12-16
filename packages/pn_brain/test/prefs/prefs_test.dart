/// 偏好的读写、搜地点。
library;

import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

const _office = Place('公司', 22.54, 113.95, address: '南山区示例路 1 号', city: '深圳', id: 'B0');

void main() {
  group('读写', () {
    test('什么都没存过：用默认的；存了以后重启还在，一项不差', () {
      fakeAsync((t) {
        final r = Rig(t);
        expect(
          (r.prefs.spareMin, r.prefs.useDingtalk, r.prefs.sendTrace, r.prefs.todoWriter),
          (15, true, false, TodoWriter.none),
        );
        r.save(
          const Prefs(
            homeCity: '深圳',
            office: _office,
            home: Place('家', 22.55, 113.89, crs: 'wgs84'),
            spareMin: 20,
            useDingtalk: false,
            usePhoneCal: false,
            todoWriter: TodoWriter.dingtalk,
            fetch: FetchWhen.wifi,
            keepAudioDays: 30,
            hotwords: ['物料清单', 'CNC'],
            voice: 'longxiaochun_v3',
            sendTrace: true,
            directOnly: true,
          ),
        );
        final p = r.restart().prefs;
        expect((p.homeCity, p.spareMin, p.useDingtalk, p.usePhoneCal), ('深圳', 20, false, false));
        expect(
          (p.todoWriter, p.fetch, p.keepAudioDays, p.voice),
          (TodoWriter.dingtalk, FetchWhen.wifi, 30, 'longxiaochun_v3'),
        );
        expect((p.sendTrace, p.directOnly), (true, true));
        expect(p.hotwords, ['物料清单', 'CNC']);
        expect(
          (
            p.office!.name,
            p.office!.lat,
            p.office!.lng,
            p.office!.address,
            p.office!.city,
            p.office!.id,
            p.office!.crs,
          ),
          ('公司', 22.54, 113.95, '南山区示例路 1 号', '深圳', 'B0', 'gcj02'),
        );
        expect((p.home!.name, p.home!.crs), ('家', 'wgs84'));
      });
    });

    test('存盘里坏了一项：只有那一项回到默认，别的照旧', () {
      fakeAsync((t) {
        final r = Rig(
          t,
          files: {
            'prefs.json': jsonEncode({
              'home_city': '深圳',
              'office': {'name': '公司', 'lat': '北纬', 'lng': 113.9},
              'home': {'name': '家', 'lat': 122.5, 'lng': 113.9},
              'spare_min': 99999,
              'use_dingtalk': '否',
              'todo_writer': '别的',
              'fetch': 3,
              'keep_audio_days': -5,
              'hotwords': ['CNC', 7, ' ', 'CNC'],
              'direct_only': true,
            }),
          },
        );
        final p = r.prefs;
        expect((p.homeCity, p.office, p.home, p.spareMin, p.useDingtalk), ('深圳', null, null, 120, true));
        expect(
          (p.todoWriter, p.fetch, p.keepAudioDays, p.directOnly),
          (TodoWriter.none, FetchWhen.always, 0, true),
        );
        expect(p.hotwords, ['CNC']);
      });
    });

    test('整个文件坏了：说清楚丢了什么，接着能用', () {
      fakeAsync((t) {
        final r = Rig(t, files: {'prefs.json': '{"home_c'});
        expect(r.prefs.homeCity, '');
        final b = r.w.k.banner.value!;
        expect((b.title, b.text, b.level), ('偏好打不开了', '手机上存的那份坏了。都回到了最初的样子，常用地点、常用词要重新填一次。', Level.warn));
        final s = r.w.trace.steps.single;
        expect((s.step, s.ok, s.s), ('app.part', false, 'prefs'));
        r.save(const Prefs(homeCity: '上海'));
        final r2 = r.restart();
        expect((r2.prefs.homeCity, r2.w.k.banner.value), ('上海', null));
      });
    });

    test('手机重启后还没解锁过：先用默认的，不许存；解锁、打开 App 以后都在', () {
      fakeAsync((t) {
        final old = Rig(t)..save(const Prefs(homeCity: '深圳'));
        final r = Rig(t, from: old, locked: true);
        expect((r.prefs.homeCity, r.w.k.banner.value), ('', null));
        expect(r.fail(() => r.m.save(const Prefs(homeCity: '上海'))).code, 'locked');
        r.w.store.locked = false;
        r.w.host.frontC.add(true);
        t.flushMicrotasks();
        expect(r.prefs.homeCity, '深圳');
      });
    });

    test('城市名超长的截短', () {
      fakeAsync((t) {
        final r = Rig(t)..save(Prefs(homeCity: ' ${'城' * 30}'));
        expect(r.prefs.homeCity, '城' * 16);
      });
    });

    test('存到「提醒事项」：这台手机还不支持，原来选的不变', () {
      fakeAsync((t) {
        final r = Rig(t)..save(const Prefs(todoWriter: TodoWriter.dingtalk));
        final e = r.fail(() => r.m.save(const Prefs(todoWriter: TodoWriter.reminders)));
        expect((e.code, e.text), ('no_reminders', '这台手机还不支持存到「提醒事项」。先选钉钉，或者不另存。'));
        expect(r.prefs.todoWriter, TodoWriter.dingtalk);
      });
    });

    test('常用词：空的、重的去掉；太长、太多说清楚，不悄悄丢', () {
      fakeAsync((t) {
        final r = Rig(t)..save(const Prefs(hotwords: [' CNC ', '', '磨砂铝', 'CNC']));
        expect(r.prefs.hotwords, ['CNC', '磨砂铝']);
        final long = r.fail(() => r.m.save(Prefs(hotwords: ['很' * 17])));
        expect((long.code, long.text), ('too_long', '「很很很很很很」这个常用词太长了，最多 16 个汉字。删短一点再存。'));
        final many = r.fail(() => r.m.save(Prefs(hotwords: [for (var i = 0; i < 51; i++) '词$i'])));
        expect((many.code, many.text), ('too_many', '常用词最多 50 个。先删掉几个用不着的。'));
        r.save(Prefs(hotwords: [for (var i = 0; i < 50; i++) '词$i']));
        expect(r.prefs.hotwords, hasLength(50));
      });
    });

    test('没改的再存一次：不写盘，也不惊动别人', () {
      fakeAsync((t) {
        final r = Rig(t)..save(const Prefs(homeCity: '深圳', office: _office));
        final n = r.w.store.writes;
        var told = 0;
        r.w.k.prefs.changes.listen((_) => told++);
        r.save(r.prefs.copyWith());
        expect((r.w.store.writes, told), (n, 0));
        r.save(r.prefs.copyWith(clearOffice: true));
        t.flushMicrotasks();
        expect((r.prefs.office, told), (null, 1));
      });
    });

    test('手机存不下：报错，别人看到的还是原来的', () {
      fakeAsync((t) {
        final r = Rig(t)..save(const Prefs(homeCity: '深圳'));
        r.w.store.broken = true;
        final e = r.fail(() => r.m.save(const Prefs(homeCity: '上海')));
        expect((e.code, e.fix, r.prefs.homeCity), ('io', Fix.retry, '深圳'));
      });
    });
  });

  group('搜地点', () {
    (Rig, AskMap) setUpMap(FakeAsync t) {
      final r = Rig(t), m = AskMap();
      r.w.hub.map = m;
      return (r, m);
    }

    test('没接地图：说去哪里接', () {
      fakeAsync((t) {
        final r = Rig(t);
        expect(r.run(() => r.m.searchPlace('  ')), isEmpty);
        final e = r.fail(() => r.m.searchPlace('科技园'));
        expect((e.code, e.fix, e.arg), ('no_map', Fix.configure, 'amap'));
        expect(e.text, '搜地点要先接上地图。去「连接与授权」填高德的 key。');
      });
    });

    test('先在常住城市找；写了别的城市就去那里找；没有再放开到全国', () {
      fakeAsync((t) {
        final (r, m) = setUpMap(t);
        r.save(const Prefs(homeCity: '深圳'));
        m.found['深圳'] = const [Place('科技园', 22.5, 113.9, city: '深圳')];
        m.found[''] = const [Place('东方明珠', 31.2, 121.5, city: '上海')];
        expect(r.run(() => r.m.searchPlace('科技园')).single.city, '深圳');
        expect(m.asked, [('科技园', '深圳')]);
        expect(r.run(() => r.m.searchPlace('上海东方明珠')).single.name, '东方明珠');
        expect(m.asked.skip(1), [('上海东方明珠', '上海'), ('上海东方明珠', '')]);
      });
    });

    test('地图给的也要查：坐标不对的不要，超长的截短，最多 10 条', () {
      fakeAsync((t) {
        final (r, m) = setUpMap(t);
        m.found[''] = [
          const Place('天上', 200, 113.9),
          const Place(' ', 22, 113.9),
          const Place('不是数', double.nan, 113.9),
          Place('长' * 200, 22.5, 113.9, address: '址\n' * 300, id: 'x' * 65),
          for (var i = 0; i < 20; i++) Place('地点$i', 22.5, 113.9, id: 'B$i'),
        ];
        final l = r.run(() => r.m.searchPlace('地点'));
        expect(l, hasLength(10));
        expect(
          (l.first.name, utf8.encode(l.first.address).length <= 240, l.first.id),
          ('长' * 32, true, null),
        );
        expect((l.last.name, l.last.id), ('地点8', 'B8'));
      });
    });

    test('key 不对：照服务说的来，告诉去哪里改', () {
      fakeAsync((t) {
        final (r, m) = setUpMap(t);
        m.fail = const ServiceException(ServiceId.amap, ServiceErr.auth, '高德的 key 不对，重新填一次。');
        final e = r.fail(() => r.m.searchPlace('科技园'));
        expect((e.text, e.fix, e.arg), ('高德的 key 不对，重新填一次。', Fix.configure, 'amap'));
        final s = r.w.trace.steps.single;
        expect((s.step, s.ok, s.s), ('prefs.place', false, 'auth'));
      });
    });

    test('全国再找一次没成：就当没找到，不拿第二次的错吓人', () {
      fakeAsync((t) {
        final (r, m) = setUpMap(t);
        r.save(const Prefs(homeCity: '深圳'));
        m.failIn[''] = const ServiceException(ServiceId.didi, ServiceErr.badRequest, '还不知道在哪个城市找，先填上所在城市');
        expect(r.run(() => r.m.searchPlace('没有的地方')), isEmpty);
      });
    });
  });
}

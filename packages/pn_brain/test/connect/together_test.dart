/// 和真的偏好、名片模块放在一起：导入的东西进得去，「清空手机」清得干净。
library;

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/src/badge/badge.dart';
import 'package:pn_brain/src/connect/catalog.dart';
import 'package:pn_brain/src/prefs/prefs.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'kit.dart';

void main() {
  late PrefsModule prefs;
  late BadgeModule badge;
  List<BrainModule> friends(Kernel k) => [prefs = PrefsModule(k), badge = BadgeModule(k)];

  final f = file(
    provision({
      'bailian': {'api_key': kBailianKey},
      'didi': {'key': kDidiKey},
      'badge': {'name': '林工', 'title': '产品经理'},
      'places': {'home_city': '深圳'},
    }),
  );

  test('导入：名片、常住城市、声音都存进盘里，重启还在', () {
    fakeAsync((t) {
      final r = Rig.real(t, friends: friends);
      final res = done(t, r.m.importFile(f));
      expect(res.applied, ['语音和对话 · 百炼', '打车 · 滴滴', '名片', '常用地点：常驻城市 深圳。不对的到「常用地点」里改']);
      expect(res.problems, isEmpty);
      final voice = r.k.hub.tts!.voices.last.id;
      r.save(ServiceId.bailian, {kVoiceField: voice});

      final again = Rig.real(t, world: r.w, friends: friends);
      expect((again.k.prefs.value.homeCity, again.k.prefs.value.voice), ('深圳', voice));
      expect((badge.mine.value.name, badge.mine.value.title), ('林工', '产品经理'));
      expect(again.field(ServiceId.bailian, kVoiceField).value, voice);
      expect(again.row(ServiceId.didi).state.phase, isNot(ServicePhase.off));
    });
  });

  test('名片模块不收的：说清楚是哪一项，别的照存', () {
    fakeAsync((t) {
      final r = Rig.real(t, friends: friends);
      final bad = file(
        provision({
          'didi': {'key': kDidiKey},
          'badge': {'name': '林工', 'email': '不是邮箱'},
        }),
      );
      final res = done(t, r.m.importFile(bad));
      expect(res.applied, ['打车 · 滴滴']);
      expect(res.problems, ['名片：邮箱的样子不对，例如 name@example.com。']);
      expect(badge.mine.value.name, isEmpty);
    });
  });

  test('没接地图：城市照存，公司地址搜不了，说清楚要先接什么', () {
    fakeAsync((t) {
      final r = Rig.real(t, friends: friends);
      final res = done(
        t,
        r.m.importFile(
          file(
            provision({
              'places': {'home_city': '深圳', 'office': '科技园'},
            }),
          ),
        ),
      );
      expect(res.applied, ['常用地点：常驻城市 深圳。不对的到「常用地点」里改']);
      expect(res.problems.single, startsWith('「公司」的地址现在搜不了，到「常用地点」里选一下。'));
      expect(res.problems.single, contains('高德'));
      expect(r.k.prefs.value.office, isNull);
    });
  });

  test('清空手机：钥匙串、存盘、横幅都没了，不互相等；之后照样能填', () {
    fakeAsync((t) {
      final r = Rig.real(t, friends: friends);
      done(t, r.m.importFile(f));
      r.w.bus.state = null;
      final storing = r.m.save(ServiceId.amap, {'key': kAmapKey});
      final erasing = prefs.eraseAll();
      done(t, storing);
      done(t, erasing);
      expect(r.w.host.vault.m, isEmpty);
      expect(r.w.store.files, isEmpty);
      expect(r.k.banner.value, isNull);
      expect(r.m.services.value.map((s) => s.state.phase).toSet(), {ServicePhase.off});
      expect((r.k.prefs.value.homeCity, badge.mine.value.name), ('', ''));

      r.save(ServiceId.amap, {'key': kAmapKey});
      expect(r.stored(ServiceId.amap), {'key': kAmapKey});
      t.elapse(const Duration(minutes: 5));
      expect(r.banners, hasLength(1), reason: '只有导入好了那一条');
    });
  });
}

/// 演示大脑：没有背夹、没填任何 key 时，「先看看」看到的就是它。
library;

import '../api.dart';
import '../live.dart';
import 'scene.dart';
import 'world.dart';

/// 十四个接口都能用，点了真的会变，但数据全是编的，只在内存里，退出就没了。
///
/// - 不连背夹，不联网，不存盘，不读也不写用户真正的数据。
/// - 建好就是 [scene] 那个样子，不用等；没人点就什么都不动，截图每次一样。
/// - [now] 可以给一个固定的时刻，日程、待办、记录都跟着它排。
final class DemoBrain implements Brain {
  DemoBrain({this.scene = DemoScene.normal, DateTime Function() now = DateTime.now})
    : _w = DemoWorld(scene, now);

  final DemoScene scene;
  final DemoWorld _w;

  @override
  ClipApi get clip => _w.clip;
  @override
  TodayApi get today => _w.today;
  @override
  AgendaApi get agenda => _w.agenda;
  @override
  TodoApi get todos => _w.todos;
  @override
  RecordApi get records => _w.records;
  @override
  TalkApi get talk => _w.talk;
  @override
  CallApi get calls => _w.calls;
  @override
  BadgeApi get badge => _w.badge;
  @override
  FileApi get files => _w.files;
  @override
  ConnectApi get connect => _w.connect;
  @override
  AccountApi get account => _w.account;
  @override
  OtaApi get ota => _w.ota;
  @override
  DiagApi get diag => _w.diag;
  @override
  PrefsApi get prefs => _w.prefs;
  @override
  Live<AppBanner?> get banner => _w.banner;

  @override
  Future<void> close() => _w.close();
}

/// 演示的场景。界面拿它开发和截图：建好就是那个样子，不用等。
library;

enum DemoScene {
  /// 连着背夹，该接的服务都接了，每一页都有内容。
  normal('平时'),

  /// 没绑定、没配置、什么都没有。
  empty('第一次打开'),

  /// 刚在新手机上登录，名下的背夹还配着旧手机。
  newPhone('换了新手机'),

  btOff('手机蓝牙没开'),
  btDenied('没给蓝牙权限'),

  /// 绑过，但背夹不在身边。
  away('没连上'),

  /// 手机里点过「忽略此设备」。
  unpaired('要重新配对'),
  wasReset('背夹恢复过出厂'),

  /// 已经点了解绑，背夹不在身边。
  unbinding('等背夹确认解绑'),
  tooOld('背夹版本太旧'),

  /// 电量低，顺带有陌生手机想连它。
  lowBatt('电量低'),
  storageFull('录音盘满了'),

  /// 钉钉要重新授权，滴滴的 key 失效，途牛今天的次数用完了。
  authExpired('授权过期'),

  /// 手机连不上网，背夹还连着。
  offline('手机没网');

  const DemoScene(this.label);

  /// 给选场景的菜单用。
  final String label;

  /// 这部手机绑过背夹。没绑过的，手机里也还没有别的数据。
  bool get hasClip => this != empty && this != newPhone;

  /// 一打开就连着背夹。
  bool get startsConnected => switch (this) {
    normal || lowBatt || storageFull || authExpired || offline => true,
    _ => false,
  };
}

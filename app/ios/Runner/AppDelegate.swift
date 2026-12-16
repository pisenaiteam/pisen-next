import Flutter
import UIKit

/// Flutter 引擎在这里建，而不是等界面出来：App 被系统杀掉后，背夹回到身边会由蓝牙把它叫醒，
/// 那时没有任何窗口，但 Dart 必须跑起来接着连（状态恢复要求尽快重建蓝牙管理器）。
@main
@objc class AppDelegate: FlutterAppDelegate {
  let engine = FlutterEngine(name: "main", project: nil, allowHeadlessExecution: true)

  override func application(
    _ application: UIApplication,
    didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?
  ) -> Bool {
    PnNative.shared.wokenByBluetooth = launchOptions?[.bluetoothCentrals] != nil
    engine.run()
    GeneratedPluginRegistrant.register(with: engine)
    PnNative.shared.attach(to: engine.binaryMessenger)
    engine.registrar(forPlugin: "PnScan")?.register(PnScanFactory(), withId: PnScanFactory.viewType)
    return super.application(application, didFinishLaunchingWithOptions: launchOptions)
  }
}

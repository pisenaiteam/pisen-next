import Cocoa
import FlutterMacOS

class MainFlutterWindow: NSWindow {
  override func awakeFromNib() {
    let controller = FlutterViewController()
    contentViewController = controller
    // 默认按手机的比例开窗，产线和开发看到的和手机上一致；可以自己拉大。
    setContentSize(NSSize(width: 430, height: 860))
    contentMinSize = NSSize(width: 360, height: 560)
    center()

    RegisterGeneratedPlugins(registry: controller)
    PnNative.shared.attach(to: controller.engine.binaryMessenger)
    controller.registrar(forPlugin: "PnScan").register(PnScanFactory(), withId: PnScanFactory.viewType)

    super.awakeFromNib()
  }
}

import AVFoundation

#if os(iOS)
import Flutter
import UIKit
typealias PnBaseView = UIView
#else
import AppKit
import FlutterMacOS
typealias PnBaseView = NSView
#endif

/// 扫码的取景框（lib/host/scanner.dart）。只认二维码，认出来就把内容报给 Dart；画面不存，也不出这个进程。
/// 不问权限：没授权就报 denied，由页面先问好再放它。
final class PnScanFactory: NSObject, FlutterPlatformViewFactory {
  static let viewType = "pisen_next/scan"

  #if os(iOS)
  func create(withFrame frame: CGRect, viewIdentifier id: Int64, arguments args: Any?) -> FlutterPlatformView {
    PnScanView(frame: frame)
  }
  #else
  func create(withViewIdentifier id: Int64, arguments args: Any?) -> NSView {
    PnScanView(frame: .zero)
  }
  #endif
}

final class PnScanView: PnBaseView, AVCaptureMetadataOutputObjectsDelegate {
  private let session = AVCaptureSession()
  private lazy var picture = AVCaptureVideoPreviewLayer(session: session)
  /// 开相机、关相机都会卡住所在的线程，官方要求别放主线程。
  private let queue = DispatchQueue(label: "pisen.scan")

  override init(frame: CGRect) {
    super.init(frame: frame)
    picture.videoGravity = .resizeAspectFill
    #if os(iOS)
    layer.addSublayer(picture)
    #else
    wantsLayer = true
    layer?.addSublayer(picture)
    #endif
    do {
      try setUp()
    } catch {
      PnNative.shared.emit("scan", ["why": (error as? PnFail)?.code ?? "no_camera"])
    }
  }

  required init?(coder: NSCoder) { nil }

  private func setUp() throws {
    guard AVCaptureDevice.authorizationStatus(for: .video) == .authorized else { throw PnFail("denied", "camera") }
    guard let camera = AVCaptureDevice.default(for: .video) else { throw PnFail("no_camera") }
    let input = try AVCaptureDeviceInput(device: camera)
    let output = AVCaptureMetadataOutput()
    guard session.canAddInput(input), session.canAddOutput(output) else { throw PnFail("no_camera") }
    session.addInput(input)
    session.addOutput(output)
    // 要先加进会话，它才知道这颗相机能认什么；设一个不能认的会直接崩。
    guard output.availableMetadataObjectTypes.contains(.qr) else { throw PnFail("no_camera") }
    output.metadataObjectTypes = [.qr]
    output.setMetadataObjectsDelegate(self, queue: .main)
    #if os(iOS)
    // 新款 iPhone 的主摄凑近了对不上焦，背夹的屏又小。放大一点，人自然会离远一些。
    if (try? camera.lockForConfiguration()) != nil {
      camera.videoZoomFactor = min(2, camera.activeFormat.videoMaxZoomFactor)
      camera.unlockForConfiguration()
    }
    #endif
  }

  nonisolated func metadataOutput(
    _ output: AVCaptureMetadataOutput, didOutput objects: [AVMetadataObject], from connection: AVCaptureConnection
  ) {
    let texts = objects.compactMap { ($0 as? AVMetadataMachineReadableCodeObject)?.stringValue }
    MainActor.assumeIsolated {
      for t in texts { PnNative.shared.emit("scan", ["text": t]) }
    }
  }

  // 放进窗口就开，拿出来就关：离开页面、切到别的页签时相机不会一直亮着。退到后台由系统自己停。
  private func run(_ on: Bool) {
    nonisolated(unsafe) let s = session
    queue.async { on ? s.startRunning() : s.stopRunning() }
  }

  #if os(iOS)
  override func didMoveToWindow() {
    super.didMoveToWindow()
    run(window != nil)
  }

  override func layoutSubviews() {
    super.layoutSubviews()
    picture.frame = bounds
  }
  #else
  override func viewDidMoveToWindow() {
    super.viewDidMoveToWindow()
    run(window != nil)
  }

  override func layout() {
    super.layout()
    picture.frame = bounds
  }
  #endif
}

#if os(iOS)
extension PnScanView: FlutterPlatformView {
  func view() -> UIView { self }
}
#endif

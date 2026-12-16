// iOS 和 macOS 共用的原生侧，对接 lib/host/native.dart。
// 方法名是「能力.动作」；没有的能力回 FlutterMethodNotImplemented，Dart 侧会变成 unsupported。

import Foundation
import Network

#if os(iOS)
import Flutter
import UIKit
#else
import AppKit
import FlutterMacOS
#endif

/// 失败原因。detail 会进日志，不许放密钥、号码、日程内容。
struct PnFail: Error {
  let code: String
  let detail: String
  init(_ code: String, _ detail: String = "") {
    self.code = code
    self.detail = detail
  }
}

@MainActor
final class PnNative: NSObject, @preconcurrency FlutterStreamHandler {
  static let shared = PnNative()

  /// 这次启动是系统因为蓝牙事件叫醒的。
  var wokenByBluetooth = false

  private var sink: FlutterEventSink?
  private let net = NWPathMonitor()
  let perms = PnPerms()
  let notes = PnNotes()
  let audio = PnAudio()
  #if os(macOS)
  let serial = PnSerial()
  #endif

  func attach(to messenger: FlutterBinaryMessenger) {
    FlutterMethodChannel(name: "pisen_next/native", binaryMessenger: messenger)
      .setMethodCallHandler { [weak self] call, result in
        guard let self else { return }
        let args = call.arguments as? [String: Any] ?? [:]
        Task { @MainActor in
          do {
            let r = try await self.run(call.method, args)
            // 没有返回值的方法给的是空元组，通道不认识它：编码时会抛异常，Dart 那头就一直等不到结果。
            result(r is Void ? nil : r)
          } catch let e as PnFail {
            result(FlutterError(code: e.code, message: e.detail, details: nil))
          } catch {
            let e = error as NSError
            result(FlutterError(code: "failed", message: "\(e.domain) \(e.code)", details: nil))
          }
        }
      }
    FlutterEventChannel(name: "pisen_next/events", binaryMessenger: messenger).setStreamHandler(self)
    net.start(queue: .main)
    notes.start()
  }

  // MARK: 事件

  func onListen(withArguments arguments: Any?, eventSink events: @escaping FlutterEventSink) -> FlutterError? {
    sink = events
    return nil
  }

  func onCancel(withArguments arguments: Any?) -> FlutterError? {
    sink = nil
    return nil
  }

  /// 返回 false = Dart 还没开始听，要的话自己留着。
  @discardableResult
  func emit(_ type: String, _ body: [String: Any] = [:]) -> Bool {
    guard let sink else { return false }
    sink(body.merging(["t": type]) { $1 })
    return true
  }

  // MARK: 方法

  private func run(_ method: String, _ a: [String: Any]) async throws -> Any? {
    switch method {
    case "env": return try env()

    case "vault.read": return try PnVault.read(try text(a, "k"))
    case "vault.write": return try PnVault.write(try text(a, "k"), try text(a, "v"))
    case "vault.delete": return try PnVault.delete(try text(a, "k"))

    case "perm.status": return await perms.status(try text(a, "p")).rawValue
    case "perm.request": return await perms.request(try text(a, "p")).rawValue
    case "perm.settings": return await PnOpen.settings(try text(a, "p"))

    case "loc.here": return try await PnLocation.once(ms: a["ms"] as? Int ?? 8000)
    case "cal.list":
      guard let from = a["from"] as? Int, let to = a["to"] as? Int else { throw PnFail("bad_args", method) }
      return try await PnCalendar.list(from: from, to: to)

    case "net.online": return net.currentPath.status == .satisfied
    case "net.wifi": return await PnOpen.wifiName()

    case "note.show": return try await notes.show(a)
    case "note.cancel": return notes.cancel(try text(a, "id"))
    case "note.launch": return notes.takeLaunchRoute()

    case "open.url":
      guard let url = URL(string: try text(a, "url")) else { throw PnFail("bad_args", method) }
      return await PnOpen.url(url, appOnly: a["app"] as? Bool ?? false)
    case "open.bluetooth": return await PnOpen.bluetooth()
    case "open.auth":
      guard let url = URL(string: try text(a, "url")) else { throw PnFail("bad_args", method) }
      return try await PnOpen.auth(url, scheme: try text(a, "scheme"))

    case "audio.play":
      guard let data = a["data"] as? FlutterStandardTypedData else { throw PnFail("bad_args", method) }
      return try audio.play(data.data)
    case "audio.stop": return audio.stop()

    // 来电由背夹自己经系统通知处理，苹果不给 App 任何来电接口，这边只有拨号盘。
    case "phone.caps": return ["dial": canDial]
    case "phone.dial":
      let n = try text(a, "number")
      guard canDial, !n.isEmpty, let url = URL(string: "tel:\(n)") else { return false }
      return await PnOpen.url(url)

    case "bg.state": return background()

    #if os(macOS)
    case "usb.list": return PnSerial.list()
    case "usb.open": return try await serial.open(try text(a, "path"))
    case "usb.write":
      guard let data = a["data"] as? FlutterStandardTypedData else { throw PnFail("bad_args", method) }
      return try await serial.write(data.data)
    case "usb.close": return await serial.close()
    #endif

    default: return FlutterMethodNotImplemented
    }
  }

  private func text(_ a: [String: Any], _ key: String) throws -> String {
    guard let s = a[key] as? String else { throw PnFail("bad_args", key) }
    return s
  }

  private var canDial: Bool {
    #if os(iOS)
    return UIApplication.shared.canOpenURL(URL(string: "tel:10086")!)
    #else
    return false
    #endif
  }

  private func background() -> [String: Any] {
    #if os(iOS)
    let ok = UIApplication.shared.backgroundRefreshStatus == .available
    return ["running": ok, "battery": ok, "maker": "Apple", "woken": wokenByBluetooth]
    #else
    return ["running": true, "battery": true, "maker": "Apple", "woken": false]
    #endif
  }

  private func env() throws -> [String: Any] {
    let b = Bundle.main
    let info = b.infoDictionary ?? [:]
    let version = info["CFBundleShortVersionString"] as? String ?? ""
    let build = info["CFBundleVersion"] as? String ?? ""
    let v = ProcessInfo.processInfo.operatingSystemVersion
    let os = "\(v.majorVersion).\(v.minorVersion)" + (v.patchVersion > 0 ? ".\(v.patchVersion)" : "")
    var r: [String: Any] = [
      "dataDir": try dataDir(),
      "version": "\(version) (\(build))",
      "bundle": b.bundleIdentifier ?? "",
      "woken": wokenByBluetooth,
    ]
    #if os(iOS)
    r["platform"] = "ios"
    r["model"] = PnModel.name
    r["os"] = "iOS \(os)"
    #else
    r["platform"] = "macos"
    // 不用电脑名：多半带着主人的名字。
    r["model"] = "Mac"
    r["os"] = "macOS \(os)"
    #endif
    return r
  }

  /// 录音、纪要、待办都在这里。不进 iCloud 备份：恢复到别的手机上也没有钥匙，读不了。
  private func dataDir() throws -> String {
    let fm = FileManager.default
    var dir = try fm.url(for: .applicationSupportDirectory, in: .userDomainMask, appropriateFor: nil, create: true)
    #if os(macOS)
    dir.appendPathComponent(Bundle.main.bundleIdentifier ?? "com.pisen.next", isDirectory: true)
    #else
    dir.appendPathComponent("pisen", isDirectory: true)
    #endif
    try fm.createDirectory(at: dir, withIntermediateDirectories: true)
    var v = URLResourceValues()
    v.isExcludedFromBackup = true
    try dir.setResourceValues(v)
    return dir.path
  }
}

#if os(iOS)
/// 系统只给内部型号（iPhone16,1），没有给商品名的接口。对照表取自 Xcode 26.6 自带的
/// device_traits.db；新机型查不到时显示「iPhone」。
enum PnModel {
  static var name: String {
    var u = utsname()
    uname(&u)
    let id = withUnsafeBytes(of: &u.machine) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
    return names[id] ?? UIDevice.current.model
  }

  private static let names = [
    "iPhone11,2": "iPhone XS", "iPhone11,4": "iPhone XS Max", "iPhone11,6": "iPhone XS Max", "iPhone11,8": "iPhone XR",
    "iPhone12,1": "iPhone 11", "iPhone12,3": "iPhone 11 Pro", "iPhone12,5": "iPhone 11 Pro Max", "iPhone12,8": "iPhone SE 2",
    "iPhone13,1": "iPhone 12 mini", "iPhone13,2": "iPhone 12", "iPhone13,3": "iPhone 12 Pro", "iPhone13,4": "iPhone 12 Pro Max",
    "iPhone14,2": "iPhone 13 Pro", "iPhone14,3": "iPhone 13 Pro Max", "iPhone14,4": "iPhone 13 mini", "iPhone14,5": "iPhone 13",
    "iPhone14,6": "iPhone SE 3", "iPhone14,7": "iPhone 14", "iPhone14,8": "iPhone 14 Plus",
    "iPhone15,2": "iPhone 14 Pro", "iPhone15,3": "iPhone 14 Pro Max", "iPhone15,4": "iPhone 15", "iPhone15,5": "iPhone 15 Plus",
    "iPhone16,1": "iPhone 15 Pro", "iPhone16,2": "iPhone 15 Pro Max",
    "iPhone17,1": "iPhone 16 Pro", "iPhone17,2": "iPhone 16 Pro Max", "iPhone17,3": "iPhone 16", "iPhone17,4": "iPhone 16 Plus",
    "iPhone17,5": "iPhone 16e",
    "iPhone18,1": "iPhone 17 Pro", "iPhone18,2": "iPhone 17 Pro Max", "iPhone18,3": "iPhone 17", "iPhone18,4": "iPhone Air",
    "iPhone18,5": "iPhone 17e",
  ]
}
#endif

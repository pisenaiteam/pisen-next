// 打开别的 App、系统设置、网页授权，以及 Wi-Fi 名。

import AuthenticationServices
import CoreLocation

#if os(iOS)
import NetworkExtension
import UIKit
#else
import AppKit
import CoreWLAN
#endif

@MainActor
enum PnOpen {
  /// false = 没有 App 能打开它，或系统没让打开。
  /// [appOnly]：https 链接只在装了对应 App 时打开，不落到浏览器（调用方另有网页兜底）。
  static func url(_ url: URL, appOnly: Bool = false) async -> Bool {
    #if os(iOS)
    let https = url.scheme == "https" || url.scheme == "http"
    return await UIApplication.shared.open(url, options: appOnly && https ? [.universalLinksOnly: true] : [:])
    #else
    return NSWorkspace.shared.open(url)
    #endif
  }

  /// App 自己的设置页。苹果只给这一个入口，蓝牙、定位、日历的开关都在里面。
  static func settings(_ perm: String) async {
    #if os(iOS)
    let s = perm == "notifications" ? UIApplication.openNotificationSettingsURLString : UIApplication.openSettingsURLString
    #else
    let pane = [
      "bluetooth": "Privacy_Bluetooth", "location": "Privacy_LocationServices",
      "calendar": "Privacy_Calendars", "camera": "Privacy_Camera",
    ][perm]
    let s = pane.map { "x-apple.systempreferences:com.apple.preference.security?\($0)" }
      ?? "x-apple.systempreferences:com.apple.preference.notifications"
    #endif
    if let u = URL(string: s) { _ = await url(u) }
  }

  /// iPhone 没有公开的办法直接到「设置 › 蓝牙」（App-Prefs 是私有接口，上架会被拒），
  /// 只能开 App 自己的设置页，剩下的靠页面上的图文告诉用户。
  static func bluetooth() async {
    #if os(iOS)
    await settings("bluetooth")
    #else
    if let u = URL(string: "x-apple.systempreferences:com.apple.BluetoothSettings") { _ = await url(u) }
    #endif
  }

  /// iPhone 要开发者账号打开「Access Wi-Fi Information」能力，并且给了定位权限；缺一样系统就回空。
  static func wifiName() async -> String? {
    #if os(iOS)
    return await NEHotspotNetwork.fetchCurrent()?.ssid
    #else
    return CWWiFiClient.shared().interface()?.ssid()
    #endif
  }

  // MARK: 网页授权

  private static var session: ASWebAuthenticationSession?
  private static var waiting: CheckedContinuation<String?, Error>?
  private static var turn = 0
  private static let anchor = Anchor()

  /// 系统的登录弹层。用户关掉返回 nil；再来一次会顶掉上一次，上一次也返回 nil。
  static func auth(_ url: URL, scheme: String) async throws -> String? {
    session?.cancel()
    finish(turn, .success(nil))
    turn += 1
    let me = turn
    return try await withCheckedThrowingContinuation { c in
      waiting = c
      let s = ASWebAuthenticationSession(url: url, callbackURLScheme: scheme) { back, error in
        let r: Result<String?, Error>
        switch error {
        case nil: r = .success(back?.absoluteString)
        case let e as ASWebAuthenticationSessionError where e.code == .canceledLogin: r = .success(nil)
        case let e?: r = .failure(e)
        }
        Task { @MainActor in finish(me, r) }
      }
      s.presentationContextProvider = anchor
      session = s
      if !s.start() { finish(me, .failure(PnFail("failed", "auth start"))) }
    }
  }

  /// 起不来时系统可能还会再回调一次，被顶掉的也可能晚到，重复回一个结果会让 App 直接崩，所以只认第一次。
  private static func finish(_ n: Int, _ r: Result<String?, Error>) {
    guard n == turn, let c = waiting else { return }
    waiting = nil
    session = nil
    c.resume(with: r)
  }

  private final class Anchor: NSObject, ASWebAuthenticationPresentationContextProviding {
    func presentationAnchor(for session: ASWebAuthenticationSession) -> ASPresentationAnchor {
      #if os(iOS)
      let scenes = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }
      return scenes.flatMap(\.windows).first { $0.isKeyWindow } ?? ASPresentationAnchor()
      #else
      return NSApplication.shared.keyWindow ?? ASPresentationAnchor()
      #endif
    }
  }
}

import UserNotifications

/// App 自己发的通知。点开后把 route 交给 Dart；App 是被点开通知启动的，先留着等 Dart 来取。
@MainActor
final class PnNotes: NSObject, UNUserNotificationCenterDelegate {
  private var launchRoute: String?

  /// 必须在启动完成前设好代理，不然点通知启动的那一次收不到。
  func start() { UNUserNotificationCenter.current().delegate = self }

  func show(_ a: [String: Any]) async throws {
    let center = UNUserNotificationCenter.current()
    let state = await center.notificationSettings().authorizationStatus
    guard state != .denied, state != .notDetermined else { return }
    let c = UNMutableNotificationContent()
    c.title = a["title"] as? String ?? ""
    c.body = a["body"] as? String ?? ""
    let kind = a["kind"] as? String ?? "system"
    c.threadIdentifier = kind
    if kind != "system" { c.sound = .default }
    // 要用户点一下才能继续的（入会、付款），专注模式下也要能出来。
    // 账号没开「时效性通知」能力时，系统按普通通知处理，不会报错。
    if kind == "confirm" { c.interruptionLevel = .timeSensitive }
    if let r = a["route"] as? String { c.userInfo = ["route": r] }
    try await center.add(UNNotificationRequest(identifier: a["id"] as? String ?? UUID().uuidString, content: c, trigger: nil))
  }

  func cancel(_ id: String) {
    let center = UNUserNotificationCenter.current()
    center.removePendingNotificationRequests(withIdentifiers: [id])
    center.removeDeliveredNotifications(withIdentifiers: [id])
  }

  func takeLaunchRoute() -> String? {
    defer { launchRoute = nil }
    return launchRoute
  }

  nonisolated func userNotificationCenter(
    _ center: UNUserNotificationCenter, willPresent notification: UNNotification
  ) async -> UNNotificationPresentationOptions { [.banner, .list, .sound] }

  nonisolated func userNotificationCenter(
    _ center: UNUserNotificationCenter, didReceive response: UNNotificationResponse
  ) async {
    guard response.actionIdentifier == UNNotificationDefaultActionIdentifier,
      let route = response.notification.request.content.userInfo["route"] as? String
    else { return }
    await MainActor.run {
      if !PnNative.shared.emit("note.tap", ["route": route]) { launchRoute = route }
    }
  }
}

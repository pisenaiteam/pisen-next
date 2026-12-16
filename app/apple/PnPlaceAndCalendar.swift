import CoreLocation
import EventKit

/// 取一次位置就停，不在后台跟踪。
@MainActor
final class PnLocation: NSObject, CLLocationManagerDelegate {
  private let manager = CLLocationManager()
  private var done: CheckedContinuation<CLLocation?, Never>?
  private static var running: PnLocation?

  /// 超时、拿不到都返回 nil。
  static func once(ms: Int) async throws -> [String: Any]? {
    running?.finish(nil)
    let one = PnLocation()
    running = one
    let timer = Task {
      try? await Task.sleep(for: .milliseconds(ms))
      if !Task.isCancelled { one.finish(nil) }
    }
    let l = await one.start()
    timer.cancel()
    if running === one { running = nil }
    guard let l else { return nil }
    return ["lat": l.coordinate.latitude, "lng": l.coordinate.longitude, "acc": l.horizontalAccuracy]
  }

  private func start() async -> CLLocation? {
    // 一分钟内刚取过的直接用，打车和算路会连着问好几次。
    if let l = manager.location, -l.timestamp.timeIntervalSinceNow < 60, l.horizontalAccuracy < 200 { return l }
    return await withCheckedContinuation { c in
      done = c
      manager.delegate = self
      manager.desiredAccuracy = kCLLocationAccuracyHundredMeters
      manager.requestLocation()
    }
  }

  private func finish(_ l: CLLocation?) {
    done?.resume(returning: l)
    done = nil
  }

  nonisolated func locationManager(_ manager: CLLocationManager, didUpdateLocations locations: [CLLocation]) {
    let l = locations.last
    Task { @MainActor in finish(l) }
  }

  nonisolated func locationManager(_ manager: CLLocationManager, didFailWithError error: Error) {
    Task { @MainActor in finish(nil) }
  }
}

/// 只读日程，不写。
enum PnCalendar {
  private static let store = EKEventStore()

  static func list(from: Int, to: Int) async throws -> [[String: Any]] {
    guard EKEventStore.authorizationStatus(for: .event) == .fullAccess else { throw PnFail("denied", "calendar") }
    // 查询是同步的，日历多的手机上会卡主线程。
    return await Task.detached(priority: .userInitiated) {
      let p = store.predicateForEvents(
        withStart: Date(timeIntervalSince1970: Double(from) / 1000),
        end: Date(timeIntervalSince1970: Double(to) / 1000),
        calendars: nil)
      return store.events(matching: p).map(map)
    }.value
  }

  private static func map(_ e: EKEvent) -> [String: Any] {
    func ms(_ d: Date) -> Int { Int(d.timeIntervalSince1970 * 1000) }
    var m: [String: Any] = [
      // 重复日程每一次的编号都一样，加上开始时间才分得开。
      "id": "\(e.calendarItemIdentifier)@\(ms(e.startDate))",
      "title": e.title ?? "",
      "start": ms(e.startDate),
      "end": ms(e.endDate),
      "allDay": e.isAllDay,
      "people": e.attendees?.count ?? 0,
      "cancelled": e.status == .canceled,
    ]
    m["place"] = e.location
    m["organizer"] = e.organizer?.name
    m["url"] = e.url?.absoluteString
    m["notes"] = e.notes
    switch e.attendees?.first(where: { $0.isCurrentUser })?.participantStatus {
    case .accepted: m["reply"] = "accepted"
    case .declined: m["reply"] = "declined"
    case .tentative: m["reply"] = "tentative"
    default: break
    }
    return m
  }
}

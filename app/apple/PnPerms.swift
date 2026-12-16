// 系统权限。只在 request 里弹框；status 永远不弹。

import AVFoundation
import CoreBluetooth
import CoreLocation
import EventKit
import UserNotifications

enum PnPermState: String { case granted, ask, blocked, none }

@MainActor
final class PnPerms {
  private var bluetooth: BluetoothAsker?
  private var location: LocationAsker?

  func status(_ name: String) async -> PnPermState {
    switch name {
    case "bluetooth":
      // 这个静态属性不会弹框；建 CBCentralManager 才会。
      switch CBManager.authorization {
      case .allowedAlways: return .granted
      case .notDetermined: return .ask
      default: return .blocked
      }
    case "notifications":
      switch await UNUserNotificationCenter.current().notificationSettings().authorizationStatus {
      case .notDetermined: return .ask
      case .denied: return .blocked
      default: return .granted
      }
    case "location":
      switch CLLocationManager().authorizationStatus {
      case .notDetermined: return .ask
      case .denied, .restricted: return .blocked
      default: return .granted
      }
    case "calendar":
      switch EKEventStore.authorizationStatus(for: .event) {
      case .fullAccess: return .granted
      // 只给了「仅添加」时，再申请完整访问系统还会弹一次。
      case .notDetermined, .writeOnly: return .ask
      default: return .blocked
      }
    case "camera":
      switch AVCaptureDevice.authorizationStatus(for: .video) {
      case .authorized: return .granted
      case .notDetermined: return .ask
      default: return .blocked
      }
    default: return .none
    }
  }

  func request(_ name: String) async -> PnPermState {
    guard await status(name) == .ask else { return await status(name) }
    switch name {
    case "bluetooth":
      let asker = BluetoothAsker()
      bluetooth = asker
      await asker.ask()
      bluetooth = nil
    case "notifications":
      _ = try? await UNUserNotificationCenter.current().requestAuthorization(options: [.alert, .sound, .badge])
    case "location":
      let asker = LocationAsker()
      location = asker
      await asker.ask()
      location = nil
    case "calendar":
      _ = try? await EKEventStore().requestFullAccessToEvents()
    case "camera":
      _ = await AVCaptureDevice.requestAccess(for: .video)
    default: break
    }
    return await status(name)
  }
}

/// 建一个蓝牙管理器系统就会弹框，用户选完会报状态。
private final class BluetoothAsker: NSObject, CBCentralManagerDelegate {
  private var manager: CBCentralManager?
  private var done: CheckedContinuation<Void, Never>?

  func ask() async {
    await withCheckedContinuation { c in
      done = c
      manager = CBCentralManager(delegate: self, queue: .main, options: [CBCentralManagerOptionShowPowerAlertKey: false])
    }
  }

  func centralManagerDidUpdateState(_ central: CBCentralManager) {
    if CBManager.authorization == .notDetermined { return }
    done?.resume()
    done = nil
  }
}

private final class LocationAsker: NSObject, CLLocationManagerDelegate {
  private let manager = CLLocationManager()
  private var done: CheckedContinuation<Void, Never>?

  func ask() async {
    await withCheckedContinuation { c in
      done = c
      manager.delegate = self
      manager.requestWhenInUseAuthorization()
    }
  }

  func locationManagerDidChangeAuthorization(_ manager: CLLocationManager) {
    if manager.authorizationStatus == .notDetermined { return }
    done?.resume()
    done = nil
  }
}

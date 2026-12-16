// 长期密钥只存钥匙串。级别是「首次解锁后可用、仅本机」：
// 锁屏时被蓝牙叫醒也读得到；不进 iCloud 钥匙串，也不会随备份换到别的手机。

import Foundation
import Security

enum PnVault {
  private static let service = (Bundle.main.bundleIdentifier ?? "com.pisen.next") + ".vault"

  #if os(macOS)
  /// 新式钥匙串要有开发者签名；没签名的开发版改用登录钥匙串，一样是加密的。
  /// 先删一条不存在的来试：没签名时写和删会报 errSecMissingEntitlement，读却说「没有这一条」，
  /// 不能等读的时候再判断。
  private static let modern: Bool = SecItemDelete(
    [
      kSecClass: kSecClassGenericPassword, kSecAttrService: service, kSecAttrAccount: "probe",
      kSecUseDataProtectionKeychain: true,
    ] as CFDictionary) != errSecMissingEntitlement
  #endif

  private static func item(_ key: String, _ more: [CFString: Any] = [:]) -> CFDictionary {
    var q: [CFString: Any] = [
      kSecClass: kSecClassGenericPassword,
      kSecAttrService: service,
      kSecAttrAccount: key,
    ]
    #if os(macOS)
    if modern { q[kSecUseDataProtectionKeychain] = true }
    #endif
    return q.merging(more) { $1 } as CFDictionary
  }

  static func read(_ key: String) throws -> String? {
    var out: CFTypeRef?
    let s = SecItemCopyMatching(item(key, [kSecReturnData: true, kSecMatchLimit: kSecMatchLimitOne]), &out)
    if s == errSecItemNotFound { return nil }
    try check(s)
    guard let d = out as? Data else { return nil }
    return String(decoding: d, as: UTF8.self)
  }

  static func write(_ key: String, _ value: String) throws {
    let data: [CFString: Any] = [
      kSecValueData: Data(value.utf8),
      kSecAttrAccessible: kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly,
    ]
    let s = SecItemUpdate(item(key), data as CFDictionary)
    try check(s == errSecItemNotFound ? SecItemAdd(item(key, data), nil) : s)
  }

  static func delete(_ key: String) throws {
    let s = SecItemDelete(item(key))
    if s != errSecItemNotFound { try check(s) }
  }

  private static func check(_ s: OSStatus) throws {
    if s == errSecSuccess { return }
    // 手机重启后还没解锁过。
    throw PnFail(s == errSecInteractionNotAllowed ? "locked" : "failed", "keychain \(s)")
  }
}

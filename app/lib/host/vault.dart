import 'package:pn_services/pn_services.dart' show SecretVault;

import 'native.dart';

/// 长期密钥只存这里。苹果是钥匙串（首次解锁后可用、仅本机、不进 iCloud 和备份），
/// 安卓是系统密钥库里的 AES 钥匙加密后存 App 私有目录。
///
/// 没有「存不进去就先写普通设置」这条路：系统说不行就抛 [HostError]，由界面告诉用户。
class NativeVault implements SecretVault {
  NativeVault(this._native);
  final Native _native;

  @override
  Future<String?> read(String key) => _native.call<String>('vault.read', {'k': key});

  @override
  Future<void> write(String key, String value) => _native.call<void>('vault.write', {'k': key, 'v': value});

  @override
  Future<void> delete(String key) => _native.call<void>('vault.delete', {'k': key});
}

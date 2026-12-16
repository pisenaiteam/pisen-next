package com.pisen.next

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import java.security.KeyStore
import javax.crypto.AEADBadTagException
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/**
 * 长期密钥用系统密钥库里的 AES-256-GCM 钥匙加密后再存。钥匙出不了密钥库，
 * 换手机、恢复备份后解不开，等于没存过，让用户重新填。任何一步失败都报错，绝不退回明文。
 */
object PnVault {
    private const val ALIAS = "pisen.next.vault"
    private val prefs get() = PnNative.app.getSharedPreferences("vault", Context.MODE_PRIVATE)
    private val store by lazy { KeyStore.getInstance("AndroidKeyStore").apply { load(null) } }

    private fun key(): SecretKey? = store.getKey(ALIAS, null) as SecretKey?

    private fun newKey(): SecretKey = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore").run {
        init(
            KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build(),
        )
        generateKey()
    }

    private fun cipher() = Cipher.getInstance("AES/GCM/NoPadding")

    fun read(name: String): String? {
        val saved = prefs.getString(name, null) ?: return null
        val raw = Base64.decode(saved, Base64.NO_WRAP)
        val key = key() ?: return null
        return try {
            val plain = cipher().run {
                init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, raw, 0, IV))
                // 名字也算进校验：密文挪到别的名字下面就解不开。
                updateAAD(name.toByteArray())
                doFinal(raw, IV, raw.size - IV)
            }
            String(plain)
        } catch (_: AEADBadTagException) {
            // 只有这一种说明密文和钥匙对不上；别的错可能是密钥库一时忙，要报出去，不能当成没存过。
            null
        }
    }

    fun write(name: String, value: String) {
        val c = cipher().apply {
            init(Cipher.ENCRYPT_MODE, key() ?: newKey())
            updateAAD(name.toByteArray())
        }
        val raw = c.iv + c.doFinal(value.toByteArray())
        val ok = prefs.edit().putString(name, Base64.encodeToString(raw, Base64.NO_WRAP)).commit()
        if (!ok) throw PnFail("failed", "vault commit")
    }

    fun delete(name: String) {
        if (!prefs.edit().remove(name).commit()) throw PnFail("failed", "vault commit")
    }

    private const val IV = 12
}

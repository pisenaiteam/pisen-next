package com.pisen.next

import android.app.Activity
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings

/** 打开别的 App 和系统设置。 */
object PnOpen {
    private val app get() = PnNative.app

    /** 没有界面时系统会悄悄拦掉、也不报错，所以直接说没打开。 */
    fun start(intent: Intent): Boolean {
        val ui = MainActivity.visible ?: return false
        return try {
            ui.startActivity(intent)
            true
        } catch (_: ActivityNotFoundException) {
            false
        } catch (_: SecurityException) {
            false
        }
    }

    /** [appOnly]：网页链接只在装了对应 App 时打开，不落到浏览器（调用方另有网页兜底）。 */
    fun url(url: String, appOnly: Boolean): Boolean {
        val uri = Uri.parse(url)
        if (uri.scheme == "tel") return dial(uri.schemeSpecificPart)
        // 安卓规定写邮件用 SENDTO。用 VIEW 的话，只认 SENDTO 的邮箱会被当成没装。
        if (uri.scheme == "mailto") return start(Intent(Intent.ACTION_SENDTO, uri))
        val i = Intent(Intent.ACTION_VIEW, uri).addCategory(Intent.CATEGORY_BROWSABLE).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        if (appOnly && uri.scheme in setOf("http", "https")) {
            // 安卓 11 才有「不要浏览器」这个选项，更早的系统分不出来，直接走网页兜底。
            if (Build.VERSION.SDK_INT < 30) return false
            i.addFlags(Intent.FLAG_ACTIVITY_REQUIRE_NON_BROWSER)
        }
        return start(i)
    }

    /** 只打开拨号盘并填好号码，不拨出。 */
    fun dial(number: String) = canDial() && start(Intent(Intent.ACTION_DIAL, Uri.fromParts("tel", number, null)))

    fun canDial() = app.packageManager.hasSystemFeature(PackageManager.FEATURE_TELEPHONY)

    fun settings(perm: String) {
        val i = if (perm == "notifications") {
            Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(Settings.EXTRA_APP_PACKAGE, app.packageName)
        } else {
            Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:${app.packageName}"))
        }
        start(i)
    }

    fun bluetooth() {
        start(Intent(Settings.ACTION_BLUETOOTH_SETTINGS))
    }
}

/** 网页授权（钉钉、途牛）：用浏览器弹层打开登录页，等 `pisennext://` 回跳。 */
object PnAuth {
    private var done: ((Any?) -> Unit)? = null

    fun start(url: String, done: (Any?) -> Unit) {
        finish(null)
        // 带上这个字段，支持的浏览器会用「弹层」样式打开，看完能直接关回来；不支持的就当普通网页打开。
        val sheet = Bundle().apply { putBinder("android.support.customtabs.extra.SESSION", null) }
        val i = Intent(Intent.ACTION_VIEW, Uri.parse(url)).putExtras(sheet)
        if (!PnOpen.start(i)) throw PnFail("failed", "no browser")
        this.done = done
    }

    /** 界面回来了。有回跳的话已经先到了；还在等，就是用户自己把网页关掉了。 */
    fun resumed() = finish(null)

    fun finish(url: String?) {
        done?.also { done = null }?.invoke(url)
    }
}

/**
 * 接 `pisennext://` 回跳。单独一个页面，是为了回来时能把盖在上面的浏览器弹层一起清掉：
 * 它收到地址后把主界面拉到最前，自己马上退出。
 */
class AuthBackActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        PnAuth.finish(intent.dataString)
        startActivity(
            Intent(this, MainActivity::class.java)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP),
        )
        finish()
    }
}

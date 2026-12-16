package com.pisen.next

import android.annotation.SuppressLint
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.Uri
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import android.provider.Settings

/**
 * 常驻服务，类型是「已连接的设备」。它自己什么也不干，只让系统知道我们正连着一台设备、别把进程停掉；
 * 连接、重连都在 Dart 里。
 */
class ClipService : Service() {
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val note = PnNotes.build("system", PnBackground.text, "在后台等背夹的按键、来电和录音。", null).setOngoing(true).build()
        try {
            startForeground(1, note, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE)
        } catch (_: RuntimeException) {
            // 系统停掉后又自动拉起来时，用户可能已经收回了蓝牙权限，或者系统这会儿不许从后台变成常驻。
            // 认了，等用户下次打开 App；不拦住的话每次拉起都会崩一次。
            stopSelf()
            return START_NOT_STICKY
        }
        running = true
        (application as PnApp).engine(byUser = false)
        // 内存紧张时被系统停掉，等有内存了再自动起来。
        return START_STICKY
    }

    override fun onDestroy() {
        running = false
        super.onDestroy()
    }

    companion object {
        var running = false
            private set
    }
}

/** 手机重启、App 升级后自己起来。「已连接的设备」这一类允许从开机广播启动。 */
class BootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != Intent.ACTION_BOOT_COMPLETED && intent.action != Intent.ACTION_MY_PACKAGE_REPLACED) return
        if (PnBackground.wanted) runCatching { PnBackground.launch() }
    }
}

object PnBackground {
    private val app get() = PnNative.app
    private val prefs get() = app.getSharedPreferences("background", Context.MODE_PRIVATE)

    /** 绑着背夹。重启后靠它决定要不要起来。 */
    val wanted get() = prefs.getBoolean("on", false)
    val text get() = prefs.getString("text", null) ?: "PISEN Next"

    fun start(text: String) {
        prefs.edit().putBoolean("on", true).putString("text", text).apply()
        launch()
    }

    fun launch() {
        // 没有蓝牙权限时系统不许起这一类服务，会直接让 App 崩掉。
        if (PnPerms.status("bluetooth") != "granted") throw PnFail("denied", "bluetooth")
        app.startForegroundService(Intent(app, ClipService::class.java))
    }

    fun stop() {
        prefs.edit().clear().apply()
        app.stopService(Intent(app, ClipService::class.java))
    }

    fun state() = mapOf(
        "running" to ClipService.running,
        "battery" to app.getSystemService(PowerManager::class.java).isIgnoringBatteryOptimizations(app.packageName),
        "maker" to Build.MANUFACTURER,
        "woken" to app.woken,
        "wanted" to wanted,
    )

    /** 系统的「允许忽略电池优化」框。谷歌商店只许少数类型的 App 弹它，「要和外设保持连接」在其中。 */
    @SuppressLint("BatteryLife")
    fun askBattery() {
        PnOpen.start(Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:${app.packageName}")))
    }
}

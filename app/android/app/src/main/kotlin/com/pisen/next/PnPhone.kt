package com.pisen.next

import android.app.AppOpsManager
import android.os.Build
import android.os.Process
import android.telecom.Call
import android.telecom.DisconnectCause
import android.telecom.InCallService
import android.telecom.TelecomManager
import android.telecom.VideoProfile

/**
 * 系统把通话交给我们的地方。只看状态、接、拒、挂，不碰声音，也不替换系统的通话界面
 * （清单里没有声明 IN_CALL_SERVICE_UI）。
 */
class ClipCallService : InCallService() {
    override fun onCallAdded(call: Call) {
        // 有来电时 App 可能没在跑，先把 Dart 叫起来，它会自己去连背夹。
        (application as PnApp).engine(byUser = false)
        PnPhone.add(call)
    }

    override fun onCallRemoved(call: Call) = PnPhone.remove(call)
}

object PnPhone {
    /** [told] 上一次报给 Dart 的样子，没变就不重复报。 */
    private class Line(val call: Call, var told: Map<String, Any?>? = null)

    private val lines = ArrayList<Line>()

    private val watcher = object : Call.Callback() {
        override fun onStateChanged(call: Call, state: Int) = report(call)

        /** 联系人名字常常比来电晚到一点。 */
        override fun onDetailsChanged(call: Call, details: Call.Details) = report(call)
    }

    /**
     * 系统放行了没有。这个权限只能由系统在建立关联时给，应用自己查不到「授予」，要查操作开关。
     * 名字是 AppOpsManager 里的隐藏常量，机器不认识时会抛异常，按没放行算。
     */
    fun allowed(): Boolean = Build.VERSION.SDK_INT >= 31 && runCatching {
        PnNative.app.getSystemService(AppOpsManager::class.java)
            .checkOpNoThrow("android:manage_ongoing_calls", Process.myUid(), PnNative.app.packageName) ==
            AppOpsManager.MODE_ALLOWED
    }.getOrDefault(false)

    fun caps(): Map<String, Boolean> {
        val ok = allowed()
        return mapOf("see" to ok, "answer" to ok, "reject" to ok, "sms" to ok, "hangup" to ok, "dial" to PnOpen.canDial())
    }

    fun add(call: Call) {
        lines += Line(call)
        call.registerCallback(watcher)
        report(call)
    }

    fun remove(call: Call) {
        call.unregisterCallback(watcher)
        val line = lines.find { it.call === call } ?: return
        lines -= line
        val told = line.told ?: return
        val missed = call.details.disconnectCause?.code == DisconnectCause.MISSED
        PnNative.emit("phone", told + mapOf("phase" to if (missed) "missed" else "ended", "at" to System.currentTimeMillis()))
    }

    /** 正在进行的通话。常常是来电把 App 叫起来的，Dart 跑起来时电话早就在响了，它一开始听就先来问一遍。 */
    fun now(): List<Map<String, Any?>> = lines.mapNotNull { describe(it.call) }

    private fun report(call: Call) {
        val line = lines.find { it.call === call } ?: return
        val now = describe(call) ?: return
        if (now == line.told) return
        line.told = now
        PnNative.emit("phone", now)
    }

    /** 正在拨出、正在挂断返回 null：背夹上没有对应的画面。 */
    private fun describe(call: Call): Map<String, Any?>? {
        val d = call.details
        val (phase, at) = when (state(call)) {
            Call.STATE_RINGING -> "ringing" to d.creationTimeMillis
            Call.STATE_ACTIVE, Call.STATE_HOLDING -> "active" to d.connectTimeMillis
            else -> return null
        }
        // 联系人名字要有读联系人的权限才有；没有就用运营商给的。
        val name = listOf(
            if (Build.VERSION.SDK_INT >= 30) d.contactDisplayName else null,
            d.callerDisplayName.takeIf { d.callerDisplayNamePresentation == TelecomManager.PRESENTATION_ALLOWED },
        ).find { !it.isNullOrBlank() }
        val number = d.handle?.schemeSpecificPart.takeIf { d.handlePresentation == TelecomManager.PRESENTATION_ALLOWED }
        return mapOf("phase" to phase, "number" to number, "name" to name, "at" to at)
    }

    /** 安卓 12 以前系统不会把通话交给我们，走不到这里。 */
    private fun state(c: Call) = if (Build.VERSION.SDK_INT >= 31) c.details.state else Call.STATE_NEW

    private fun ringing() = lines.find { state(it.call) == Call.STATE_RINGING }?.call

    fun answer(): Boolean {
        (ringing() ?: return false).answer(VideoProfile.STATE_AUDIO_ONLY)
        return true
    }

    fun reject(sms: String?): Boolean {
        (ringing() ?: return false).reject(!sms.isNullOrBlank(), sms)
        return true
    }

    fun hangup(): Boolean {
        val live = lines.findLast { state(it.call) !in setOf(Call.STATE_RINGING, Call.STATE_DISCONNECTED) } ?: return false
        live.call.disconnect()
        return true
    }
}

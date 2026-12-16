package com.pisen.next

import android.Manifest.permission as P
import android.annotation.SuppressLint
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.companion.AssociationRequest
import android.companion.BluetoothDeviceFilter
import android.companion.CompanionDeviceManager
import android.content.Context
import android.content.IntentSender
import android.content.pm.PackageManager.PERMISSION_GRANTED
import android.os.Build
import android.os.Handler
import android.os.Looper

/** 系统权限。只在 request 里弹框；status 永远不弹。 */
object PnPerms {
    private val app get() = PnNative.app
    private val asked get() = app.getSharedPreferences("perms", Context.MODE_PRIVATE)
    private val waiting = HashMap<Int, (Boolean) -> Unit>()
    private val main = Handler(Looper.getMainLooper())
    private var code = 100

    private fun of(name: String): Array<String>? = when (name) {
        "bluetooth" ->
            if (Build.VERSION.SDK_INT >= 31) arrayOf(P.BLUETOOTH_SCAN, P.BLUETOOTH_CONNECT)
            else arrayOf(P.ACCESS_FINE_LOCATION, P.ACCESS_COARSE_LOCATION)
        "notifications" -> if (Build.VERSION.SDK_INT >= 33) arrayOf(P.POST_NOTIFICATIONS) else emptyArray()
        "location" -> arrayOf(P.ACCESS_FINE_LOCATION, P.ACCESS_COARSE_LOCATION)
        "calendar" -> arrayOf(P.READ_CALENDAR)
        "camera" -> arrayOf(P.CAMERA)
        else -> null
    }

    private fun has(p: String) = app.checkSelfPermission(p) == PERMISSION_GRANTED

    fun status(name: String): String {
        if (name == "phone") return if (Build.VERSION.SDK_INT < 31) "none" else if (PnPhone.allowed()) "granted" else "ask"
        val need = of(name) ?: return "none"
        // 安卓 12 以前没有通知权限，只有系统里的总开关。
        if (need.isEmpty()) return if (PnNotes.enabled()) "granted" else "blocked"
        // 用户可以只给大致位置，也够用，所以定位只要有一项就算给了。
        if (if (name == "location") need.any(::has) else need.all(::has)) return "granted"
        // 系统不直接告诉我们「不会再弹了」：问过、又不让再解释，就是用户选了不再询问。
        val canAsk = MainActivity.visible?.let { a -> need.any(a::shouldShowRequestPermissionRationale) } ?: true
        return if (asked.getBoolean(name, false) && !canAsk) "blocked" else "ask"
    }

    fun request(name: String, done: (Any?) -> Unit) {
        val ui = MainActivity.visible
        if (status(name) != "ask" || ui == null) return done(status(name))
        val n = ++code
        if (name == "phone") {
            // 关联建好以后，系统放行通话权限要晚一点点，最多等 2 秒。
            waiting[n] = { ok -> settle(if (ok) 10 else 0, done) }
            link(ui, n)
        } else {
            waiting[n] = { done(status(name)) }
            asked.edit().putBoolean(name, true).apply()
            ui.requestPermissions(of(name)!!, n)
        }
    }

    /** 权限框或关联框有了结果，再去查一次真实状态。 */
    fun answered(code: Int, ok: Boolean) {
        waiting.remove(code)?.invoke(ok)
    }

    private fun settle(left: Int, done: (Any?) -> Unit) {
        if (left == 0 || status("phone") == "granted") done(status("phone"))
        else main.postDelayed({ settle(left - 1, done) }, 200)
    }

    /**
     * 来电能力：请系统把背夹登记成这个 App 的「手表类伴侣设备」，用户点同意后系统就放行
     * MANAGE_ONGOING_CALLS，并把通话交给 ClipCallService。
     * 出处：InCallService 文档「Access to InCallService for Wearable Devices」、AOSP「Companion device profiles」。
     */
    private fun link(ui: MainActivity, code: Int) {
        if (Build.VERSION.SDK_INT < 31) return answered(code, false)
        val address = clipAddress() ?: return answered(code, false)
        val request = AssociationRequest.Builder()
            // 按地址找、只找一台时，系统连已配对、已连接的设备一起查，背夹不用另外进配对模式。
            .addDeviceFilter(BluetoothDeviceFilter.Builder().setAddress(address).build())
            .setSingleDevice(true)
            .setDeviceProfile(AssociationRequest.DEVICE_PROFILE_WATCH)
            .build()
        val cdm = app.getSystemService(CompanionDeviceManager::class.java)
        val back = object : CompanionDeviceManager.Callback() {
            private fun ask(s: IntentSender) = ui.startIntentSenderForResult(s, code, null, 0, 0, 0)
            override fun onAssociationPending(intentSender: IntentSender) = ask(intentSender)

            /** 安卓 12 走这里。 */
            @Suppress("OVERRIDE_DEPRECATION")
            override fun onDeviceFound(intentSender: IntentSender) = ask(intentSender)
            override fun onFailure(error: CharSequence?) = answered(code, false)
        }
        if (Build.VERSION.SDK_INT >= 33) cdm.associate(request, app.mainExecutor, back)
        else cdm.associate(request, back, main)
    }

    /** 已连上或已配对的背夹。名字以「PISEN 」开头（docs/02 §1.1）。 */
    @SuppressLint("MissingPermission")
    private fun clipAddress(): String? {
        if (status("bluetooth") != "granted") return null
        val bt = app.getSystemService(BluetoothManager::class.java)
        val all = bt.getConnectedDevices(BluetoothProfile.GATT) + bt.adapter?.bondedDevices.orEmpty()
        return all.firstOrNull { it.name?.startsWith("PISEN ") == true }?.address
    }
}

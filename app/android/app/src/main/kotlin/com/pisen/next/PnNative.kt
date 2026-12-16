package com.pisen.next

import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import io.flutter.plugin.common.BinaryMessenger
import io.flutter.plugin.common.EventChannel
import io.flutter.plugin.common.MethodCall
import io.flutter.plugin.common.MethodChannel
import java.io.File
import java.util.concurrent.Executors

/** 失败原因。detail 会进日志，不许放密钥、号码、日程内容。 */
class PnFail(val code: String, val detail: String = "") : Exception("$code $detail")

/**
 * 安卓原生侧，对接 lib/host/native.dart。方法名是「能力.动作」，和 apple/PnNative.swift 一一对应；
 * 没有的能力回 notImplemented，Dart 侧会变成 unsupported。
 */
object PnNative : MethodChannel.MethodCallHandler, EventChannel.StreamHandler {
    lateinit var app: PnApp
    private val main = Handler(Looper.getMainLooper())

    /** 钥匙串和日历会卡几十毫秒到几秒，排队在后台做。 */
    private val io = Executors.newSingleThreadExecutor()
    private var sink: EventChannel.EventSink? = null

    fun attach(messenger: BinaryMessenger) {
        MethodChannel(messenger, "pisen_next/native").setMethodCallHandler(this)
        EventChannel(messenger, "pisen_next/events").setStreamHandler(this)
    }

    override fun onListen(arguments: Any?, events: EventChannel.EventSink) {
        sink = events
    }

    override fun onCancel(arguments: Any?) {
        sink = null
    }

    /** 返回 false = Dart 还没开始听，要的话自己留着。 */
    fun emit(type: String, body: Map<String, Any?>): Boolean {
        val s = sink ?: return false
        s.success(body + ("t" to type))
        return true
    }

    override fun onMethodCall(call: MethodCall, result: MethodChannel.Result) {
        // 结果必须在主线程回，而且只能回一次。
        val reply = { r: Result<Any?> ->
            r.fold(
                { if (it === NOT_HERE) result.notImplemented() else result.success(if (it === Unit) null else it) },
                { e ->
                    if (e is PnFail) result.error(e.code, e.detail, null)
                    else result.error("failed", e.javaClass.simpleName, null)
                },
            )
        }
        if (call.method.startsWith("vault.") || call.method == "cal.list") {
            io.execute {
                val r = runCatching { slow(call) }
                main.post { reply(r) }
            }
            return
        }
        val later = { r: Any? -> reply(Result.success(r)) }
        runCatching { run(call, later) }.fold({ if (it !== LATER) later(it) }, { reply(Result.failure(it)) })
    }

    private object NOT_HERE
    private object LATER

    private fun MethodCall.text(key: String): String = argument<String>(key) ?: throw PnFail("bad_args", key)

    private fun slow(c: MethodCall): Any? = when (c.method) {
        "vault.read" -> PnVault.read(c.text("k"))
        "vault.write" -> PnVault.write(c.text("k"), c.text("v"))
        "vault.delete" -> PnVault.delete(c.text("k"))
        "cal.list" -> PnCalendar.list(c.argument<Number>("from")!!.toLong(), c.argument<Number>("to")!!.toLong())
        else -> NOT_HERE
    }

    private fun run(c: MethodCall, later: (Any?) -> Unit): Any? {
        when (c.method) {
            "env" -> return env()

            "perm.status" -> return PnPerms.status(c.text("p"))
            "perm.request" -> PnPerms.request(c.text("p"), later)
            "perm.settings" -> return PnOpen.settings(c.text("p"))

            "loc.here" -> PnLocation.once(c.argument<Int>("ms") ?: 8000, later)

            "net.online" -> return online()
            "net.wifi" -> return wifiName()

            "note.show" -> return PnNotes.show(
                c.text("id"), c.text("kind"), c.text("title"), c.text("body"), c.argument<String>("route"),
            )
            "note.cancel" -> return PnNotes.cancel(c.text("id"))
            "note.launch" -> return PnNotes.takeLaunchRoute()

            "open.url" -> return PnOpen.url(c.text("url"), c.argument<Boolean>("app") ?: false)
            "open.bluetooth" -> return PnOpen.bluetooth()
            "open.auth" -> PnAuth.start(c.text("url"), later)

            "audio.play" -> return PnAudio.play(c.argument<ByteArray>("data") ?: throw PnFail("bad_args", "data"))
            "audio.stop" -> return PnAudio.stop()

            "phone.caps" -> return PnPhone.caps()
            "phone.now" -> return PnPhone.now()
            "phone.answer" -> return PnPhone.answer()
            "phone.reject" -> return PnPhone.reject(c.argument<String>("sms"))
            "phone.hangup" -> return PnPhone.hangup()
            "phone.dial" -> return PnOpen.dial(c.text("number"))

            "bg.state" -> return PnBackground.state()
            "bg.start" -> return PnBackground.start(c.text("text"))
            "bg.stop" -> return PnBackground.stop()
            "bg.battery" -> return PnBackground.askBattery()

            else -> return NOT_HERE
        }
        return LATER
    }

    private fun env(): Map<String, Any?> {
        val info = app.packageManager.getPackageInfo(app.packageName, 0)
        val maker = Build.MANUFACTURER.replaceFirstChar { it.uppercase() }
        return mapOf(
            "platform" to "android",
            "dataDir" to File(app.filesDir, "pisen").apply { mkdirs() }.path,
            "model" to if (Build.MODEL.startsWith(maker, ignoreCase = true)) Build.MODEL else "$maker ${Build.MODEL}",
            "os" to "Android ${Build.VERSION.RELEASE}",
            "version" to "${info.versionName} (${info.longVersionCode})",
            "bundle" to app.packageName,
            "woken" to app.woken,
        )
    }

    /** 不看系统的「已验证能上网」：国内有的网络访问不到验证地址，会一直误报没网。 */
    private fun online(): Boolean {
        val cm = app.getSystemService(ConnectivityManager::class.java)
        val c = cm.getNetworkCapabilities(cm.activeNetwork ?: return false) ?: return false
        return c.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) &&
            !c.hasCapability(NetworkCapabilities.NET_CAPABILITY_CAPTIVE_PORTAL)
    }

    /** 要定位权限，并且系统定位开着；缺一样就拿不到。 */
    private fun wifiName(): String? {
        // 官方说明：这个旧接口可以继续用，新接口只多了「主动隐去位置信息」。
        @Suppress("DEPRECATION")
        val raw = app.getSystemService(WifiManager::class.java).connectionInfo?.ssid ?: return null
        return raw.removeSurrounding("\"").takeUnless { it.isEmpty() || it == WifiManager.UNKNOWN_SSID }
    }
}

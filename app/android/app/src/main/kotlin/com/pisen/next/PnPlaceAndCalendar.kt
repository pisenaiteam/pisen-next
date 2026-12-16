package com.pisen.next

import android.Manifest.permission as P
import android.annotation.SuppressLint
import android.content.ContentUris
import android.content.pm.PackageManager.PERMISSION_GRANTED
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Handler
import android.os.Looper
import android.provider.CalendarContract.Attendees
import android.provider.CalendarContract.Events
import android.provider.CalendarContract.Instances
import java.util.TimeZone

/** 取一次位置就停，不在后台跟踪。 */
object PnLocation {
    private const val GOOD_ENOUGH = 200f
    private val main = Handler(Looper.getMainLooper())
    private var cancel: (() -> Unit)? = null

    /** 超时、拿不到都回 null。 */
    @SuppressLint("MissingPermission")
    fun once(ms: Int, done: (Any?) -> Unit) {
        if (PnPerms.status("location") != "granted") throw PnFail("denied", "location")
        cancel?.invoke()
        val lm = PnNative.app.getSystemService(LocationManager::class.java)
        // 不挑来源：国内手机的融合定位、网络定位、卫星定位各有缺失，一起问，谁先给出够用的就用谁。
        val from = lm.getProviders(true) - LocationManager.PASSIVE_PROVIDER
        // 系统定位关着，等也没用。
        if (from.isEmpty()) return done(null)
        val now = System.currentTimeMillis()
        // 一分钟内刚取过的直接用，打车和算路会连着问好几次。
        from.mapNotNull(lm::getLastKnownLocation).find { now - it.time < 60_000 && it.accuracy < GOOD_ENOUGH }
            ?.let { return done(map(it)) }

        var best: Location? = null
        var open = true
        lateinit var listener: LocationListener
        // 结果只能回一次：够用了、超时、被下一次顶掉，三条路都走这里。
        val finish = {
            if (open) {
                open = false
                lm.removeUpdates(listener)
                main.removeCallbacksAndMessages(listener)
                done(best?.let(::map))
            }
        }
        listener = object : LocationListener {
            override fun onLocationChanged(l: Location) {
                if (best.let { it == null || l.accuracy < it.accuracy }) best = l
                if (l.accuracy < GOOD_ENOUGH) finish()
            }

            // 安卓 10 上没有默认实现，用户这时关掉定位会崩。
            override fun onProviderEnabled(provider: String) = Unit
            override fun onProviderDisabled(provider: String) = Unit
        }
        cancel = finish
        main.postDelayed(finish, listener, ms.toLong())
        from.forEach { lm.requestLocationUpdates(it, 0, 0f, listener, Looper.getMainLooper()) }
    }

    private fun map(l: Location) = mapOf("lat" to l.latitude, "lng" to l.longitude, "acc" to l.accuracy.toDouble())
}

/** 只读日程，不写。 */
object PnCalendar {
    fun list(from: Long, to: Long): List<Map<String, Any?>> {
        val app = PnNative.app
        if (app.checkSelfPermission(P.READ_CALENDAR) != PERMISSION_GRANTED) throw PnFail("denied", "calendar")
        val uri = Instances.CONTENT_URI.buildUpon().also {
            ContentUris.appendId(it, from)
            ContentUris.appendId(it, to)
        }.build()
        val want = arrayOf(
            Instances.EVENT_ID, Instances.BEGIN, Instances.END, Events.ALL_DAY, Events.TITLE, Events.EVENT_LOCATION,
            Events.ORGANIZER, Events.DESCRIPTION, Events.STATUS, Events.SELF_ATTENDEE_STATUS,
        )
        val out = ArrayList<Map<String, Any?>>()
        val people = HashMap<Long, Int>()
        app.contentResolver.query(uri, want, "${Events.VISIBLE} = 1", null, "${Instances.BEGIN} ASC")?.use { c ->
            while (c.moveToNext()) {
                val event = c.getLong(0)
                val allDay = c.getInt(3) == 1
                out += mapOf(
                    // 重复日程每一次的编号都一样，加上开始时间才分得开。
                    "id" to "$event@${c.getLong(1)}",
                    "start" to local(c.getLong(1), allDay),
                    "end" to local(c.getLong(2), allDay),
                    "allDay" to allDay,
                    "title" to c.getString(4).orEmpty(),
                    "place" to c.getString(5),
                    "organizer" to c.getString(6),
                    "notes" to c.getString(7),
                    "cancelled" to (c.getInt(8) == Events.STATUS_CANCELED),
                    "reply" to when (c.getInt(9)) {
                        Attendees.ATTENDEE_STATUS_ACCEPTED -> "accepted"
                        Attendees.ATTENDEE_STATUS_DECLINED -> "declined"
                        Attendees.ATTENDEE_STATUS_TENTATIVE -> "tentative"
                        else -> "none"
                    },
                    "people" to people.getOrPut(event) { attendees(event) },
                )
            }
        }
        return out
    }

    /** 全天日程系统按 UTC 零点存，换成本地零点，和 iPhone 一致。 */
    private fun local(ms: Long, allDay: Boolean) = if (allDay) ms - TimeZone.getDefault().getOffset(ms) else ms

    private fun attendees(event: Long): Int = PnNative.app.contentResolver.query(
        Attendees.CONTENT_URI, arrayOf(Attendees._ID), "${Attendees.EVENT_ID} = ?", arrayOf("$event"), null,
    )?.use { it.count } ?: 0
}

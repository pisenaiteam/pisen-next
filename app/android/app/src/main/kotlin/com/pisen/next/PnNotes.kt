package com.pisen.next

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Intent

/** App 自己发的通知。点开后把 route 交给 Dart；Dart 还没起来就先留着等它来取。 */
object PnNotes {
    private const val ROUTE = "route"
    private val app get() = PnNative.app
    private val nm get() = app.getSystemService(NotificationManager::class.java)
    private var launchRoute: String? = null

    /** 渠道建好后重要程度就归用户管，改不了，所以按「打不打断人」分。 */
    private val channels = mapOf(
        "confirm" to ("等你点一下" to NotificationManager.IMPORTANCE_HIGH),
        "arrive" to ("到点和到达" to NotificationManager.IMPORTANCE_HIGH),
        "result" to ("办好了" to NotificationManager.IMPORTANCE_DEFAULT),
        "missed" to ("漏掉的" to NotificationManager.IMPORTANCE_DEFAULT),
        "system" to ("连接状态" to NotificationManager.IMPORTANCE_LOW),
    )

    fun enabled() = nm.areNotificationsEnabled()

    fun build(kind: String, title: String, body: String, route: String?): Notification.Builder {
        val (name, level) = channels[kind] ?: throw PnFail("bad_args", "kind")
        nm.createNotificationChannel(NotificationChannel(kind, name, level))
        val tap = Intent(app, MainActivity::class.java)
            .setAction(Intent.ACTION_VIEW)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP)
            .putExtra(ROUTE, route)
        return Notification.Builder(app, kind)
            .setSmallIcon(R.drawable.ic_note)
            .setContentTitle(title)
            .setContentText(body)
            .setStyle(Notification.BigTextStyle().bigText(body))
            .setContentIntent(
                PendingIntent.getActivity(
                    app, "$kind$title$route".hashCode(), tap,
                    PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
                ),
            )
    }

    fun show(id: String, kind: String, title: String, body: String, route: String?) {
        // 没给通知权限时系统会直接丢掉，不报错，和 iPhone 一样。
        nm.notify(id, 1, build(kind, title, body, route).setAutoCancel(true).build())
    }

    fun cancel(id: String) = nm.cancel(id, 1)

    fun opened(intent: Intent) {
        val route = intent.getStringExtra(ROUTE) ?: return
        intent.removeExtra(ROUTE)
        if (!PnNative.emit("note.tap", mapOf("route" to route))) launchRoute = route
    }

    fun takeLaunchRoute(): String? = launchRoute.also { launchRoute = null }
}

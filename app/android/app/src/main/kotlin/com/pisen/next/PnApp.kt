package com.pisen.next

import android.app.Application
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.embedding.engine.dart.DartExecutor

/**
 * 整个进程只有一个 Flutter 引擎，归它管，不归界面管：
 * 开机自启、系统把我们叫起来接电话时都没有界面，Dart 也必须跑着，才能和背夹说话。
 */
class PnApp : Application() {
    private var engine: FlutterEngine? = null

    /** 这次进程不是用户点开的。 */
    var woken = false
        private set

    override fun onCreate() {
        super.onCreate()
        PnNative.app = this
    }

    fun engine(byUser: Boolean): FlutterEngine = engine ?: run {
        woken = !byUser
        FlutterEngine(this).also {
            engine = it
            PnNative.attach(it.dartExecutor.binaryMessenger)
            it.platformViewsController.registry.registerViewFactory(PnScan.Factory.TYPE, PnScan.Factory)
            it.dartExecutor.executeDartEntrypoint(DartExecutor.DartEntrypoint.createDefault())
        }
    }
}

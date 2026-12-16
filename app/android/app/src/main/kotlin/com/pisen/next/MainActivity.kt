package com.pisen.next

import android.content.Context
import android.content.Intent
import android.os.Bundle
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine

class MainActivity : FlutterActivity() {
    override fun provideFlutterEngine(context: Context): FlutterEngine = (application as PnApp).engine(byUser = true)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // 从多任务里重新打开、旋转重建时，系统会把旧的 Intent 再给一次，不能当成又点了一次通知。
        val replay = savedInstanceState != null || intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY != 0
        if (!replay) PnNotes.opened(intent)
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        PnNotes.opened(intent)
    }

    override fun onStart() {
        super.onStart()
        visible = this
    }

    override fun onResume() {
        super.onResume()
        PnAuth.resumed()
    }

    override fun onStop() {
        if (visible === this) visible = null
        super.onStop()
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        PnPerms.answered(requestCode, true)
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        PnPerms.answered(requestCode, resultCode == RESULT_OK)
    }

    companion object {
        /** 用户正看着的界面。没有时系统不让打开任何页面，也弹不了权限框。 */
        var visible: MainActivity? = null
            private set
    }
}

package com.pisen.next

import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.MediaDataSource
import android.media.MediaPlayer
import android.os.Handler
import android.os.Looper

/** 放一段短音频：语音回复、录音回放。一次只放一段，新的顶掉旧的。 */
object PnAudio {
    private val main = Handler(Looper.getMainLooper())
    private val am get() = PnNative.app.getSystemService(AudioManager::class.java)
    private val how = AudioAttributes.Builder()
        .setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()

    /** 放的时候把别的声音压低，放完还回去。 */
    private val focus = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK).setAudioAttributes(how).build()
    private var player: MediaPlayer? = null

    private val tick = object : Runnable {
        override fun run() {
            report(player?.currentPosition ?: return)
            main.postDelayed(this, 200)
        }
    }

    fun play(data: ByteArray) {
        stop()
        val p = MediaPlayer()
        try {
            p.setAudioAttributes(how)
            p.setDataSource(Bytes(data))
            p.prepare()
        } catch (e: Exception) {
            p.release()
            throw PnFail("failed", "audio ${e.javaClass.simpleName}")
        }
        p.setOnCompletionListener {
            val total = it.duration
            stop()
            report(total)
        }
        am.requestAudioFocus(focus)
        p.start()
        player = p
        main.postDelayed(tick, 200)
    }

    fun stop() {
        main.removeCallbacks(tick)
        val p = player ?: return
        player = null
        p.release()
        am.abandonAudioFocusRequest(focus)
    }

    private fun report(ms: Int) {
        PnNative.emit("audio", mapOf("ms" to ms))
    }

    private class Bytes(private val b: ByteArray) : MediaDataSource() {
        override fun getSize() = b.size.toLong()
        override fun readAt(position: Long, buffer: ByteArray, offset: Int, size: Int): Int {
            if (position >= b.size) return -1
            val n = minOf(size, b.size - position.toInt())
            b.copyInto(buffer, offset, position.toInt(), position.toInt() + n)
            return n
        }

        override fun close() = Unit
    }
}

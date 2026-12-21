package com.anu.notify

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioManager
import android.media.Ringtone
import android.media.RingtoneManager
import android.os.Handler
import android.os.Looper
import android.os.VibrationEffect
import android.os.Vibrator
import android.view.KeyEvent
import android.os.Build

/** Things the ESP asks the phone to do (music buttons, find my phone). Works even if the app screen is closed. */
@Suppress("DEPRECATION")
object PhoneActions {
    private val main = Handler(Looper.getMainLooper())
    private var ring: Ringtone? = null
    private var savedVol = -1
    private var pendingCtx: Context? = null
    @Volatile var finding = false

    private val autoStop = Runnable { pendingCtx?.let { find(it, false) } }

    fun handle(c: Context, line: String) {
        val p = line.indexOf(':')
        val cmd = if (p < 0) line else line.substring(0, p)
        val v = if (p < 0) "" else line.substring(p + 1)
        if (cmd == "MUSIC") music(c, v.trim())
        else if (cmd == "FINDPHONE") find(c, v.trim() == "1")
    }

    fun music(c: Context, v: String) {
        val am = c.getSystemService(Context.AUDIO_SERVICE) as AudioManager
        if (v == "VOLUP") {
            am.adjustStreamVolume(AudioManager.STREAM_MUSIC, AudioManager.ADJUST_RAISE, AudioManager.FLAG_SHOW_UI)
            return
        }
        if (v == "VOLDOWN") {
            am.adjustStreamVolume(AudioManager.STREAM_MUSIC, AudioManager.ADJUST_LOWER, AudioManager.FLAG_SHOW_UI)
            return
        }
        val code = when (v) {
            "PLAYPAUSE" -> KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE
            "NEXT" -> KeyEvent.KEYCODE_MEDIA_NEXT
            "PREV" -> KeyEvent.KEYCODE_MEDIA_PREVIOUS
            else -> return
        }
        am.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_DOWN, code))
        am.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_UP, code))
    }

    fun find(c: Context, on: Boolean) {
        val ctx = c.applicationContext
        main.post {
            main.removeCallbacks(autoStop)
            val am = ctx.getSystemService(Context.AUDIO_SERVICE) as AudioManager
            if (on) {
                if (!finding) {
                    finding = true
                    pendingCtx = ctx
                    savedVol = am.getStreamVolume(AudioManager.STREAM_ALARM)
                    am.setStreamVolume(AudioManager.STREAM_ALARM, am.getStreamMaxVolume(AudioManager.STREAM_ALARM), 0)
                    val uri = RingtoneManager.getDefaultUri(RingtoneManager.TYPE_ALARM)
                        ?: RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE)
                    val r = RingtoneManager.getRingtone(ctx, uri)
                    if (r != null) {
                        r.setAudioAttributes(
                            AudioAttributes.Builder()
                                .setUsage(AudioAttributes.USAGE_ALARM)
                                .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                                .build()
                        )
                        if (Build.VERSION.SDK_INT >= 28) r.isLooping = true
                        r.play()
                        ring = r
                    }
                    val vib = ctx.getSystemService(Context.VIBRATOR_SERVICE) as Vibrator
                    vib.vibrate(VibrationEffect.createWaveform(longArrayOf(0, 500, 300), 0))
                }
                main.postDelayed(autoStop, 120000)
            } else if (finding) {
                finding = false
                ring?.stop()
                ring = null
                (ctx.getSystemService(Context.VIBRATOR_SERVICE) as Vibrator).cancel()
                if (savedVol >= 0) am.setStreamVolume(AudioManager.STREAM_ALARM, savedVol, 0)
            }
        }
    }
}

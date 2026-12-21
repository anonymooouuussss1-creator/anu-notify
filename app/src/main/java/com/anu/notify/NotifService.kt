package com.anu.notify

import android.app.Notification
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification

class NotifService : NotificationListenerService() {
    private var lastSig = ""
    private var lastAt = 0L
    private var lastPct = -1
    private var battOn = false

    private val battRx = object : BroadcastReceiver() {
        override fun onReceive(c: Context, i: Intent) {
            val lvl = i.getIntExtra(BatteryManager.EXTRA_LEVEL, -1)
            val scale = i.getIntExtra(BatteryManager.EXTRA_SCALE, 100)
            val st = i.getIntExtra(BatteryManager.EXTRA_STATUS, -1)
            if (lvl < 0 || scale <= 0) return
            val pct = lvl * 100 / scale
            val charging = st == BatteryManager.BATTERY_STATUS_CHARGING || st == BatteryManager.BATTERY_STATUS_FULL
            if (charging) { lastPct = -1; return }
            if (pct != lastPct) {
                lastPct = pct
                if (pct <= 50 && BleLink.connected) BleLink.send("PBATT:" + pct)
            }
        }
    }

    override fun onListenerConnected() {
        BleLink.connect(this)
        if (!battOn) {
            registerReceiver(battRx, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
            battOn = true
        }
    }

    override fun onListenerDisconnected() {
        if (battOn) {
            try { unregisterReceiver(battRx) } catch (_: Exception) {}
            battOn = false
        }
    }

    override fun onNotificationPosted(sbn: StatusBarNotification) {
        val label = Prefs.labelFor(this, sbn.packageName) ?: return
        val n = sbn.notification ?: return
        if ((n.flags and Notification.FLAG_GROUP_SUMMARY) != 0) return
        if ((n.flags and Notification.FLAG_ONGOING_EVENT) != 0) return

        val ex = n.extras
        val title = ex.getCharSequence(Notification.EXTRA_TITLE)?.toString() ?: ""
        val text = ex.getCharSequence(Notification.EXTRA_TEXT)?.toString() ?: ""
        if (text.startsWith("Checking for new messages")) return

        val body = if (title.isNotBlank() && text.isNotBlank()) "$title: $text" else (title + text)

        // same notification updated again within 3 seconds -> ignore
        val sig = label + body
        val now = System.currentTimeMillis()
        if (sig == lastSig && now - lastAt < 3000) return
        lastSig = sig
        lastAt = now

        if (!BleLink.connected) {
            BleLink.connect(this)
            return
        }
        BleLink.sendNotif(label, body)
    }
}

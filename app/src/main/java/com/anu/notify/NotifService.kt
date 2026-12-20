package com.anu.notify

import android.app.Notification
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification

class NotifService : NotificationListenerService() {
    private var lastSig = ""
    private var lastAt = 0L

    override fun onListenerConnected() {
        BleLink.connect(this)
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

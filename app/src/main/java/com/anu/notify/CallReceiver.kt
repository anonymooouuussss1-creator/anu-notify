package com.anu.notify

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.telephony.TelephonyManager

class CallReceiver : BroadcastReceiver() {
    override fun onReceive(c: Context, i: Intent) {
        if (i.action != TelephonyManager.ACTION_PHONE_STATE_CHANGED) return
        val st = i.getStringExtra(TelephonyManager.EXTRA_STATE)
        if (st == TelephonyManager.EXTRA_STATE_RINGING && Prefs.callAlert(c)) {
            BleLink.connect(c)
            BleLink.send("RING")
        }
    }
}

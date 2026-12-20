package com.anu.notify

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Typeface
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Switch
import android.widget.TextView
import android.widget.Toast

class MainActivity : Activity() {
    private lateinit var status: TextView
    private val h = Handler(Looper.getMainLooper())
    private val tick = object : Runnable {
        override fun run() {
            refresh()
            h.postDelayed(this, 1000)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val pad = (16 * resources.displayMetrics.density).toInt()
        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(pad, pad, pad, pad)
        }

        fun label(t: String, size: Float, bold: Boolean = false) = TextView(this).apply {
            text = t
            textSize = size
            if (bold) setTypeface(null, Typeface.BOLD)
            setPadding(0, pad / 2, 0, pad / 2)
        }

        fun button(t: String, onClick: () -> Unit) = Button(this).apply {
            text = t
            setOnClickListener { onClick() }
        }

        col.addView(label("Anu Notify", 26f, true))
        status = label("", 15f)
        col.addView(status)

        col.addView(button("1. Allow notification access") {
            startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))
        })
        col.addView(button("2. Connect to Anu Buddy") {
            askPerms()
            BleLink.connect(this)
        })
        col.addView(button("3. Send test message") {
            if (!BleLink.sendNotif("Anu", "Test works!"))
                Toast.makeText(this, "Not connected yet", Toast.LENGTH_SHORT).show()
        })
        col.addView(button("4. Keep running in background") {
            startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
        })

        col.addView(label("Show notifications from:", 18f, true))
        for (a in Prefs.APPS) {
            col.addView(Switch(this).apply {
                text = a.label
                isChecked = Prefs.enabled(this@MainActivity, a)
                setOnCheckedChangeListener { _, on -> Prefs.setEnabled(this@MainActivity, a, on) }
            })
        }
        col.addView(Switch(this).apply {
            text = "Incoming call alert"
            isChecked = Prefs.callAlert(this@MainActivity)
            setOnCheckedChangeListener { _, on -> Prefs.setCallAlert(this@MainActivity, on) }
        })

        setContentView(ScrollView(this).apply { addView(col) })
        askPerms()
    }

    private fun askPerms() {
        val need = mutableListOf<String>()
        if (Build.VERSION.SDK_INT >= 31) {
            need += Manifest.permission.BLUETOOTH_SCAN
            need += Manifest.permission.BLUETOOTH_CONNECT
        } else {
            need += Manifest.permission.ACCESS_FINE_LOCATION
        }
        need += Manifest.permission.READ_PHONE_STATE
        val missing = need.filter { checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }
        if (missing.isNotEmpty()) requestPermissions(missing.toTypedArray(), 1)
    }

    override fun onRequestPermissionsResult(code: Int, perms: Array<out String>, res: IntArray) {
        super.onRequestPermissionsResult(code, perms, res)
        BleLink.connect(this)
    }

    private fun listenerOn(): Boolean {
        val s = Settings.Secure.getString(contentResolver, "enabled_notification_listeners")
        return s != null && s.contains(packageName)
    }

    private fun refresh() {
        status.text = "Notification access: " + (if (listenerOn()) "ON" else "OFF") +
            "\nBluetooth: " + BleLink.status
    }

    override fun onResume() {
        super.onResume()
        BleLink.connect(this)
        h.post(tick)
    }

    override fun onPause() {
        super.onPause()
        h.removeCallbacks(tick)
    }
}

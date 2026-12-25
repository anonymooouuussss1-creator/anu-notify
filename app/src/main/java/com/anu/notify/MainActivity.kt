package com.anu.notify

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.view.View
import android.view.ViewGroup
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.net.Uri
import android.provider.OpenableColumns
import android.widget.FrameLayout
import android.window.OnBackInvokedCallback
import android.window.OnBackInvokedDispatcher
import android.webkit.JavascriptInterface
import android.webkit.WebResourceRequest
import android.webkit.WebView
import android.webkit.WebViewClient
import org.json.JSONArray
import org.json.JSONObject

class MainActivity : Activity() {
    private lateinit var web: WebView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val bg = Color.parseColor("#F6F3FF")
        web = WebView(this)
        val root = FrameLayout(this)
        root.setBackgroundColor(bg)
        root.addView(
            web,
            FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
        )
        setContentView(root)

        // Light status/navigation bar icons on our light background
        if (Build.VERSION.SDK_INT >= 30) {
            val ic = window.insetsController
            if (ic != null) {
                val m = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or
                    WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS
                ic.setSystemBarsAppearance(m, m)
            }
        } else {
            var flags = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR
            if (Build.VERSION.SDK_INT >= 26) flags = flags or View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR
            window.decorView.systemUiVisibility = flags
        }
        if (Build.VERSION.SDK_INT < 35) {
            window.statusBarColor = bg
            window.navigationBarColor = Color.WHITE
        } else {
            // Android 15+ always draws behind the system bars: keep our content clear of them
            root.setOnApplyWindowInsetsListener { v, insets ->
                val b = insets.getInsets(
                    WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout() or WindowInsets.Type.ime()
                )
                v.setPadding(b.left, b.top, b.right, b.bottom)
                WindowInsets.CONSUMED
            }
        }
        if (Build.VERSION.SDK_INT >= 33) {
            onBackInvokedDispatcher.registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                OnBackInvokedCallback { moveTaskToBack(true) }
            )
        }

        val s = web.settings
        s.javaScriptEnabled = true
        s.domStorageEnabled = true
        s.mediaPlaybackRequiresUserGesture = false
        s.textZoom = 100
        s.allowFileAccess = true
        s.allowContentAccess = false
        web.overScrollMode = View.OVER_SCROLL_NEVER
        web.setBackgroundColor(Color.parseColor("#F6F3FF"))
        web.addJavascriptInterface(Bridge(), "AnuNative")
        web.webViewClient = object : WebViewClient() {
            override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest): Boolean = true
        }
        web.loadUrl("file:///android_asset/index.html")

        BleLink.onOta = { msg, done ->
            if (done) window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            showOta(msg)
        }

        askPerms()
        BleLink.connect(this)
    }

    private fun showOta(msg: String) {
        js("window.__anuOta&&window.__anuOta(" + JSONObject.quote(msg) + ")")
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(code: Int, result: Int, data: Intent?) {
        super.onActivityResult(code, result, data)
        if (code != PICK_BIN || result != RESULT_OK) return
        val uri = data?.data ?: return
        try {
            val name = fileName(uri).lowercase()
            val bytes = contentResolver.openInputStream(uri)?.use { it.readBytes() }
            val wrong = !name.endsWith(".bin") || name.contains("bootloader") ||
                name.contains("partitions") || name.contains("merged")
            if (wrong || bytes == null || bytes.size < 200_000 || bytes.size > 0x1E0000 ||
                bytes[0] != 0xE9.toByte()
            ) {
                showOta("Wrong file. Choose the file ending in .ino.bin")
                return
            }
            window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            BleLink.startUpdate(bytes)
        } catch (_: Exception) {
            showOta("Could not read that file.")
        }
    }

    private fun fileName(uri: Uri): String {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
            if (it.moveToFirst()) return it.getString(0) ?: ""
        }
        return uri.lastPathSegment ?: ""
    }

    private fun js(code: String) {
        web.evaluateJavascript(code, null)
    }

    override fun onResume() {
        super.onResume()
        BleLink.onLine = { line ->
            js("window.__anuLine&&window.__anuLine(" + JSONObject.quote(line) + ")")
        }
        BleLink.onState = {
            js("window.__anuResume&&window.__anuResume()")
        }
        BleLink.connect(this)
        js("window.__anuResume&&window.__anuResume()")
    }

    override fun onPause() {
        super.onPause()
        BleLink.onLine = null
        BleLink.onState = null
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        moveTaskToBack(true)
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

    private val PICK_BIN = 42

    /** Functions the Anu web page can call. */
    inner class Bridge {
        @JavascriptInterface
        fun send(line: String): Boolean = BleLink.send(line)

        @JavascriptInterface
        fun connect() {
            runOnUiThread {
                askPerms()
                BleLink.connect(this@MainActivity, true)
            }
        }

        @JavascriptInterface
        fun disconnect() {
            runOnUiThread { BleLink.disconnect() }
        }

        @JavascriptInterface
        fun isConnected(): Boolean = BleLink.connected

        @JavascriptInterface
        fun statusText(): String = BleLink.status

        @JavascriptInterface
        fun notifAccessOn(): Boolean = listenerOn()

        @JavascriptInterface
        fun openNotifAccess() {
            runOnUiThread { startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)) }
        }

        @JavascriptInterface
        fun openBattery() {
            runOnUiThread { startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)) }
        }

        @JavascriptInterface
        fun getApps(): String {
            val arr = JSONArray()
            for (a in Prefs.APPS) {
                arr.put(JSONObject().put("label", a.label).put("on", Prefs.enabled(this@MainActivity, a)))
            }
            return arr.toString()
        }

        @JavascriptInterface
        fun setApp(label: String, on: Boolean) {
            val a = Prefs.APPS.firstOrNull { it.label == label }
            if (a != null) Prefs.setEnabled(this@MainActivity, a, on)
        }

        @JavascriptInterface
        fun findPhone(on: Boolean) {
            PhoneActions.find(applicationContext, on)
        }

        @JavascriptInterface
        fun pickFirmware() {
            runOnUiThread {
                if (BleLink.updating) return@runOnUiThread
                val i = Intent(Intent.ACTION_OPEN_DOCUMENT)
                i.addCategory(Intent.CATEGORY_OPENABLE)
                i.type = "*/*"
                startActivityForResult(i, PICK_BIN)
            }
        }

        @JavascriptInterface
        fun isFinding(): Boolean = PhoneActions.finding
    }
}

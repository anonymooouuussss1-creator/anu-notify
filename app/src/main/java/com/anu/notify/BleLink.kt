package com.anu.notify

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.*
import android.bluetooth.le.*
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import java.util.UUID

/** One Bluetooth link to the ESP32 "Anu Buddy" (Nordic UART, write only). */
@SuppressLint("MissingPermission")
object BleLink {
    private val SERVICE: UUID = UUID.fromString("6E400001-B5A3-F393-E0A9-E50E24DCCA9E")
    private val RX: UUID = UUID.fromString("6E400002-B5A3-F393-E0A9-E50E24DCCA9E")

    private val main = Handler(Looper.getMainLooper())
    private lateinit var app: Context
    private var gatt: BluetoothGatt? = null
    private var rx: BluetoothGattCharacteristic? = null
    private var scanning = false
    private var mtu = 23
    private val queue = kotlin.collections.ArrayDeque<ByteArray>()
    private var busy = false

    @Volatile var status = "Not connected"
    val connected: Boolean get() = rx != null

    private fun hasPerms(c: Context): Boolean {
        val need = if (Build.VERSION.SDK_INT >= 31)
            listOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        else listOf(Manifest.permission.ACCESS_FINE_LOCATION)
        return need.all { c.checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED }
    }

    fun connect(ctx: Context) {
        app = ctx.applicationContext
        if (gatt != null || scanning) return
        if (!hasPerms(app)) { status = "Bluetooth permission needed"; return }
        val adapter = (app.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
        if (adapter == null || !adapter.isEnabled) { status = "Turn Bluetooth on"; return }
        val scanner = adapter.bluetoothLeScanner ?: return
        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE)).build()
        val settings = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_BALANCED).build()
        scanning = true
        status = "Searching for Anu Buddy..."
        scanner.startScan(listOf(filter), settings, scanCb)
        main.postDelayed(scanTimeout, 15000)
    }

    private val scanTimeout = Runnable {
        stopScan()
        status = "Anu Buddy not found (is it on?)"
        main.postDelayed({ connect(app) }, 30000)
    }

    private fun stopScan() {
        main.removeCallbacks(scanTimeout)
        if (!scanning) return
        scanning = false
        try {
            (app.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager)
                .adapter.bluetoothLeScanner?.stopScan(scanCb)
        } catch (_: Exception) {}
    }

    private val scanCb = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            if (!scanning) return
            stopScan()
            status = "Connecting..."
            gatt = result.device.connectGatt(app, false, gattCb, BluetoothDevice.TRANSPORT_LE)
        }
        override fun onScanFailed(errorCode: Int) {
            scanning = false
            status = "Scan failed ($errorCode)"
        }
    }

    private val gattCb = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, st: Int, newState: Int) {
            if (newState == BluetoothProfile.STATE_CONNECTED) {
                gatt = g
                status = "Connected, setting up..."
                if (!g.requestMtu(185)) g.discoverServices()
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                g.close()
                gatt = null
                rx = null
                mtu = 23
                synchronized(queue) { queue.clear(); busy = false }
                status = "Disconnected"
                main.postDelayed({ connect(app) }, 4000)
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, m: Int, st: Int) {
            mtu = m
            g.discoverServices()
        }

        override fun onServicesDiscovered(g: BluetoothGatt, st: Int) {
            rx = g.getService(SERVICE)?.getCharacteristic(RX)
            status = if (rx != null) "Connected" else "Anu Buddy service not found"
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, st: Int) {
            synchronized(queue) { busy = false }
            pump()
        }
    }

    /** Keep only plain characters the OLED font can show. */
    fun clean(s: String, max: Int): String {
        val sb = StringBuilder()
        for (ch in s) {
            if (ch.code in 32..126 && ch != '|') sb.append(ch)
            else if (ch == '\n' || ch == '\t') sb.append(' ')
        }
        return sb.toString().trim().take(max)
    }

    fun sendNotif(label: String, text: String): Boolean {
        var t = clean(text, 48)
        if (t.isEmpty()) t = "New message"
        return send("NOTIF:" + clean(label, 12) + "|" + t)
    }

    fun send(line: String): Boolean {
        if (rx == null) return false
        val maxBytes = mtu - 3
        var b = (line + "\n").toByteArray(Charsets.US_ASCII)
        if (b.size > maxBytes) {
            b = b.copyOf(maxBytes)
            b[maxBytes - 1] = '\n'.code.toByte()
        }
        synchronized(queue) { queue.add(b) }
        pump()
        return true
    }

    private fun pump() {
        val g = gatt ?: return
        val c = rx ?: return
        val data: ByteArray = synchronized(queue) {
            if (busy || queue.isEmpty()) return
            busy = true
            queue.removeFirst()
        }
        val ok = if (Build.VERSION.SDK_INT >= 33) {
            g.writeCharacteristic(c, data, BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE) ==
                BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            run {
                c.writeType = BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
                c.value = data
                g.writeCharacteristic(c)
            }
        }
        if (!ok) synchronized(queue) { busy = false }
    }
}

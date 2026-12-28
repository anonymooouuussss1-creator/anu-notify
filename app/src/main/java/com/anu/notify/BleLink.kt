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

/** The one Bluetooth link to the ESP32 "Anu Buddy" (Nordic UART). */
@Suppress("DEPRECATION")
@SuppressLint("MissingPermission")
object BleLink {
    private val SERVICE: UUID = UUID.fromString("6E400001-B5A3-F393-E0A9-E50E24DCCA9E")
    private val RX: UUID = UUID.fromString("6E400002-B5A3-F393-E0A9-E50E24DCCA9E")
    private val TX: UUID = UUID.fromString("6E400003-B5A3-F393-E0A9-E50E24DCCA9E")
    private val CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

    private val main = Handler(Looper.getMainLooper())
    private lateinit var app: Context
    private var gatt: BluetoothGatt? = null
    private var rx: BluetoothGattCharacteristic? = null
    private var scanning = false
    private var manualOff = false
    private var mtu = 23
    private val queue = kotlin.collections.ArrayDeque<ByteArray>()
    private var busy = false
    private val rxBuf = StringBuilder()

    /** Lines sent by the ESP (called on the main thread). */
    var onLine: ((String) -> Unit)? = null
    /** Connection status changed (called on the main thread). */
    var onState: (() -> Unit)? = null

    @Volatile
    var status = "Not connected"
        private set
    val connected: Boolean get() = rx != null

    private fun updateStatus(s: String) {
        status = s
        main.post { onState?.invoke() }
    }

    private fun hasPerms(c: Context): Boolean {
        val need = if (Build.VERSION.SDK_INT >= 31)
            listOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        else listOf(Manifest.permission.ACCESS_FINE_LOCATION)
        return need.all { c.checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED }
    }

    // ---------- Firmware update (OTA) ----------
    @Volatile
    var updating = false
        private set
    /** Update progress text (called on the main thread). */
    var onOta: ((String, Boolean) -> Unit)? = null

    private var image = ByteArray(0)
    private var sent = 0
    private var chunk = 0
    private var ready = false       // Anu said OTA:READY
    private var inFlight = false    // one piece is being sent

    private val otaTimeout = Runnable { finishOta("Update stopped: no reply from Anu. Try again.") }

    private fun report(msg: String, done: Boolean) {
        main.post { onOta?.invoke(msg, done) }
    }

    private fun watch() {
        main.removeCallbacks(otaTimeout)
        main.postDelayed(otaTimeout, 20000)
    }

    private fun finishOta(msg: String) {
        if (!updating) return
        updating = false
        main.removeCallbacks(otaTimeout)
        gatt?.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_BALANCED)
        image = ByteArray(0)
        synchronized(queue) { queue.clear(); busy = false }
        report(msg, true)
    }

    fun startUpdate(data: ByteArray) {
        if (updating) return
        if (rx == null) { report("Connect to your Anu first.", true); return }
        image = data
        sent = 0
        ready = false
        inFlight = false
        updating = true
        gatt?.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)
        synchronized(queue) { queue.clear() }
        report("Starting...", false)
        watch()
        // let any message already being sent finish first
        main.postDelayed({ otaWrite(("OTABEGIN:" + image.size).toByteArray()) }, 700)
    }

    private fun otaWrite(data: ByteArray, tries: Int = 0) {
        if (!updating) return
        val g = gatt
        val c = rx
        if (g == null || c == null) { finishOta("Update failed: connection lost."); return }
        inFlight = true
        val ok = if (Build.VERSION.SDK_INT >= 33) {
            g.writeCharacteristic(c, data, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) ==
                BluetoothStatusCodes.SUCCESS
        } else {
            c.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
            c.value = data
            g.writeCharacteristic(c)
        }
        if (ok) return
        // Bluetooth is busy: send the same piece again a little later
        if (tries < 50) main.postDelayed({ otaWrite(data, tries + 1) }, 150)
        else finishOta("Update failed: could not send. Turn Bluetooth off and on.")
    }

    private fun sendChunk() {
        if (!updating || !ready || inFlight) return
        if (sent >= image.size) { report("Installing...", false); return }
        val end = minOf(sent + chunk, image.size)
        val part = image.copyOfRange(sent, end)
        sent = end
        otaWrite(part)
    }

    private fun otaWritten(st: Int) {
        if (!updating) return
        if (st != BluetoothGatt.GATT_SUCCESS) { finishOta("Update failed (error $st). Try again."); return }
        inFlight = false
        watch()
        if (ready) {
            report("Sending... ${(sent * 100L / image.size).toInt()}%", false)
            sendChunk()
        }
    }

    private fun percent(): Int = if (image.isEmpty()) 0 else (sent * 100L / image.size).toInt()

    private fun otaReply(line: String) {
        if (!updating) return
        watch()
        when {
            line == "OTA:READY" && sent == 0 -> {
                chunk = minOf(mtu - 3, 500)
                ready = true
                main.postDelayed({ sendChunk() }, 400)
            }
            line == "OTA:DONE" -> finishOta("Update complete. Anu is restarting.")
            line.startsWith("OTA:ERROR") -> finishOta(
                "Failed at ${percent()}%: " + line.removePrefix("OTA:ERROR").removePrefix(":").ifEmpty { "unknown error" })
            line.startsWith("ERR:OTABEGIN") -> finishOta("Anu has old code. Upload the new code by USB once.")
        }
    }

    fun connect(ctx: Context, force: Boolean = false) {
        app = ctx.applicationContext
        if (force) manualOff = false
        if (manualOff) return
        if (gatt != null || scanning) return
        if (!hasPerms(app)) { updateStatus("Bluetooth permission needed"); return }
        val adapter = (app.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
        if (adapter == null || !adapter.isEnabled) { updateStatus("Turn Bluetooth on"); return }
        val scanner = adapter.bluetoothLeScanner ?: return
        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE)).build()
        val settings = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_BALANCED).build()
        scanning = true
        updateStatus("Searching for Anu Buddy...")
        scanner.startScan(listOf(filter), settings, scanCb)
        main.postDelayed(scanTimeout, 15000)
    }

    fun disconnect() {
        manualOff = true
        stopScan()
        val g = gatt
        if (g != null) g.disconnect() else updateStatus("Disconnected")
    }

    private val scanTimeout = Runnable {
        stopScan()
        updateStatus("Anu Buddy not found (is it on?)")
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
            updateStatus("Connecting...")
            gatt = result.device.connectGatt(app, false, gattCb, BluetoothDevice.TRANSPORT_LE)
        }
        override fun onScanFailed(errorCode: Int) {
            scanning = false
            updateStatus("Scan failed ($errorCode)")
        }
    }

    private val gattCb = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, st: Int, newState: Int) {
            if (newState == BluetoothProfile.STATE_CONNECTED) {
                gatt = g
                updateStatus("Connecting...")
                if (!g.requestMtu(517)) g.discoverServices()
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                g.close()
                gatt = null
                rx = null
                mtu = 23
                rxBuf.setLength(0)
                if (updating) finishOta(if (sent >= image.size) "Connection closed while installing. Check if Anu restarted." else "Disconnected at ${percent()}%. Try again.")
                synchronized(queue) { queue.clear(); busy = false }
                updateStatus("Disconnected")
                if (!manualOff) main.postDelayed({ connect(app) }, 4000)
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, m: Int, st: Int) {
            mtu = m
            g.discoverServices()
        }

        override fun onServicesDiscovered(g: BluetoothGatt, st: Int) {
            val svc = g.getService(SERVICE)
            val r = svc?.getCharacteristic(RX)
            val t = svc?.getCharacteristic(TX)
            if (r == null) {
                updateStatus("Anu Buddy service not found")
                return
            }
            rx = r
            updateStatus("Connected")
            val d = t?.getDescriptor(CCCD)
            if (t != null && d != null) {
                g.setCharacteristicNotification(t, true)
                synchronized(queue) { busy = true }
                val ok = if (Build.VERSION.SDK_INT >= 33) {
                    g.writeDescriptor(d, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) == BluetoothStatusCodes.SUCCESS
                } else {
                    d.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                    g.writeDescriptor(d)
                }
                if (!ok) synchronized(queue) { busy = false }
            }
        }

        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, st: Int) {
            synchronized(queue) { busy = false }
            send("HELLO:" + phoneId())
            pump()
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, st: Int) {
            if (updating) {
                main.post { otaWritten(st) }
                return
            }
            synchronized(queue) { busy = false }
            pump()
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) {
            feed(value)
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
            if (Build.VERSION.SDK_INT < 33) {
                val v = c.value
                if (v != null) feed(v)
            }
        }
    }

    /** This phone's own ID, used for pairing with Anu. */
    private fun phoneId(): String {
        val p = app.getSharedPreferences("anu_pair", Context.MODE_PRIVATE)
        return p.getString("id", null) ?: UUID.randomUUID().toString().take(8).also {
            p.edit().putString("id", it).apply()
        }
    }

    private fun feed(b: ByteArray) {
        rxBuf.append(String(b, Charsets.UTF_8))
        while (true) {
            val i = rxBuf.indexOf("\n")
            if (i < 0) break
            val line = rxBuf.substring(0, i).trim()
            rxBuf.delete(0, i + 1)
            if (line.isNotEmpty()) handleLine(line)
        }
    }

    private fun handleLine(l: String) {
        if (l.startsWith("OTA:") || l.startsWith("ERR:OTABEGIN")) { main.post { otaReply(l) }; return }
        try { PhoneActions.handle(app, l) } catch (_: Exception) {}
        main.post { onLine?.invoke(l) }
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
        if (rx == null || updating) return false
        val maxBytes = mtu - 3
        var b = (line + "\n").toByteArray(Charsets.UTF_8)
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
        if (updating) return
        val data: ByteArray = synchronized(queue) {
            if (busy || queue.isEmpty()) return
            busy = true
            queue.removeFirst()
        }
        val ok = if (Build.VERSION.SDK_INT >= 33) {
            g.writeCharacteristic(c, data, BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE) ==
                BluetoothStatusCodes.SUCCESS
        } else {
            c.writeType = BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
            c.value = data
            g.writeCharacteristic(c)
        }
        if (!ok) synchronized(queue) { busy = false }
    }
}

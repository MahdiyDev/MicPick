package dev.micpick.transport

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothClass
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothSocket
import android.content.Context
import dev.micpick.protocol.Proto
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream

data class PairedDevice(val name: String, val address: String, val looksLikeComputer: Boolean)

/**
 * Bluetooth Classic RFCOMM client. The PC publishes an SDP record with [Proto.SERVICE_UUID];
 * Android resolves the RFCOMM channel through SDP on every connect.
 *
 * All methods require BLUETOOTH_CONNECT (API 31+); callers check it first.
 */
@SuppressLint("MissingPermission")
class RfcommConnector(private val adapter: BluetoothAdapter, private val device: BluetoothDevice) : Connector {
    @Volatile private var pending: BluetoothSocket? = null
    @Volatile private var cancelled = false

    override val targetName: String =
        try { device.name } catch (_: SecurityException) { null } ?: device.address

    override fun connect(): Link {
        cancelled = false
        if (!adapter.isEnabled) throw IOException("Bluetooth is off")
        // Note: do NOT call adapter.isDiscovering / cancelDiscovery() here. On Android 12+ they
        // require BLUETOOTH_SCAN, which this app deliberately does not request (no scanning), and
        // the resulting SecurityException crashed the app on Connect.

        val socket = device.createRfcommSocketToServiceRecord(Proto.SERVICE_UUID)
        pending = socket
        try {
            if (cancelled) throw IOException("cancelled")
            socket.connect()
        } catch (e: IOException) {
            try { socket.close() } catch (_: IOException) {}
            // Android caches the PC's SDP records from pairing time; refresh them so the next attempt
            // sees the MicPick service if the receiver was started after pairing.
            if (!cancelled) try { device.fetchUuidsWithSdp() } catch (_: SecurityException) {}
            throw IOException(if (cancelled) "cancelled" else "Could not reach MicPick on ${targetName}: ${e.message}", e)
        } finally {
            pending = null
        }
        return SocketLink(socket, targetName)
    }

    override fun cancel() {
        cancelled = true
        try { pending?.close() } catch (_: IOException) {}
    }

    private class SocketLink(private val s: BluetoothSocket, override val peerName: String) : Link {
        override val input: InputStream = s.inputStream
        override val output: OutputStream = s.outputStream
        override fun close() { try { s.close() } catch (_: IOException) {} }
    }

    companion object {
        fun adapter(context: Context): BluetoothAdapter? =
            (context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager?)?.adapter

        /** Bonded devices, computers first. Requires BLUETOOTH_CONNECT. */
        fun pairedDevices(context: Context): List<PairedDevice> {
            val a = adapter(context) ?: return emptyList()
            if (!a.isEnabled) return emptyList()
            return a.bondedDevices.orEmpty().map {
                PairedDevice(
                    name = it.name ?: it.address,
                    address = it.address,
                    looksLikeComputer = it.bluetoothClass?.majorDeviceClass == BluetoothClass.Device.Major.COMPUTER,
                )
            }.sortedWith(compareByDescending<PairedDevice> { it.looksLikeComputer }.thenBy { it.name.lowercase() })
        }

        fun forAddress(context: Context, address: String): RfcommConnector? {
            val a = adapter(context) ?: return null
            if (!BluetoothAdapter.checkBluetoothAddress(address)) return null
            return RfcommConnector(a, a.getRemoteDevice(address))
        }
    }
}

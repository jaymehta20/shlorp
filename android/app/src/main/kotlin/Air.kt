package app.shlorp

import android.annotation.SuppressLint
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothSocket
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.ParcelUuid
import java.nio.ByteBuffer
import java.util.UUID
import kotlinx.coroutines.channels.Channel

/** What fits through the air in a few seconds. Bigger copies wait for the Wi-Fi. */
const val MAX_AIR = 64 shl 10

private val shlorp = "shlorp2a".toByteArray()

/** What a computer calls itself over Bluetooth on this day, without the last two bytes. */
fun airName(id: ByteArray, day: Int) =
    shlorp + sha256(id, ByteBuffer.allocate(4).putInt(day).array()).copyOf(6)

private fun uuid(b: ByteArray) =
    ParcelUuid(ByteBuffer.wrap(b.copyOf(16)).run { UUID(getLong(), getLong()) })

/**
 * Looks for these computers until it has them all, or until it is stopped. The Bluetooth chip only
 * wakes us for a Shlorp.
 */
@SuppressLint("MissingPermission") // it is caught: anybody can take a permission back
suspend fun listenToAir(
    app: Context,
    wanted: MutableList<Device>,
    found: (Device, BluetoothSocket) -> Unit,
) {
    val radio =
        app.getSystemService(BluetoothManager::class.java)?.adapter?.bluetoothLeScanner ?: return
    val heard = Channel<ScanResult>(Channel.UNLIMITED)
    val ear =
        object : ScanCallback() {
            override fun onScanResult(type: Int, r: ScanResult) {
                heard.trySend(r)
            }

            override fun onScanFailed(code: Int) {
                heard.close()
            }
        }
    try {
        radio.startScan(
            listOf(
                ScanFilter.Builder()
                    .setServiceUuid(uuid(shlorp), uuid(ByteArray(8) { -1 }))
                    .build(),
            ),
            ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(),
            ear,
        )
        for (r in heard) {
            val today = (System.currentTimeMillis() / 86_400_000).toInt()
            for (u in r.scanRecord?.serviceUuids.orEmpty()) {
                val name =
                    ByteBuffer.allocate(16)
                        .putLong(u.uuid.mostSignificantBits)
                        .putLong(u.uuid.leastSignificantBits)
                val d =
                    wanted.firstOrNull { d ->
                        (today - 1..today + 1).any {
                            airName(d.id.unhex(), it).contentEquals(name.array().copyOf(14))
                        }
                    } ?: continue
                wanted -= d
                val door = name.getShort(14).toInt() and 0xffff
                found(d, r.device.createInsecureL2capChannel(door)) // we have our own encryption
                if (wanted.isEmpty()) return
            }
        }
    } catch (_: SecurityException) {} finally {
        runCatching { radio.stopScan(ear) }
    }
}

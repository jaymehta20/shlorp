package app.shlorp

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.net.Socket
import java.nio.ByteBuffer
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.Channel

const val MAC: Byte = 1
const val PHONE: Byte = 3

/** Another device of yours. */
class Device(
    val id: String,
    val key: ByteArray,
    val kind: Byte,
    name: String,
    var host: String,
    var port: Int,
    muted: Boolean = false,
) {
    var name by mutableStateOf(name)
    var near by mutableStateOf(false)
    /** Only over Bluetooth, so big copies have to wait. */
    var air by mutableStateOf(false)
    /** It said so: older versions hang up when they get a file. */
    var files by mutableStateOf(false)
    var several by mutableStateOf(false)
    var big by mutableStateOf(false)
    /** Our copies do not go there by themselves. Only this phone knows. */
    var muted by mutableStateOf(muted)
    /** It says it does not know this phone. */
    var forgotten by mutableStateOf(false)
    /** It says it is there now. Tried once, because anybody can say that. */
    internal var tip: String? = null
    internal val waiting = ArrayDeque<Parcel>()
    internal var session: Session? = null
    internal var job: Job? = null
    /** A call that has not got through yet. */
    internal var dialing: Socket? = null
    /** A call made while the session before it was still there. */
    internal var redial: Job? = null
    internal val nudge = Channel<Unit>(Channel.CONFLATED)

    /** Does its version know this kind of copy? */
    fun knows(clip: Clip) =
        if (clip.huge != null) big
        else clip.look != Clip.Look.File || if (clip.several) several else files

    /** Can this copy go there now? */
    fun takes(clip: Clip) = near && (!air || clip.huge == null && clip.size <= MAX_AIR) && knows(clip)
}

/**
 * Everything that has to survive a restart: who we are and who is ours. The same rules as Circle in
 * Device.swift.
 */
class Circle(var id: ByteArray = randomBytes(16), var key: Key = Key(), var port: Int = 0) {
    val devices = mutableStateListOf<Device>()
    val removed = mutableSetOf<String>()

    /** kind, port, identity key, name */
    fun hello(name: String) =
        byteArrayOf(PHONE) +
            port.two() +
            key.public +
            name.toByteArray().let { it.copyOf(minOf(it.size, 120)) }

    fun roster(): ByteArray {
        val out = java.io.ByteArrayOutputStream()
        for (d in devices) {
            out.write(byteArrayOf(1) + d.id.unhex() + d.kind + d.key + d.port.two())
            for (s in listOf(d.host, d.name)) s.toByteArray()
                .let { it.copyOf(minOf(it.size, 255)) }
                .let {
                    out.write(it.size)
                    out.write(it)
                }
        }
        for (id in removed) out.write(byteArrayOf(0) + id.unhex())
        return out.toByteArray()
    }

    class Change(val new: List<Device>, val gone: List<Device>, val me: Boolean)

    /** What another device knows. */
    fun merge(roster: ByteArray): Change {
        if (roster.size > MAX_ROSTER) throw BadMessage()
        val r = Reader(roster)
        val new = mutableListOf<Device>()
        val gone = mutableListOf<Device>()
        var me = false
        // all of it is read before anything changes, because the end can be damaged
        val entries = buildList { while (!r.done) add(r.entry()) }
        for ((id, d) in entries) {
            val known = devices.firstOrNull { it.id == id }
            if (id == this.id.hex()) me = me || d == null
            else if (d == null) {
                if (known != null || removed.size < MAX_REMOVED) removed += id
                if (known != null) {
                    gone += known
                    devices -= known
                    new -= known
                }
            } else if (
                known == null &&
                    d.kind in MAC..PHONE &&
                    id !in removed &&
                    removed.size < MAX_REMOVED &&
                    devices.size < 32
            ) {
                devices += d
                new += d
            }
        }
        return Change(new, gone, me)
    }

    /** Its id, and nothing else when it was removed. */
    private fun Reader.entry(): Pair<String, Device?> {
        val here = take(1)[0] != 0.toByte()
        val id = take(16).hex()
        if (!here) return id to null
        val kind = take(1)[0]
        val key = take(65)
        val port = take(2).port()
        val host = take(take(1)[0].toInt() and 255).decodeToString()
        val name = take(take(1)[0].toInt() and 255).tidy()
        return id to Device(id, key, kind, name, host, port)
    }
}

class Reader(private val data: ByteArray) {
    private var at = 0
    val done
        get() = at == data.size

    val rest
        get() = data.copyOfRange(at, data.size)

    fun take(n: Int): ByteArray {
        if (data.size - at < n) throw BadMessage()
        at += n
        return data.copyOfRange(at - n, at)
    }
}

class Hello(data: ByteArray) {
    private val r = Reader(data)
    val kind = r.take(1)[0].also { if (it !in MAC..PHONE) throw BadMessage() }
    val port = r.take(2).port()
    val key = r.take(65)
    val name = r.rest.tidy()
}

private fun Int.two() = ByteBuffer.allocate(2).putShort(toShort()).array()

private fun ByteArray.port() = ByteBuffer.wrap(this).short.toInt() and 0xFFFF

// it goes into notifications and logs: nothing that breaks a line or turns the writing around
private fun ByteArray.tidy(): String {
    val name =
        decodeToString()
            .dropLastWhile { it == '\uFFFD' } // cut in the middle of a letter
            .filterNot {
                it.isISOControl() ||
                    it in '\u2028'..'\u202E' ||
                    it in '\u2066'..'\u2069' ||
                    it == '\u200E' ||
                    it == '\u200F' ||
                    it == '\u061C'
            }
            .trim()
    val end = name.offsetByCodePoints(0, minOf(40, name.codePointCount(0, name.length)))
    return name.take(end).ifBlank { "Device" }
}

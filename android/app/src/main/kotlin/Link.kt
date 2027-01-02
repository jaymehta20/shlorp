package app.shlorp

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.net.wifi.WifiManager
import android.os.Build
import android.os.PowerManager
import android.provider.Settings
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.io.Closeable
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.ServerSocket
import java.net.Socket
import java.security.MessageDigest
import kotlin.coroutines.resume
import kotlinx.coroutines.*
import kotlinx.coroutines.Dispatchers.IO
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import org.json.JSONArray
import org.json.JSONObject

class Found(
    val id: String,
    val name: String,
    val kind: Byte,
    val host: String,
    val port: Int,
    val service: String,
)

sealed interface Pairing {
    data object Off : Pairing

    data object Looking : Pairing

    data class Asking(val name: String) : Pairing

    data class Code(val name: String, val code: String, val agreed: Boolean) : Pairing
}

/**
 * One clip on its way to one device. Sending something again is a new copy there, so it has its own
 * id.
 */
internal class Parcel(
    val clip: Clip,
    val id: String = randomBytes(16).hex(),
    val at: Long = System.currentTimeMillis(),
)

/** Up to this a clip counts as small, and goes before the larger ones. */
private const val SMALL = 256 shl 10

/** Small ones first, so a text does not wait behind photos, and of each the newest. */
internal fun Iterable<Parcel>.next(takes: (Clip) -> Boolean) = filter {
    takes(it.clip)
}
    .maxWithOrNull(compareBy({ it.clip.size <= SMALL }, { it.at }))

internal class Session(
    val wire: Wire,
    val channel: Secure,
    /** And it did not call us. */
    val weCalled: Boolean = false,
) {
    val out = Channel<() -> ByteArray>(Channel.UNLIMITED) // made only when it is its turn
    var sending: Parcel? = null

    fun post(kind: Byte, body: ByteArray = ByteArray(0)) {
        out.trySend { byteArrayOf(kind) + body }
    }
}

private class Refused : Exception()

/**
 * The phone's end: finds devices, pairs, stays connected and makes sure every copy arrives. Main
 * thread only; sockets run on IO.
 */
class Link(
    private val app: Context,
    private val scope: CoroutineScope,
    private val folder: File,
    private val arrived: (Clip) -> Unit,
    /** Waits for the next login code. False if nobody wants them. */
    private val awaitCode: () -> Boolean,
    moved: (Clip) -> Unit,
    ended: (Clip, Ended, List<File>) -> Unit,
    private val say: (String) -> Unit,
) {
    val carry = Carry(app, this, scope, moved, ended)

    // shortcut: secrets are only protected by Android's private storage, wrap them with a Keystore
    // key if they ever leave it
    private val store = app.getSharedPreferences("link", Context.MODE_PRIVATE)
    private var circle by mutableStateOf(load()) // the screen has to see it when we start clean
    val devices
        get() = circle.devices

    val found = mutableStateListOf<Found>()
    var pairing by mutableStateOf<Pairing>(Pairing.Off)
        private set

    /** The last one we asked: a firewall there may be in the way. */
    var unanswered by mutableStateOf<String?>(null)
        private set

    var wifi by mutableStateOf<Network?>(null)
        private set

    /** Android answers faster over Wi-Fi for the app that is on the screen, if it asks for that. */
    private val quick =
        app.getSystemService(WifiManager::class.java)
            .createWifiLock(WifiManager.WIFI_MODE_FULL_LOW_LATENCY, "shlorp")
            .apply { setReferenceCounted(false) }
    var visible = false
        set(on) {
            field = on
            if (on) quick.acquire() else quick.release()
        }

    /** The ones that get our copies by themselves. */
    val targets
        get() = devices.filter { !it.muted }

    var changed = {}
    val me
        get() = circle.id.hex()

    val port
        get() = circle.port

    /** On this Wi-Fi and not ours yet. */
    val new
        get() = found.filter { f -> devices.none { it.id == f.id } }

    private val name
        get() =
            Settings.Global.getString(app.contentResolver, Settings.Global.DEVICE_NAME)
                ?: Build.MODEL

    /** Copies that are here. One that comes again only gets its answer again. */
    internal val seen = ArrayDeque<String>()
    /** Done once `restore` saw the history. Until then nothing is taken in and no line is saved. */
    internal val restored = Job()
    private val saving = Mutex()
    /** The last one that could not be saved. It comes again, and once is enough to say so. */
    private var unsaved = ""
    private val strangers = ArrayDeque<Wire>()
    private var guesses = 0
    private var agree = {}
    private var asking: Pair<String, Job>? = null
    private var pairWire: Wire? = null

    init {
        val request =
            NetworkRequest.Builder()
                .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .build()
        app.getSystemService(ConnectivityManager::class.java)
            .registerNetworkCallback(
                request,
                object : ConnectivityManager.NetworkCallback() {
                    override fun onAvailable(network: Network) {
                        scope.launch {
                            wifi = network
                            looked = 0
                            announce()
                            nudge()
                        }
                    }

                    override fun onLost(network: Network) {
                        scope.launch {
                            if (wifi == network) {
                                wifi = null
                                announce()
                                found.clear()
                                devices.forEach { if (!it.air) it.session?.wire?.close() }
                            }
                        }
                    }
                },
            )
        scope.launch { listen() }
        devices.forEach(::keep)
    }

    private fun load() =
        store.getString("me", null)?.let { me ->
            Circle(store.getString("id2", "")!!.unhex(), Key.load(me), store.getInt("port", 0))
                .also { c ->
                    c.removed += store.getStringSet("removed", emptySet())!!
                    val all = JSONArray(store.getString("devices", "[]"))
                    for (i in 0 until all.length()) all.getJSONObject(i).run {
                        c.devices +=
                            Device(
                                getString("id"),
                                getString("key").unhex(),
                                getInt("kind").toByte(),
                                getString("name"),
                                getString("host"),
                                getInt("port"),
                                optBoolean("muted"),
                            )
                    }
                }
        }
            ?: Circle().also { c ->
                store
                    .edit()
                    .clear()
                    .putString("id2", c.id.hex())
                    .putString("me", c.key.save())
                    .apply()
            }

    private fun save() {
        val all = JSONArray()
        for (d in devices) all.put(
            JSONObject()
                .put("id", d.id)
                .put("key", d.key.hex())
                .put("kind", d.kind.toInt())
                .put("name", d.name)
                .put("host", d.host)
                .put("port", d.port)
                .put("muted", d.muted),
        )
        store
            .edit()
            .putString("id2", circle.id.hex())
            .putString("me", circle.key.save())
            .putInt("port", circle.port)
            .putStringSet("removed", circle.removed.toSet())
            .putString("devices", all.toString())
            .apply()
        changed()
    }

    // MARK: listening

    private suspend fun listen() {
        while (true) try {
            // the same port as last time, so the others find us again without searching
            withContext(IO) {
                    ServerSocket().apply {
                        reuseAddress = true
                        bind(InetSocketAddress(circle.port))
                    }
                }
                .use { server ->
                    if (circle.port != server.localPort) {
                        circle.port = server.localPort
                        save()
                    }
                    announce()
                    while (true) {
                        val socket = withContext(IO) { server.accept() }
                        scope.launch { answer(socket) }
                    }
                }
        } catch (_: java.io.IOException) {
            circle.port = 0
            delay(1000)
        }
    }

    private suspend fun answer(socket: Socket) {
        try {
            hold(socket) {
                val wire =
                    withContext(IO) {
                        socket.tcpNoDelay = true
                        socket.soTimeout = 5000
                        Wire(socket)
                    }
                // somebody who only holds connections open must not keep our own devices out
                strangers.removeAll { it.greeted || it.closed }
                if (strangers.size >= 16) strangers.removeFirst().close()
                strangers += wire
                launch {
                    delay(5000)
                    if (!wire.greeted) wire.close()
                }
                val hi = withContext(IO) { wire.read() }
                when {
                    hi[0].toInt() == 0x11 && hi.size == 17 ->
                        answerPair(wire, hi.copyOfRange(1, 17))
                    hi[0].toInt() == 0x12 && hi.size == 82 ->
                        answerSession(wire, hi.copyOfRange(1, 17), hi.copyOfRange(17, 82))
                    hi[0].toInt() == 0x13 && hi.size == 17 ->
                        devices
                            .firstOrNull { it.id == hi.copyOfRange(1, 17).hex() }
                            ?.let { d ->
                                d.tip = wire.host
                                ping(d) // it lost this one, and we did not notice
                                wake(d)
                            }
                    hi[0].toInt() == 0x14 && hi.size == 17 ->
                        carry.came(wire, hi.copyOfRange(1, 17).hex())
                }
            }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            log(e)
        } catch (_: OutOfMemoryError) {}
    }

    internal fun log(e: Exception) {
        if (BuildConfig.TRIAL) android.util.Log.w("shlorp-trial", e)
    }

    // MARK: staying connected

    /** A phone calls a computer. Between two phones, the lower id calls. */
    private fun weCall(d: Device) = d.kind != PHONE || circle.id.hex() < d.id

    /** Try now instead of later. If it is the other side that calls, ask it to. */
    private fun wake(d: Device) {
        if (d.near && !d.air || wifi == null) return
        if (weCall(d)) {
            d.nudge.trySend(Unit)
            return
        }
        if (d.host.isEmpty()) return
        ask(d)
        scope.launch {
            delay(3000)
            callBack(d)
        }
    }

    /** Asks the other side to call us. */
    private fun ask(d: Device) {
        scope.launch {
            try {
                connect(d.host, d.port) {
                    withContext(IO) { it.write(byteArrayOf(0x13) + circle.id) }
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {}
        }
    }

    /** It should have called by now. A firewall here keeps calls out, but lets ours leave. */
    private suspend fun callBack(d: Device) {
        if (d !in devices || d.near || d.dialing != null || found.none { it.id == d.id }) return
        try {
            dial(d, d.host, wanted = { d.session == null })
        } catch (e: CancellationException) {
            throw e
        } catch (_: Refused) {
            d.forgotten = true
        } catch (e: Exception) {
            log(e)
        } catch (_: OutOfMemoryError) {}
    }

    /** Something changed (screen on, new network, app opened). */
    fun nudge() {
        devices.forEach(::wake)
        if (devices.any { !it.near || it.air }) search()
        breathe()
    }

    /**
     * On screen: always. In the background: now and then, because looking keeps the Wi-Fi awake and
     * a device that is back calls us itself.
     */
    private var looked = 0L

    private fun search() {
        if (!visible && (!awake() || looked > 0 && now() - looked < 600_000)) return
        looked = now()
        look(if (visible) 20_000 else 8_000)
    }

    private fun keep(d: Device) {
        if (!weCall(d)) return wake(d)
        d.job = scope.launch {
            var tries = 0
            while (d in devices) {
                while (d.redial?.isActive == true) d.redial?.join() // never two calls to one device
                val host = d.tip ?: d.host
                // a computer behind a firewall calls us instead
                if (wifi == null || host.isEmpty() || d.near && !d.air) {
                    d.nudge.receive()
                    continue
                }
                d.tip = null
                try {
                    dial(d, host) { tries = 0 }
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Refused) {
                    d.forgotten = true
                    tries = WAITS.size
                } catch (e: Exception) {
                    log(e)
                } catch (_: OutOfMemoryError) {
                    tries = WAITS.size
                } // one copy too big for this phone must not take the app down
                search() // the address may have changed
                val wait =
                    WAITS[tries++.coerceAtMost(WAITS.lastIndex)].coerceAtMost(
                        if (visible) 4 else 300,
                    )
                if (withTimeoutOrNull(wait * 1000L) { d.nudge.receive() } != null)
                    tries = tries.coerceAtMost(2)
            }
        }
    }

    private suspend fun dial(
        d: Device,
        host: String,
        wanted: () -> Boolean = { true },
        ready: () -> Unit = {},
    ) {
        var mine: Socket? = null
        try {
            connect(
                host,
                d.port,
                {
                    mine = it
                    d.dialing = it
                },
            ) { wire ->
                call(d, wire, wanted) {
                    d.dialing = null
                    ready()
                }
            }
        } finally {
            if (d.dialing === mine) d.dialing = null
        }
    }

    private fun awake() = visible || app.getSystemService(PowerManager::class.java).isInteractive

    /** Closes the socket when we stop, which also ends a read that is stuck. */
    private suspend fun hold(socket: Closeable, run: suspend CoroutineScope.() -> Unit) =
        coroutineScope {
            launch(start = CoroutineStart.UNDISPATCHED) {
                try {
                    awaitCancellation()
                } finally {
                    socket.close()
                }
            }
            try {
                run()
            } finally {
                coroutineContext.cancelChildren()
            }
        }

    internal suspend fun connect(
        host: String,
        port: Int,
        started: (Socket) -> Unit = {},
        talk: suspend CoroutineScope.(Wire) -> Unit,
    ) =
        Socket().let { socket ->
            started(socket)
            hold(socket) {
                talk(
                    withContext(IO) {
                        runCatching {
                            wifi?.bindSocket(socket)
                        } // a VPN may forbid it, then the normal route is fine
                        socket.tcpNoDelay = true
                        socket.soTimeout = 5000
                        socket.connect(InetSocketAddress(host, port), 4000)
                        Wire(socket)
                    },
                )
            }
        }

    /** `wanted` is asked last: a session that was thought dead may have answered meanwhile. */
    private suspend fun CoroutineScope.call(
        d: Device,
        wire: Wire,
        wanted: () -> Boolean = { true },
        ready: () -> Unit,
    ) {
        val channel =
            withContext(IO) {
                val key = Key()
                val them = d.id.unhex()
                wire.write(byteArrayOf(0x12) + circle.id + key.public)
                val theirs = wire.read()
                if (theirs.size != 65) throw Refused()
                Secure(
                    key.shared(theirs),
                    hkdf(circle.key.shared(d.key), circle.id + them, "shlorp2 pair"),
                    sha256(circle.id, key.public, them, theirs),
                )
            }
        if (!wanted()) return
        talk(d, Session(wire, channel, weCalled = true), ready)
    }

    private suspend fun CoroutineScope.answerSession(
        wire: Wire,
        them: ByteArray,
        theirs: ByteArray,
    ) {
        val d =
            devices.firstOrNull { it.id == them.hex() }
                ?: return withContext(IO) { wire.write(byteArrayOf(0)) }
        val channel =
            withContext(IO) {
                val key = Key()
                val shared = key.shared(theirs)
                wire.write(key.public)
                Secure(
                    shared,
                    hkdf(circle.key.shared(d.key), them + circle.id, "shlorp2 pair"),
                    sha256(them, theirs, circle.id, key.public),
                    called = true,
                )
            }
        try {
            talk(d, Session(wire, channel))
        } finally {
            d.nudge.trySend(Unit)
        }
    }

    /** The same for both sides, for as long as it lasts. */
    private suspend fun CoroutineScope.talk(d: Device, s: Session, ready: () -> Unit = {}) {
        val wire = s.wire
        if (wire.slow && d.near) return // the Wi-Fi was faster
        val hello = circle.hello(name)
        val hi =
            withContext(IO) {
                wire.write(s.channel.seal(Kind.HELLO, hello))
                s.channel.open(wire.read()).let {
                    if (it.kind != Kind.HELLO) throw BadMessage()
                    Hello(it.body)
                }
            }
        if (!hi.key.contentEquals(d.key) || d !in devices) throw BadMessage()
        wire.greeted = true
        ready()
        wire.limit = MAX_FRAME
        wire.patience = 0
        launch(IO) { for (make in s.out) wire.write(s.channel.seal(make())) }
        d.session?.wire?.close()
        d.session = s
        d.files = false
        d.several = false
        d.big = false
        d.near = true
        d.air = wire.slow
        d.forgotten = false
        wire.host?.let {
            if (d.host != it || d.port != hi.port || d.name != hi.name) {
                d.host = it
                d.port = hi.port
                d.name = hi.name
                save()
            }
        }
        try {
            s.post(Kind.ROSTER, circle.roster())
            s.post(Kind.PING, byteArrayOf(2)) // files are welcome
            s.post(Kind.PING, byteArrayOf(6)) // also several at once
            if (Carry.works) s.post(Kind.PING, byteArrayOf(7)) // and what is too big for that
            if (awaitCode()) s.post(Kind.PING, byteArrayOf(1))
            if (awake()) s.post(Kind.PING, byteArrayOf(3))
            flush(d)
            while (true) {
                val m = withContext(IO) { s.channel.open(wire.read()) }
                if (d.session !== s) return
                // removed a moment ago: it only still hears so, and cannot bring somebody new
                if (d !in devices) continue
                val kind = m.kind
                // of a clip only its id, so the big message is garbage before the next one is read
                val body = if (kind == Kind.CLIP) m.copyOfRange(1, 17) else m.body
                when (kind) {
                    Kind.CLIP -> if (take(d, m, hi.name, wire.began)) s.post(Kind.ACK, body)
                    Kind.ACK ->
                        s.sending
                            ?.takeIf { it.id == body.hex() }
                            ?.let {
                                s.sending = null
                                d.waiting -= it
                                tidy(it.clip)
                                flush(d)
                            }
                    Kind.PING -> {
                        s.post(Kind.PONG)
                        when (body.firstOrNull()?.toInt()) {
                            2 -> d.files = true
                            6 -> d.several = true
                            7 -> d.big = true
                        }
                        flush(d)
                        if (body.isEmpty()) awaitCode()
                    }
                    Kind.ROSTER -> heard(body)
                    Kind.GET -> carry.asked(body, d, s)
                    Kind.FILES,
                    Kind.END -> carry.heard(kind, body)
                }
            }
        } finally {
            if (d.session === s) {
                d.session = null
                d.near = false
                d.air = false
                breathe()
            }
        }
    }

    /**
     * True when the clip is listed or was, and only then may the other side hear that it arrived.
     * One at a time: an older session of that device can still be saving this very clip.
     */
    private suspend fun take(d: Device, m: ByteArray, from: String, began: Long): Boolean =
        saving.withLock {
            val id = m.copyOfRange(1, 17).hex()
            restored.join() // the history knows what is here, and cleans up the folder
            if (id in seen) return true
            val clip =
                try {
                    withContext(IO) {
                        // what is left of a try that never got into the list
                        folder.listFiles().orEmpty().forEach {
                            if (it.name.startsWith(id)) it.delete()
                        }
                        Clip.fromMessage(m, folder, from, began)
                    }
                } catch (e: BadMessage) {
                    throw e
                } catch (e: IOException) {
                    log(e)
                    // no answer: it stays in line there, and comes again later
                    if (unsaved != id)
                        say(
                            if (folder.usableSpace < m.size + (1 shl 20)) "Not enough room"
                            else "It could not be saved",
                        )
                    unsaved = id
                    return false
                }
            seen += id
            if (seen.size > 200) seen.removeFirst()
            // computers send by themselves, people with a phone mean it
            clip.late = d.kind != PHONE && clip.at < System.currentTimeMillis() - 300_000
            if (clip.huge != null) carry.offered(clip, d)
            arrived(clip)
            // somebody shared it on a phone, or pressed Send on a computer
            if (clip.huge != null && (d.kind == PHONE || clip.huge.isSent)) carry.get(clip)
            true
        }

    /**
     * To every device that gets our copies, or only to these. It stays in line until that device
     * says it has it.
     */
    fun send(clip: Clip, to: List<Device> = targets) {
        clip.sent = to
        for (d in to) {
            if (d.waiting.none { it.clip === clip && it !== d.session?.sending })
                d.waiting += Parcel(clip)
            flush(d)
            wake(d)
        }
        breathe(asked = true)
        tidy(clip)
    }

    private fun tidy(clip: Clip) {
        clip.left = devices.filter { d -> d.waiting.any { it.clip === clip } }
        saveWaiting()
    }

    /** Only ids: the copies themselves are in the history. Offers and secrets are not. */
    private fun saveWaiting() {
        if (!restored.isCompleted) return // it would forget what still waits
        val all = JSONObject()
        for (d in devices) {
            val ids = d.waiting.filter { !it.clip.brief && it.clip.huge == null }.map { it.clip.id }
            if (ids.isNotEmpty()) all.put(d.id, JSONArray(ids))
        }
        store.edit().putString("waiting", all.toString()).apply()
    }

    /** What still waited when the app ended, if it is in the history and not over a day old. */
    fun restore(clips: List<Clip>) {
        val all =
            runCatching { JSONObject(store.getString("waiting", "{}")!!) }.getOrNull()
                ?: JSONObject()
        val since = System.currentTimeMillis() - 86_400_000
        val fresh =
            clips.filter { it.at > since && !it.brief && it.huge == null }.associateBy { it.id }
        for (d in devices) {
            val ids = all.optJSONArray(d.id) ?: continue
            for (i in 0 until ids.length()) fresh[ids.optString(i)]?.let {
                d.waiting += Parcel(it, at = it.at)
            }
        }
        for (clip in devices.flatMap { d -> d.waiting.map { it.clip } }.distinct()) {
            tidy(clip)
            clip.sent = clip.left
        }
        devices.forEach(::flush) // one can be connected already
        restored.complete()
    }

    private fun flush(d: Device) {
        val s = d.session ?: return
        if (s.sending != null) return
        d.waiting.removeAll { it.clip.lost }
        val p = d.waiting.next(d::takes) ?: return
        s.sending = p
        if (p.clip.huge != null) carry.sending(p.id, p.clip)
        s.out.trySend { p.clip.message(p.id, p.at) }
        scope.launch {
            delay(5000L + p.clip.size / if (s.wire.slow) 5 else 250)
            // while something still comes in, the answer can be behind it
            while (s.sending === p && System.nanoTime() - s.wire.heard < 3e9) delay(3000)
            if (s.sending === p) s.wire.close()
        }
    }

    /** Clearing the history also takes back what has not left yet. */
    fun forgetWaiting(only: Clip? = null) {
        devices.forEach { d ->
            d.waiting.removeAll { it !== d.session?.sending && (only == null || it.clip === only) }
        }
        saveWaiting()
    }

    /**
     * Somebody looks at this phone, or not any more. Only then do computers keep its Wi-Fi awake
     * around a copy.
     */
    fun screen(on: Boolean) {
        for (d in devices) d.session?.post(Kind.PING, byteArrayOf(if (on) 3 else 4))
        if (on) check() else sleep()
    }

    /** Notice a device that left without saying so. */
    fun check() {
        devices.forEach(::ping)
        nudge()
    }

    private fun ping(d: Device) {
        val s = d.session ?: return
        val asked = System.nanoTime()
        s.post(Kind.PING)
        scope.launch {
            delay(700)
            // while we save something big we do not read, so silence means nothing then
            if (d.session === s && !s.wire.slow && s.sending == null && !saving.isLocked)
                if (s.wire.heard < asked) again(d, s, asked)
            delay(2300)
            if (s.wire.heard < asked && s.sending == null) s.wire.close()
        }
    }

    /** No answer at once: call while the old session is still there. The new one replaces it. */
    private fun again(d: Device, old: Session, asked: Long) {
        if (!weCall(d)) return ask(d)
        if (d.dialing != null || d.host.isEmpty()) return
        d.redial =
            scope.launch(start = CoroutineStart.UNDISPATCHED) {
                try {
                    dial(
                        d,
                        d.host,
                        wanted = {
                            d.session == null || d.session === old && old.wire.heard < asked
                        },
                    )
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Refused) {
                    d.forgotten = true
                } catch (e: Exception) {
                    log(e)
                } catch (_: OutOfMemoryError) {} finally {
                    d.nudge.trySend(Unit)
                }
            }
    }

    // MARK: Bluetooth, when there is no Wi-Fi to share

    var overAir by mutableStateOf(store.getBoolean("air", false))
        private set

    private var breathed = 0L
    private var breath: Job? = null
    private var nextBreath: Job? = null

    fun useAir(on: Boolean) {
        overAir = on
        store.edit().putBoolean("air", on).apply()
        if (on) breathe(asked = true) else devices.forEach { if (it.air) it.session?.wire?.close() }
    }

    /**
     * Looks for Macs that are away: for a few seconds, and only while somebody uses the phone.
     * Nobody pastes on a phone that is off.
     */
    private fun breathe(asked: Boolean = false) {
        if (!overAir || !awake() || breath?.isActive == true) return
        fun away() = devices.filter { it.kind == MAC && !it.near }
        val rest = if (visible || asked) 10_000 else 60_000
        if (away().isEmpty()) return
        val early = if (breathed > 0) breathed + rest - now() else 0
        if (early > 0) { // too soon: look when the rest is over
            nextBreath?.cancel()
            nextBreath = scope.launch {
                delay(early)
                breathe(asked)
            }
            return
        }
        breathed = now()
        breath = scope.launch {
            if (wifi != null) delay(1500) // the Wi-Fi is better, if it works
            val wanted = away().toMutableList()
            if (wanted.isNotEmpty())
                withTimeoutOrNull(6000) {
                    listenToAir(app, wanted) { d, socket ->
                        scope.launch {
                            overAir(d, socket) {
                                socket.connect()
                                socket.inputStream to socket.outputStream
                            }
                        }
                    }
                }
        }
    }

    internal suspend fun overAir(
        d: Device,
        line: Closeable,
        open: () -> Pair<InputStream, OutputStream>,
    ) {
        try {
            hold(line) {
                var wire: Wire? = null
                launch {
                    delay(10_000)
                    if (wire?.greeted != true) line.close()
                }
                val (input, output) = withContext(IO) { open() }
                wire = Wire(line, input, output, slow = true)
                call(d, wire) {}
            }
        } catch (e: CancellationException) {
            throw e
        } catch (_: Refused) {
            d.forgotten = true
        } catch (e: Exception) {
            log(e)
        }
    }

    /** The screen is off. A connection over Bluetooth costs a little all the time, so not then. */
    private fun sleep() {
        scope.launch {
            delay(30_000)
            if (!awake()) devices.forEach { if (it.air) it.session?.wire?.close() }
        }
    }

    /**
     * Waiting for a login code: a phone that nobody touches sleeps through it, unless the computer
     * says something now and then.
     */
    fun stayAwake() {
        for (d in devices) if (d.near && d.kind != PHONE) d.session?.post(Kind.PING, byteArrayOf(1))
    }

    // MARK: the devices we know

    fun mute(d: Device, on: Boolean) {
        d.muted = on
        save()
    }

    /** Removes it everywhere: the others hear it from us or from each other. */
    fun forget(d: Device) {
        circle.removed += d.id
        devices -= d
        d.session?.post(
            Kind.ROSTER,
            circle.roster(),
        ) // it hears so as well, while it is still connected
        rosterChanged()
        scope.launch {
            delay(200)
            drop(d)
        }
    }

    private fun drop(d: Device) {
        d.job?.cancel()
        d.redial?.cancel()
        d.dialing?.close()
        d.session?.wire?.close()
        devices -= d
        carry.forget(d)
        val clips = d.waiting.map { it.clip }
        d.waiting.clear()
        clips.forEach(::tidy)
    }

    private fun rosterChanged() {
        save()
        val now = circle.roster()
        for (d in devices) d.session?.post(Kind.ROSTER, now)
    }

    private fun heard(roster: ByteArray) {
        val change = circle.merge(roster)
        if (change.me) { // removed by another device: start clean, as somebody new
            devices.toList().forEach(::drop)
            circle = Circle(port = circle.port)
            save()
            announce()
            return
        }
        change.gone.forEach(::drop)
        if (change.new.isEmpty() && change.gone.isEmpty()) return
        rosterChanged()
        change.new.forEach(::keep)
    }

    // MARK: pairing

    /** The "add a device" screen is open: others may ask us too. */
    fun startPairing() {
        if (pairing == Pairing.Off) pairing = Pairing.Looking
    }

    fun stopPairing() {
        asking?.second?.cancel()
        asking = null
        pairWire?.close()
        pairWire = null
        agree = {}
        unanswered = null
        pairing = Pairing.Off
    }

    /** The person holding the phone says the numbers match. */
    fun confirm() = agree()

    fun pair(f: Found) {
        if (pairing != Pairing.Looking) return
        pairWire?.close() // somebody who asked us, and has no number yet
        pairWire = null
        unanswered = null
        pairing = Pairing.Asking(f.name)
        var answered = false
        asking =
            f.id to
                scope.launch {
                    try {
                        while (true) try {
                            connect(f.host, f.port) {
                                answered = true
                                askPair(f, it)
                            }
                            break
                        } catch (_: Refused) {
                            delay(1000)
                        } // until it is adding devices too
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: Exception) {
                        log(e)
                        if (!answered) unanswered = f.name
                        found.clear()
                        lookAgain()
                    }
                    asking = null
                    if (pairing != Pairing.Off) pairing = Pairing.Looking
                }
    }

    private suspend fun CoroutineScope.askPair(f: Found, wire: Wire) {
        val (shared, transcript) =
            withContext(IO) {
                val key = Key()
                val mine = key.public + randomBytes(16)
                wire.write(byteArrayOf(0x11) + circle.id)
                val commit = wire.read()
                if (commit.size != 32) throw Refused()
                wire.write(mine)
                val theirs = wire.read()
                if (
                    theirs.size != 97 ||
                        theirs.copyOf(16).hex() != f.id ||
                        !MessageDigest.isEqual(sha256(theirs.copyOfRange(16, 97)), commit)
                )
                    throw BadMessage()
                key.shared(theirs.copyOfRange(16, 81)) to sha256(circle.id, commit, mine, theirs)
            }
        compare(f.id, wire, shared, transcript, false)
    }

    private suspend fun CoroutineScope.answerPair(wire: Wire, them: ByteArray) {
        val id = them.hex()
        // both people tapped each other: the lower id is the one that asks
        val crossed = asking?.first == id && id < circle.id.hex()
        val busy = pairWire != null || guesses >= 5
        if (!visible || busy || !(pairing == Pairing.Looking || crossed))
            return withContext(IO) { wire.write(byteArrayOf(0)) }
        asking?.second?.cancel()
        asking = null
        pairWire = wire
        val (shared, transcript) =
            try {
                withContext(IO) {
                    val key = Key()
                    val mine = key.public + randomBytes(16)
                    val commit = sha256(mine)
                    wire.write(commit)
                    val theirs = wire.read()
                    if (theirs.size != 81) throw BadMessage()
                    guessed()
                    wire.write(circle.id + mine)
                    key.shared(theirs.copyOf(65)) to sha256(them, commit, theirs, circle.id, mine)
                }
            } catch (e: Exception) {
                pairingOver(wire)
                throw e
            }
        compare(id, wire, shared, transcript, true)
    }

    /** Whoever hangs up now knows the number, and may try until it fits: five times a minute. */
    private fun guessed() {
        scope.launch {
            guesses++
            delay(60_000)
            guesses = maxOf(0, guesses - 1)
        }
    }

    private fun pairingOver(wire: Wire) {
        if (pairWire !== wire) return
        pairWire = null
        agree = {}
        if (pairing != Pairing.Off) pairing = Pairing.Looking
    }

    /**
     * The same for both sides: show the number, and remember each other once both people said yes.
     */
    private suspend fun CoroutineScope.compare(
        id: String,
        wire: Wire,
        shared: ByteArray,
        transcript: ByteArray,
        called: Boolean,
    ) {
        try {
            val s =
                Session(
                    wire,
                    Secure(shared, hkdf(shared, transcript, "shlorp2 pair"), transcript, called),
                )
            val hello = circle.hello(name)
            launch(IO) { for (make in s.out) wire.write(s.channel.seal(make())) }
            s.out.trySend { byteArrayOf(Kind.HELLO) + hello }
            val hi =
                withContext(IO) {
                    s.channel.open(wire.read()).let {
                        if (it.kind != Kind.HELLO) throw BadMessage()
                        Hello(it.body)
                    }
                }
            // a slow stranger must not change the number while you look at another one
            if (pairing == Pairing.Off || pairWire !== if (called) wire else null)
                throw BadMessage()
            pairWire = wire
            wire.greeted = true
            wire.limit = MAX_ROSTER // many devices do not fit in a tiny message
            wire.patience = 120_000 // now people are reading numbers
            val code = pairingCode(shared, transcript)
            var mine = false
            var yours = false
            fun both() {
                if (mine && yours) s.post(Kind.ROSTER, circle.roster())
            }
            agree = {
                if (!mine) {
                    mine = true
                    s.post(Kind.CONFIRM)
                    pairing = Pairing.Code(hi.name, code, true)
                    both()
                }
            }
            pairing = Pairing.Code(hi.name, code, false)
            while (true) {
                val m = withContext(IO) { s.channel.open(wire.read()) }
                if (m.kind == Kind.CONFIRM && !yours) {
                    yours = true
                    both()
                }
                if (m.kind != Kind.ROSTER || !mine || !yours) continue
                // one of us was removed while it was away: it has just heard so, and has to come
                // back as somebody new. Both of us may have removed the other.
                if (id in circle.removed) {
                    if (Circle(circle.id, circle.key).merge(m.body).me) heard(m.body)
                    throw BadMessage()
                }
                val was = circle.id
                heard(m.body)
                if (was !== circle.id) throw BadMessage()
                devices.firstOrNull { it.id == id }?.let(::drop)
                val d = Device(id, hi.key, hi.kind, hi.name, wire.host ?: "", hi.port)
                devices += d
                pairWire = null
                agree = {}
                guesses = 0
                pairing = Pairing.Off
                rosterChanged()
                keep(d)
                Stay.start(app)
                break
            }
            delay(200) // our last word has to get there
        } finally {
            pairingOver(wire)
        }
    }

    // MARK: being found

    private var shownAs: NsdManager.RegistrationListener? = null

    private fun announce() {
        val nsd = app.getSystemService(NsdManager::class.java)
        shownAs?.let { runCatching { nsd.unregisterService(it) } }
        shownAs = null
        if (wifi == null || circle.port == 0) return
        val card =
            NsdServiceInfo().apply {
                serviceName = name
                serviceType = SERVICE
                port = circle.port
                setAttribute("v", "2")
                setAttribute("id", circle.id.hex())
                setAttribute("k", "$PHONE")
            }
        val listener =
            object : NsdManager.RegistrationListener {
                override fun onRegistrationFailed(s: NsdServiceInfo, code: Int) {
                    val failed = this
                    scope.launch {
                        delay(10_000)
                        if (shownAs === failed) announce()
                    }
                }

                override fun onUnregistrationFailed(s: NsdServiceInfo, code: Int) {}

                override fun onServiceRegistered(s: NsdServiceInfo) {}

                override fun onServiceUnregistered(s: NsdServiceInfo) {}
            }
        runCatching { nsd.registerService(card, NsdManager.PROTOCOL_DNS_SD, listener) }
            .onSuccess { shownAs = listener }
    }

    // MARK: finding (Bonjour). Only for short whiles: it keeps the Wi-Fi radio awake.

    private var lookUntil = 0L
    private var looker: Job? = null

    fun look(ms: Long) {
        lookUntil = maxOf(lookUntil, now() + ms)
        if (looker?.isActive == true || wifi == null) return
        looker = scope.launch {
            val browsing = launch { browse() }
            while (now() < lookUntil && browsing.isActive) delay(500)
            browsing.cancel()
        }
    }

    private fun lookAgain() {
        looker?.cancel()
        looker = null
        look(20_000)
    }

    private fun now() = android.os.SystemClock.elapsedRealtime()

    private suspend fun browse() {
        val nsd = app.getSystemService(NsdManager::class.java)
        val queue = Channel<NsdServiceInfo>(Channel.UNLIMITED)
        val listener =
            object : NsdManager.DiscoveryListener {
                override fun onServiceFound(s: NsdServiceInfo) {
                    queue.trySend(s)
                }

                override fun onServiceLost(s: NsdServiceInfo) {
                    scope.launch { found.removeAll { it.service == s.serviceName } }
                }

                override fun onStartDiscoveryFailed(type: String, code: Int) {
                    queue.close()
                }

                override fun onStopDiscoveryFailed(type: String, code: Int) {}

                override fun onDiscoveryStarted(type: String) {}

                override fun onDiscoveryStopped(type: String) {}
            }
        val lock = app.getSystemService(WifiManager::class.java).createMulticastLock("shlorp")
        lock.acquire()
        try {
            nsd.discoverServices(SERVICE, NsdManager.PROTOCOL_DNS_SD, listener)
            for (s in queue) resolve(nsd, s)?.let(::heardOf)
        } finally {
            runCatching { nsd.stopServiceDiscovery(listener) } // throws if it never started
            lock.release()
        }
    }

    @Suppress("DEPRECATION") // the new call needs Android 14
    private suspend fun resolve(nsd: NsdManager, s: NsdServiceInfo) =
        withTimeoutOrNull(5000) {
            suspendCancellableCoroutine<Found?> { k ->
                nsd.resolveService(
                    s,
                    object : NsdManager.ResolveListener {
                        override fun onResolveFailed(s: NsdServiceInfo, code: Int) = k.resume(null)

                        override fun onServiceResolved(s: NsdServiceInfo) {
                            val all =
                                if (Build.VERSION.SDK_INT >= 34) s.hostAddresses
                                else listOfNotNull(s.host)
                            val host =
                                (all.firstOrNull { it is Inet4Address } ?: all.firstOrNull())
                                    ?.hostAddress
                            fun of(key: String) = s.attributes[key]?.decodeToString()
                            val id = of("id")
                            val kind = of("k")?.toByteOrNull()
                            k.resume(
                                if (host == null || id == null || kind == null || of("v") != "2")
                                    null
                                else Found(id, s.serviceName, kind, host, s.port, s.serviceName),
                            )
                        }
                    },
                )
            }
        }

    private fun heardOf(f: Found) {
        // or what is left on the network of this phone before Shlorp was installed again
        val host = InetAddress.getByName(f.host) // a number, so this asks nobody
        if (f.id == circle.id.hex() || NetworkInterface.getByInetAddress(host) != null) return
        found.removeAll { it.id == f.id }
        found += f
        val d = devices.firstOrNull { it.id == f.id } ?: return
        if (d.near && !d.air) return
        // a call to the old address would only run out
        if (d.host != f.host || d.port != f.port) d.dialing?.close()
        d.host = f.host
        d.port = f.port // kept for good once a session proves it is really that device
        wake(d)
    }

    private companion object {
        val SERVICE = if (BuildConfig.TRIAL) "_shlorptrial._tcp" else "_shlorp._tcp"
        val WAITS = longArrayOf(1, 2, 4, 8, 15, 30, 60, 300)
    }
}

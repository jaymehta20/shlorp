// Big things on their way. The session only says what should come. The bytes take connections of
// their own, so a text never waits behind a film. The same as Carry.swift on the Mac.
package app.shlorp

import android.content.Context
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Environment
import android.os.PowerManager
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import kotlinx.coroutines.*
import kotlinx.coroutines.Dispatchers.IO
import kotlinx.coroutines.channels.Channel

/** How far something big is. */
data class Progress(
    val done: Long,
    val total: Long,
    val perSecond: Long = 0,
    /** The other device is away right now. */
    val waits: Boolean = false,
    /** From here to there. */
    val leaves: Boolean = false,
) {
    val part
        get() = if (total == 0L) 0f else done.toFloat() / total

    /** In seconds, as soon as there is an idea of it. */
    val left
        get() = if (perSecond > 0 && !waits) (total - done) / perSecond else null
}

enum class Ended {
    Here,
    Sent,
    Stopped,
    /** It was moved or changed on the other device, or that one started again. */
    Gone,
    NoRoom,
    Failed,
}

/** The speed of the last few seconds. */
private class Meter {
    private val seen = ArrayDeque<Pair<Long, Long>>()
    var moved = System.nanoTime()
        private set

    fun read(done: Long): Long {
        val now = System.nanoTime()
        if (seen.lastOrNull()?.second != done) moved = now
        seen += now to done
        while (seen.size > 2 && seen[0].first < now - 3_000_000_000) seen.removeFirst()
        val time = (now - seen[0].first) / 1e9
        return if (time < .5) 0 else ((done - seen[0].second) / time).toLong().coerceAtLeast(0)
    }

    fun quietFor(seconds: Int) = System.nanoTime() - moved > seconds * 1_000_000_000L
}

/** More than one, because a single one often does not fill a Wi-Fi. */
private const val LANES = 4

/** No ticket is good for more. */
private const val MOST_LANES = 16

private sealed interface Event {
    class Files(val port: Int, val list: ByteArray) : Event

    class Lane(val wire: Wire, val over: CompletableDeferred<Unit>) : Event

    data object Full : Event

    class Broken(val why: Throwable?) : Event

    class End(val why: Int) : Event
}

private class Getting(val clip: Clip, val from: Device) {
    var job: Job? = null
    var sink: Sink? = null

    /** Of this try: where it was asked, and that the pieces can come. */
    var session: Session? = null
    var ready = false
    var ticket = ""
    var events = Channel<Event>(Channel.UNLIMITED)
    var meter = Meter()
}

private class Giving(val clip: Clip, val to: Device, val seal: Seal, val scope: CoroutineScope) {
    var source: Source? = null
    val meter = Meter()
    val wires = mutableListOf<Wire>()
}

/** Main thread only; the bytes run on IO. */
class Carry internal constructor(
    private val app: Context,
    private val link: Link,
    private val scope: CoroutineScope,
    /** About once a second. */
    private val moved: (Clip) -> Unit,
    private val ended: (Clip, Ended, List<File>) -> Unit,
) {
    private val getting = mutableMapOf<String, Getting>() // by clip
    private val giving = mutableMapOf<String, Giving>() // by ticket
    private val offered = mutableMapOf<String, Pair<Clip, Device>>()
    private val mine = mutableMapOf<String, Clip>() // by the id it has on the other side
    private val holding = mutableSetOf<Clip>() // their files are open
    private var watcher: Job? = null

    private val folder =
        if (BuildConfig.TRIAL) File(app.getExternalFilesDir(null), "Download")
        else Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS)

    internal fun offered(clip: Clip, by: Device) {
        offered[clip.id] = clip to by
    }

    internal fun sending(id: String, clip: Clip) {
        mine[id] = clip
    }

    fun canGet(clip: Clip) = clip.id in offered

    init {
        if (works) scope.launch(IO) { Sink.tidy(folder) }
    }

    /** What is not in the list any more cannot be asked for, and nobody gets it from us. */
    fun keep(clips: List<Clip>) {
        offered.keys.retainAll { id -> id in getting || clips.any { it.id == id } }
        holding += clips.filter { it.huge?.held?.isNotEmpty() == true }
        val busy = giving.values.map { it.clip }
        for (old in holding.filter { it !in clips && it !in busy }) {
            holding -= old
            mine.values.removeAll { it === old }
            scope.launch {
                delay(GRACE)
                old.discard()
            }
        }
    }

    /** It is not one of yours any more: nothing goes there, and nothing comes from it. */
    internal fun forget(d: Device) {
        offered.values.removeAll { it.second === d }
        getting.values.filter { it.from === d }.forEach { end(it, Ended.Gone) }
        for ((ticket, g) in giving.toMap()) if (g.to === d) {
            letGo(ticket)
            ended(g.clip, Ended.Stopped, emptyList())
        }
    }

    fun get(clip: Clip) {
        val (_, from) = offered[clip.id] ?: return
        if (clip.id in getting) return
        clip.trouble = null
        val g = Getting(clip, from)
        getting[clip.id] = g
        clip.moving = Progress(0, clip.huge!!.size, waits = true)
        watch()
        g.job = scope.launch {
            var there = emptyList<File>()
            val how =
                try {
                    fetch(g) { there = it }
                } finally {
                    g.sink?.let { old -> if (there.isEmpty()) scope.launch(IO) { old.drop() } }
                }
            getting -= clip.id
            clip.moving = null
            if (how == Ended.Gone) offered -= clip.id
            ended(clip, how, there)
        }
    }

    /** On either side. */
    fun stop(clip: Clip) {
        getting[clip.id]?.let { end(it, Ended.Stopped) }
        for ((ticket, g) in giving.toMap()) if (g.clip === clip) {
            g.to.say(ticket, 1)
            letGo(ticket)
            ended(clip, Ended.Stopped, emptyList())
        }
    }

    private fun end(g: Getting, how: Ended) {
        getting -= g.clip.id
        if (g.ticket.isNotEmpty()) g.from.say(g.ticket, 1)
        g.job?.cancel()
        g.clip.moving = null
        ended(g.clip, how, emptyList())
    }

    private fun Device.say(ticket: String, why: Int) =
        session?.post(Kind.END, ticket.unhex() + why.toByte())

    // MARK: getting

    /** Goes on until all of it is here, over lost connections and restarts of the Wi-Fi. */
    private suspend fun fetch(g: Getting, here: (List<File>) -> Unit): Ended {
        var tries = 0
        var starts = 0
        while (true) {
            val s = g.from.session
            if (s == null || !g.from.big || s.wire.slow) {
                g.clip.moving = g.clip.moving?.copy(waits = true)
                if (g.from !in link.devices) return Ended.Gone
                delay(300)
                continue
            }
            val before = g.sink?.received ?: 0
            val events = Channel<Event>(Channel.UNLIMITED)
            val key = randomBytes(32)
            val seal = Seal(key)
            g.ticket = randomBytes(16).hex()
            g.events = events
            g.session = s
            g.ready = false
            s.post(
                Kind.GET,
                g.clip.id.unhex() +
                    g.ticket.unhex() +
                    key +
                    ByteBuffer.allocate(6)
                        .putInt(g.sink?.firstMissing ?: 0)
                        .putShort(link.port.toShort())
                        .array(),
            )
            val lanes = CoroutineScope(currentCoroutineContext() + Job())
            val waiting = mutableListOf<Event.Lane>()
            var came = 0
            fun fill(wire: Wire, over: CompletableDeferred<Unit>) {
                val sink = g.sink!!
                lanes.launch {
                    try {
                        fill(wire, sink, seal)
                        events.trySend(Event.Full)
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: Exception) {
                        events.trySend(Event.Broken(e))
                    } finally {
                        over.complete(Unit)
                    }
                }
            }
            try {
                next@ for (event in events) when (event) {
                    is Event.Files -> {
                        if (g.ready) continue@next // once is enough
                        if (event.list.isEmpty()) return Ended.Gone
                        val old = g.sink
                        val sink =
                            try {
                                withContext(IO) {
                                    val tree = Tree.from(event.list)
                                    if (old?.tree == tree) return@withContext old
                                    old?.drop()
                                    folder.mkdirs()
                                    if (folder.usableSpace < tree.size) null
                                    else Sink(tree, folder)
                                }
                            } catch (_: IOException) {
                                g.from.say(g.ticket, 1)
                                return Ended.Failed
                            }
                        g.sink = sink
                        if (sink == null) {
                            g.from.say(g.ticket, 1)
                            return Ended.NoRoom
                        }
                        if (old != null && old !== sink) {
                            // it changed there while it came. One that never stops changing ends.
                            if (++starts > 2) {
                                g.from.say(g.ticket, 1)
                                return Ended.Failed
                            }
                            break@next // the pieces that come now are not the first ones
                        }
                        if (sink.isFull) {
                            events.trySend(Event.Full)
                            continue@next
                        }
                        g.meter = Meter()
                        g.ready = true
                        waiting.forEach { fill(it.wire, it.over) }
                        waiting.clear()
                        if (s.weCalled)
                            lanes.open(s, event.port, g.ticket, { events.trySend(Event.Broken(it)) }) { wire ->
                                CompletableDeferred<Unit>().let {
                                    fill(wire, it)
                                    it.await()
                                }
                            }
                    }
                    is Event.Lane ->
                        if (++came > MOST_LANES) event.over.complete(Unit)
                        else if (g.ready) fill(event.wire, event.over) else waiting += event
                    Event.Full -> {
                        val all =
                            try {
                                withContext(IO) { g.sink!!.finish() }
                            } catch (_: IOException) {
                                g.from.say(g.ticket, 1)
                                return Ended.Failed
                            }
                        g.from.say(g.ticket, 0)
                        here(all)
                        return Ended.Here
                    }
                    is Event.Broken -> {
                        if (event.why is DiskTrouble) {
                            g.from.say(g.ticket, 1)
                            return if (folder.usableSpace < 1 shl 20) Ended.NoRoom else Ended.Failed
                        }
                        break@next
                    }
                    is Event.End -> return if (event.why == 1) Ended.Stopped else Ended.Gone
                }
            } finally {
                waiting.forEach { it.over.complete(Unit) }
                lanes.cancel()
            }
            tries = if ((g.sink?.received ?: 0) > before) 0 else tries + 1
            delay(longArrayOf(200, 1000, 2000, 4000, 8000)[minOf(tries, 4)])
        }
    }

    /** Everything that is still missing, until there is nothing more or the line breaks. */
    private suspend fun fill(wire: Wire, sink: Sink, seal: Seal) =
        withContext(IO) {
            val hand = seal.Hand()
            val sealed = ByteArray(Tree.PIECE + 16)
            val plain = ByteArray(Tree.PIECE)
            while (!sink.isFull) {
                val piece = wire.input.readInt()
                if (piece !in 0..<sink.tree.pieces) throw BadMessage()
                val n = sink.tree.length(piece) + 16
                wire.input.readFully(sealed, 0, n)
                hand.open(piece, sealed, n, plain)
                sink.write(piece, plain)
            }
        }

    /**
     * The side that got through with the session makes the connections too: between the two can be
     * a firewall that lets only one of them call.
     */
    private fun CoroutineScope.open(
        s: Session,
        port: Int,
        ticket: String,
        failed: (Exception) -> Unit,
        use: suspend (Wire) -> Unit,
    ) =
        repeat(LANES) {
            launch {
                try {
                    link.connect(s.wire.host!!, port) { wire ->
                        wire.patience = 15_000
                        withContext(IO) { wire.write(byteArrayOf(0x14) + ticket.unhex()) }
                        use(wire)
                    }
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    failed(e)
                }
            }
        }

    /** Somebody called with a ticket. Returns when that connection is not needed any more. */
    internal suspend fun came(wire: Wire, ticket: String) {
        val g = getting.values.firstOrNull { it.ticket == ticket }
        if (g != null) {
            wire.greeted = true
            wire.patience = 15_000
            val lane = Event.Lane(wire, CompletableDeferred())
            g.events.trySend(lane)
            return lane.over.await()
        }
        val give = giving[ticket]?.takeIf { it.wires.size < MOST_LANES } ?: return
        wire.greeted = true
        give.wires += wire
        give.scope.launch { empty(wire, give) }.join()
    }

    // MARK: giving

    internal fun asked(body: ByteArray, by: Device, s: Session) {
        val r = Reader(body)
        val id = r.take(16).hex()
        val ticket = r.take(16).hex()
        val seal = Seal(r.take(32))
        val from = ByteBuffer.wrap(r.take(4)).int
        val port = r.short()
        val clip = mine[id]
        giving.filterValues { it.clip === clip && it.to === by }.keys.toList().forEach(::letGo)
        if (clip == null || from < 0) return s.post(Kind.FILES, ticket.unhex() + ByteArray(2))
        val g = Giving(clip, by, seal, CoroutineScope(scope.coroutineContext + SupervisorJob()))
        giving[ticket] = g
        watch()
        g.scope.launch {
            val held = clip.huge!!.held
            val tree =
                try {
                    withContext(IO) { Tree.of(held) }
                } catch (_: IOException) {
                    null
                }
            if (giving[ticket] !== g) return@launch
            val list = tree?.wire
            if (list == null || list.size >= MAX_CLIP) {
                letGo(ticket)
                return@launch s.post(Kind.FILES, ticket.unhex() + ByteArray(2))
            }
            g.source = Source(tree, held, from)
            val here = ByteBuffer.allocate(2).putShort(link.port.toShort()).array()
            s.post(Kind.FILES, ticket.unhex() + here + list)
            if (s.weCalled) open(s, port, ticket, {}) { empty(it, g) }
        }
    }

    /** When the line breaks or a file changed it only ends: the other side asks again. */
    private suspend fun empty(wire: Wire, g: Giving) {
        val source = g.source ?: return
        try {
            withContext(IO) { empty(wire, source, g.seal) }
        } catch (e: IOException) {
            link.log(e)
        }
    }

    private fun CoroutineScope.empty(wire: Wire, source: Source, seal: Seal) {
        val hand = seal.Hand()
        val plain = ByteArray(Tree.PIECE)
        val sealed = ByteArray(Tree.PIECE + 20)
        while (true) {
            ensureActive()
            val piece = source.take() ?: break
            val n = source.read(piece, plain)
            ByteBuffer.wrap(sealed).putInt(piece)
            wire.output.write(sealed, 0, 4 + hand.close(piece, plain, n, sealed, 4))
            source.left(piece)
        }
        // the other side hangs up when it has all of it: hanging up first could lose the end
        wire.patience = 60_000
        runCatching { wire.input.read() }
    }

    /**
     * No more pieces. The other side hangs up when it hears why: a line that breaks before that
     * looks like bad Wi-Fi, and it would ask again.
     */
    private fun letGo(ticket: String) {
        val g = giving.remove(ticket) ?: return
        g.source?.stop()
        if (giving.values.none { it.clip === g.clip }) g.clip.moving = null
        scope.launch {
            delay(GRACE)
            g.scope.cancel()
            g.wires.forEach { it.close() } // also ends a write that is stuck
        }
    }

    /** FILES and END, by ticket. */
    internal fun heard(kind: Byte, body: ByteArray) {
        val r = Reader(body)
        val ticket = r.take(16).hex()
        val port = if (kind == Kind.FILES) r.short() else 0
        val rest = r.rest
        getting.values
            .firstOrNull { it.ticket == ticket }
            ?.let {
                it.events.trySend(
                    if (kind == Kind.FILES) Event.Files(port, rest)
                    else Event.End(rest.firstOrNull()?.toInt() ?: 1),
                )
                return
            }
        val g = giving[ticket]
        if (kind != Kind.END || g == null) return
        letGo(ticket)
        ended(g.clip, if (rest.firstOrNull() == 0.toByte()) Ended.Sent else Ended.Stopped, emptyList())
    }

    // MARK: how far

    private val power =
        app.getSystemService(PowerManager::class.java)
            .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "shlorp:carry")
            .apply { setReferenceCounted(false) }

    @Suppress("DEPRECATION") // the new one only works while Shlorp is on the screen
    private val wifi =
        app.getSystemService(WifiManager::class.java)
            .createWifiLock(WifiManager.WIFI_MODE_FULL_HIGH_PERF, "shlorp:carry")
            .apply { setReferenceCounted(false) }

    /** Only while something is on its way. The phone stays awake for that long too. */
    private fun watch() {
        if (watcher?.isActive == true) return
        watcher = scope.launch {
            var turn = 0
            try {
                while (getting.isNotEmpty() || giving.isNotEmpty()) {
                    for (g in getting.values.toList()) {
                        val sink = g.sink
                        val done = sink?.received ?: 0
                        val speed = g.meter.read(done)
                        val waits = g.from.session?.wire?.slow != false
                        g.clip.moving =
                            Progress(done, sink?.tree?.size ?: g.clip.huge!!.size, speed, waits)
                        // nothing came for a while: the line is dead, even if nobody said so.
                        // And what was asked in a session that is over gets no answer
                        if (if (g.ready) g.meter.quietFor(8) else g.from.session !== g.session)
                            g.events.trySend(Event.Broken(null))
                    }
                    for ((ticket, g) in giving.toMap()) {
                        val source = g.source ?: continue
                        val speed = g.meter.read(source.sent)
                        // the one that is furthest behind, when several devices get it at once
                        if (giving.values.none { o ->
                                o !== g &&
                                    o.clip === g.clip &&
                                    (o.source?.sent ?: 0) < source.sent
                            })
                            g.clip.moving =
                                Progress(source.sent, source.tree.size, speed, leaves = true)
                        if (g.meter.quietFor(20)) letGo(ticket)
                    }
                    // one that waits for a device that is away must not keep the phone awake
                    val idle =
                        giving.isEmpty() && getting.values.all { it.clip.moving?.waits == true }
                    if (idle) {
                        power.release()
                        wifi.release()
                    } else {
                        power.acquire(60_000)
                        wifi.acquire()
                    }
                    if (turn++ % (if (idle) 1 else 10) == 0)
                        (getting.values.map { it.clip } + giving.values.map { it.clip })
                            .distinct()
                            .forEach(moved)
                    delay(if (idle) 1000 else 100)
                }
            } finally {
                wifi.release()
                if (power.isHeld) power.release()
            }
        }
    }

    companion object {
        /** For the other side to hear why, before the lines are closed. */
        private const val GRACE = 3000L

        /** Before Android 11 an app cannot write in Downloads without asking for all your files. */
        val works
            get() = Build.VERSION.SDK_INT >= 30
    }
}

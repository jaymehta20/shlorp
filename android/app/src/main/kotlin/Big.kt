// Files and folders that only go when somebody asks for them, and the disk work for it. The same as Big.swift on the Mac.
package app.shlorp

import java.io.Closeable
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.channels.FileChannel
import java.nio.file.StandardOpenOption.CREATE
import java.nio.file.StandardOpenOption.WRITE
import javax.crypto.Cipher
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

/**
 * Only its name and size go to the other device, until somebody gets it there. `held` is what this
 * phone gives, kept open: the app that shared it only lets us open it once. `isSent`: somebody
 * pressed Send on that computer, so it comes by itself.
 */
class Big(
    name: String,
    val size: Long,
    val count: Int = 1,
    val isFolder: Boolean = false,
    val held: List<Held> = emptyList(),
    val isSent: Boolean = false,
) {
    val name = name.asFileName()

    val bytes
        get() =
            this.name.toByteArray().let { name ->
                ByteBuffer.allocate(12 + name.size)
                    .putLong(size)
                    .putShort(count.toShort())
                    .put(((if (isFolder) 1 else 0) + if (isSent) 2 else 0).toByte())
                    .put(name.size.toByte())
                    .put(name)
                    .array()
            }

    companion object {
        fun from(bytes: ByteArray): Big {
            val r = Reader(bytes)
            val size = r.long()
            val count = r.short()
            val flags = r.take(1)[0].toInt()
            val name = r.take(r.take(1)[0].toInt() and 255).decodeToString()
            if (size < 0 || count == 0) throw BadMessage()
            return Big(name, size, count, flags and 1 != 0, isSent = flags and 2 != 0)
        }
    }
}

/** A file this phone gives. `changed` asks the file when that was, in milliseconds since 1970. */
class Held(
    val name: String,
    val size: Long,
    val channel: FileChannel,
    val changed: () -> Long,
) : Closeable by channel

private fun Reader.long() = ByteBuffer.wrap(take(8)).long

internal fun Reader.short() = ByteBuffer.wrap(take(2)).short.toInt() and 0xFFFF

/**
 * Everything that goes over, as one long line of bytes: the files one after the other. It is cut in
 * pieces of the same size, and a small file is only a part of one.
 */
class Tree private constructor(val entries: List<Entry>) {
    /** With `/` between folders, and also at the end when it is a folder. */
    data class Entry(val path: String, val size: Long, val changed: Long) {
        val isFolder
            get() = path.endsWith('/')
    }

    /** Where each one begins in the line. */
    private val starts = LongArray(entries.size)
    val size: Long

    init {
        var at = 0L
        entries.forEachIndexed { i, e ->
            starts[i] = at
            at += e.size
            // the number of a piece has 4 bytes, and one of ours has to fit an Int
            if (e.size < 0 || at < 0 || at / PIECE >= Int.MAX_VALUE) throw BadMessage()
        }
        size = at
    }

    val pieces = ((size + PIECE - 1) / PIECE).toInt()

    fun length(piece: Int) = minOf(PIECE.toLong(), size - piece.toLong() * PIECE).toInt()

    /** The file, where in that file, where in the piece, how much. */
    inline fun parts(piece: Int, each: (entry: Int, at: Long, from: Int, count: Int) -> Unit) {
        val begin = piece.toLong() * PIECE
        val end = begin + length(piece)
        var i = first(begin)
        while (i < entries.size && start(i) < end) {
            val from = maxOf(begin, start(i))
            val count = (minOf(end, start(i) + entries[i].size) - from).toInt()
            if (count > 0) each(i, from - start(i), (from - begin).toInt(), count)
            i++
        }
    }

    fun start(i: Int) = starts[i]

    /** The last one that begins at `at` or before it. */
    fun first(at: Long): Int {
        var low = 0
        var high = starts.size
        while (low < high) {
            val middle = (low + high) / 2
            if (starts[middle] <= at) low = middle + 1 else high = middle
        }
        return low - 1
    }

    /** For each: the length of its path (2), path, size (8), changed (8). */
    val wire
        get() =
            java.io.ByteArrayOutputStream().also { all ->
                java.io.DataOutputStream(all).run {
                    for (e in entries) {
                        val path = e.path.toByteArray()
                        writeShort(path.size)
                        write(path)
                        writeLong(e.size)
                        writeLong(e.changed)
                    }
                }
            }
                .toByteArray()

    override fun equals(other: Any?) = other is Tree && other.entries == entries

    override fun hashCode() = entries.hashCode()

    companion object {
        const val PIECE = 512 shl 10
        private const val MOST = 200_000

        fun of(held: List<Held>) = Tree(held.map { Entry(it.name.asFileName(), it.size, it.changed()) })

        /**
         * From another device, so no name is trusted: none leads out of the folder, and no two are
         * the same, whatever the capitals.
         */
        fun from(wire: ByteArray): Tree {
            val r = Reader(wire)
            val folders = mutableMapOf<String, String>()
            val taken = mutableSetOf<String>()
            fun own(path: String, name: String) =
                path + name.numbered { taken.add((path + it).lowercase()) }
            val entries = mutableListOf<Entry>()
            while (!r.done) {
                val raw = r.take(r.short()).decodeToString()
                val size = r.long()
                val changed = r.long()
                val names = raw.split('/').filter { it.isNotEmpty() }.toMutableList()
                val isFolder = raw.endsWith('/')
                if (names.isEmpty() || isFolder && size != 0L || names.size > 200)
                    throw BadMessage()
                val file = if (isFolder) null else names.removeAt(names.lastIndex)
                var at = ""
                var key = ""
                for (name in names) {
                    val safe = name.asFileName()
                    key += safe.lowercase() + "/"
                    at = folders.getOrPut(key) { own(at, safe) + "/" }
                }
                entries += Entry(if (file == null) at else own(at, file.asFileName()), size, changed)
                if (entries.size > MOST) throw BadMessage()
            }
            if (entries.isEmpty()) throw BadMessage()
            return Tree(entries)
        }
    }
}

/** The key of one try. Every piece goes at most once with it, so its number is a good nonce. */
class Seal(key: ByteArray) {
    private val key = SecretKeySpec(key, "AES")

    /** One for each thread. */
    inner class Hand {
        private val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        private val nonce = ByteBuffer.allocate(12)

        private fun init(mode: Int, piece: Int) =
            cipher.init(
                mode,
                key,
                GCMParameterSpec(128, nonce.putLong(4, piece.toLong()).array()),
            )

        /** Returns how long it became. */
        fun close(piece: Int, plain: ByteArray, n: Int, to: ByteArray, at: Int): Int {
            init(Cipher.ENCRYPT_MODE, piece)
            return cipher.doFinal(plain, 0, n, to, at)
        }

        fun open(piece: Int, sealed: ByteArray, n: Int, to: ByteArray): Int {
            init(Cipher.DECRYPT_MODE, piece)
            return cipher.doFinal(sealed, 0, n, to, 0)
        }
    }
}

/** Reads the pieces, for whoever is free to send the next one. */
class Source(val tree: Tree, private val held: List<Held>, from: Int) {
    private var next = from

    /** How much has left, with what the other side had already. */
    @get:Synchronized
    var sent = minOf(tree.size, from.toLong() * Tree.PIECE)
        private set

    @Synchronized fun take() = if (next < tree.pieces) next++ else null

    @Synchronized
    fun stop() {
        next = tree.pieces
    }

    @Synchronized
    fun left(piece: Int) {
        sent += tree.length(piece)
    }

    fun read(piece: Int, to: ByteArray): Int {
        tree.parts(piece) { entry, at, from, count ->
            val into = ByteBuffer.wrap(to, from, count)
            while (into.hasRemaining()) {
                val n = held[entry].channel.read(into, at + count - into.remaining())
                if (n < 0) throw IOException("shorter than before")
            }
            // after reading: somebody can be saving it right now
            if (held[entry].changed() != tree.entries[entry].changed) throw IOException("changed")
        }
        return tree.length(piece)
    }
}

/** Writes the pieces where they belong, in whatever order they come. */
class Sink(val tree: Tree, private val folder: File) {
    private val hidden = File(folder, PREFIX + randomBytes(8).hex())
    private val have = BooleanArray(tree.pieces)
    private val open = mutableMapOf<Int, FileChannel>()
    private val left = mutableMapOf<Int, Long>()

    @get:Synchronized
    var received = 0L
        private set

    val isFull
        get() = received == tree.size

    /** Everything before this piece is here. */
    @get:Synchronized
    val firstMissing
        get() = have.indexOf(false).let { if (it < 0) have.size else it }

    init {
        if (!hidden.mkdirs()) throw IOException("no folder")
        val made = mutableSetOf<String>()
        for (e in tree.entries) {
            val inside = e.path.substringBeforeLast('/', "")
            if (inside.isNotEmpty() && made.add(inside)) File(hidden, inside).mkdirs()
            if (e.size == 0L && !e.isFolder) file(e).run {
                createNewFile()
                finish(e)
            }
        }
    }

    private fun file(e: Tree.Entry) = File(hidden, e.path)

    private fun finish(e: Tree.Entry) {
        if (e.changed > 0) file(e).setLastModified(e.changed)
    }

    private fun channel(e: Tree.Entry) = FileChannel.open(file(e).toPath(), CREATE, WRITE)

    fun write(piece: Int, data: ByteArray) {
        synchronized(this) {
            if (have[piece]) return
            have[piece] = true
        }
        var out: FileChannel? = null
        try {
            tree.parts(piece) { i, at, from, count ->
                val entry = tree.entries[i]
                val whole = count.toLong() == entry.size
                val to =
                    if (whole) channel(entry).also { out = it }
                    else synchronized(this) { open.getOrPut(i) { channel(entry) } }
                val bytes = ByteBuffer.wrap(data, from, count)
                while (bytes.hasRemaining()) to.write(bytes, at + count - bytes.remaining())
                val done =
                    whole ||
                        synchronized(this) {
                            val rest = (left[i] ?: entry.size) - count
                            if (rest > 0) left[i] = rest
                            else {
                                left -= i
                                open -= i
                            }
                            rest == 0L
                        }
                if (done) {
                    to.close()
                    finish(entry)
                }
            }
        } catch (e: IOException) {
            out?.close()
            synchronized(this) { have[piece] = false }
            throw DiskTrouble(e)
        }
        synchronized(this) { received += tree.length(piece) }
    }

    /** All of it is here: it gets its own name, or one with a number when that is taken. */
    fun finish(): List<File> {
        val tops = tree.entries.map { it.path.substringBefore('/') }.distinct()
        // one at a time: a name that is free must still be free a moment later
        return synchronized(Sink) {
            tops.map { top ->
                val to = File(folder, top.numbered { !File(folder, it).exists() })
                if (!File(hidden, top).renameTo(to)) throw IOException("no name")
                to
            }
        }
            .also { hidden.delete() }
    }

    fun drop() {
        synchronized(this) { open.values.forEach { runCatching { it.close() } } }
        hidden.deleteRecursively()
    }

    companion object {
        const val PREFIX = ".shlorp-"

        /** What an app that was killed left behind. */
        fun tidy(folder: File) {
            folder.listFiles { f -> f.name.startsWith(PREFIX) }?.forEach { it.deleteRecursively() }
        }
    }
}

/** Not the other side: this phone cannot write it. */
class DiskTrouble(why: IOException) : IOException(why)

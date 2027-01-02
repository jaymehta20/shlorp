package app.shlorp

import android.graphics.Bitmap
import android.net.Uri
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.Color
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File
import java.io.FileNotFoundException
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.channels.Channels
import java.security.DigestInputStream
import java.security.MessageDigest

/** At most this many files in one copy. */
const val MAX_FILES = 500

/** A file of a copy: its name, and where it is in the `file` of that. */
class Part(val name: String, val at: Long, val size: Int)

/**
 * One thing that was copied, on any device. The rules for looks and titles are the same as in
 * Clip.swift. Pictures and files live in a `file`: this process runs all day, so its memory has to
 * stay small. `mark` is the hash of it. The `text` of a file is its name, a picture has none.
 * Several files are packed in one, the way they travel, and `parts` says where they are.
 */
class Clip
private constructor(
    val id: String,
    val text: String,
    val file: File?,
    val size: Int,
    private val mark: String,
    val from: String?,
    val parts: List<Part> = if (text.isEmpty()) emptyList() else listOf(Part(text, 0, size)),
    /** Still on the other device: only its name and size are here. */
    val huge: Big? = null,
) {
    enum class Look {
        Text,
        Link,
        Code,
        Color,
        Image,
        File,
        /** A key or a card number: shown as dots. */
        Secret,
    }

    var at = System.currentTimeMillis()
    /** It waited at a computer for so long that nobody expects it on the clipboard any more. */
    var late = false
    val look: Look
    val title: String
    var thumb by mutableStateOf<Bitmap?>(null) // for the list
    var big by mutableStateOf<Bitmap?>(null) // for the big card, only while it is on screen
    /** The devices it was sent to, and the ones that have not said yet that they have it. */
    var sent by mutableStateOf(emptyList<Device>())
    var left by mutableStateOf(emptyList<Device>())
    var flash by mutableStateOf(false) // just sent by hand
    /** How far something huge is, while it is on its way. */
    var moving by mutableStateOf<Progress?>(null)
    /** Where something huge is now that it is here. */
    var there by mutableStateOf(emptyList<File>())
    /** The other device has all of it. */
    var delivered by mutableStateOf(false)
    /** For the app that opens it. */
    var address: Uri? = null
    /** Why it is not. */
    var trouble by mutableStateOf<String?>(null)
    /** Secrets and login codes only stay for a while. */
    var brief = false
    var forgetAt = Long.MAX_VALUE

    init {
        val start = text.take(400).trim()
        val dots = if (file == null && huge == null) hidden(text) else null
        brief = dots != null
        look =
            when {
                huge != null -> Look.File
                file != null -> if (text.isEmpty()) Look.Image else Look.File
                dots != null -> Look.Secret
                COLOR.matches(start) -> Look.Color
                LINK.matches(start) -> Look.Link
                CODE.containsMatchIn(start) -> Look.Code
                else -> Look.Text
            }
        title =
            when (look) {
                Look.Image -> "Photo"
                Look.File -> text
                Look.Secret -> dots!!
                else -> start.replace(SPACES, " ").replace(SCHEME, "")
            }
    }

    val color
        get() = Color(0xFF000000 or title.drop(1).toLong(16))

    val several
        get() = parts.size > 1 || huge != null && huge.count > 1

    val lost
        get() = file?.exists() == false

    /** It is in no list, so nobody needs its files. */
    fun discard() {
        file?.delete()
        huge?.held?.forEach { runCatching { it.close() } }
    }

    fun same(o: Clip) = text == o.text && mark == o.mark

    /** The offer of a file that is here now, because somebody pressed Send after copying it. */
    fun isOffer(of: Clip) =
        huge != null &&
            there.isEmpty() &&
            moving == null &&
            from == of.from &&
            huge.count == of.parts.size &&
            huge.name == of.parts[0].name &&
            huge.size == of.size.toLong()

    /**
     * The whole message, ready to seal. Reads the file, so not on the main thread. Sending again is
     * a new copy, with its own id.
     */
    fun message(id: String = this.id, at: Long = this.at): ByteArray {
        val age = (System.currentTimeMillis() - at).coerceIn(0, UInt.MAX_VALUE.toLong()).toInt()
        val start =
            byteArrayOf(Kind.CLIP) + id.unhex() + ByteBuffer.allocate(4).putInt(age).array()
        if (huge != null) return start + BIG + huge.bytes
        val head =
            start +
                when (look) {
                    Look.Image -> byteArrayOf(IMAGE)
                    Look.File ->
                        if (several) byteArrayOf(FILES)
                        else text.toByteArray().let { byteArrayOf(FILE, it.size.toByte()) + it }
                    else -> byteArrayOf(TEXT)
                }
        if (file == null) return head + text.toByteArray()
        val n = file.length().toInt()
        val all = head.copyOf(head.size + n)
        file.inputStream().use { s ->
            var at = head.size
            while (at < all.size) {
                val got = s.read(all, at, all.size - at)
                if (got < 0) throw BadMessage()
                at += got
            }
        }
        return all
    }

    fun copy(part: Part, to: OutputStream) =
        file!!.inputStream().channel.use { from ->
            val out = Channels.newChannel(to)
            var done = 0L
            while (done < part.size) {
                val n = from.transferTo(part.at + done, part.size - done, out)
                if (n <= 0) throw IOException()
                done += n
            }
        }

    /** For the history on the disk. A picture or a file stays where it is. */
    fun saved(at: Long): ByteArray =
        ByteArrayOutputStream().also { all ->
            DataOutputStream(all).run {
                writeLong(at)
                writeUTF(from ?: "")
                writeUTF(file?.name ?: "")
                writeUTF(mark)
                write(text.toByteArray())
            }
        }
            .toByteArray()

    companion object {
        private const val TEXT: Byte = 1
        private const val IMAGE: Byte = 2
        private const val FILE: Byte = 3
        private const val FILES: Byte = 4
        private const val BIG: Byte = 5
        private val COLOR = Regex("#[0-9a-fA-F]{6}")
        private val LINK = Regex("""https?://\S+|([a-z0-9-]+\.)+[a-z]{2,}/\S*""")
        private val CODE =
            Regex(
                """=>|&&|\|\||</|\{\s*$|;\s*$|\(\)|^(npm|git|cd|sudo|const|let|func|def|import) """,
            )
        private val SPACES = Regex("""\s+""")
        private val SCHEME = Regex("""^https?://(www\.)?""")

        /** Something from this phone. */
        fun of(text: String) =
            clean(text).let { Clip(randomBytes(16).hex(), it, null, it.bytes, "", null) }

        fun of(big: Big, id: String = randomBytes(16).hex(), device: String? = null) =
            Clip(
                id,
                if (big.count == 1) big.name else "${big.count} files: ${big.name}, …",
                null,
                1, // it is not in the history itself
                "${big.size}",
                device,
                huge = big,
            )

        /** Saves a picture, or a file when it has a name. Null when it is over the limit. */
        fun save(
            from: InputStream,
            folder: File,
            name: String = "",
            id: String = randomBytes(16).hex(),
            device: String? = null,
        ): Clip? {
            folder.mkdirs()
            val part = File(folder, "part.$id") // no copy begins like this
            val hash = MessageDigest.getInstance("SHA-256")
            try {
                val size =
                    DigestInputStream(from, hash).use { s ->
                        part.outputStream().use { out ->
                            val b = ByteArray(1 shl 16)
                            var n = 0L
                            while (n <= MAX_CLIP) {
                                val got = s.read(b)
                                if (got < 0) break
                                out.write(b, 0, got)
                                n += got
                            }
                            n
                        }
                    }
                if (size > MAX_CLIP) return null
                val file =
                    File(
                        folder,
                        id +
                            "." +
                            if (name.isEmpty())
                                Model.kindOf(
                                    part.inputStream().use { s ->
                                        ByteArray(16).also { s.read(it) }
                                    },
                                )
                            else name.substringAfterLast('.', "bin"),
                    )
                if (!part.renameTo(file)) throw IOException()
                return Clip(id, name, file, size.toInt(), hash.digest().hex(), device)
            } finally {
                part.delete()
            }
        }

        /** Several files with their names. Null when they are over the limit. */
        fun save(files: List<Pair<String, () -> InputStream>>, folder: File): Clip? {
            folder.mkdirs()
            val id = randomBytes(16).hex()
            val all = File(folder, id)
            try {
                RandomAccessFile(all, "rw").use { out ->
                    val b = ByteArray(1 shl 16)
                    for ((name, open) in files) {
                        val called = name.asFileName().toByteArray()
                        out.writeByte(called.size)
                        out.write(called)
                        val start = out.filePointer + 4
                        out.writeInt(0) // not known yet
                        open().use { from ->
                            while (out.filePointer <= MAX_CLIP) {
                                val got = from.read(b)
                                if (got < 0) break
                                out.write(b, 0, got)
                            }
                        }
                        val end = out.filePointer
                        if (end > MAX_CLIP) {
                            all.delete()
                            return null
                        }
                        out.seek(start - 4)
                        out.writeInt((end - start).toInt())
                        out.seek(end)
                    }
                }
            } catch (e: Exception) {
                all.delete()
                throw e
            }
            return packed(id, all)
        }

        /** Never trusts what is in there, because it can come from another device. */
        private fun packed(
            id: String,
            file: File,
            device: String? = null,
            mark: String? = null,
        ): Clip =
            try {
                val parts = partsOf(file)
                Clip(
                    id,
                    "${parts.size} files: " + parts.take(20).joinToString { it.name },
                    file,
                    parts.sumOf { it.size },
                    mark ?: hashOf(file),
                    device,
                    parts,
                )
            } catch (e: IOException) {
                file.delete()
                throw e
            }

        private fun hashOf(file: File) =
            MessageDigest.getInstance("SHA-256").let { hash ->
                file.inputStream().use { from ->
                    val b = ByteArray(1 shl 16)
                    while (true) {
                        val n = from.read(b)
                        if (n < 0) break
                        hash.update(b, 0, n)
                    }
                }
                hash.digest().hex()
            }

        private fun partsOf(file: File) =
            RandomAccessFile(file, "r").use { all ->
                val names = mutableSetOf<String>()
                val parts = mutableListOf<Part>()
                while (all.filePointer < all.length()) {
                    val raw = ByteArray(all.readUnsignedByte()).also(all::readFully)
                    val size = all.readInt()
                    val at = all.filePointer
                    if (
                        raw.isEmpty() ||
                            size < 0 ||
                            at + size > all.length() ||
                            parts.size == MAX_FILES
                    )
                        throw BadMessage()
                    val name = raw.words().asFileName().numbered { names.add(it.lowercase()) }
                    parts += Part(name, at, size)
                    all.seek(at + size)
                }
                if (parts.size < 2 || parts.all { it.size == 0 }) throw BadMessage()
                parts
            }

        /** What `saved` made. */
        fun load(id: String, saved: ByteArray, folder: File): Clip {
            val r = DataInputStream(saved.inputStream())
            val at = r.readLong()
            val from = r.readUTF().ifEmpty { null }
            val name = r.readUTF()
            val mark = r.readUTF()
            val text = r.readBytes().decodeToString()
            val file = File(folder, name)
            if (name.isNotEmpty() && !file.exists()) throw FileNotFoundException()
            return when (name) {
                "" -> Clip(id, text, null, text.bytes, mark, from)
                id -> packed(id, file, from, mark)
                else -> Clip(id, text, file, file.length().toInt(), mark, from)
            }.also { it.at = at }
        }

        /**
         * `began`: when its first byte came in. A photo can take seconds, and what was copied
         * meanwhile is newer.
         */
        fun fromMessage(
            m: ByteArray,
            folder: File,
            device: String,
            began: Long = System.currentTimeMillis(),
        ): Clip {
            if (m.size < 23 || m[21] !in TEXT..BIG) throw BadMessage()
            val id = m.copyOfRange(1, 17).hex()
            val at = began - ByteBuffer.wrap(m, 17, 4).int.toUInt().toLong()
            val clip =
                if (m[21] == BIG) of(Big.from(m.copyOfRange(22, m.size)), id, device)
                else if (m[21] == FILES) {
                    if (m.size - 22 > MAX_CLIP) throw BadMessage()
                    folder.mkdirs()
                    val part = File(folder, "part.$id")
                    val file = File(folder, id)
                    try {
                        part.outputStream().use { it.write(m, 22, m.size - 22) }
                        if (!part.renameTo(file)) throw IOException()
                    } finally {
                        part.delete()
                    }
                    packed(id, file, device)
                } else if (m[21] != TEXT) {
                    val named = if (m[21] == FILE) 1 + (m[22].toInt() and 255) else 0
                    val start = 22 + named
                    if (m.size <= start || named == 1) throw BadMessage()
                    val name = if (named == 0) "" else m.words(23, start).asFileName()
                    save(m.inputStream(start, m.size - start), folder, name, id, device)
                        ?: throw BadMessage()
                } else m.words(22, m.size).let { Clip(id, it, null, it.bytes, "", device) }
            return clip.also { it.at = at }
        }
    }
}

/** Damaged text is refused, as the other apps do, and not changed without a word. */
internal fun ByteArray.words(from: Int = 0, to: Int = size) =
    try {
        decodeToString(from, to, throwOnInvalidSequence = true)
    } catch (_: CharacterCodingException) {
        throw BadMessage()
    }

/** What it takes on the way. */
private val String.bytes
    get() = toByteArray().size

/** With a number when it is taken: "Film 2.mkv", and ".env 2". */
fun String.numbered(isFree: (String) -> Boolean): String {
    val dot = lastIndexOf('.')
    val end = if (dot < 1 || indexOf(' ', dot) > 0) "" else drop(dot)
    var name = this
    var turn = 2
    while (!isFree(name)) name = "${dropLast(end.length)} ${turn++}$end"
    return name
}

/** Safe as the name of a file on every system, because it can come from another device. */
fun String.asFileName(): String {
    val name =
        // letters that change direction can make "gpj.exe" look like "exe.jpg"
        replace(Regex("[\\u200E\\u200F\\u202A-\\u202E\\u2066-\\u2069]"), "")
            .replace(Regex("""[\x00-\x1F\x7F/\\:*?"<>|]"""), "_")
            .trimStart(' ')
            .trimEnd(' ', '.')
    if (name.isEmpty()) return "File"
    var stem = name.substringBeforeLast('.')
    var kind = name.drop(stem.length)
    if (kind.toByteArray().size > 20) {
        stem = name
        kind = ""
    }
    while ((stem + kind).toByteArray().size > 180) stem =
        stem.dropLast(if (stem.last().isLowSurrogate()) 2 else 1)
    // Windows drops these at the end, and it would be another name
    if (kind.isEmpty()) stem = stem.trimEnd(' ', '.')
    return (stem + kind).ifEmpty { "File" }
}

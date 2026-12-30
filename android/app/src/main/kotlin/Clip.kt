package app.shlorp

import android.graphics.Bitmap
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.Color
import java.io.File
import java.io.InputStream
import java.nio.ByteBuffer
import java.security.DigestInputStream
import java.security.MessageDigest

/**
 * One thing that was copied, on any device. The rules for looks and titles are the same as in
 * Clip.swift. Pictures live in a file: this process runs all day, so its memory has to stay small.
 * `mark` is the hash of the file.
 */
class Clip
private constructor(
    val id: String,
    val text: String,
    val file: File?,
    val size: Int,
    private val mark: String,
    val from: String?,
) {
    enum class Look {
        Text,
        Link,
        Code,
        Color,
        Image,
    }

    var at = System.currentTimeMillis()
    val look: Look
    val title: String
    var thumb by mutableStateOf<Bitmap?>(null) // for the list
    var big by mutableStateOf<Bitmap?>(null) // for the big card, only while it is on screen
    /** The devices it was sent to, and the ones that have not said yet that they have it. */
    var sent by mutableStateOf(emptyList<Device>())
    var left by mutableStateOf(emptyList<Device>())
    var flash by mutableStateOf(false) // just sent by hand

    init {
        val start = text.take(400).trim()
        look =
            when {
                file != null -> Look.Image
                COLOR.matches(start) -> Look.Color
                LINK.matches(start) -> Look.Link
                CODE.containsMatchIn(start) -> Look.Code
                else -> Look.Text
            }
        title = if (file != null) "Photo" else start.replace(SPACES, " ").replace(SCHEME, "")
    }

    val color
        get() = Color(0xFF000000 or title.drop(1).toLong(16))

    val lost
        get() = file?.exists() == false

    fun same(o: Clip) = text == o.text && mark == o.mark

    /**
     * The whole message, ready to seal. Reads the file, so not on the main thread. Sending again is
     * a new copy, with its own id.
     */
    fun message(id: String = this.id, at: Long = this.at): ByteArray {
        val age = (System.currentTimeMillis() - at).coerceIn(0, UInt.MAX_VALUE.toLong()).toInt()
        val head =
            byteArrayOf(Kind.CLIP) +
                id.unhex() +
                ByteBuffer.allocate(4).putInt(age).array() +
                (if (file == null) TEXT else IMAGE)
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

    companion object {
        private const val TEXT: Byte = 1
        private const val IMAGE: Byte = 2
        private val COLOR = Regex("#[0-9a-fA-F]{6}")
        private val LINK = Regex("""https?://\S+|([a-z0-9-]+\.)+[a-z]{2,}/\S*""")
        private val CODE =
            Regex(
                """=>|&&|\|\||</|\{\s*$|;\s*$|\(\)|^(npm|git|cd|sudo|const|let|func|def|import) """,
            )
        private val SPACES = Regex("""\s+""")
        private val SCHEME = Regex("""^https?://(www\.)?""")

        fun of(text: String) = Clip(randomBytes(16).hex(), text, null, text.length, "", null)

        /** Saves a picture. Null when it is over the limit. */
        fun picture(
            from: InputStream,
            folder: File,
            id: String = randomBytes(16).hex(),
            device: String? = null,
        ): Clip? {
            folder.mkdirs()
            val part = File(folder, "$id.part")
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
                            Model.kindOf(
                                part.inputStream().use { s -> ByteArray(16).also { s.read(it) } },
                            ),
                    )
                part.renameTo(file)
                return Clip(id, "", file, size.toInt(), hash.digest().hex(), device)
            } finally {
                part.delete()
            }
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
            if (m.size < 23 || m[21] !in TEXT..IMAGE) throw BadMessage()
            val id = m.copyOfRange(1, 17).hex()
            val at = began - ByteBuffer.wrap(m, 17, 4).int.toUInt().toLong()
            val clip =
                if (m[21] == IMAGE)
                    picture(m.inputStream(22, m.size - 22), folder, id, device)
                        ?: throw BadMessage()
                else m.decodeToString(22, m.size).let { Clip(id, it, null, it.length, "", device) }
            return clip.also { it.at = at }
        }
    }
}

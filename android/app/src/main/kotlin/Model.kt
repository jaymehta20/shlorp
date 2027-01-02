package app.shlorp

import android.app.DownloadManager
import android.content.ClipData
import android.content.ClipboardManager
import android.content.ContentValues
import android.content.Context
import android.content.Intent
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.graphics.Bitmap
import android.graphics.ImageDecoder
import android.graphics.drawable.Icon
import android.media.MediaScannerConnection
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.os.PersistableBundle
import android.os.SystemClock
import android.provider.MediaStore
import android.provider.OpenableColumns
import android.system.ErrnoException
import android.system.Os
import android.webkit.MimeTypeMap
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.core.content.FileProvider
import java.io.File
import java.io.FileInputStream
import java.io.FilterInputStream
import java.io.IOException
import java.io.InputStream
import java.util.concurrent.atomic.AtomicLong
import kotlin.math.sqrt
import kotlinx.coroutines.Dispatchers.IO
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** What is on the big card, and if it fell out of the camera hole. */
class Shown(val clip: Clip, val fell: Boolean)

/** The history, the phone's clipboard, and what the screen shows. Main thread only. */
class Model(private val app: App) {
    val clips = mutableStateListOf<Clip>()
    /** The big card: what is on the phone's clipboard, or a file. */
    var shown by mutableStateOf<Shown?>(null)
        private set

    /** The copy that just left the big card. */
    var gone by mutableStateOf<Clip?>(null)
        private set

    private val store = app.getSharedPreferences("board", Context.MODE_PRIVATE)
    /** When the copy we looked at last was made. */
    private var readAt = 0L
    /** The picture on the phone's clipboard: other apps read our file when they paste it. */
    private var lent = store.getString("lent", null)

    /** Pictures and files. Not the cache folder: Android empties that when it likes. */
    private val folder = File(app.filesDir, "copies")
    private val shelf = Shelf(File(app.filesDir, "history"), folder)
    val codes = Codes(app)
    val link = Link(app, app.scope, folder, ::arrived, codes::listen, ::moved, ::ended, ::say)

    val updater = Updater(app)
    val guide = Guide(app, link)
    val files = Files(app)
    private val board = app.getSystemService(ClipboardManager::class.java)

    /** The history is here. Until then the list is not empty, it is unknown. */
    var loaded by mutableStateOf(false)
        private set

    init {
        link.changed = {
            if (link.devices.isEmpty()) Stay.stop(app)
            guide.look()
            app.scope.launch { introduce() }
        }
        app.scope.launch { introduce() }
        // read off the screen: what adds to the history or saves it waits for `link.restored`
        app.scope.launch {
            clips +=
                withContext(IO) {
                    shelf.read().also { old ->
                        val used = old.mapNotNull { it.file?.name } + lent
                        folder.listFiles()?.forEach { if (it.name !in used) it.delete() }
                    }
                }
            clips.forEach { link.seen += it.id }
            loaded = true
            link.restore(clips)
        }
    }

    /** At once when the history is here, or else as soon as it is, in the order of the calls. */
    fun whenLoaded(then: () -> Unit) {
        if (link.restored.isCompleted) return then()
        app.scope.launch {
            link.restored.join()
            then()
        }
    }

    var forgetAfter = 600_000L

    /** Secrets and login codes that were here long enough. */
    private fun forget() =
        clips.filter { it.forgetAt <= System.currentTimeMillis() }.forEach(::delete)

    /** Only from this list. What the clipboard has stays there. */
    fun delete(clip: Clip) {
        link.forgetWaiting(clip)
        link.carry.stop(clip)
        if (shown?.clip === clip) shown = null
        if (gone === clip) gone = null
        drop { it === clip }
        link.carry.keep(clips)
    }

    /** Newest first; one that arrives late takes its place in time. */
    private fun add(clip: Clip) {
        if (clip.brief) {
            clip.forgetAt = System.currentTimeMillis() + forgetAfter
            app.scope.launch {
                delay(forgetAfter + 50) // longer when the phone sleeps: then read() does it
                forget()
            }
        }
        drop { it !== clip && it.left.isEmpty() && (it.same(clip) || it.isOffer(clip)) }
        clips.remove(clip)
        clips.add(
            clips.indexOfFirst { it.at <= clip.at }.let { if (it < 0) clips.size else it },
            clip,
        )
        var disk = 128L shl 20
        var memory = 16L shl 20
        val old =
            clips.drop(100) +
                clips.filter {
                    if (it.file != null) {
                        disk -= it.size
                        disk < 0
                    } else {
                        memory -= it.size
                        memory < 0
                    }
                }
        drop { it in old && it !== clip && it !== shown?.clip && it.left.isEmpty() }
        link.carry.keep(clips)
    }

    private fun drop(which: (Clip) -> Boolean) {
        val out = clips.filter(which)
        clips.removeAll(out)
        out.forEach { if (it.file?.name != lent) it.file?.delete() }
        val now = clips.toList()
        app.scope.launch { shelf.keep(now) }
    }

    private fun lend(file: File?) {
        val old = lent
        lent = file?.name
        store.edit().putString("lent", lent).apply()
        if (old != null && old != lent && clips.none { it.file?.name == old })
            File(folder, old).delete()
    }

    private fun show(clip: Clip, fell: Boolean = false) {
        shown?.clip?.let { if (it !== clip) it.big = null }
        gone = null
        shown = Shown(clip, fell)
    }

    /** The small picture for the list. After a restart nobody has made it yet. */
    suspend fun preview(clip: Clip) {
        if (clip.file != null && clip.look == Clip.Look.Image && clip.thumb == null)
            clip.thumb = withContext(IO) { decode(clip.file, 120) }
    }

    /** The screen asks for the big picture when it shows one, and only then. */
    suspend fun enlarge(clip: Clip) {
        if (clip.file != null && clip.look == Clip.Look.Image && clip.big == null)
            clip.big = withContext(IO) { decode(clip.file, 1080) }
    }

    /** Nobody is looking any more: give the memory back. */
    fun rest() {
        if (link.devices.isNotEmpty()) link.stopPairing()
        clips.forEach { it.big = null }
        shown?.clip?.big = null
        // Android only tidies up apps it may stop, and this one stays
        app.scope.launch {
            delay(1500)
            withContext(IO) { Runtime.getRuntime().gc() }
        }
    }

    /**
     * From another device: straight onto the phone's clipboard, unless something newer is there
     * already, or it comes too late.
     */
    private fun arrived(clip: Clip) {
        app.scope.launch {
            read() // something copied here a moment ago must not be lost under this one
            add(clip)
            val newest = clips.firstOrNull() === clip && !clip.late
            if (newest) write(clip) // ready to paste before the picture for the screen is made
            val before = shown
            preview(clip)
            if (link.visible) enlarge(clip)
            // while it decoded, something newer may have come
            if (newest && clips.firstOrNull() === clip) {
                if (shown === before) show(clip, fell = link.visible)
                if (guide.lesson == Lesson.Copy) guide.lesson = Lesson.Got
                // who copies a file often only moves it, so its name alone is no news
                if (clip.look == Clip.Look.File && clip.huge == null && !link.visible)
                    files.tell(clip)
            }
            if (clip.file != null && !link.visible)
                rest() // a photo passes through memory several times
        }
    }

    fun send(clip: Clip, to: List<Device> = link.targets) {
        if (clip.huge != null && to.any { it.near } && to.none { it.big || !it.near })
            say("Update Shlorp there to get something this big")
        clip.at = System.currentTimeMillis()
        add(clip)
        link.send(clip, to)
        guide.lesson = null // that is all there is to learn
        shown?.clip?.big = null
        shown = null
        gone = clip
    }

    private fun moved(clip: Clip) {
        if (!link.visible) files.moving(clip)
    }

    /** Something huge came to an end, on its way here or from here. */
    private fun ended(clip: Clip, how: Ended, there: List<File>) {
        files.done(clip)
        when (how) {
            Ended.Here -> {
                clip.there = there
                MediaScannerConnection.scanFile(
                    app,
                    there.map { it.path }.toTypedArray(),
                    null,
                ) { _, uri -> if (there.size == 1 && there[0].isFile) clip.address = uri }
                if (link.visible) show(clip) else files.tell(clip)
            }
            Ended.Sent -> {
                clip.delivered = true
                clip.flash = true
                app.scope.launch {
                    delay(1500)
                    clip.flash = false
                }
            }
            Ended.Stopped -> {}
            Ended.Gone -> clip.trouble = "Not there any more"
            Ended.NoRoom -> clip.trouble = "Not enough room"
            Ended.Failed -> clip.trouble = "It could not be saved"
        }
        link.carry.keep(clips)
    }

    /**
     * From a row: it goes there, and the phone's own clipboard stays as it is. `before`: who got it
     * a moment ago, from the same sheet.
     */
    fun sendRow(clip: Clip, to: List<Device>, before: List<Device> = emptyList()) {
        if (clip === shown?.clip) return send(clip, to)
        link.send(clip, to)
        clip.sent = before + to
        clip.flash = true // the row says "Sent" once they have it
        app.scope.launch {
            snapshotFlow { clip.left.isEmpty() }.first { it }
            delay(1500)
            clip.flash = false
        }
    }

    fun pick(clip: Clip) {
        write(clip)
        show(clip)
    }

    fun clear() = whenLoaded {
        link.forgetWaiting()
        clips.toList().forEach(link.carry::stop)
        shown = null
        gone = null
        drop { true }
        link.carry.keep(clips)
    }

    /** Your devices, one by one, in the share sheet and behind a long press on the icon. */
    private fun introduce() {
        if (BuildConfig.TRIAL) return
        val all = link.devices.toList()
        val list =
            if (all.size < 2) emptyList()
            else
                all.take(4).map { d ->
                    ShortcutInfo.Builder(app, d.id)
                        .setShortLabel(d.name)
                        .setIcon(
                            Icon.createWithResource(
                                app,
                                if (d.kind == PHONE) R.drawable.ic_phone_round
                                else R.drawable.ic_laptop_round,
                            ),
                        )
                        .setCategories(setOf("app.shlorp.DEVICE"))
                        .setIntent(
                            Intent(app, SendCopy::class.java)
                                .setAction(Intent.ACTION_SEND)
                                .putExtra(Intent.EXTRA_SHORTCUT_ID, d.id),
                        )
                        .build()
                }
        runCatching { app.getSystemService(ShortcutManager::class.java).dynamicShortcuts = list }
    }

    fun say(text: String) = Toast.makeText(app, text, Toast.LENGTH_LONG).show()

    // MARK: the phone's clipboard

    /** Android apps do not take a file from the clipboard, so what was there can stay. */
    private fun write(clip: Clip) {
        if (clip.look == Clip.Look.File) return
        if (BuildConfig.TRIAL) {
            trialBoard = clip.title
            return lend(clip.file)
        }
        val data =
            if (clip.file == null) ClipData.newPlainText("Shlorp", clip.text)
            else ClipData.newUri(app.contentResolver, "Shlorp", address(clip))
        if (clip.look == Clip.Look.Secret) // Android and keyboards then hide it too
            data.description.extras = PersistableBundle().apply { putBoolean(SENSITIVE, true) }
        runCatching { board.setPrimaryClip(data) }
            .onSuccess { lend(clip.file) }
            .onFailure { say("Android refused this copy. It may be too long.") }
    }

    /** For other apps to read it. */
    private fun address(clip: Clip) =
        FileProvider.getUriForFile(
            app,
            app.packageName + ".files",
            clip.file!!,
            clip.text.ifEmpty { clip.file.name },
        )

    private fun typeOf(name: String) =
        MimeTypeMap.getSingleton()
            .getMimeTypeFromExtension(name.substringAfterLast('.', "").lowercase())

    fun open(clip: Clip) {
        files.done(clip)
        val at =
            if (clip.huge == null) address(clip)
            else
                clip.address
                    ?: return app.startActivity(
                        Intent(DownloadManager.ACTION_VIEW_DOWNLOADS)
                            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
                    )
        val look =
            Intent(Intent.ACTION_VIEW)
                .setDataAndType(at, typeOf(clip.text) ?: "*/*")
                .addFlags(
                    Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK,
                )
        runCatching { app.startActivity(look) }
            .onFailure { say("No app on this phone opens this. You can save it.") }
    }

    fun save(clip: Clip) {
        files.done(clip)
        app.scope.launch {
            val saved =
                withContext(IO) {
                    val all = app.contentResolver
                    val there = mutableListOf<Uri>()
                    runCatching {
                        for (part in clip.parts) {
                            val card = ContentValues()
                            card.put(MediaStore.Downloads.DISPLAY_NAME, part.name)
                            card.put(
                                MediaStore.Downloads.MIME_TYPE,
                                typeOf(part.name) ?: "application/octet-stream",
                            )
                            there += all.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, card)!!
                            all.openOutputStream(there.last())!!.use { clip.copy(part, it) }
                        }
                    }
                        .onFailure { there.forEach { half -> all.delete(half, null, null) } }
                }
            say(if (saved.isSuccess) "Saved in Downloads" else "It could not be saved")
        }
    }

    /**
     * Android only lets us read it while Shlorp is on screen and has the focus. It never leaves by
     * itself: you may have copied it hours ago, for something else.
     */
    fun read() {
        forget()
        if (BuildConfig.TRIAL || guide.lesson == Lesson.Copy) return
        val about = board.primaryClipDescription ?: return
        if (about.timestamp == readAt) return
        readAt = about.timestamp
        if (about.extras?.getBoolean(SENSITIVE) == true)
            return // passwords stay where they are
        val data = board.primaryClip ?: return
        if (data.itemCount == 0) return
        val item = data.getItemAt(0)
        val uri = item.uri
        if (uri?.authority == app.packageName + ".files")
            return whenLoaded {
                clips
                    .firstOrNull { it.id == uri.lastPathSegment?.substringBefore('.') }
                    ?.let { if (shown?.clip !== it) show(it) }
            }
        fun show(new: Clip) {
            new.at = about.timestamp
            copied(new)
        }
        if (uri != null && (about.hasMimeType("image/*") || item.text == null))
            return load(urisOf(data), then = ::show)
        val text = item.text?.toString() ?: return
        if (text.isNotBlank()) show(Clip.of(text))
    }

    /**
     * The quick settings button and the icon's own menu: whatever is on the clipboard, because you
     * asked.
     */
    fun grab(then: (Clip?) -> Unit) {
        if (BuildConfig.TRIAL) return then(Clip.of(trialBoard))
        val about = board.primaryClipDescription
        val data = board.primaryClip
        if (about == null || data == null || data.itemCount == 0) {
            say("Nothing on the clipboard")
            return then(null)
        }
        if (about.extras?.getBoolean(SENSITIVE) == true) {
            say("This looks like a password, so it stays here")
            return then(null)
        }
        readAt = about.timestamp
        val item = data.getItemAt(0)
        val uri = item.uri
        whenLoaded {
            clips
                .firstOrNull {
                    uri?.authority == app.packageName + ".files" &&
                        it.id == uri.lastPathSegment?.substringBefore('.')
                }
                ?.let {
                    return@whenLoaded then(it)
                }
            if (uri != null && (about.hasMimeType("image/*") || item.text == null))
                return@whenLoaded load(urisOf(data), { then(null) }) { then(it) }
            then(
                item.text?.toString()?.takeIf { it.isNotBlank() }?.let(::known)
                    ?: null.also { say("Nothing on the clipboard") },
            )
        }
    }

    /** Copied files come one by one. */
    private fun urisOf(data: ClipData) =
        (0 until data.itemCount).mapNotNull { data.getItemAt(it).uri }

    private fun known(text: String) =
        Clip.of(text).let { c -> clips.firstOrNull { it.same(c) } ?: c }

    /** Something new on the phone's clipboard. It waits on the big card until you send it. */
    fun copied(new: Clip): Unit = whenLoaded {
        val clip = clips.firstOrNull { it.same(new) } ?: new
        if (clip !== new) new.discard()
        if (clip === shown?.clip) return@whenLoaded
        clip.at = maxOf(clip.at, new.at)
        add(clip)
        show(clip)
    }

    /** A picture, a file, or several of them. */
    fun load(uris: List<Uri>, failed: () -> Unit = {}, then: (Clip) -> Unit) {
        if (uris.size > MAX_HELD) {
            say("Too many to send. $MAX_HELD files is the limit.")
            return failed()
        }
        // an app that stops giving must not leave an unseen screen open; a slow one goes on
        val beat = AtomicLong(SystemClock.uptimeMillis())
        var late = false
        val watch =
            app.scope.launch {
                while (true) {
                    val left = beat.get() + STUCK - SystemClock.uptimeMillis()
                    if (left <= 0) break
                    delay(left)
                }
                late = true
                say("The other app took too long to give it.")
                failed()
            }
        app.scope.launch {
            link.restored.join() // `take` writes into the folder that is cleaned up then
            beat.set(SystemClock.uptimeMillis())
            val clip = runCatching {
                withContext(IO) { take(uris) { beat.set(SystemClock.uptimeMillis()) } }
            }
            watch.cancel()
            val got = clip.getOrNull()
            if (late) return@launch got?.discard() ?: Unit
            got?.let { preview(it) }
            if (got != null && got.size > 0) return@launch then(got)
            got?.file?.delete()
            say(
                if (got != null) "This file is empty."
                else if (clip.isSuccess) "Too big to send. 64 MB is the limit."
                else "This could not be opened.",
            )
            failed()
        }
    }

    /** In a message when all of it fits, or else held open until it goes. Null when too big. */
    private fun take(uris: List<Uri>, beat: () -> Unit): Clip? {
        val open = mutableListOf<ParcelFileDescriptor>()
        var held = false
        try {
            uris.mapTo(open) { open(it, beat).also { beat() } }
            val size = open.sumOf { it.statSize }
            if (size <= MAX_CLIP && uris.size <= MAX_FILES) {
                // from what is open already: some apps give it only once
                fun from(i: Int) =
                    Beating(
                        FileInputStream(open[i].fileDescriptor).apply { channel.position(0) },
                        beat,
                    )
                return if (uris.size == 1) one(uris[0]) { from(0) }
                else
                    Clip.save(
                        uris.mapIndexed { i, uri ->
                            nameOf(uri).also { beat() } to { from(i) }
                        },
                        folder,
                    )
            }
            val names = uris.map { nameOf(it).asFileName().also { beat() } }
            val files =
                names.zip(open) { name, file ->
                    val channel = ParcelFileDescriptor.AutoCloseInputStream(file).channel
                    Held(name, file.statSize, channel) {
                        try {
                            Os.fstat(file.fileDescriptor).st_mtime * 1000
                        } catch (e: ErrnoException) {
                            throw IOException(e) // closed, because nobody gets it any more
                        }
                    }
                }
            val big = Clip.of(Big(names[0], size, files.size, held = files))
            held = true
            return big
        } finally {
            if (!held) open.forEach { it.close() }
        }
    }

    private fun open(uri: Uri, beat: () -> Unit): ParcelFileDescriptor {
        val file = app.contentResolver.openFileDescriptor(uri, "r")!!
        if (file.statSize >= 0) return file
        // a few apps give it as a stream that can be read once
        val copy = File(folder, "held." + randomBytes(8).hex())
        folder.mkdirs()
        try {
            ParcelFileDescriptor.AutoCloseInputStream(file).use { from ->
                copy.outputStream().use { Beating(from, beat).copyTo(it) }
            }
            return ParcelFileDescriptor.open(copy, ParcelFileDescriptor.MODE_READ_ONLY)
        } finally {
            copy.delete() // it stays for as long as we have it open
        }
    }

    /** A picture that every device can read, or else a file with its name. */
    private fun one(uri: Uri, read: () -> InputStream): Clip? {
        val type = app.contentResolver.getType(uri)
        if (type?.startsWith("image/") != false) {
            val c = Clip.save(read(), folder) ?: return null
            if (c.file!!.extension != "bin") return c
            // a GIF, say: the computer gets a PNG
            val png = File(folder, c.id + ".png.tmp")
            try {
                decode(c.file, 4096)?.let { b ->
                    png.outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 100, it) }
                    return Clip.save(png.inputStream(), folder)
                }
            } finally {
                png.delete()
                c.file.delete()
            }
        }
        return Clip.save(read(), folder, nameOf(uri).asFileName())
    }

    private fun nameOf(uri: Uri): String {
        val from = app.contentResolver
        var name =
            from.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
                if (it.moveToFirst()) it.getString(0) else null
            } ?: uri.lastPathSegment?.substringAfterLast('/') ?: ""
        if ('.' !in name)
            MimeTypeMap.getSingleton().getExtensionFromMimeType(from.getType(uri))
                ?.let { name += ".$it" }
        return name
    }

    /** Says that it still comes. */
    private class Beating(from: InputStream, private val beat: () -> Unit) :
        FilterInputStream(from) {
        override fun read(b: ByteArray, off: Int, len: Int) =
            super.read(b, off, len).also { beat() }
    }

    companion object {
        /** Every one of them stays open. */
        private const val MAX_HELD = 2000
        private const val STUCK = 60_000L
        private const val SENSITIVE = "android.content.extra.IS_SENSITIVE"
        var trialBoard = ""
        var trialLight by mutableStateOf(false)

        /** The four picture kinds both devices can read, by their first bytes. */
        fun kindOf(b: ByteArray): String {
            fun at(i: Int, s: String) =
                b.size > i + s.length && s.indices.all { b[i + it] == s[it].code.toByte() }
            return when {
                at(1, "PNG") -> "png"
                b.size > 3 && b[0] == 0xFF.toByte() && b[1] == 0xD8.toByte() -> "jpg"
                at(0, "RIFF") && at(8, "WEBP") -> "webp"
                at(4, "ftyphei") || at(4, "ftypmif1") -> "heic"
                else -> "bin"
            }
        }

        fun decode(file: File, width: Int): Bitmap? = runCatching {
            ImageDecoder.decodeBitmap(ImageDecoder.createSource(file)) { d, info, _ ->
                d.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
                val (w, h) = info.size.width.toFloat() to info.size.height.toFloat()
                // Android does not draw one of 100 MB, and a narrow one can be very long
                val r = minOf(width / minOf(w, h), sqrt(16_000_000 / w / h))
                if (r < 1) {
                    val s = minOf(r, 4096 / maxOf(w, h))
                    d.setTargetSize(
                        (w * s).toInt().coerceAtLeast(1),
                        (h * s).toInt().coerceAtLeast(1),
                    )
                }
            }
        }
            .getOrNull()
    }
}

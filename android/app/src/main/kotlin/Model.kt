package app.shlorp

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.graphics.Bitmap
import android.graphics.ImageDecoder
import android.graphics.drawable.Icon
import android.net.Uri
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.content.FileProvider
import java.io.File
import kotlinx.coroutines.Dispatchers.IO
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * What is on the big card, how it got there, and if it leaves again by itself because it is already
 * on its way.
 */
class Shown(val clip: Clip, val fell: Boolean, val leaves: Boolean)

/** The history, the phone's clipboard, and what the screen shows. Main thread only. */
class Model(private val app: App) {
    val clips = mutableStateListOf<Clip>()
    /** The big card: what is on the phone's clipboard. */
    var shown by mutableStateOf<Shown?>(null)
        private set

    /** The copy that just left the big card. */
    var gone by mutableStateOf<Clip?>(null)
        private set

    /**
     * When the copy we looked at last was made. Kept, so a restart does not send it again. Only the
     * time, never the copy.
     */
    private val store = app.getSharedPreferences("board", Context.MODE_PRIVATE)
    private var readAt = 0L
    /** The picture on the phone's clipboard: other apps read our file when they paste it. */
    private var lent = store.getString("lent", null)

    /**
     * Pictures of this run. The history is not kept, so neither are they. Not the cache folder:
     * Android empties that when it likes.
     */
    private val folder =
        File(app.filesDir, "copies").apply {
            listFiles()?.forEach { if (it.name != lent) it.delete() }
        }
    val codes = Codes(app)
    val link = Link(app, app.scope, folder, ::arrived, codes::listen)

    val updater = Updater(app)
    private val board = app.getSystemService(ClipboardManager::class.java)

    init {
        link.changed = {
            if (link.devices.isEmpty()) Stay.stop(app)
            app.scope.launch { introduce() }
        }
        app.scope.launch { introduce() }
    }

    /** Newest first; one that arrives late takes its place in time. */
    private fun add(clip: Clip) {
        drop { it !== clip && it.same(clip) && it.left.isEmpty() }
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
    }

    private fun drop(which: (Clip) -> Boolean) {
        val out = clips.filter(which)
        clips.removeAll(out)
        out.forEach { if (it.file?.name != lent) it.file?.delete() }
    }

    private fun lend(file: File?) {
        val old = lent
        lent = file?.name
        store.edit().putString("lent", lent).apply()
        if (old != null && old != lent && clips.none { it.file?.name == old })
            File(folder, old).delete()
    }

    private fun show(clip: Clip, fell: Boolean = false, leaves: Boolean = false) {
        shown?.clip?.let { if (it !== clip) it.big = null }
        gone = null
        shown = Shown(clip, fell, leaves)
    }

    /** The screen asks for the big picture when it shows one, and only then. */
    suspend fun enlarge(clip: Clip) {
        if (clip.file != null && clip.big == null)
            clip.big = withContext(IO) { decode(clip.file, 1080) }
    }

    /** Nobody is looking any more: give the memory back. */
    fun rest() {
        shown?.let { if (it.leaves) left(it) }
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
     * already.
     */
    private fun arrived(clip: Clip) {
        app.scope.launch {
            if (clip.file != null) {
                clip.thumb = withContext(IO) { decode(clip.file, 120) }
                if (link.visible) enlarge(clip)
            }
            add(clip)
            if (clips.first() === clip) {
                write(clip)
                show(clip, fell = link.visible)
            }
            if (clip.file != null && !link.visible)
                rest() // a photo passes through memory several times
        }
    }

    fun send(clip: Clip, to: List<Device> = link.targets) {
        if (clip.size > MAX_CLIP) return say("Too big to send. 64 MB is the limit.")
        clip.at = System.currentTimeMillis()
        add(clip)
        link.send(clip, to)
        shown?.clip?.big = null
        shown = null
        gone = clip
    }

    /** From a row: it goes there, and the phone's own clipboard stays as it is. */
    fun sendRow(clip: Clip, to: List<Device>) {
        if (clip === shown?.clip) return send(clip, to)
        link.send(clip, to)
        clip.flash = true
        app.scope.launch {
            delay(1500)
            clip.flash = false
        }
    }

    /** The card has flown away. */
    fun left(s: Shown) {
        if (shown === s) {
            s.clip.big = null
            shown = null
            gone = s.clip
        }
    }

    fun pick(clip: Clip) {
        write(clip)
        show(clip)
    }

    fun clear() {
        link.forgetWaiting()
        shown = null
        gone = null
        drop { true }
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

    private fun write(clip: Clip) {
        if (BuildConfig.TRIAL) {
            trialBoard = clip.title
            return lend(clip.file)
        }
        val data =
            if (clip.file == null) ClipData.newPlainText("Shlorp", clip.text)
            else
                ClipData.newUri(
                    app.contentResolver,
                    "Shlorp",
                    FileProvider.getUriForFile(app, app.packageName + ".files", clip.file),
                )
        runCatching { board.setPrimaryClip(data) }
            .onSuccess { lend(clip.file) }
            .onFailure { say("Android refused this copy. It may be too long.") }
    }

    /**
     * Android only lets us read it while Shlorp is on screen and has the focus. A copy we have not
     * seen goes out at once.
     */
    fun read() {
        if (BuildConfig.TRIAL) return
        val about = board.primaryClipDescription ?: return
        if (about.timestamp == readAt) return
        readAt = about.timestamp
        val fresh = readAt != store.getLong("at", 0) && about.label != "Shlorp"
        store.edit().putLong("at", readAt).apply()
        if (about.extras?.getBoolean("android.content.extra.IS_SENSITIVE") == true)
            return // passwords stay where they are
        val data = board.primaryClip ?: return
        if (data.itemCount == 0) return
        val item = data.getItemAt(0)
        val uri = item.uri
        if (uri?.authority == app.packageName + ".files")
            return clips
                .firstOrNull { it.id == uri.lastPathSegment?.substringBefore('.') }
                ?.let { if (shown?.clip !== it) show(it) } ?: Unit
        if (uri != null && about.hasMimeType("image/*")) return load(uri) { copied(it, fresh) }
        val text = item.text?.toString() ?: return
        if (text.isNotBlank()) copied(Clip.of(text), fresh)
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
        if (about.extras?.getBoolean("android.content.extra.IS_SENSITIVE") == true) {
            say("This looks like a password, so it stays here")
            return then(null)
        }
        readAt = about.timestamp
        store.edit().putLong("at", readAt).apply()
        val item = data.getItemAt(0)
        val uri = item.uri
        clips
            .firstOrNull {
                uri?.authority == app.packageName + ".files" &&
                    it.id == uri.lastPathSegment?.substringBefore('.')
            }
            ?.let {
                return then(it)
            }
        if (uri != null && about.hasMimeType("image/*")) return load(uri) { then(it) }
        then(
            item.text?.toString()?.takeIf { it.isNotBlank() }?.let(::known)
                ?: null.also { say("Nothing on the clipboard") },
        )
    }

    private fun known(text: String) =
        Clip.of(text).let { c -> clips.firstOrNull { it.same(c) } ?: c }

    /** Something new on the phone's clipboard. */
    fun copied(new: Clip, fresh: Boolean) {
        val clip = clips.firstOrNull { it.same(new) } ?: new
        if (clip === shown?.clip) return
        val leaves = fresh && clip !== clips.firstOrNull() && link.targets.isNotEmpty()
        if (leaves) clip.at = System.currentTimeMillis()
        if (leaves || clip === new) add(clip)
        show(clip, leaves = leaves)
        if (leaves) link.send(clip)
    }

    fun load(uri: Uri, then: (Clip) -> Unit) {
        app.scope.launch {
            val clip = runCatching {
                withContext(IO) {
                        val c = Clip.picture(app.contentResolver.openInputStream(uri)!!, folder)
                        if (c?.file?.extension != "bin") return@withContext c
                        // a GIF, say: the computer gets a PNG
                        val png = File(folder, c.id + ".png.tmp")
                        try {
                            png.outputStream().use {
                                decode(c.file, 4096)!!.compress(Bitmap.CompressFormat.PNG, 100, it)
                            }
                            Clip.picture(png.inputStream(), folder)
                        } finally {
                            png.delete()
                            c.file.delete()
                        }
                    }
                    .also { it?.thumb = withContext(IO) { it?.file?.let { f -> decode(f, 120) } } }
            }
            val got = clip.getOrNull()
            if (got != null) then(got)
            else
                say(
                    if (clip.isSuccess) "Too big to send. 64 MB is the limit."
                    else "This picture could not be opened.",
                )
        }
    }

    companion object {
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
                val r = width / minOf(info.size.width, info.size.height).toFloat()
                if (r < 1)
                    d.setTargetSize(
                        (info.size.width * r).toInt().coerceIn(1, 4096),
                        (info.size.height * r).toInt().coerceIn(1, 4096),
                    )
            }
        }
            .getOrNull()
    }
}

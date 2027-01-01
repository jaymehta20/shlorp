package app.shlorp

import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.Parcelable
import android.view.WindowManager
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.launch

/**
 * Sending from any app: a small card goes into the camera hole, and you never leave the app you
 * were in.
 */
open class Send : ComponentActivity() {
    protected open val fromClipboard = false
    private var clip by mutableStateOf<Clip?>(null)

    override fun onCreate(saved: Bundle?) {
        super.onCreate(saved)
        if (model.link.devices.isEmpty()) {
            startActivity(Intent(this, Main::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
            return finish()
        }
        // only the clipboard needs the focus, and only until it is read
        if (!fromClipboard) letGo()
        enableEdgeToEdge()
        window.isNavigationBarContrastEnforced = false
        setContent { clip?.let { Over(it) } }
        begin(saved)
    }

    protected open fun begin(saved: Bundle?) {
        if (intent.action == Intent.ACTION_PROCESS_TEXT) model.guide.close(Hint.Words)
        val text =
            (intent.getCharSequenceExtra(Intent.EXTRA_PROCESS_TEXT)
                    ?: intent.getCharSequenceExtra(Intent.EXTRA_TEXT))
                ?.toString()
        // only what another app shares: a path could point at a file of our own
        @Suppress("DEPRECATION")
        val uris =
            (if (intent.action == Intent.ACTION_SEND_MULTIPLE)
                    intent.getParcelableArrayListExtra<Parcelable>(Intent.EXTRA_STREAM)
                else listOf(intent.getParcelableExtra<Parcelable>(Intent.EXTRA_STREAM)))
                .orEmpty()
                .filterIsInstance<Uri>()
                .filter { it.scheme == "content" }
        when {
            saved != null -> finish()
            fromClipboard -> window.decorView.postDelayed({ if (clip == null) finish() }, 8000)
            uris.isNotEmpty() -> {
                model.load(uris, ::go)
                window.decorView.postDelayed({ if (clip == null) finish() }, 8000)
            }
            !text.isNullOrBlank() -> go(Clip.of(text))
            else -> finish()
        }
    }

    private var asked = false

    override fun onWindowFocusChanged(has: Boolean) {
        super.onWindowFocusChanged(has)
        if (!has || asked || !fromClipboard) return
        asked = true
        model.grab { if (it == null) finish() else go(it) }
        letGo()
    }

    private fun letGo() =
        window.addFlags(
            WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE,
        )

    private fun go(c: Clip) {
        val id = intent.getStringExtra(Intent.EXTRA_SHORTCUT_ID)
        go(c, if (id == null) model.link.targets else model.link.devices.filter { it.id == id })
    }

    protected fun go(c: Clip, to: List<Device>) {
        if (to.isEmpty()) {
            model.say(
                if (!intent.hasExtra(Intent.EXTRA_SHORTCUT_ID))
                    "Every device is switched off in Shlorp"
                else "This device was removed from Shlorp",
            )
            if (c !in model.clips) c.discard()
            return finish()
        }
        model.send(c, to)
        if (to.any { it.takes(c) })
            lifecycleScope.launch {
                model.enlarge(c)
                clip = c
            }
        else {
            Toast.makeText(this, "Waiting for " + names(to), Toast.LENGTH_SHORT).show()
            finish()
        }
    }

    override fun onDestroy() {
        clip?.big = null
        if (!model.link.visible) model.rest()
        super.onDestroy()
    }

    @androidx.compose.runtime.Composable
    private fun Over(c: Clip) {
        val colors = if (isSystemInDarkTheme()) Dark else Light
        val dp = LocalDensity.current.density
        val hole = rememberHole()
        val wide = LocalWindowInfo.current.containerSize.width
        val w = 260 * dp
        val h = 132 * dp
        val pad = (24 * dp).toInt()
        val at =
            remember(wide) {
                Rect(wide / 2 - w / 2, hole.y + 90 * dp, wide / 2 + w / 2, hole.y + 90 * dp + h)
            }
        val f = remember { Flight(c, show = 0f) }
        f.card = remember { paint(this, c, w.toInt(), h.toInt(), pad, dp, colors) }
        LaunchedEffect(Unit) {
            f.show.animateTo(1f, androidx.compose.animation.core.tween(160, easing = Out))
            f.y.animateTo(hole.y - at.bottom - 2 * pad, bounce(.5f, 1f), -350 * dp) {
                if (at.bottom + value + pad < hole.y) finish()
            }
            finish()
        }
        Canvas(Modifier.fillMaxSize()) { fly(f, at, hole, tone(c, colors)) }
    }
}

/**
 * What is on the clipboard. Only for our own button and shortcuts, so no other app can start it.
 */
class SendCopy : Send() {
    override val fromClipboard = true
}

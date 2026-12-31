// The first five minutes: a first copy that falls out of the camera hole, one that goes back, and
// after that one hint at a time.
package app.shlorp

import android.Manifest
import android.app.NotificationManager
import android.app.StatusBarManager
import android.content.ComponentName
import android.content.Context
import android.graphics.drawable.Icon
import android.os.Build
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import androidx.annotation.RequiresApi
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyItemScope
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.*
import androidx.compose.ui.unit.dp

/** Right after the first device. */
enum class Lesson {
    /** Copy something there. */
    Copy,
    /** It is here. */
    Got,
    /** Send one back. */
    Send,
}

enum class Hint {
    /** To tell when a file comes, Android has to allow it. */
    Files,
    /** The button in quick settings. */
    Button,
    /** Shlorp in the menu of selected words. */
    Words,
}

class Guide(private val app: App, private val link: Link) {
    private val store = app.getSharedPreferences("board", Context.MODE_PRIVATE)
    private var known = link.devices.size
    var lesson by mutableStateOf<Lesson?>(null)
    var hint by mutableStateOf<Hint?>(null)
        private set

    var hasTile by mutableStateOf(store.getBoolean("tile", false))
        private set

    init {
        look()
    }

    fun tile(there: Boolean) {
        store.edit().putBoolean("tile", there).apply()
        hasTile = there
        look()
    }

    /** With the button in the app, which is the long way. */
    fun sentByHand() {
        store.edit().putInt("sent", store.getInt("sent", 0) + 1).apply()
        look()
    }

    /** Not needed any more. The next one gives you some time. */
    fun close(hint: Hint) {
        store.edit().putBoolean("no $hint", true).putInt("sent", 0).apply()
        look()
    }

    fun look() {
        val all = link.devices
        if (known == 0 && all.size == 1)
            lesson = if (all[0].kind == PHONE) Lesson.Send else Lesson.Copy
        if (all.isEmpty()) lesson = null
        known = all.size

        val quiet =
            Build.VERSION.SDK_INT >= 33 &&
                !app.getSystemService(NotificationManager::class.java).areNotificationsEnabled()
        val slow = store.getInt("sent", 0) >= 3
        hint =
            Hint.entries.firstOrNull {
                !store.getBoolean("no $it", false) &&
                    when (it) {
                        Hint.Files -> quiet && all.any { d -> d.kind != PHONE }
                        Hint.Button -> slow && Build.VERSION.SDK_INT >= 33 && !hasTile
                        Hint.Words -> slow
                    }
            }
    }
}

/** Android asks, and then the button is in quick settings. `failed`: this phone cannot do that. */
@RequiresApi(33)
fun addTile(app: Context, failed: () -> Unit = {}) =
    app.getSystemService(StatusBarManager::class.java).requestAddTileService(
        ComponentName(app, Tile::class.java),
        "Shlorp",
        Icon.createWithResource(app, R.drawable.ic_up),
        app.mainExecutor,
    ) {
        when (it) {
            StatusBarManager.TILE_ADD_REQUEST_RESULT_TILE_ADDED,
            StatusBarManager.TILE_ADD_REQUEST_RESULT_TILE_ALREADY_ADDED ->
                app.model.guide.tile(true)
            StatusBarManager.TILE_ADD_REQUEST_RESULT_TILE_NOT_ADDED -> {}
            else -> failed()
        }
    }

@Composable
private fun Words(title: String, more: String) {
    Say(
        title,
        26,
        Modifier.semantics {
            heading()
            liveRegion = LiveRegionMode.Polite
        },
        weight = 500,
        center = true,
    )
    Spacer(Modifier.height(4.dp))
    Say(more, 16, color = Now.current.soft, center = true)
}

/** Under the big card, where the list will be: so the card stays where it is. */
@Composable
fun ColumnScope.FirstCopy(m: Model, lesson: Lesson, hole: Hole) {
    val from = m.link.devices.firstOrNull() ?: return
    Column(
        Modifier.weight(1f).fillMaxWidth().padding(top = 8.dp).rise(lesson),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        if (lesson == Lesson.Copy)
            Words(
                "Copy something on your " + if (from.kind == MAC) "Mac" else "computer",
                if (!from.near) "Waiting for ${from.name}"
                else if (hole.y > 0) "Watch the camera up here" else "Watch the top of the screen",
            )
        else
            Words(
                "That’s all there is to it",
                if (m.shown?.clip?.several == true) "Save them on this phone"
                else if (m.shown?.clip?.look == Clip.Look.File) "Open it, or save it"
                else "Paste it in any app",
            )
    }
    Column(Modifier.padding(horizontal = 8.dp).navigationBarsPadding().padding(bottom = 16.dp)) {
        if (lesson == Lesson.Copy) Quiet("Skip") { m.guide.lesson = null }
        else Go("Now send one back") { m.guide.lesson = Lesson.Send }
    }
}

/** Rings of light around the camera hole: something will come out of it. */
@Composable
fun Expecting(hole: Hole) {
    val time = rememberInfiniteTransition()
    val at by
        time.animateFloat(0f, 1f, infiniteRepeatable(tween(2000, easing = Out), RepeatMode.Restart))
    Canvas(Modifier.fillMaxSize()) {
        val small = hole.mouth * .6f
        drawCircle(
            Green.copy(alpha = .5f * (1 - at)),
            small + 26.dp.toPx() * at,
            Offset(hole.x, hole.y),
        )
        drawCircle(Green.copy(alpha = .3f), small + 4.dp.toPx(), Offset(hole.x, hole.y))
    }
}

@Composable
fun SendBack(m: Model) {
    val c = Now.current
    val app = LocalContext.current.applicationContext // Android may hold on to it for a while
    fun done() {
        m.guide.lesson = null
    }
    BackHandler(onBack = ::done)
    var cannot by remember { mutableStateOf(Build.VERSION.SDK_INT < 33) }
    val added = m.guide.hasTile
    Column(Modifier.widthIn(max = 420.dp).fillMaxSize().safeDrawingPadding().padding(24.dp)) {
        Column(
            Modifier.weight(1f).rise(cannot to added),
            Arrangement.Center,
            Alignment.CenterHorizontally,
        ) {
            Box(
                Modifier.fillMaxWidth()
                    .background(c.card, RoundedCornerShape(30.dp))
                    .border(1.dp, c.line, RoundedCornerShape(30.dp))
                    .padding(16.dp)
                    .clearAndSetSemantics {},
                Alignment.Center,
            ) {
                if (cannot && !added) TextMenu() else QuickSettings(added)
            }
            Spacer(Modifier.height(32.dp))
            if (added)
                Words(
                    "Now swipe down twice",
                    "Tap Shlorp on the last page. The pencil there moves it to the front.",
                )
            else if (cannot) Words("Send from any app", "Hold the words, then choose Shlorp")
            else Words("Send from any app", "Copy something, swipe down, tap Shlorp")
        }
        if (added) Spacer(Modifier.height(56.dp)) // the rest stays where it is
        else if (cannot) Go("Got it", ::done)
        else
            Go("Add the button") {
                if (Build.VERSION.SDK_INT >= 33) addTile(app) { cannot = true }
            }
        if (added || !cannot) Quiet("Later", ::done) else Spacer(Modifier.height(64.dp))
    }
}

/** A new button comes last. Android has no way to ask for a better place. */
@Composable
private fun QuickSettings(last: Boolean) {
    val c = Now.current
    Column(
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        for (pair in listOf("Internet" to "Bluetooth", "Torch" to "Shlorp")) Row(
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            for (name in pair.toList()) {
                val ours = name == "Shlorp"
                Row(
                    Modifier.weight(1f)
                        .height(60.dp)
                        .background(if (ours) c.go else c.press, RoundedCornerShape(22.dp))
                        .padding(horizontal = 16.dp),
                    Arrangement.spacedBy(10.dp),
                    Alignment.CenterVertically,
                ) {
                    if (ours) Glyph(R.drawable.ic_up, c.onGo)
                    Say(name, 15, color = if (ours) c.onGo else c.soft, weight = 500, lines = 1)
                }
            }
        }
        Row(Modifier.padding(top = 6.dp), Arrangement.spacedBy(6.dp)) {
            for (page in 0..2) {
                val here = page == if (last) 2 else 0
                Box(Modifier.size(6.dp).background(if (here) c.ink else c.press, CircleShape))
            }
        }
    }
}

@Composable
private fun TextMenu() {
    val c = Now.current
    Column(
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Row(Modifier.clip(CircleShape).background(c.fill)) {
            for (name in listOf("Copy", "Shlorp", "Share")) {
                val ours = name == "Shlorp"
                Say(
                    name,
                    15,
                    Modifier.background(if (ours) c.go else Color.Transparent)
                        .padding(horizontal = 18.dp, vertical = 12.dp),
                    color = if (ours) c.onGo else c.soft,
                    weight = 500,
                )
            }
        }
        Say(
            "Table for four at eight",
            17,
            Modifier.background(Green.copy(alpha = .28f)).padding(horizontal = 3.dp),
        )
    }
}

/** One line of help above the list, until you do it or close it. */
@Composable
fun LazyItemScope.Tip(hint: Hint, m: Model) {
    val c = Now.current
    val app = LocalContext.current.applicationContext
    val ask =
        rememberLauncherForActivityResult(RequestPermission()) { m.guide.close(Hint.Files) }
    val act =
        when (hint) {
            Hint.Files -> "Allow"
            Hint.Button -> "Add"
            Hint.Words -> null
        }
    Row(
        Modifier.animateItem()
            .padding(bottom = 8.dp)
            .fillMaxWidth()
            .then(
                if (act == null) Modifier
                else
                    Modifier.press(act, .985f) {
                        if (Build.VERSION.SDK_INT < 33) return@press
                        if (hint == Hint.Files) ask.launch(Manifest.permission.POST_NOTIFICATIONS)
                        else addTile(app) { m.guide.close(hint) }
                    },
            )
            .background(c.fill, RoundedCornerShape(16.dp))
            .padding(start = 16.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f).padding(vertical = 11.dp)) {
            Say(if (hint == Hint.Files) "Know when a file comes" else "Quicker next time", 16)
            Say(
                when (hint) {
                    Hint.Files -> "Without a sound, ready to open"
                    Hint.Button -> "A quick settings button for any app"
                    Hint.Words -> "Hold the words in any app and choose Shlorp"
                },
                14,
                color = c.soft,
            )
        }
        if (act != null)
            Say(act, 16, Modifier.padding(start = 12.dp), color = c.go, weight = 500)
        Box(
            Modifier.size(48.dp)
                .press("Close") { m.guide.close(hint) }
                .semantics { contentDescription = "Close" },
            Alignment.Center,
        ) {
            Glyph(R.drawable.ic_close, c.soft, 16.dp)
        }
    }
}

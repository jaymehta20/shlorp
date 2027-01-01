package app.shlorp

import android.content.Intent
import android.os.Bundle
import android.util.Log
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.util.VelocityTracker
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onPlaced
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.semantics.*
import androidx.compose.ui.unit.dp
import androidx.lifecycle.lifecycleScope
import kotlin.math.exp
import kotlin.math.roundToInt
import kotlinx.coroutines.Dispatchers.IO
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class Main : ComponentActivity() {
    override fun onCreate(saved: Bundle?) {
        super.onCreate(saved)
        enableEdgeToEdge()
        if (android.os.Build.VERSION.SDK_INT >= 29) window.isNavigationBarContrastEnforced = false
        setContent {
            CompositionLocalProvider(
                Now provides
                    if (isSystemInDarkTheme() && !(BuildConfig.TRIAL && Model.trialLight)) Dark
                    else Light,
            ) {
                Root(model)
            }
        }
        obey(intent)
    }

    override fun onNewIntent(i: Intent) {
        super.onNewIntent(i)
        obey(i)
    }

    /**
     * Everything worth keeping is in the Model, and opening again takes 0.15 s. So a screen nobody
     * sees is not kept.
     */
    private val leave = Runnable {
        finish()
        model.rest()
    }

    override fun onStart() {
        super.onStart()
        window.decorView.removeCallbacks(leave)
        model.link.visible = true
        model.files.done()
        model.link.check()
        model.updater.check()
        Stay.start(this)
    }

    override fun onStop() {
        model.link.visible = false
        if (!isFinishing) window.decorView.postDelayed(leave, 20_000) else model.rest()
        super.onStop()
    }

    /**
     * Android takes its time to really destroy a hidden screen, and only then can its memory be
     * given back.
     */
    override fun onDestroy() {
        super.onDestroy()
        if (!model.link.visible) model.rest()
    }

    override fun onWindowFocusChanged(has: Boolean) {
        super.onWindowFocusChanged(has)
        if (has && model.link.devices.isNotEmpty()) model.read()
        if (has) model.guide.look() // a permission may have changed
    }

    /** test/drive.ts talks to the trial build. The real app has none of this. */
    private fun obey(i: Intent) {
        if (!BuildConfig.TRIAL) return
        val say = i.getStringExtra("do") ?: return
        val word = say.substringBefore(' ')
        val rest = say.substringAfter(' ', "")
        val m = model
        /** Copied, and sent with the button. */
        fun sent(clip: Clip) {
            m.copied(clip)
            m.shown?.let { m.send(it.clip) }
        }
        when (word) {
            "pair" ->
                rest.split(' ').let { (id, host, port) ->
                    m.link.pair(Found(id, "Trial Mac", MAC, host, port.toInt(), ""))
                }
            "add" -> m.link.startPairing()
            // a phone behind an emulator cannot be reached where the others think it is
            "at" ->
                rest.split(' ').let { (id, host, port) ->
                    m.link.devices
                        .filter { it.id == id }
                        .forEach {
                            it.host = host
                            it.port = port.toInt()
                        }
                    m.link.nudge()
                }
            // an emulator has no Bluetooth: the same, over the network
            "air" ->
                rest.split(' ').let { (id, host, port) ->
                    val s = java.net.Socket()
                    lifecycleScope.launch {
                        m.link.overAir(m.link.devices.first { it.id == id }, s) {
                            s.connect(java.net.InetSocketAddress(host, port.toInt()))
                            s.getInputStream() to s.getOutputStream()
                        }
                    }
                }
            "codes" -> m.codes.set(rest == "on")
            "confirm" -> m.link.confirm()
            "look" -> m.copied(Clip.of(rest))
            "copy" -> sent(Clip.of(rest))
            "board" -> Model.trialBoard = rest
            // a picture or any other file, or several: a|b
            "load" ->
                m.load(rest.split('|').map { android.net.Uri.fromFile(java.io.File(it)) }, ::sent)
            "get" -> m.clips.first { it.huge != null }.let(m.link.carry::get)
            "stop" -> m.clips.first { it.moving != null }.let(m.link.carry::stop)
            "light" -> Model.trialLight = rest == "on"
            "update" -> rest.split(' ').let { (url, key) -> m.updater.check(url, key, true) }
            "install" -> m.updater.install()
            "mute" ->
                m.link.devices.filter { it.name == rest }.forEach { m.link.mute(it, !it.muted) }
            "clear" -> m.clear()
            "skip" -> m.guide.lesson = null
            "hurry" -> m.forgetAfter = rest.toLong()
            "forget" -> m.link.devices.filter { it.name == rest }.forEach(m.link::forget)
        }
        Log.i(
            "shlorp-trial",
            listOf(
                    word,
                    m.link.pairing,
                    if (m.link.unanswered != null) "unanswered" else "",
                    "id ${m.link.me} port ${m.link.port}",
                    "devices " +
                        m.link.devices.map {
                            it.name +
                                (if (it.muted) " muted" else "") +
                                if (it.air) " air" else if (it.near) "" else " away"
                        },
                    "shown ${m.shown?.clip?.title}",
                    "gone ${m.gone?.title} sent ${m.gone?.sent?.size} left ${m.gone?.left?.size}",
                    "clips ${m.clips.map { it.title }}",
                    "huge " +
                        m.clips
                            .filter { it.huge != null }
                            .map { c ->
                                "${c.moving?.done} of ${c.huge!!.size} ${c.moving?.perSecond} " +
                                    "waits ${c.moving?.waits} there ${c.there} ${c.trouble}"
                            },
                    "waiting ${m.clips.count { it.left.isNotEmpty() }}",
                    "files ${java.io.File(filesDir, "copies").list()?.size}",
                    "kept ${java.io.File(filesDir, "history").list()?.size}",
                    "board ${Model.trialBoard}",
                    "version ${BuildConfig.VERSION_NAME} update ${m.updater.ready}",
                    "lesson ${m.guide.lesson} hint ${m.guide.hint}",
                    "found ${m.link.found.map { it.name }}",
                )
                .joinToString(" | "),
        )
    }
}

@Composable
fun Root(m: Model) {
    // coming from setup it fades in; an ordinary opening is instant
    val new = remember { m.link.devices.isEmpty() || m.guide.lesson != null }
    Box(Modifier.fillMaxSize().background(Now.current.surface), Alignment.TopCenter) {
        if (m.link.devices.isEmpty() || m.link.pairing != Pairing.Off) Setup(m.link)
        else if (m.guide.lesson == Lesson.Send) SendBack(m) else Home(m, new)
    }
}

// MARK: every day

private const val PULL = -80 // dp: let go above this and it is sent

@Composable
private fun Home(m: Model, new: Boolean) {
    val c = Now.current
    val here = LocalContext.current
    val density = LocalDensity.current
    val dp = density.density
    val scope = rememberCoroutineScope()
    val feel = LocalHapticFeedback.current
    val hole = rememberHole()
    var sheet by remember { mutableStateOf(false) }
    var choose by remember { mutableStateOf<Clip?>(null) }
    val all = m.link.devices
    val targets = m.link.targets
    val lesson = m.guide.lesson
    BackHandler(lesson != null) { m.guide.lesson = null }
    var rest by remember { mutableStateOf(Rect.Zero) }
    val high = (LocalConfiguration.current.screenHeightDp * .29f).coerceIn(170f, 264f).dp
    val pad = with(density) { 24.dp.roundToPx() }

    val shown = m.shown
    val flight = remember(shown) { shown?.let { Flight(it.clip, show = 0f) } }
    val leaving = remember { mutableStateListOf<Flight>() }
    if (flight != null && rest.width > 0)
        flight.card =
            remember(flight, rest.size, c, flight.clip.big, flight.clip.thumb, flight.clip.there) {
                paint(
                    here,
                    flight.clip,
                    rest.width.roundToInt(),
                    rest.height.roundToInt(),
                    pad,
                    dp,
                    c,
                )
            }
    /** The card leaves: into the camera hole, or it fades when nobody is near. */
    fun take(f: Flight, swallow: Boolean, speed: Float = 0f, then: () -> Unit) {
        leaving += f
        then()
        scope.launch {
            if (swallow) {
                f.y.animateTo(
                    hole.y - rest.bottom - 2 * pad,
                    bounce(.5f, 1f),
                    minOf(speed, -520 * dp),
                ) {
                    if (rest.bottom + value + pad < hole.y) scope.launch { leaving -= f }
                }
                feel.performHapticFeedback(HapticFeedbackType.Confirm)
            } else f.show.animateTo(0f, tween(150, easing = Out))
            leaving -= f
        }
    }
    LaunchedEffect(flight) { flight?.let { m.enlarge(it.clip) } }
    LaunchedEffect(flight) {
        if (flight == null) return@LaunchedEffect
        snapshotFlow { rest.width }
            .first {
                it > 0
            } // not a key: the first layouts change it, and that would cut the entrance short
        if (shown!!.fell) { // out of the hole, onto the clipboard
            flight.y.snapTo(hole.y - rest.bottom - pad)
            flight.show.snapTo(1f)
            var landed = false
            flight.y.animateTo(0f, bounce(.5f, .76f), 900 * dp) {
                if (value < 0 || landed) return@animateTo
                landed = true
                feel.performHapticFeedback(HapticFeedbackType.ContextClick)
            }
        } else flight.show.animateTo(1f, tween(220, easing = Out))
    }

    LaunchedEffect(Unit) { m.read() } // right after pairing
    LaunchedEffect(Unit) {
        while (true) {
            delay(8000)
            if (m.link.visible) m.link.check()
        }
    } // "Connected" has to be true while you look at it

    fun send(speed: Float = 0f, to: List<Device> = m.link.targets) {
        val f = flight ?: return
        if (to.isEmpty()) {
            choose = f.clip
            return
        }
        take(f, to.any { it.takes(f.clip) }, speed) { m.send(f.clip, to) }
    }

    Column(Modifier.widthIn(max = 480.dp).statusBarsPadding().padding(horizontal = 16.dp)) {
        val rise = if (new) Modifier.rise(lesson == null) else Modifier
        if (lesson == null) Head(all, rise) { sheet = true } else Spacer(Modifier.height(64.dp))
        Spacer(Modifier.height(8.dp))
        Box(Modifier.fillMaxWidth().height(high + 66.dp)) {
            Box(Modifier.fillMaxWidth().height(high).onPlaced { rest = it.boundsInRoot() })
            if (flight != null && shown != null)
                Column {
                    val ready = flight.clip.from == null
                    val file = flight.clip.look == Clip.Look.File
                    Box(
                        Modifier.fillMaxWidth()
                            .height(high)
                            .semantics {
                                contentDescription =
                                    (if (file) "File: " else "On your clipboard: ") +
                                        flight.clip.title
                            }
                            .then(
                                if (!ready) Modifier
                                else
                                    Modifier.pointerInput(flight) {
                                        var raw = 0f
                                        val pace = VelocityTracker()
                                        fun back(v: Float = 0f) = scope.launch {
                                            flight.y.animateTo(0f, bounce(.36f, .82f), v)
                                        }
                                        detectVerticalDragGestures(
                                            onDragStart = {
                                                raw = flight.y.value
                                                pace.resetTracking()
                                            },
                                            onDragEnd = {
                                                val v = pace.calculateVelocity().y
                                                if (raw < -8 * dp && raw + v * .18f < PULL * dp)
                                                    send(v)
                                                else back(v)
                                            },
                                            onDragCancel = { back() },
                                            onVerticalDrag = { at, by ->
                                                pace.addPosition(at.uptimeMillis, at.position)
                                                val was = raw
                                                raw += by
                                                if ((was < PULL * dp) != (raw < PULL * dp))
                                                    feel.performHapticFeedback(
                                                        HapticFeedbackType.GestureThresholdActivate,
                                                    )
                                                scope.launch {
                                                    flight.y.snapTo(
                                                        if (raw > 0)
                                                            20 * dp * (1 - exp(-raw / (90 * dp)))
                                                        else raw,
                                                    )
                                                }
                                            },
                                        )
                                    },
                            ),
                    )
                    Spacer(Modifier.height(10.dp))
                    if (ready) {
                        val pulled by
                            remember(flight) { derivedStateOf { flight.y.value < PULL * dp } }
                        val go = targets.isEmpty() || targets.any { it.takes(flight.clip) }
                        Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(8.dp)) {
                            Row(
                                Modifier.weight(1f)
                                    .height(56.dp)
                                    .press {
                                        send()
                                        m.guide.sentByHand()
                                    }
                                    .background(if (go) c.go else c.ink, CircleShape),
                                Arrangement.spacedBy(9.dp, Alignment.CenterHorizontally),
                                Alignment.CenterVertically,
                            ) {
                                val on = if (go) c.onGo else c.surface
                                Glyph(if (go) R.drawable.ic_up else R.drawable.ic_clock, on)
                                Say(
                                    if (!go) "Send when it’s back"
                                    else if (pulled) "Let go to send"
                                    else if (targets.isEmpty()) "Send to"
                                    else if (all.size > 1 && targets.size == all.size) "Send to all"
                                    else "Send to " + names(targets),
                                    17,
                                    Modifier.weight(1f, false),
                                    color = on,
                                    weight = 500,
                                    lines = 1,
                                )
                            }
                            if (all.size > 1)
                                Box(
                                    Modifier.size(56.dp)
                                        .press("Choose devices") { choose = flight.clip }
                                        .background(c.fill, CircleShape)
                                        .semantics { contentDescription = "Choose devices" },
                                    Alignment.Center,
                                ) {
                                    Glyph(R.drawable.ic_down, c.ink)
                                }
                        }
                    } else if (flight.clip.huge != null) Carrying(m, flight.clip)
                    else if (file)
                        Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(8.dp)) {
                            val acts =
                                if (flight.clip.several) listOf("Save all" to m::save)
                                else listOf("Open" to m::open, "Save" to m::save)
                            for ((what, act) in acts) {
                                val main = what == acts[0].first
                                Box(
                                    Modifier.weight(1f)
                                        .height(56.dp)
                                        .press { act(flight.clip) }
                                        .background(if (main) c.go else c.fill, CircleShape),
                                    Alignment.Center,
                                ) {
                                    Say(what, 17, color = if (main) c.onGo else c.ink, weight = 500)
                                }
                            }
                        }
                    else
                        Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(8.dp)) {
                            val offer by
                                produceState<Offer?>(null, flight) {
                                    value = withContext(IO) { Offer.find(here, flight.clip) }
                                }
                            Row(
                                Modifier.weight(1f).height(56.dp).semantics {
                                    liveRegion = LiveRegionMode.Polite
                                },
                                Arrangement.spacedBy(9.dp, Alignment.CenterHorizontally),
                                Alignment.CenterVertically,
                            ) {
                                Glyph(R.drawable.ic_check, c.go)
                                Say(
                                    if (all.size > 1 && flight.clip.from != null)
                                        "Ready to paste, from " + flight.clip.from
                                    else "Ready to paste",
                                    17,
                                    Modifier.weight(1f, false),
                                    color = c.go,
                                    weight = 500,
                                    lines = 1,
                                )
                            }
                            offer?.let {
                                Box(
                                    Modifier.weight(1f)
                                        .height(56.dp)
                                        .press {
                                            runCatching { it.take(here) }
                                                .onFailure { m.say("No app for this here") }
                                        }
                                        .background(c.go, CircleShape),
                                    Alignment.Center,
                                ) {
                                    Say(it.name, 17, color = c.onGo, weight = 500)
                                }
                            }
                        }
                }
            else if (lesson != null)
                Box(
                    Modifier.fillMaxWidth()
                        .height(high)
                        .rise()
                        .background(c.fill, RoundedCornerShape(28.dp)),
                )
            else
                m.gone.let { g ->
                    when {
                        g == null ->
                            Calm(
                                "Copy something",
                                if (m.guide.hasTile) "Then swipe down and tap Shlorp"
                                else "Then open Shlorp to send it to " +
                                    if (all.size == 1) all[0].name else "your devices",
                            )
                        g.huge != null && g.moving != null ->
                            Column {
                                Box(Modifier.weight(1f)) { Calm("On its way", g.title) }
                                Carrying(m, g)
                            }
                        g.huge != null && g.trouble != null ->
                            Calm("It did not get there", g.trouble!!)
                        g.huge != null && g.delivered ->
                            Calm("On " + names(g.sent), "It is in Downloads there")
                        g.left.isEmpty() && g.huge != null -> Calm("On its way", "Almost there")
                        g.left.isEmpty() ->
                            Calm(
                                if (g.sent.size > 1 && g.sent.size == all.size)
                                    "On all your devices"
                                else "On " + names(g.sent),
                                if (g.look == Clip.Look.File && g.sent.all { it.kind == PHONE })
                                    "Open it there"
                                else "Paste it anywhere",
                            )
                        g.left.any { it.takes(g) } ->
                            Calm(
                                "On its way",
                                if (g.file != null) "Big ones take a moment" else "Almost there",
                            )
                        g.left.any { it.near && !it.knows(g) } ->
                            Calm(
                                "Waiting for an update",
                                "Files need the newest Shlorp on " +
                                    names(g.left.filter { it.near && !it.knows(g) }),
                                asleep = true,
                            )
                        g.left.any { it.near } ->
                            Calm(
                                "Waiting for Wi-Fi",
                                "Too big for Bluetooth, it goes by itself",
                                asleep = true,
                            )
                        else ->
                            Calm(
                                "Waiting for " + names(g.left),
                                if (g.left.size < g.sent.size) "The others have it already"
                                else "It goes by itself when it’s back",
                                asleep = true,
                            )
                    }
                }
        }
        Spacer(Modifier.height(10.dp))
        if (lesson != null) return@Column FirstCopy(m, lesson, hole)
        val now by
            produceState(System.currentTimeMillis()) {
                while (true) {
                    delay(20_000)
                    value = System.currentTimeMillis()
                }
            }
        Box(rise.fillMaxSize()) {
            val rows = m.clips.filter { it !== shown?.clip }
            val list = rememberLazyListState()
            // who is at the top stays there: otherwise it holds on to the row that was the first
            DisposableEffect(rows.firstOrNull()) { // before the list is measured again
                if (!list.canScrollBackward) list.requestScrollToItem(0)
                onDispose {}
            }
            LazyColumn(
                Modifier.fillMaxSize(),
                list,
                contentPadding =
                    PaddingValues(
                        bottom =
                            24.dp +
                                WindowInsets.navigationBars
                                    .asPaddingValues()
                                    .calculateBottomPadding(),
                    ),
            ) {
                val version = m.updater.ready
                if (version != null) item("update") { Fresh(version) { m.updater.install() } }
                else m.guide.hint?.let { item(it) { Tip(it, m) } }
                items(rows, key = { it.id }) {
                    LaunchedEffect(it) { m.preview(it) }
                    Line(it, now, { choose = it }) { m.pick(it) }
                }
            }
            Box(
                Modifier.align(Alignment.BottomCenter).fillMaxWidth().height(56.dp).drawBehind {
                    drawRect(Brush.verticalGradient(listOf(c.surface.copy(alpha = 0f), c.surface)))
                },
            )
        }
    }
    if (lesson == Lesson.Copy) Expecting(hole)
    Canvas(Modifier.fillMaxSize()) {
        flight?.let { fly(it, rest, hole, tone(it.clip, c)) }
        for (f in leaving) if (f !== flight) fly(f, rest, hole, tone(f.clip, c))
    }
    Box(Modifier.fillMaxSize()) { Devices(sheet, { sheet = false }, m) }
    Box(Modifier.fillMaxSize()) {
        Chooser(choose, { choose = null }, m) { clip, to ->
            if (clip === m.shown?.clip) send(to = to) else m.sendRow(clip, to)
        }
    }
}

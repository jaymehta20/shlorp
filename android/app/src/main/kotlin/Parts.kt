package app.shlorp

import android.Manifest
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothManager
import android.content.ComponentName
import android.content.Intent
import android.os.Build
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.RequestMultiplePermissions
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult
import androidx.annotation.RequiresApi
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.snap
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.draggable
import androidx.compose.foundation.gestures.rememberDraggableState
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyItemScope
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.semantics.*
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** "Mac B", or "2 devices". */
fun names(all: List<Device>) = all.singleOrNull()?.name ?: "${all.size} devices"

/** A new version: `here`, and a tap puts it in place; or else a tap gets it. */
@Composable
fun LazyItemScope.Fresh(version: String, here: Boolean = true, tap: () -> Unit) {
    val c = Now.current
    Row(
        Modifier.animateItem()
            .padding(bottom = 8.dp)
            .fillMaxWidth()
            .height(56.dp)
            .press("Update", .985f, tap)
            .background(c.fill, RoundedCornerShape(16.dp))
            .padding(horizontal = 16.dp),
        Arrangement.SpaceBetween,
        Alignment.CenterVertically,
    ) {
        Say("Shlorp $version is ${if (here) "ready" else "out"}", 16, lines = 1)
        Say(if (here) "Update" else "Get", 16, color = c.go, weight = 500)
    }
}

@Composable
fun Head(all: List<Device>, modifier: Modifier, open: () -> Unit) {
    val c = Now.current
    val near = all.count { it.near }
    val one = all.singleOrNull()
    Row(
        modifier.fillMaxWidth().heightIn(min = 64.dp).press("Your devices", .985f, open),
        Arrangement.spacedBy(12.dp),
        Alignment.CenterVertically,
    ) {
        Box(
            Modifier.size(44.dp).clip(CircleShape).background(if (near > 0) Green else c.press),
            Alignment.BottomCenter,
        ) {
            Husky(36.dp, near == 0)
        }
        Column(Modifier.weight(1f)) {
            Say(names(all), 17, weight = 500, lines = 1)
            Say(
                if (one != null) status(one)
                else if (near == all.size) "All connected"
                else if (near == 0) "All out of range" else "$near of ${all.size} nearby",
                14,
                color = if (one?.forgotten == true) c.wait else c.soft,
            )
        }
        if ("alpha" in BuildConfig.VERSION_NAME) Say("Alpha", 14, color = c.soft)
    }
}

private fun status(d: Device) =
    if (d.air) "Connected over Bluetooth"
    else if (d.near) "Connected" else if (d.forgotten) "It forgot this phone" else "Out of range"

/** Comes up a little while it fades in, again for every new `step`. */
@Composable
fun Modifier.rise(step: Any = Unit): Modifier {
    val come = remember(step) { Animatable(0f) }
    LaunchedEffect(step) { come.animateTo(1f, tween(240, 60, Out)) }
    return graphicsLayer {
        alpha = come.value
        translationY = 8.dp.toPx() * (1 - come.value)
    }
}

@Composable
fun Calm(title: String, more: String, asleep: Boolean = false) {
    Column(
        Modifier.fillMaxSize()
            .rise()
            .semantics { liveRegion = LiveRegionMode.Polite },
        Arrangement.Center,
        Alignment.CenterHorizontally,
    ) {
        Husky(96.dp, asleep)
        Spacer(Modifier.height(16.dp))
        Say(title, 21, weight = 500, center = true)
        Say(more, 15, color = Now.current.soft, center = true)
    }
}

@Composable
fun LazyItemScope.Line(clip: Clip, now: Long, choose: () -> Unit, pick: () -> Unit) {
    val c = Now.current
    val touch = remember { MutableInteractionSource() }
    val down by touch.collectIsPressedAsState()
    Row(
        Modifier.animateItem(tween(180), tween(280, easing = Out), tween(100))
            .fillMaxWidth()
            .height(56.dp)
            .combinedClickable(
                touch,
                null,
                onClickLabel = if (clip.look == Clip.Look.File) "Show" else "Copy",
                onLongClickLabel = "Send or delete",
                onLongClick = choose,
                onClick = pick,
            )
            .background(if (down) c.fill else Color.Transparent, RoundedCornerShape(16.dp)),
        Arrangement.spacedBy(14.dp),
        Alignment.CenterVertically,
    ) {
        val square = RoundedCornerShape(11.dp)
        Box(
            Modifier.size(38.dp)
                .clip(square)
                .background(if (clip.look == Clip.Look.Color) clip.color else c.fill)
                .border(1.dp, Color(0x1F808080), square),
            Alignment.Center,
        ) {
            when (clip.look) {
                Clip.Look.Image ->
                    clip.thumb?.let {
                        Image(
                            remember(it) { it.asImageBitmap() },
                            null,
                            Modifier.fillMaxSize(),
                            contentScale = ContentScale.Crop,
                        )
                    }
                Clip.Look.Color -> {}
                else ->
                    Glyph(
                        when (clip.look) {
                            Clip.Look.Link -> R.drawable.ic_link
                            Clip.Look.Code -> R.drawable.ic_code
                            Clip.Look.File -> R.drawable.ic_file
                            Clip.Look.Secret -> R.drawable.ic_lock
                            else -> R.drawable.ic_text
                        },
                        c.soft,
                    )
            }
        }
        Say(clip.title, 16, Modifier.weight(1f), lines = 1)
        val waits = clip.left.any { !it.takes(clip) }
        Say(
            if (waits) "Waiting"
            else if (clip.moving != null) "${(clip.moving!!.part * 100).toInt()}%"
            else if (clip.flash && clip.left.isEmpty()) "Sent" else ago(now - clip.at),
            13,
            color = if (waits) c.wait else c.soft,
            digits = true,
        )
    }
}

/**
 * The button of something huge. One shape all the way: Get turns into how far it is, and when that is
 * full it is the button that opens it.
 */
@Composable
fun Carrying(m: Model, clip: Clip) {
    val c = Now.current
    val here = LocalContext.current
    val p = clip.moving
    val isHere = clip.there.isNotEmpty()
    val can = p == null && (isHere || m.link.carry.canGet(clip))
    val full by animateColorAsState(if (can) c.go else c.fill, tween(220))
    val part by
        animateFloatAsState(
            if (p == null) 0f else maxOf(.04f, p.part),
            if (p == null) snap() else tween(200, easing = LinearEasing),
        )
    Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(8.dp)) {
        Box(
            Modifier.weight(1f)
                .height(56.dp)
                .then(
                    if (!can) Modifier
                    else Modifier.press { if (isHere) m.open(clip) else m.link.carry.get(clip) },
                )
                .clip(CircleShape)
                .drawBehind {
                    drawRect(full)
                    drawRect(c.go.copy(alpha = .28f), size = size.copy(width = size.width * part))
                }
                .semantics {
                    if (p != null) progressBarRangeInfo = ProgressBarRangeInfo(p.part, 0f..1f)
                },
            Alignment.Center,
        ) {
            Say(
                if (p != null) far(here, p)
                else if (isHere) "Open"
                else if (clip.trouble != null)
                    clip.trouble!! + if (can) " · Try again" else ""
                else if (can) "Get" else "Not there any more",
                if (p == null) 17 else 15,
                color = if (can) c.onGo else c.ink,
                weight = 500,
                lines = 1,
                digits = true,
            )
        }
        if (p != null)
            Box(
                Modifier.size(56.dp)
                    .press("Stop") { m.link.carry.stop(clip) }
                    .background(c.fill, CircleShape)
                    .semantics { contentDescription = "Stop" },
                Alignment.Center,
            ) {
                Glyph(R.drawable.ic_close, c.ink)
            }
    }
}

fun ago(ms: Long) =
    (ms / 60_000).let {
        if (it < 1) "now"
        else if (it < 60) "${it}m" else if (it < 1440) "${it / 60}h" else "${it / 1440}d"
    }

@Composable
private fun BoxScope.Sheet(
    open: Boolean,
    close: () -> Unit,
    inside: @Composable ColumnScope.() -> Unit,
) {
    val c = Now.current
    val scope = rememberCoroutineScope()
    val down = remember { Animatable(1f) } // 1 = hidden, 0 = open
    var tall by remember { mutableFloatStateOf(1000f) }
    LaunchedEffect(open) {
        down.animateTo(if (open) 0f else 1f, tween(if (open) 360 else 240, easing = SheetEase))
    }
    val there by remember { derivedStateOf { down.value < 1f } }
    BackHandler(open, close)
    if (!open && !there) return
    Box(
        Modifier.fillMaxSize()
            .graphicsLayer { alpha = 1 - down.value.coerceIn(0f, 1f) }
            .background(Color(0x5C000000))
            .pointerInput(Unit) { detectTapGestures { close() } },
    )
    Column(
        Modifier.align(Alignment.BottomCenter)
            .widthIn(max = 480.dp)
            .padding(8.dp)
            .navigationBarsPadding()
            .onSizeChanged { tall = it.height + 200f }
            .graphicsLayer { translationY = down.value * tall }
            .draggable(
                rememberDraggableState { by ->
                    scope.launch { down.snapTo((down.value + by / tall).coerceAtLeast(-.02f)) }
                },
                Orientation.Vertical,
                onDragStopped = { v ->
                    if (v > 900 || down.value > .3f) close()
                    else scope.launch { down.animateTo(0f, bounce(.36f, .9f)) }
                },
            )
            .pointerInput(Unit) { detectTapGestures {} }
            .background(c.card, RoundedCornerShape(30.dp))
            .padding(horizontal = 12.dp, vertical = 20.dp),
    ) {
        val scroll = rememberScrollState()
        // only when it does not fit: otherwise a pull closes the sheet
        Column(Modifier.verticalScroll(scroll, scroll.maxValue > 0)) { inside() }
    }
}

@Composable
private fun Title(text: String, more: String) {
    Say(text, 20, Modifier.padding(horizontal = 12.dp).semantics { heading() }, weight = 500)
    Say(more, 15, Modifier.padding(12.dp, 1.dp, 12.dp, 10.dp), color = Now.current.soft, lines = 2)
}

/** One line in a sheet that you can press. */
@Composable
private fun Choice(
    run: () -> Unit,
    high: Int = 56,
    hold: (() -> Unit)? = null,
    inside: @Composable RowScope.() -> Unit,
) {
    val touch = remember { MutableInteractionSource() }
    val pressed by touch.collectIsPressedAsState()
    Row(
        Modifier.fillMaxWidth()
            .heightIn(min = high.dp)
            .combinedClickable(touch, null, role = Role.Button, onLongClick = hold, onClick = run)
            .background(
                if (pressed) Now.current.press else Color.Transparent,
                RoundedCornerShape(18.dp),
            )
            .padding(horizontal = 12.dp),
        Arrangement.spacedBy(14.dp),
        Alignment.CenterVertically,
        inside,
    )
}

@Composable
private fun RowScope.Who(d: Device, says: String = status(d)) {
    val c = Now.current
    Box(Modifier.size(40.dp).background(c.fill, CircleShape), Alignment.Center) {
        Glyph(
            if (d.kind == PHONE) R.drawable.ic_phone else R.drawable.ic_laptop,
            if (d.near) c.ink else c.soft,
        )
    }
    Column(Modifier.weight(1f)) {
        Say(d.name, 17, lines = 1)
        Say(says, 14, color = if (d.forgotten) c.wait else c.soft)
    }
}

@Composable
private fun Switch(on: Boolean, label: String, set: (Boolean) -> Unit) {
    val c = Now.current
    val at by animateFloatAsState(if (on) 1f else 0f, tween(180, easing = Out))
    Box(
        Modifier.size(56.dp, 48.dp)
            .toggleable(
                on,
                role = Role.Switch,
                interactionSource = null,
                indication = null,
                onValueChange = set,
            )
            .semantics { contentDescription = label },
        Alignment.Center,
    ) {
        Box(
            Modifier.size(50.dp, 30.dp).drawBehind {
                drawRoundRect(
                    lerp(c.press, Green, at),
                    cornerRadius = CornerRadius(size.height / 2),
                )
                drawCircle(
                    Color.White,
                    12.dp.toPx(),
                    Offset(15.dp.toPx() + 20.dp.toPx() * at, center.y),
                )
            },
        )
    }
}

/** Something you can switch on, and what it does. */
@Composable
private fun Option(on: Boolean, title: String, more: String, set: (Boolean) -> Unit) =
    Choice({ set(!on) }, 68) {
        Column(Modifier.weight(1f).padding(vertical = 10.dp)) {
            Say(title, 17)
            Say(more, 14, color = Now.current.soft)
        }
        Switch(on, title, set)
    }

/** Text over Bluetooth. Android asks for it only when somebody switches it on. */
@RequiresApi(31)
@Composable
private fun OverAir(m: Model) {
    val here = LocalContext.current
    val bluetooth = rememberLauncherForActivityResult(StartActivityForResult()) {}
    val allow =
        rememberLauncherForActivityResult(RequestMultiplePermissions()) { got ->
            if (!got.values.all { it })
                m.say("Allow Nearby devices for Shlorp in the settings of your phone")
            else {
                m.link.useAir(true)
                if (
                    here.getSystemService(BluetoothManager::class.java)?.adapter?.isEnabled == false
                )
                    bluetooth.launch(Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE))
            }
        }
    Option(
        m.link.overAir,
        "Connect without Wi-Fi",
        "Text goes over Bluetooth when you are not on the same Wi-Fi. Photos wait. " +
            "Switch it on in Shlorp on your Mac too.",
    ) {
        if (it)
            allow.launch(
                arrayOf(
                    Manifest.permission.BLUETOOTH_SCAN,
                    Manifest.permission.BLUETOOTH_CONNECT,
                ),
            )
        else m.link.useAir(false)
    }
}

@Composable
private fun LoginCodes(m: Model) {
    val allow =
        rememberLauncherForActivityResult(RequestPermission()) {
            if (it) m.codes.set(true)
            else m.say("Allow notifications for Shlorp in the settings of your phone")
        }
    Option(
        m.codes.on,
        "Login codes",
        "When a code comes in a text message, Shlorp offers to put it on your computer. " +
            "It cannot read your messages, only the one you allow.",
    ) {
        if (it && Build.VERSION.SDK_INT >= 33) allow.launch(Manifest.permission.POST_NOTIFICATIONS)
        else m.codes.set(it)
    }
}

/** Your devices: who gets your copies, adding and removing. */
@Composable
fun BoxScope.Devices(open: Boolean, close: () -> Unit, m: Model) =
    Sheet(open, close) {
        val c = Now.current
        val here = LocalContext.current
        val all = m.link.devices
        var chosen by remember(open) { mutableStateOf<Device?>(null) }
        Title(
            "Your devices",
            if (all.size > 1) "Switched on: gets everything you copy here"
            else "Copies go here by themselves",
        )
        for (d in all) {
            Choice({ chosen = if (chosen === d) null else d }, 68) {
                Who(d)
                if (all.size > 1)
                    Switch(!d.muted, "Send my copies to " + d.name) { m.link.mute(d, !it) }
            }
            if (chosen === d)
                Choice({
                    if (all.size == 1) close()
                    m.link.forget(d)
                }) {
                    Say(
                        if (all.size > 1) "Remove from all your devices" else "Remove " + d.name,
                        17,
                        Modifier.padding(start = 54.dp),
                        color = c.wait,
                    )
                }
        }
        Box(Modifier.padding(12.dp, 8.dp).fillMaxWidth().height(1.dp).background(c.line))
        Choice({
            close()
            m.link.startPairing()
        }) {
            Say("Add a device", 17)
        }
        if (Build.VERSION.SDK_INT >= 31 && all.any { it.kind == MAC }) OverAir(m)
        if (all.any { it.kind != PHONE }) LoginCodes(m)
        if (Build.VERSION.SDK_INT >= 33 && !m.guide.hasTile)
            Choice({
                close()
                addTile(here.applicationContext)
            }) {
                Say("Add the quick settings button", 17)
            }
        Choice({
            close()
            m.clear()
        }) {
            Say("Clear history", 17)
        }
        val ready = m.updater.ready
        Choice({
            close()
            if (ready != null) m.updater.install() else m.updater.check(byHand = true)
        }) {
            Say(
                if (ready != null) "Update to $ready" else "Check for updates",
                17,
                Modifier.weight(1f),
            )
            Say(BuildConfig.VERSION_NAME, 14, color = c.soft)
        }
    }

/**
 * This one copy: it goes to every device you tap, at once, or away with it. The sheet closes by
 * itself a moment after the last tap.
 */
@Composable
fun BoxScope.Chooser(
    clip: Clip?,
    close: () -> Unit,
    m: Model,
    delete: ((Clip) -> Unit)? = null,
    /** Opens before there is a `clip`: the devices show, and a tap waits for it. */
    loading: Boolean = false,
    send: (Clip, to: List<Device>, before: List<Device>) -> Unit,
) {
    val feel = LocalHapticFeedback.current
    var last by remember { mutableStateOf(clip) }
    var sent by remember { mutableStateOf(emptyList<Device>()) }
    // who is near comes first, and nobody moves while you aim
    val all =
        remember(clip != null || loading, m.link.devices.size) {
            m.link.devices.sortedBy { !it.near }
        }
    LaunchedEffect(clip) {
        if (clip == null) return@LaunchedEffect
        last = clip
        sent = emptyList()
    }
    LaunchedEffect(sent) {
        if (sent.isEmpty()) return@LaunchedEffect
        delay(if (sent.size < all.size) 1600 else 600) // long enough to tap one more
        close()
    }
    fun go(to: List<Device>) {
        val it = last ?: return
        val new = to - sent
        if (clip == null || new.isEmpty()) return
        send(it, new, sent)
        sent = sent + new
        feel.performHapticFeedback(HapticFeedbackType.Confirm)
    }
    Sheet(clip != null || loading, close) {
        val it = clip ?: last
        if (it == null && !loading) return@Sheet
        Title("Send to", it?.title ?: "Getting it ready…")
        if (all.size > 1)
            Choice({ go(all) }, 68) {
                Box(Modifier.size(40.dp).background(Green, CircleShape), Alignment.Center) {
                    Glyph(R.drawable.ic_up, Color.White)
                }
                Say("All devices", 17)
            }
        for (d in all) Choice({ go(listOf(d)) }, 68) {
            val has = d in sent
            // "Sent" only once it has said so
            val there = d.near && it != null && d !in it.left
            Who(
                d,
                if (!has) status(d)
                else if (there) "Sent"
                else if (d.near) "Sending…"
                else "It goes when it’s back",
            )
            if (has)
                Glyph(
                    if (there) R.drawable.ic_check else R.drawable.ic_clock,
                    if (there) Now.current.go else Now.current.wait,
                )
        }
        if (delete != null)
            Choice({
                close()
                it?.let(delete)
            }) {
                Say("Delete", 17, Modifier.padding(start = 54.dp), color = Now.current.wait)
            }
    }
}

// MARK: first setup

@Composable
fun Setup(link: Link) {
    val c = Now.current
    LaunchedEffect(link.wifi) {
        while (true) {
            if (link.visible) link.look(10_000)
            delay(4_000)
        }
    }
    LaunchedEffect(link.pairing) {
        if (link.devices.isEmpty()) link.startPairing()
    } // the first device: nothing to choose
    // what is already open somewhere shows up within a second or two: do not send anyone away first
    var waited by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) {
        delay(2500)
        waited = true
    }
    val first = link.devices.isEmpty()
    BackHandler(!first || link.pairing is Pairing.Asking || link.pairing is Pairing.Code) {
        link.stopPairing()
    }
    Column(
        Modifier.widthIn(max = 420.dp)
            .fillMaxSize()
            .safeDrawingPadding()
            .padding(24.dp)
            .rise(link.pairing::class to link.new.isEmpty()),
        Arrangement.Center,
        Alignment.CenterHorizontally,
    ) {
        when (val p = link.pairing) {
            Pairing.Off,
            Pairing.Looking -> {
                Box(
                    Modifier.size(104.dp).clip(CircleShape).background(Green),
                    Alignment.BottomCenter,
                ) {
                    Husky(84.dp)
                }
                Spacer(Modifier.height(24.dp))
                val all = link.new
                val alone = link.wifi != null && all.isEmpty()
                Say(
                    if (link.wifi == null) "Turn on Wi-Fi"
                    else if (all.isEmpty())
                        if (first && waited) "Now get it on your computer"
                        else if (first) "Looking for your computer"
                        else "Open Shlorp on your other device"
                    else if (all.size == 1) "Is this yours?" else "Which one is yours?",
                    26,
                    Modifier.semantics {
                        heading()
                        liveRegion = LiveRegionMode.Polite
                    },
                    weight = 500,
                    center = true,
                )
                Spacer(Modifier.height(4.dp))
                Say(
                    if (link.wifi == null) "Your devices need the same network"
                    else if (all.isEmpty())
                        (if (first && waited) "Open this there, on the same Wi-Fi"
                        else if (first) "On your Wi-Fi"
                        else "Choose Add a device there too")
                    else
                        link.unanswered?.let {
                            "$it didn’t answer. Choose this phone there instead."
                        } ?: "Found on your Wi-Fi",
                    16,
                    color = c.soft,
                    center = true,
                )
                Spacer(Modifier.height(28.dp))
                for (f in all) {
                    Row(
                        Modifier.fillMaxWidth()
                            .padding(vertical = 5.dp)
                            .heightIn(min = 76.dp)
                            .press { link.pair(f) }
                            .background(c.card, RoundedCornerShape(24.dp))
                            .border(1.dp, c.line, RoundedCornerShape(24.dp))
                            .padding(horizontal = 20.dp),
                        Arrangement.spacedBy(16.dp),
                        Alignment.CenterVertically,
                    ) {
                        Glyph(
                            if (f.kind == PHONE) R.drawable.ic_phone else R.drawable.ic_laptop,
                            c.ink,
                            26.dp,
                        )
                        Column {
                            Say(f.name, 17, weight = 500, lines = 1)
                            Say("Tap to connect", 14, color = c.soft)
                        }
                    }
                }
                if (alone && waited) Address()
                if (!first) Quiet("Cancel") { link.stopPairing() }
            }
            is Pairing.Asking -> {
                Calm2("Now choose Add a device", "In Shlorp on ${p.name}")
                Quiet("Cancel") { link.stopPairing() }
            }
            is Pairing.Code -> {
                Say(
                    "Same number on ${p.name}?",
                    26,
                    Modifier.semantics { heading() },
                    weight = 500,
                    center = true,
                )
                Row(
                    Modifier.padding(top = 20.dp, bottom = 32.dp).clearAndSetSemantics {
                        contentDescription = p.code.toList().joinToString(" ")
                    },
                    Arrangement.spacedBy(18.dp),
                ) {
                    Say(p.code.take(3), 60, weight = 500, digits = true)
                    Say(p.code.drop(3), 60, weight = 500, digits = true)
                }
                if (p.agreed)
                    Box(Modifier.height(56.dp), Alignment.Center) {
                        Say(
                            "Now press Connect there",
                            16,
                            Modifier.semantics { liveRegion = LiveRegionMode.Polite },
                            color = c.soft,
                        )
                    }
                else
                    Go("Connect") { link.confirm() }
                Quiet(if (p.agreed) "Cancel" else "No") { link.stopPairing() }
            }
        }
    }
}

@Composable
private fun Calm2(title: String, more: String) {
    Husky(96.dp)
    Spacer(Modifier.height(24.dp))
    Say(title, 26, Modifier.semantics { heading() }, weight = 500, center = true)
    Spacer(Modifier.height(4.dp))
    Say(more, 16, color = Now.current.soft, center = true)
    Spacer(Modifier.height(28.dp))
}

/** Where to get Shlorp, and a way to get that to the computer. */
@Composable
private fun Address() {
    val c = Now.current
    val here = LocalContext.current
    Box(
        Modifier.rise()
            .fillMaxWidth()
            .height(76.dp)
            .background(c.card, RoundedCornerShape(24.dp))
            .border(1.dp, c.line, RoundedCornerShape(24.dp)),
        Alignment.Center,
    ) {
        Say(SITE.substringAfter("//"), 21, weight = 500, lines = 1)
    }
    Spacer(Modifier.height(10.dp))
    Go("Share the link") {
        val share =
            Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, SITE)
        here.startActivity(
            Intent.createChooser(share, null)
                .putExtra(
                    Intent.EXTRA_EXCLUDE_COMPONENTS,
                    arrayOf(ComponentName(here, Send::class.java)),
                ),
        )
    }
}

/** The one thing to press. */
@Composable
fun Go(text: String, run: () -> Unit) =
    Box(
        Modifier.fillMaxWidth().height(56.dp).press(onClick = run).background(
            Now.current.go,
            CircleShape,
        ),
        Alignment.Center,
    ) {
        Say(text, 17, color = Now.current.onGo, weight = 500)
    }

@Composable
fun Quiet(text: String, run: () -> Unit) =
    Box(
        Modifier.padding(top = 8.dp).fillMaxWidth().height(56.dp).press(onClick = run),
        Alignment.Center,
    ) {
        Say(text, 17, color = Now.current.soft, weight = 500)
    }

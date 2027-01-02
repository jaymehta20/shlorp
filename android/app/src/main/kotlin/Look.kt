// Colours, type, the husky, and how a copy is painted on its card.
package app.shlorp

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.fonts.Font as PhoneFont
import android.graphics.fonts.FontFamily as PhoneFamily
import android.graphics.text.LineBreaker
import android.text.Layout
import android.text.SpannableString
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
import android.text.format.Formatter
import android.text.style.ForegroundColorSpan
import androidx.compose.animation.core.CubicBezierEasing
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Image
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.composed
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.imageResource
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.ExperimentalTextApi
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontVariation
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import kotlin.math.roundToInt
import kotlinx.coroutines.delay

class Colors(
    val dark: Boolean,
    val surface: Color,
    val card: Color,
    val fill: Color,
    val press: Color,
    val line: Color,
    val ink: Color,
    val soft: Color,
    val go: Color,
    val onGo: Color,
    val wait: Color,
)

val Light =
    Colors(
        false,
        Color(0xFFF6F5F2),
        Color.White,
        Color(0xFFEDECE8),
        Color(0xFFE4E3DE),
        Color(0xFFE6E5E1),
        Color(0xFF1C1B1A),
        Color(0xFF6B6966),
        Color(0xFF147A41),
        Color.White,
        Color(0xFF8F5600),
    )
val Dark =
    Colors(
        true,
        Color(0xFF191918),
        Color(0xFF2A2A28),
        Color(0xFF292927),
        Color(0xFF353533),
        Color(0xFF2F2F2D),
        Color(0xFFF2F1EE),
        Color(0xFFA5A29D),
        Color(0xFF35C072),
        Color(0xFF06200F),
        Color(0xFFE2A03F),
    )
val Green = Color(0xFF1FA45A)
val Now = staticCompositionLocalOf { Light }

val Out = CubicBezierEasing(.23f, 1f, .32f, 1f)
val SheetEase = CubicBezierEasing(.32f, .72f, 0f, 1f)

@OptIn(ExperimentalTextApi::class)
private fun family(opsz: Float) =
    FontFamily(
        listOf(400, 500, 600).map {
            Font(
                R.font.google_sans_flex,
                FontWeight(it),
                variationSettings =
                    FontVariation.Settings(
                        FontVariation.weight(it),
                        FontVariation.Setting("opsz", opsz),
                    ),
            )
        },
    )

private val Small = family(14f)
private val Large = family(28f)

@Composable
fun Say(
    text: String,
    size: Int,
    modifier: Modifier = Modifier,
    color: Color = Now.current.ink,
    weight: Int = 400,
    center: Boolean = false,
    lines: Int = Int.MAX_VALUE,
    digits: Boolean = false,
) =
    BasicText(
        text,
        modifier,
        maxLines = lines,
        overflow = TextOverflow.Ellipsis,
        style =
            TextStyle(
                color,
                size.sp,
                FontWeight(weight),
                fontFamily = if (size > 19) Large else Small,
                letterSpacing = if (size > 19) (-.02).em else 0.em,
                lineHeight = 1.32.em,
                textAlign = if (center) TextAlign.Center else TextAlign.Unspecified,
                fontFeatureSettings = if (digits) "tnum" else null,
            ),
    )

@Composable
fun Glyph(id: Int, tint: Color, size: Dp = 20.dp) =
    Image(painterResource(id), null, Modifier.size(size), colorFilter = ColorFilter.tint(tint))

/** No ripple: it gives a little under the finger. */
fun Modifier.press(label: String? = null, scale: Float = .97f, onClick: () -> Unit) = composed {
    val touch = remember { MutableInteractionSource() }
    val down by touch.collectIsPressedAsState()
    val s by animateFloatAsState(if (down) scale else 1f, tween(160, easing = Out))
    graphicsLayer {
            scaleX = s
            scaleY = s
        }
        .clickable(touch, null, onClickLabel = label, role = Role.Button, onClick = onClick)
}

/** The husky: every pixel of the drawing is a whole number of screen pixels. */
@Composable
fun Husky(size: Dp, asleep: Boolean = false, modifier: Modifier = Modifier) {
    val awake = ImageBitmap.imageResource(R.drawable.dog)
    val blink = ImageBitmap.imageResource(R.drawable.dog_blink)
    var shut by remember { mutableStateOf(false) }
    if (!asleep)
        LaunchedEffect(Unit) {
            while (true) {
                delay((3500L..7000L).random())
                shut = true
                delay(130)
                shut = false
            }
        }
    val real =
        with(LocalDensity.current) {
            ((size.toPx() / 32).roundToInt().coerceAtLeast(1) * 32).toDp()
        }
    Image(
        if (asleep || shut) blink else awake,
        null,
        modifier.size(real),
        filterQuality = FilterQuality.None,
    )
}

// MARK: the card. Painted once to a bitmap, so the card at rest and the one in the camera hole are
// the same pixels.

private val faces = HashMap<Pair<Int, Int>, Typeface>()

private fun face(c: Context, weight: Int, opsz: Int) =
    faces.getOrPut(weight to opsz) {
        val font =
            PhoneFont.Builder(c.resources, R.font.google_sans_flex)
                .setFontVariationSettings("'wght' $weight, 'opsz' $opsz")
                .build()
        Typeface.CustomFallbackBuilder(PhoneFamily.Builder(font).build())
            .setSystemFallback("sans-serif")
            .build()
    }

fun tone(clip: Clip, colors: Colors) =
    when (clip.look) {
        Clip.Look.Color -> clip.color
        Clip.Look.Image -> Color(0xFF8DB4DC)
        else -> if (colors.dark) Color(0xFF6F6D69) else Color.White
    }

/** `w` and `h` are the card; around it there are `pad` pixels for the shadow. */
fun paint(c: Context, clip: Clip, w: Int, h: Int, pad: Int, dp: Float, colors: Colors): Bitmap {
    val out = Bitmap.createBitmap(w + 2 * pad, h + 2 * pad, Bitmap.Config.ARGB_8888)
    val g = Canvas(out)
    g.translate(pad.toFloat(), pad.toFloat())
    val box = RectF(0f, 0f, w.toFloat(), h.toFloat())
    val round = 28 * dp
    val back =
        when (clip.look) {
            Clip.Look.Color -> clip.color
            Clip.Look.Image -> Color(0xFF56708C)
            else -> colors.card
        }
    val ink =
        if (clip.look == Clip.Look.Color) (if (back.luminance() > .4f) Light.ink else Color.White)
        else colors.ink
    g.drawRoundRect(
        box,
        round,
        round,
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = back.toArgb()
            if (!colors.dark) setShadowLayer(12 * dp, 0f, 5 * dp, 0x24000000)
        },
    )
    g.save()
    g.clipPath(Path().apply { addRoundRect(box, round, round, Path.Direction.CW) })
    val P = 26 * dp
    val room = (w - 2 * P).toInt()
    fun type(size: Float, weight: Int = 500, alpha: Float = 1f) =
        TextPaint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply {
            color = ink.copy(alpha = alpha).toArgb()
            textSize = size * dp
            typeface = face(c, weight, if (size > 19) 28 else 14)
            letterSpacing = if (size > 26) -.025f else if (size > 19) -.01f else 0f
        }
    fun lay(text: CharSequence, p: TextPaint, max: Int) =
        StaticLayout.Builder.obtain(text, 0, text.length, p, room)
            .setMaxLines(max)
            .setEllipsize(TextUtils.TruncateAt.END)
            .setLineSpacing(0f, .98f)
            .setIncludePad(false)
            .setBreakStrategy(LineBreaker.BREAK_STRATEGY_HIGH_QUALITY)
            .build()
    fun bottom(l: Layout, up: Float = 0f) {
        g.save()
        g.translate(P, h - P * .85f - up - l.height)
        l.draw(g)
        g.restore()
    }
    fun oneLine(text: String, from: Float): TextPaint {
        var s = from
        while (s > 18 && type(s).measureText(text) > room) s -= 1
        return type(s)
    }
    when (clip.look) {
        Clip.Look.Image ->
            (clip.big ?: clip.thumb)?.let { b ->
                val r = maxOf(w / b.width.toFloat(), h / b.height.toFloat())
                val pw = b.width * r
                val ph = b.height * r
                g.drawBitmap(
                    b,
                    null,
                    RectF((w - pw) / 2, (h - ph) / 2, (w + pw) / 2, (h + ph) / 2),
                    Paint(Paint.FILTER_BITMAP_FLAG),
                )
            }
        Clip.Look.File -> {
            bottom(lay(clip.title, type(28f), 3), 28 * dp)
            val name = clip.huge?.name ?: clip.file!!.name
            val kind = name.substringAfterLast('.', "bin").uppercase()
            val size = Formatter.formatShortFileSize(c, clip.huge?.size ?: clip.size.toLong())
            val more =
                if (clip.huge?.isFolder == true && !clip.several) "Folder, $size"
                else if (clip.several || kind == "BIN" || kind.length > 5) size else "$kind, $size"
            val where = if (clip.there.isEmpty()) more else "$more, in Downloads"
            bottom(lay(where, type(16f, 400, .78f), 1))
        }
        Clip.Look.Color -> {
            val n = back.toArgb()
            bottom(lay(clip.title, type(52f), 1), 26 * dp)
            bottom(
                lay(
                    "rgb ${n shr 16 and 255}, ${n shr 8 and 255}, ${n and 255}",
                    type(16f, 400, .82f),
                    1,
                ),
            )
        }
        Clip.Look.Link -> {
            val at =
                clip.title
                    .indexOfFirst { it == '/' || it == '?' }
                    .let { if (it < 0) clip.title.length else it }
            val site = clip.title.take(at)
            val rest = clip.title.drop(at).trimEnd('/')
            bottom(lay(site, oneLine(site, 46f), 1), if (rest.isEmpty()) 0f else 27 * dp)
            if (rest.isNotEmpty()) bottom(lay(rest, type(16f, 400, .78f), 1))
        }
        Clip.Look.Code -> {
            val s = SpannableString(clip.text.trim().take(600))
            for (m in CODE_WORDS.findAll(s)) s.setSpan(
                ForegroundColorSpan(
                    (if (m.value[0].isLetter()) (if (colors.dark) 0xFF8FD6A8 else 0xFF147A41)
                        else (if (colors.dark) 0xFF9AA6FF else 0xFF4A56C9))
                        .toInt(),
                ),
                m.range.first,
                m.range.last + 1,
                0,
            )
            val l =
                lay(
                    s,
                    type(17f).apply {
                        typeface = Typeface.MONOSPACE
                        textSize = 16.5f * dp
                    },
                    8,
                )
            g.translate(P, P)
            l.draw(g)
        }
        // short things get big: a booking code should be readable from across the desk
        Clip.Look.Secret,
        Clip.Look.Text -> {
            val text =
                if (clip.look == Clip.Look.Secret) clip.title else clip.text.trim().take(700)
            val words = text.split(' ', '\n')
            val tall = h - 1.7f * P
            // the biggest size that fits, found by halves: laying out a long text is slow
            val sizes = (62 downTo 32 step 3) + (29 downTo 17)
            val at = sizes.binarySearch { s ->
                val p = type(s.toFloat())
                if (words.any { p.measureText(it) > room } || lay(text, p, 99).height > tall) -1
                else 1
            }
            val size = sizes.getOrElse(-at - 1) { 17 }.toFloat()
            var l = lay(text, type(size), 99)
            if (l.height > tall)
                l =
                    lay(
                        text,
                        type(size),
                        (tall / (l.height / l.lineCount.toFloat())).toInt().coerceAtLeast(1),
                    )
            bottom(l)
        }
    }
    g.restore()
    if (colors.dark)
        g.drawRoundRect(
            RectF(.5f * dp, .5f * dp, w - .5f * dp, h - .5f * dp),
            round,
            round,
            Paint(Paint.ANTI_ALIAS_FLAG).apply {
                style = Paint.Style.STROKE
                strokeWidth = dp
                color = 0x14FFFFFF
            },
        )
    return out
}

private val CODE_WORDS =
    Regex("""&&|\|\||=>|\b(npm|git|cd|sudo|const|let|func|def|import|return|if|for)\b""")

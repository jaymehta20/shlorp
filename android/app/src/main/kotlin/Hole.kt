// The camera hole swallows a card, and spits one out. Only drawing: positions are read while
// drawing, so nothing recomposes.
package app.shlorp

import android.graphics.Bitmap
import android.graphics.Paint
import android.graphics.RectF
import android.os.Build
import android.view.View
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.spring
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.runtime.*
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalView
import kotlin.math.PI
import kotlin.math.pow

class Hole(val x: Float, val y: Float, val mouth: Float)

/** The real hole in this phone's screen, or the middle of the top edge. */
@Composable
fun rememberHole(): Hole {
    val view = LocalView.current
    val changed = WindowInsets.displayCutout.getTop(LocalDensity.current)
    return remember(changed, view.width) { findHole(view) }
}

private fun findHole(view: View): Hole {
    val cut = view.rootWindowInsets?.displayCutout
    val wide = view.resources.displayMetrics.widthPixels.toFloat()
    val r = RectF()
    if (Build.VERSION.SDK_INT >= 31) cut?.cutoutPath?.computeBounds(r, true)
    if (r.isEmpty) cut?.boundingRectTop?.let { r.set(it) }
    return if (r.isEmpty || r.top > wide / 4) Hole(wide / 2, 0f, wide * .05f)
    else Hole(r.centerX(), r.centerY(), r.width() * .8f)
}

/** One card, at rest or travelling. `y` is how far it is from its place. */
class Flight(val clip: Clip, start: Float = 0f, show: Float = 1f) {
    var card by mutableStateOf<Bitmap?>(null)
    val y = Animatable(start)
    val show = Animatable(show)
}

fun <T> bounce(response: Float, damping: Float) =
    spring<T>(damping, (2 * PI / response).pow(2.0).toFloat())

private const val COLS = 6
private const val ROWS = 64
private val mesh = FloatArray((COLS + 1) * (ROWS + 1) * 2)
private val brush = Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG)

private fun smooth(t: Float) = t * t * (3 - 2 * t)

/** Near the hole a card narrows and stretches. `at` is where the card rests. */
fun DrawScope.fly(f: Flight, at: Rect, hole: Hole, tone: Color) {
    val b = f.card ?: return
    val lift = f.y.value
    val show = f.show.value
    if (show <= 0f) return
    val pad = (b.width - at.width) / 2
    val top = at.top + lift
    val inside = top < hole.y && top + at.height > hole.y
    if (inside) { // a little light where it goes through
        val r = 210 * density
        val a =
            .45f *
                minOf(
                    1f,
                    (hole.y - top) / (40 * density),
                    (top + at.height - hole.y) / (40 * density),
                )
        drawCircle(
            Brush.radialGradient(
                listOf(tone.copy(alpha = a), tone.copy(alpha = 0f)),
                Offset(hole.x, hole.y),
                r,
            ),
            r,
            Offset(hole.x, hole.y),
        )
    }
    drawIntoCanvas { c ->
        brush.alpha = (show * 255).toInt()
        val s = .96f + .04f * show
        // the hole only starts to pull once the card has left its place, so nothing jumps
        val reach = 280 * density * smooth((-lift / (130 * density)).coerceIn(0f, 1f))
        if (reach < 1f || top - pad > hole.y + reach) {
            c.nativeCanvas.save()
            c.nativeCanvas.scale(s, s, at.center.x, at.center.y + lift)
            c.nativeCanvas.drawBitmap(b, at.left - pad, top - pad, brush)
            return@drawIntoCanvas c.nativeCanvas.restore()
        }
        var i = 0
        for (row in 0..ROWS) {
            val src = top - pad + b.height * row / ROWS.toFloat()
            val t = ((src - hole.y) / reach).coerceAtLeast(0f)
            val y = if (t >= 1f) src else hole.y + reach * t.pow(1 / .68f)
            val k = smooth(minOf(1f, (y - hole.y) / reach))
            val half = if (t == 0f) 0f else hole.mouth / 2 + (b.width / 2f - hole.mouth / 2) * k
            val mid = hole.x + (at.center.x - hole.x) * k
            for (col in 0..COLS) {
                mesh[i++] = mid + half * (2f * col / COLS - 1)
                mesh[i++] = y
            }
        }
        c.nativeCanvas.drawBitmapMesh(b, COLS, ROWS, mesh, 0, null, 0, brush)
    }
}

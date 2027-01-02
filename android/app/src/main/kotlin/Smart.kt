package app.shlorp

import android.app.ActivityOptions
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.LocaleList
import android.view.textclassifier.TextClassificationManager
import android.view.textclassifier.TextClassifier

// What Shlorp notices about a text. The rules are the ones of mac/Sources/Core/Smart.swift, and
// test/copies.txt has examples for all of them.

private val KEYS =
    Regex(
        """(?<![A-Za-z0-9_-])(?:""" +
            """(?:sk-|[sr]k_live_|gh[opsu]_|github_pat_|glpat-|xox[abprs]-|npm_|hf_)""" +
            // sixteen letters and numbers in a row, with a number in it: not just words with dashes
            """(?=[A-Za-z0-9_-]*?(?=[A-Za-z]{0,15}[0-9])[A-Za-z0-9]{16})[A-Za-z0-9_-]+""" +
            """|A[KS]IA[A-Z0-9]{16}(?![A-Za-z0-9])|AIza[A-Za-z0-9_-]{35}""" +
            """|eyJ[A-Za-z0-9_-]{8,}\.eyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]+)""" +
            """|-----BEGIN [A-Z ]*PRIVATE KEY-----""",
    )
private val CARD = Regex("""[0-9]+([ -][0-9]+)*""")
private val SIXTEEN = Regex("""(4|5[1-5]|2[2-7]|6|8[12]|508)[0-9]*""")
private val FIFTEEN = Regex("""3[47][0-9]{13}""")
private val HOST = Regex("""https?://([^/?#\s]+)\S*""")
private val MAIL = Regex("""[A-Za-z0-9._+-]+@([A-Za-z0-9-]+\.)+[A-Za-z]{2,}""")
private val PHONE_LIKE = Regex("""[+(]?[0-9][0-9 ()-]*""")
private val NUMBER = Regex("""\+[0-9]{8,15}|0[0-9]{9,11}|[2-9][0-9]{9,11}""")
private val FOLLOWS =
    setOf(
        "fbclid", "gclid", "gbraid", "wbraid", "msclkid", "twclid", "ttclid", "yclid", "igsh",
        "igshid", "mc_cid", "mc_eid", "_ga", "ref_src",
    )

/** In bytes of UTF-8, as the other apps count it. */
private fun String.fits(bytes: Int) = length <= bytes && toByteArray().size <= bytes

/** What the list shows instead of a key or a card number, or null when it is neither. */
fun hidden(text: String): String? {
    KEYS.find(text.take(16384))?.let { // more than that is a document
        return if (it.value.startsWith("-")) "Private key" else "•••• " + it.value.takeLast(4)
    }
    val card = text.takeIf { it.fits(40) }?.trim() ?: return null
    if (!CARD.matches(card)) return null
    val digits = card.filter { it in '0'..'9' }
    if (if (SIXTEEN.matches(digits)) digits.length != 16 else !FIFTEEN.matches(digits)) return null
    val sum =
        digits.reversed().withIndex().sumOf { (i, c) ->
            ((c - '0') * (i % 2 + 1)).let { it / 10 + it % 10 }
        }
    return if (sum % 10 == 0) "•••• " + digits.takeLast(4) else null
}

/** A link without the parts that only tell its owner where you came from. */
fun clean(text: String): String {
    if (!text.fits(8192)) return text
    val link = text.trim()
    val ask = link.indexOf('?')
    val host = HOST.matchEntire(link)?.groupValues?.get(1)?.lowercase()
    if (ask < 0 || host == null) return text
    val end = link.indexOf('#', ask).let { if (it < 0) link.length else it }
    val shares =
        listOf("youtube.com", "youtu.be", "spotify.com").any { host == it || host.endsWith(".$it") }
    val parts = link.substring(ask + 1, end).split('&')
    val kept =
        parts.filterNot {
            val name = it.substringBefore('=').lowercase()
            name.startsWith("utm_") || name in FOLLOWS || shares && name == "si"
        }
    if (kept.size == parts.size) return text
    val rest = if (kept.isEmpty()) "" else "?" + kept.joinToString("&")
    return link.take(ask) + rest + link.drop(end)
}

/** The page or the email that a copy is the address of. */
val Clip.opens: String?
    get() {
        if (file != null || !text.fits(8192)) return null
        val t = text.trim()
        return if (look == Clip.Look.Link) if (HOST.matches(t)) t else "https://$t"
        else if (MAIL.matches(t)) "mailto:$t" else null
    }

/** The number, when this is one to call and not one of an order, an address or a clock. */
val Clip.calls: String?
    get() {
        val t = text.takeIf { look == Clip.Look.Text && it.fits(40) }?.trim() ?: return null
        if (!PHONE_LIKE.matches(t)) return null
        return t.filter { it == '+' || it in '0'..'9' }.takeIf(NUMBER::matches)
    }

/** The one thing a copy is good for, besides pasting it. Only offered, when it is clear. */
class Offer(val name: String, val take: (Context) -> Unit) {
    companion object {
        private fun open(name: String, action: String, to: String) =
            Offer(name) { it.startActivity(Intent(action, Uri.parse(to))) }

        /** The part of Android that knows texts lives in another process, so ask off the screen. */
        fun find(c: Context, clip: Clip): Offer? {
            clip.opens?.let {
                return if (it.startsWith("mailto:")) open("Mail", Intent.ACTION_SENDTO, it)
                else open("Open", Intent.ACTION_VIEW, it)
            }
            clip.calls?.let { return open("Call", Intent.ACTION_DIAL, "tel:$it") }
            val text = clip.text.trim()
            if (clip.look != Clip.Look.Text || text.length !in 5..200) return null
            val about =
                c.applicationContext // it holds on to who asks, and a screen has to be let go
                    .getSystemService(TextClassificationManager::class.java)
                    .textClassifier
                    .classifyText(text, 0, text.length, LocaleList.getDefault())
            if (about.entityCount == 0) return null
            val kind = about.getEntity(0)
            if (about.getConfidenceScore(kind) < .5f) return null
            return when (kind) {
                TextClassifier.TYPE_ADDRESS ->
                    open("Maps", Intent.ACTION_VIEW, "geo:0,0?q=" + Uri.encode(text))
                TextClassifier.TYPE_DATE_TIME ->
                    // it can show that day, or make an event: that one is the last
                    about.actions.lastOrNull()?.actionIntent?.let { event ->
                        Offer("Calendar") {
                            val may = ActivityOptions.makeBasic()
                            if (Build.VERSION.SDK_INT >= 34)
                                may.setPendingIntentBackgroundActivityStartMode(
                                    ActivityOptions.MODE_BACKGROUND_ACTIVITY_START_ALLOWED,
                                )
                            event.send(it, 0, null, null, null, null, may.toBundle())
                        }
                    }
                else -> null
            }
        }
    }
}

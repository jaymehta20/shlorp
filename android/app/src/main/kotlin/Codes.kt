package app.shlorp

import android.app.Activity
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Bundle
import android.os.SystemClock
import androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.content.ContextCompat
import com.google.android.gms.auth.api.phone.SmsRetriever
import com.google.android.gms.common.api.CommonStatusCodes
import com.google.android.gms.common.api.Status
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

private val word =
    Regex(
        "code|otp|pass ?word|passcode|\\bpin\\b|verif|c[oó]digo|codice|kod|कोड|ओटीपी|код|验证码|認証",
        RegexOption.IGNORE_CASE,
    )
private val code =
    Regex(
        "(?<![\\p{L}\\d.,*#/:+-])(?:[A-Z]{1,3}-)?" +
            "(\\d{3}[ -]\\d{3}|\\d{4,8}|(?=[A-Z]*\\d)(?=\\d*[A-Z])[A-Z\\d]{5,8})" +
            "(?![\\p{L}\\d*/:-]|[.,]\\d)",
    )
private val notCode =
    Regex(
        "(?:₹|\\$|€|£|\\b(?:rs|inr|usd|eur)\\.?|ending(?: in| with)?|a/c(?: no\\.?)?|account|card)\\s*$",
        RegexOption.IGNORE_CASE,
    )

/** The login code in a text message, and not the amount or the card number next to it. */
fun codeIn(message: String): String? {
    // made for machines: the last line is "@example.com #123456"
    Regex("^@\\S+ #(\\w+)", RegexOption.MULTILINE).find(message)?.let {
        return it.groupValues[1]
    }
    val words = word.findAll(message).map { it.range }.toList()
    return code
        .findAll(message)
        .filter { !notCode.containsMatchIn(message.substring(0, it.range.first)) }
        .minByOrNull { m ->
            words.minOfOrNull { maxOf(m.range.first - it.last, it.first - m.range.last) } ?: 0
        }
        ?.groupValues
        ?.get(1)
        ?.replace(Regex("[ -]"), "")
}

/**
 * Login codes from text messages to your computers. Shlorp cannot read messages and does not ask
 * to: Google's own service tells it that one with a code came, and shows you that one. Only if you
 * tap Allow do we get to see it, and only the code goes on.
 */
class Codes(private val app: App) : BroadcastReceiver() {
    private val store = app.getSharedPreferences("codes", Context.MODE_PRIVATE)
    private val link
        get() = app.model.link

    private var asked = 0L
    var on by mutableStateOf(false)
        private set

    fun start() = set(store.getBoolean("on", false))

    fun set(want: Boolean) {
        if (want == on) return
        on = want
        store.edit().putBoolean("on", on).apply()
        if (!on) return app.unregisterReceiver(this)
        ContextCompat.registerReceiver(
            app,
            this,
            IntentFilter(SmsRetriever.SMS_RETRIEVED_ACTION),
            SmsRetriever.SEND_PERMISSION, // only Google's service has it
            null,
            ContextCompat.RECEIVER_EXPORTED,
        )
        link.stayAwake()
        listen()
    }

    /**
     * Google's service waits for one message, for five minutes at most. Asked again when that is
     * over, and when a computer that is in use says something, which is every four minutes.
     */
    fun listen(): Boolean {
        val now = SystemClock.elapsedRealtime()
        val early = asked > 0 && now - asked < 200_000
        if (!on || early || link.devices.none { it.near && it.kind != PHONE }) return on
        asked = now
        SmsRetriever.getClient(app).startSmsUserConsent(null).addOnFailureListener { asked = 0 }
        return true
    }

    @Suppress("DEPRECATION") // the new calls crash on Android 13
    override fun onReceive(c: Context, i: Intent) {
        asked = 0
        val status = i.extras?.get(SmsRetriever.EXTRA_STATUS) as? Status
        val ask = i.getParcelableExtra<Intent>(SmsRetriever.EXTRA_CONSENT_INTENT)
        if (status?.statusCode == CommonStatusCodes.SUCCESS && ask != null)
            app.scope.launch {
                // Android shows the last one that came, and the message itself comes too
                delay(1000)
                offer(ask)
            }
        listen()
    }

    /** From another app Android does not let us ask right away, but a notification may offer it. */
    private fun offer(ask: Intent) {
        val open =
            Intent(app, SendCode::class.java)
                .putExtra(Intent.EXTRA_INTENT, ask)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_MULTIPLE_TASK)
        if (link.visible) return app.startActivity(open)
        val all = app.getSystemService(NotificationManager::class.java)
        all.createNotificationChannel(
            NotificationChannel("codes", "Login codes", NotificationManager.IMPORTANCE_HIGH).apply {
                setSound(null, null) // the message has made one already
            },
        )
        val to = link.targets.filter { it.kind != PHONE }
        if (to.isEmpty()) return
        all.notify(
            CODE,
            Notification.Builder(app, "codes")
                .setSmallIcon(R.drawable.ic_laptop)
                .setContentTitle("Send the login code to ${names(to)}")
                .setContentText("Tap, then Allow")
                .setCategory(Notification.CATEGORY_RECOMMENDATION)
                .setAutoCancel(true)
                .setTimeoutAfter(300_000) // Google's question is only good for five minutes
                .setContentIntent(
                    PendingIntent.getActivity(
                        app,
                        CODE,
                        open,
                        PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_CANCEL_CURRENT,
                    ),
                )
                .build(),
        )
    }

    private companion object {
        const val CODE = 2
    }
}

/** Shows Google's question, and sends the code if the answer is Allow. */
class SendCode : Send() {
    private val ask =
        registerForActivityResult(StartActivityForResult()) {
            val message = it.data?.getStringExtra(SmsRetriever.EXTRA_SMS_MESSAGE)
            val code = message?.let(::codeIn)
            if (code != null)
                model.whenLoaded {
                    go(
                        Clip.of(code).apply { brief = true },
                        model.link.targets.filter { d -> d.kind != PHONE },
                    )
                }
            else {
                if (it.resultCode == Activity.RESULT_OK) model.say("No code in this message")
                finish()
            }
        }

    @Suppress("DEPRECATION")
    override fun begin(saved: Bundle?) {
        if (saved == null) ask.launch(intent.getParcelableExtra(Intent.EXTRA_INTENT)!!)
    }
}

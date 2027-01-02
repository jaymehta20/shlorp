package app.shlorp

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInstaller
import android.net.ConnectivityManager
import android.net.Uri
import android.os.Build
import android.provider.Settings
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.io.ByteArrayOutputStream
import java.io.File
import java.math.BigInteger
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.security.Signature
import kotlinx.coroutines.Dispatchers.IO
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

const val SITE = "https://getshlorp.vercel.app"
private const val LIST = "$SITE/latest.txt"
private const val IN_PLAY = "https://play.google.com/store/apps/details?id=app.shlorp"
private const val KEY =
    "043c0f5004693a25088f72762607cdac117379b35826aa1a74961f5eea8fa47e0c59d3c82891f9f62836a3addc89bbbc6f38669773201bae5b6ba8388ec85285e3"

/**
 * A newer version, from the signed list all three apps read (made by release/release.py): line 1 is
 * the signature (P-256 over everything after it, hex), then one line per platform: platform build
 * version size sha256 url
 */
class Update(val build: Int, val version: String, val size: Int, val sum: String, val url: String) {
    fun matches(file: ByteArray) =
        file.size == size && MessageDigest.getInstance("SHA-256").digest(file).hex() == sum

    companion object {
        fun newer(list: ByteArray, platform: String, than: Int, key: String = KEY): Update? =
            runCatching {
                val end = list.indexOf('\n'.code.toByte())
                val sign = list.decodeToString(0, end).unhex()
                val body = list.copyOfRange(end + 1, list.size)
                require(sign.size == 64)
                // Java wants the two numbers wrapped (DER), the list has them bare
                val two =
                    listOf(sign.copyOf(32), sign.copyOfRange(32, 64))
                        .map {
                            BigInteger(1, it).toByteArray().let { n ->
                                byteArrayOf(2, n.size.toByte()) + n
                            }
                        }
                        .let { it[0] + it[1] }
                require(
                    Signature.getInstance("SHA256withECDSA").run {
                        initVerify(publicKey(key.unhex()))
                        update(body)
                        verify(byteArrayOf(0x30, two.size.toByte()) + two)
                    },
                )
                body
                    .decodeToString()
                    .lines()
                    .map { it.split(' ') }
                    .firstOrNull {
                        it.size == 6 &&
                            it[0] == platform &&
                            it[1].toInt() > than &&
                            it[5].startsWith("https://")
                    }
                    ?.let { Update(it[1].toInt(), it[2], it[3].toInt(), it[4], it[5]) }
            }
            .getOrNull()
    }
}

/**
 * Looks for a new version when you open Shlorp, never in the background, so it costs no battery.
 * Not in the version for Google Play: there it only opens the page where Play updates it.
 */
class Updater(private val app: App) {
    var ready by mutableStateOf<String?>(null)
        private set

    /** Newer, but not fetched: on mobile data that takes a tap. */
    var there by mutableStateOf<String?>(null)
        private set

    private var readyBuild = BuildConfig.VERSION_CODE
    private val file = File(app.filesDir, "update.apk")
    /** The signed list that `file` came with. */
    private val signed = File(app.filesDir, "update.txt")
    private var trusted = KEY
    @Volatile private var checkedAt = 0L
    private var busy = false
    @Volatile private var wanted = false
    private var asked = false

    /**
     * At most once an hour, unless you ask for it: then it also says what came of it. When it could
     * not get it, it tries again the next time.
     */
    fun check(from: String = LIST, key: String = KEY, byHand: Boolean = false) {
        if (BuildConfig.PLAY) {
            if (byHand)
                app.startActivity(
                    Intent(Intent.ACTION_VIEW, Uri.parse(IN_PLAY))
                        .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
                )
            return
        }
        if (asked && ready != null) {
            asked = false
            if (app.packageManager.canRequestPackageInstalls()) return install()
        }
        if (from == LIST && BuildConfig.TRIAL) return
        wanted = wanted || byHand
        val recent = System.currentTimeMillis() - checkedAt < 3600_000
        if (busy || from == LIST && recent && !byHand) return
        busy = true
        trusted = key
        app.scope.launch {
            // what an earlier run already got
            if (ready == null) withContext(IO) { kept(key) }?.let(::offer)
            val found = withContext(IO) { runCatching { look(from, key) } }
            busy = false
            found.getOrNull()?.let(::offer)
            if (wanted)
                app.model.say(
                    if (found.isFailure) "Could not look for updates. Are you online?"
                    else if (ready == null) "You have the newest version"
                    else "Shlorp $ready is ready",
                )
            wanted = false
        }
    }

    private fun offer(it: Update) {
        readyBuild = it.build
        ready = it.version
        there = null
    }

    /** What is on the disk, if it is still newer, signed and byte for byte the same. */
    private fun kept(key: String): Update? {
        val found = runCatching { verified(file.readBytes(), key) }.getOrNull()
        if (found == null) forget()
        return found
    }

    private fun verified(apk: ByteArray, key: String) =
        Update.newer(signed.readBytes(), "android", BuildConfig.VERSION_CODE, key)?.takeIf {
            it.matches(apk)
        }

    private fun forget() {
        signed.delete()
        file.delete()
    }

    /** The one that is ready now, or null when there is nothing newer than what already waits. */
    private fun look(from: String, key: String): Update? {
        val list = get(from, 64 shl 10)
        val new = Update.newer(list, "android", readyBuild, key)
        if (new == null) {
            checkedAt = System.currentTimeMillis()
            return null
        }
        // not on mobile data, unless you asked
        val net = app.getSystemService(ConnectivityManager::class.java)
        if (!wanted && net.isActiveNetworkMetered) {
            there = new.version
            return null
        }
        val url =
            if (from == LIST) new.url
            else from.substringBeforeLast('/') + "/" + new.url.substringAfterLast('/')
        val apk = get(url, 64 shl 20)
        check(new.matches(apk))
        val whole = File(app.filesDir, "update.new")
        whole.writeBytes(apk)
        check(whole.renameTo(file))
        signed.writeBytes(list)
        checkedAt = System.currentTimeMillis()
        return new
    }

    private fun get(url: String, most: Int): ByteArray {
        val c =
            URL(url).openConnection().apply {
                connectTimeout = 10_000
                readTimeout = 20_000
                useCaches = false
            }
        try {
            if (c is HttpURLConnection) check(c.responseCode == 200)
            return c.getInputStream().use { from ->
                val all = ByteArrayOutputStream()
                val part = ByteArray(1 shl 14)
                while (true) {
                    val n = from.read(part)
                    if (n < 0) break
                    all.write(part, 0, n)
                    check(all.size() <= most)
                }
                all.toByteArray()
            }
        } finally {
            (c as? HttpURLConnection)?.disconnect()
        }
    }

    /**
     * Android wants to hear once that Shlorp may do this. After that, from Android 12 on, an app
     * may update itself without a question. Shlorp closes, and is the new one when it opens again.
     */
    fun install() {
        if (!app.packageManager.canRequestPackageInstalls()) {
            asked = true // the way back goes on by itself: check()
            app.model.say("Allow this once, and Shlorp can update itself")
            return app.startActivity(
                Intent(
                        Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                        Uri.parse("package:" + app.packageName),
                    )
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
            )
        }
        val installer = app.packageManager.packageInstaller
        app.scope.launch {
            runCatching {
                withContext(IO) {
                    // checked again: it may have been on the disk for a long time
                    val apk = file.readBytes()
                    checkNotNull(verified(apk, trusted))
                    val how =
                        PackageInstaller.SessionParams(
                                PackageInstaller.SessionParams.MODE_FULL_INSTALL,
                            )
                            .apply {
                                setAppPackageName(app.packageName)
                                if (Build.VERSION.SDK_INT >= 31)
                                    setRequireUserAction(
                                        PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED,
                                    )
                            }
                    installer.openSession(installer.createSession(how)).use { s ->
                        s.openWrite("app", 0, apk.size.toLong()).use { out ->
                            out.write(apk)
                            s.fsync(out)
                        }
                        val flags =
                            PendingIntent.FLAG_UPDATE_CURRENT or
                                if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0
                        s.commit(
                            PendingIntent.getBroadcast(
                                    app,
                                    0,
                                    Intent(app, Installed::class.java),
                                    flags,
                                )
                                .intentSender,
                        )
                    }
                }
            }
                .onFailure { failed() }
        }
    }

    fun failed() {
        ready = null
        readyBuild = BuildConfig.VERSION_CODE
        forget()
        app.model.say("The update did not work. Shlorp tries again later.")
    }
}

/** What Android says about the update. When it worked, this app is already gone. */
class Installed : BroadcastReceiver() {
    override fun onReceive(c: Context, i: Intent) {
        when (i.getIntExtra(PackageInstaller.EXTRA_STATUS, 0)) {
            PackageInstaller.STATUS_SUCCESS -> {}
            PackageInstaller.STATUS_PENDING_USER_ACTION ->
                @Suppress("DEPRECATION")
                i.getParcelableExtra<Intent>(Intent.EXTRA_INTENT)?.let {
                    c.startActivity(it.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                }
            PackageInstaller.STATUS_FAILURE_ABORTED -> {} // you said no: the row stays
            else -> c.model.updater.failed()
        }
    }
}

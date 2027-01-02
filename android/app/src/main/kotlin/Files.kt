// A file that comes while Shlorp is closed gets a notification: it is not on the clipboard, so
// nothing else would tell. Without a sound, because every file you copy on a computer comes here.
package app.shlorp

import android.app.Activity
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.graphics.drawable.Icon
import android.os.Bundle
import android.text.format.Formatter

class Files(private val app: App) {
    private val all = app.getSystemService(NotificationManager::class.java)

    private fun channel() =
        all.createNotificationChannel(
            NotificationChannel("files", "Files", NotificationManager.IMPORTANCE_DEFAULT).apply {
                setSound(null, null)
            },
        )

    private fun act(name: String, run: PendingIntent) =
        Notification.Action.Builder(null as Icon?, name, run).build()

    private fun tap(to: Class<*>, clip: Clip) =
        PendingIntent.getBroadcast(
            app,
            clip.id.hashCode(), // the extra alone would not keep two apart
            Intent(app, to).putExtra("clip", clip.id),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )

    /** Something huge is on its way, and Shlorp is closed. */
    fun moving(clip: Clip) {
        val p = clip.moving ?: return
        channel()
        all.notify(
            clip.id,
            FILE,
            Notification.Builder(app, "files")
                .setSmallIcon(R.drawable.ic_file)
                .setContentTitle(clip.title)
                .setContentText(far(app, p))
                .setProgress(1000, (p.part * 1000).toInt(), p.waits)
                .setOnlyAlertOnce(true)
                .setOngoing(true)
                .addAction(act("Stop", tap(StopFile::class.java, clip)))
                .build(),
        )
    }

    fun tell(clip: Clip) {
        channel()
        fun go(to: Class<*>) =
            Intent(app, to)
                .putExtra("clip", clip.id)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_MULTIPLE_TASK)
        val flags = PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        // several files cannot be opened at once, so then it only shows them
        val show = Intent(app, Main::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        val open =
            PendingIntent.getActivity(
                app,
                clip.id.hashCode(),
                if (clip.several) show else go(OpenFile::class.java),
                flags,
            )
        val size = Formatter.formatShortFileSize(app, clip.size.toLong())
        all.notify(
            clip.id,
            FILE,
            Notification.Builder(app, "files")
                .setSmallIcon(R.drawable.ic_file)
                .setContentTitle(clip.title)
                .setContentText(
                    if (clip.huge == null) "From ${clip.from}, $size" else "Saved in Downloads",
                )
                .setAutoCancel(true)
                .setContentIntent(open)
                .apply {
                    if (clip.huge != null || !clip.several) addAction(act("Open", open))
                    if (clip.huge == null)
                        addAction(
                            act(
                                if (clip.several) "Save all" else "Save",
                                tap(SaveFile::class.java, clip),
                            ),
                        )
                }
                .build(),
        )
    }

    fun done(clip: Clip) = all.cancel(clip.id, FILE)

    /** Shlorp is on the screen, and shows them all. */
    fun done() =
        all.activeNotifications.filter { it.id == FILE }.forEach { all.cancel(it.tag, FILE) }

    private companion object {
        const val FILE = 3
    }
}

/** The file of a notification, while it is still in the list. */
private fun Context.fileOf(i: Intent) =
    model.clips
        .firstOrNull { it.id == i.getStringExtra("clip") }
        .also { if (it == null) model.say("This file is not here any more") }

/** Nothing to see: it only gives the file to the app that opens it. */
class OpenFile : Activity() {
    override fun onCreate(saved: Bundle?) {
        super.onCreate(saved)
        model.whenLoaded {
            fileOf(intent)?.let(model::open)
            finish()
        }
    }
}

class SaveFile : BroadcastReceiver() {
    override fun onReceive(c: Context, i: Intent) {
        c.model.whenLoaded { c.fileOf(i)?.let(c.model::save) }
    }
}

class StopFile : BroadcastReceiver() {
    override fun onReceive(c: Context, i: Intent) {
        c.model.whenLoaded { c.fileOf(i)?.let(c.model.link.carry::stop) }
    }
}

/** "1.2 of 4.2 GB · 12 s left" */
fun far(c: Context, p: Progress): String {
    val total = Formatter.formatShortFileSize(c, p.total)
    val unit = total.substringAfterLast(' ', "")
    val done = Formatter.formatShortFileSize(c, p.done)
    val parts = "${if (done.endsWith(" $unit")) done.substringBeforeLast(' ') else done} of $total"
    val s = p.left
    return parts +
        when {
            p.waits -> " · waiting"
            s == null -> ""
            s < 60 -> " · ${s + 1} s left"
            s < 3600 -> " · ${(s + 59) / 60} min left"
            else -> " · ${s / 3600} h ${s % 3600 / 60} min left"
        }
}

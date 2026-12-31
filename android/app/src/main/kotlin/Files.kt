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

    fun tell(clip: Clip) {
        all.createNotificationChannel(
            NotificationChannel("files", "Files", NotificationManager.IMPORTANCE_DEFAULT).apply {
                setSound(null, null)
            },
        )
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
                FILE,
                if (clip.several) show else go(OpenFile::class.java),
                flags,
            )
        val save = PendingIntent.getBroadcast(app, FILE, go(SaveFile::class.java), flags)
        fun act(name: String, run: PendingIntent) =
            Notification.Action.Builder(null as Icon?, name, run).build()
        val size = Formatter.formatShortFileSize(app, clip.size.toLong())
        all.notify(
            FILE,
            Notification.Builder(app, "files")
                .setSmallIcon(R.drawable.ic_file)
                .setContentTitle(clip.title)
                .setContentText("From ${clip.from}, $size")
                .setAutoCancel(true)
                .setContentIntent(open)
                .apply { if (!clip.several) addAction(act("Open", open)) }
                .addAction(act(if (clip.several) "Save all" else "Save", save))
                .build(),
        )
    }

    fun done() = all.cancel(FILE)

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
        fileOf(intent)?.let(model::open)
        finish()
    }
}

class SaveFile : BroadcastReceiver() {
    override fun onReceive(c: Context, i: Intent) {
        c.fileOf(i)?.let(c.model::save)
    }
}

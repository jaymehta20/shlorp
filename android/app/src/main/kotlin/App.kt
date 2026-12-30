package app.shlorp

import android.app.Application
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.ServiceInfo
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob

class App : Application() {
    val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    lateinit var model: Model

    override fun onCreate() {
        super.onCreate()
        model = Model(this)
        model.codes.start()
    }
}

val Context.model
    get() = (applicationContext as App).model

/**
 * Keeps the connection alive while Shlorp is not on screen. Does nothing itself: Link does the
 * work.
 */
class Stay : Service() {
    private val screen =
        object : BroadcastReceiver() {
            override fun onReceive(c: Context, i: Intent) {
                if (i.action == Intent.ACTION_SCREEN_OFF) return model.link.sleep()
                model.link.check()
                model.codes.listen()
            }
        }

    override fun onCreate() {
        super.onCreate()
        getSystemService(NotificationManager::class.java)
            .createNotificationChannel(
                NotificationChannel(
                    "stay",
                    "Staying connected",
                    NotificationManager.IMPORTANCE_MIN,
                ),
            )
        val open =
            PendingIntent.getActivity(
                this,
                0,
                Intent(this, Main::class.java),
                PendingIntent.FLAG_IMMUTABLE,
            )
        startForeground(
            1,
            Notification.Builder(this, "stay")
                .setSmallIcon(R.drawable.ic_laptop)
                .setContentTitle("Ready for copies from your devices")
                .setContentIntent(open)
                .build(),
            ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE,
        )
        registerReceiver(
            screen,
            IntentFilter(Intent.ACTION_SCREEN_ON).apply { addAction(Intent.ACTION_SCREEN_OFF) },
        )
    }

    override fun onStartCommand(i: Intent?, flags: Int, id: Int) = START_STICKY

    override fun onDestroy() {
        unregisterReceiver(screen)
        super.onDestroy()
    }

    override fun onBind(i: Intent?) = null

    companion object {
        fun start(c: Context) {
            if (c.model.link.devices.isNotEmpty())
                runCatching {
                    c.startForegroundService(Intent(c, Stay::class.java))
                } // Android can refuse from the background; opening the app starts it
        }

        fun stop(c: Context) {
            c.stopService(Intent(c, Stay::class.java))
        }
    }
}

/** After a restart of the phone or an update of the app. */
class Wake : BroadcastReceiver() {
    override fun onReceive(c: Context, i: Intent) = Stay.start(c)
}

package edu.msuiit.babymon

import android.Manifest
import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.content.ContextCompat

/** Notification channels (APP-2): a high-priority "Cry alert" channel, environment/device, and the service. */
object Notifier {
    const val CH_CRY = "cry_alerts"
    const val CH_ENV = "env_alerts"
    const val CH_SERVICE = "monitor_service"
    const val SERVICE_ID = 1

    fun createChannels(ctx: Context) {
        val nm = ctx.getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel(CH_CRY, "Cry alert", NotificationManager.IMPORTANCE_HIGH).apply {
            description = "Possible baby crying detected by the monitor"
            enableVibration(true)
            vibrationPattern = longArrayOf(0, 600, 300, 600, 300, 600)
        })
        nm.createNotificationChannel(NotificationChannel(CH_ENV, "Environment and device", NotificationManager.IMPORTANCE_DEFAULT).apply {
            description = "Temperature, humidity, tilt, sensor faults and monitor offline"
        })
        nm.createNotificationChannel(NotificationChannel(CH_SERVICE, "Monitoring connection", NotificationManager.IMPORTANCE_LOW).apply {
            description = "Shown while the app keeps a live connection to the server"
        })
    }

    fun canPost(ctx: Context): Boolean = Build.VERSION.SDK_INT < 33 ||
        ContextCompat.checkSelfPermission(ctx, Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED

    private fun openApp(ctx: Context): PendingIntent = PendingIntent.getActivity(
        ctx, 0,
        Intent(ctx, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP),
        PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
    )

    private fun ackAction(ctx: Context, id: Long): PendingIntent = PendingIntent.getBroadcast(
        ctx, id.toInt(),
        Intent(ctx, AckReceiver::class.java).putExtra(AckReceiver.EXTRA_ID, id),
        PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
    )

    @SuppressLint("MissingPermission")
    fun showEvent(ctx: Context, ev: Event, prefix: String = "") {
        if (!canPost(ctx)) return
        val cry = ev.type == "CRY"
        val text = prefix + if (cry) {
            "Possible baby crying detected — ${Fmt.hms(ev.tsMs)}, confidence ${Fmt.num(ev.prob, 2)}"
        } else {
            "${ev.detail.ifEmpty { ev.title }} — ${Fmt.hms(ev.tsMs)}"
        }
        val n = NotificationCompat.Builder(ctx, if (cry) CH_CRY else CH_ENV)
            .setSmallIcon(R.drawable.ic_stat_baby)
            .setContentTitle(if (cry) "Cry alert" else ev.title)
            .setContentText(text)
            .setStyle(NotificationCompat.BigTextStyle().bigText(text))
            .setPriority(if (cry) NotificationCompat.PRIORITY_HIGH else NotificationCompat.PRIORITY_DEFAULT)
            .setCategory(if (cry) NotificationCompat.CATEGORY_ALARM else NotificationCompat.CATEGORY_STATUS)
            .setContentIntent(openApp(ctx))
            .setAutoCancel(true)
            .setWhen(ev.tsMs)
            .setShowWhen(true)
            .addAction(0, "Acknowledge", ackAction(ctx, ev.id))
            .build()
        NotificationManagerCompat.from(ctx).notify(ev.id.toInt(), n)
    }

    fun cancel(ctx: Context, id: Long) = NotificationManagerCompat.from(ctx).cancel(id.toInt())

    fun serviceNotification(ctx: Context, text: String): Notification =
        NotificationCompat.Builder(ctx, CH_SERVICE)
            .setSmallIcon(R.drawable.ic_stat_baby)
            .setContentTitle("Baby monitor is watching")
            .setContentText(text)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setContentIntent(openApp(ctx))
            .build()

    @SuppressLint("MissingPermission")
    fun updateService(ctx: Context, text: String) {
        if (canPost(ctx)) NotificationManagerCompat.from(ctx).notify(SERVICE_ID, serviceNotification(ctx, text))
    }
}

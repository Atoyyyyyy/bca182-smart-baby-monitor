package edu.msuiit.babymon

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent

/** "Acknowledge" button on an alert notification (APP-4). Runs the HTTP call off the main thread. */
class AckReceiver : BroadcastReceiver() {
    companion object {
        const val EXTRA_ID = "event_id"
    }

    override fun onReceive(ctx: Context, intent: Intent) {
        val id = intent.getLongExtra(EXTRA_ID, -1L)
        if (id < 0) return
        val app = ctx.applicationContext
        val pending = goAsync()
        Thread {
            try {
                val ev = Parse.event(Api.from(app).ack(id, "app-notification"))
                Notifier.cancel(app, ev.id)
                Repo.eventsChanged()
            } catch (e: Exception) {
                // Keep the alert visible with the Acknowledge button so the parent can retry.
                Notifier.showEvent(app, Event(id, System.currentTimeMillis(), "ACK_FAILED", "warning",
                    "Acknowledge failed (${e.message}). Tap Acknowledge to retry", null, "app", null, null))
            } finally {
                pending.finish()
            }
        }.start()
    }
}

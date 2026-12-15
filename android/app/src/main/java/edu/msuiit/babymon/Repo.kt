package edu.msuiit.babymon

import android.content.Context
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.withContext
import org.json.JSONObject

/** Process-wide live state shared by the UI and MonitorService. */
object Repo {
    val latest = MutableStateFlow<Latest?>(null)
    val error = MutableStateFlow<String?>(null)          // last refresh error, null = OK
    val lastOkMs = MutableStateFlow(0L)                   // phone time of the last successful refresh
    val live = MutableStateFlow(false)                    // WebSocket connected
    val lastInference = MutableStateFlow<Pair<Double, Long>?>(null)
    val eventsVersion = MutableStateFlow(0)               // bumped when events change: History reloads

    fun loadCache(ctx: Context) {
        if (latest.value != null) return
        val p = Prefs(ctx)
        val js = p.cachedLatest ?: return
        runCatching { latest.value = Parse.latest(JSONObject(js), p.cachedAtMs) }
        lastOkMs.value = p.cachedAtMs
    }

    fun setFromJson(ctx: Context, o: JSONObject) {
        val now = System.currentTimeMillis()
        latest.value = Parse.latest(o, now)
        lastOkMs.value = now
        error.value = null
        Prefs(ctx).apply {
            cachedLatest = o.toString()
            cachedAtMs = now
        }
    }

    /** GET /api/latest off the main thread. Returns true on success. */
    suspend fun refresh(ctx: Context): Boolean = withContext(Dispatchers.IO) {
        try {
            setFromJson(ctx, Api.from(ctx).latest())
            true
        } catch (e: Exception) {
            error.value = e.message ?: e.javaClass.simpleName
            false
        }
    }

    fun eventsChanged() {
        eventsVersion.value = eventsVersion.value + 1
    }

    /** POST /api/events/{id}/ack, then refresh. Returns a message for the UI. */
    suspend fun ack(ctx: Context, id: Long, by: String = "app"): String = withContext(Dispatchers.IO) {
        try {
            Api.from(ctx).ack(id, by)
            Notifier.cancel(ctx, id)
            eventsChanged()
            refresh(ctx)
            "Acknowledged. The monitor's alarm stops too."
        } catch (e: Exception) {
            "Acknowledge failed: ${e.message}"
        }
    }
}

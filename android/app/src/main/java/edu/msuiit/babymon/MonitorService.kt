package edu.msuiit.babymon

import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.util.Log
import androidx.core.content.ContextCompat
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import okhttp3.Request
import okhttp3.Response
import okhttp3.WebSocket
import okhttp3.WebSocketListener
import org.json.JSONObject

/**
 * Foreground service (APP-7): keeps a WebSocket to /ws so alerts arrive while the app is in the background.
 * Reconnects with exponential backoff (1 s -> 30 s) and polls /api/latest every 15 s as a fallback.
 * Every alert it shows is reported back with POST /delivered (app receive time, for end-to-end latency).
 */
class MonitorService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    @Volatile private var ws: WebSocket? = null
    @Volatile private var running = false
    private var backoffMs = 1_000L
    private val shown = HashSet<Long>()

    companion object {
        private const val TAG = "MonitorService"
        private const val RECENT_MS = 3 * 60_000L      // on (re)start, only notify alerts newer than this

        fun start(ctx: Context) {
            if (Prefs(ctx).monitorEnabled) ContextCompat.startForegroundService(ctx, Intent(ctx, MonitorService::class.java))
        }

        fun stop(ctx: Context) {
            ctx.stopService(Intent(ctx, MonitorService::class.java))
        }

        fun restart(ctx: Context) {
            stop(ctx)
            start(ctx)
        }
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val n = Notifier.serviceNotification(this, "Connecting to ${Prefs(this).serverUrl}")
        if (Build.VERSION.SDK_INT >= 34) {
            startForeground(Notifier.SERVICE_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
        } else {
            startForeground(Notifier.SERVICE_ID, n)
        }
        if (!running) {
            running = true
            connect()
            scope.launch { pollLoop() }
        }
        return START_STICKY
    }

    override fun onDestroy() {
        running = false
        ws?.close(1000, "service stopped")
        ws = null
        Repo.live.value = false
        scope.cancel()
        super.onDestroy()
    }

    private fun status(text: String) = Notifier.updateService(this, text)

    private fun connect() {
        if (!running) return
        val api = Api.from(this)
        val req = try {
            Request.Builder().url(api.wsUrl()).build()
        } catch (e: IllegalArgumentException) {
            status("Invalid server URL. Check Settings")
            return
        }
        ws = Api.http.newWebSocket(req, object : WebSocketListener() {
            override fun onOpen(webSocket: WebSocket, response: Response) {
                backoffMs = 1_000L
                Repo.live.value = true
                status("Live: connected to the monitor server")
            }

            override fun onMessage(webSocket: WebSocket, text: String) {
                try {
                    handle(JSONObject(text))
                } catch (e: Exception) {
                    Log.w(TAG, "bad message: ${e.message}")
                }
            }

            override fun onClosing(webSocket: WebSocket, code: Int, reason: String) {
                webSocket.close(1000, null)
            }

            override fun onClosed(webSocket: WebSocket, code: Int, reason: String) {
                if (webSocket === ws) lost(if (code == 4401) "token rejected, check Settings" else "connection closed")
            }

            override fun onFailure(webSocket: WebSocket, t: Throwable, response: Response?) {
                if (webSocket === ws) lost(t.message ?: "network error")
            }
        })
    }

    private fun lost(why: String) {
        Repo.live.value = false
        if (!running) return
        val wait = backoffMs
        backoffMs = (backoffMs * 2).coerceAtMost(30_000L)
        status("Reconnecting in ${wait / 1000} s ($why)")
        scope.launch {
            delay(wait)
            connect()
        }
    }

    private fun handle(o: JSONObject) {
        when (o.optString("type")) {
            "status" -> {
                Repo.setFromJson(this, o.getJSONObject("status"))
                Repo.latest.value?.unacked?.forEach { onAlert(it, fromSnapshot = true) }
            }
            "reading" -> scope.launch { Repo.refresh(this@MonitorService) }
            "event" -> {
                onAlert(Parse.event(o.getJSONObject("event")), fromSnapshot = false)
                Repo.eventsChanged()
                scope.launch { Repo.refresh(this@MonitorService) }
            }
            "ack" -> {
                Notifier.cancel(this, Parse.event(o.getJSONObject("event")).id)
                Repo.eventsChanged()
                scope.launch { Repo.refresh(this@MonitorService) }
            }
            "inference" -> Repo.lastInference.value = o.optDouble("prob") to o.optLong("done_ms")
        }
    }

    /** Show each open alert once. Old alerts found in a snapshot after (re)connecting are not re-announced. */
    private fun onAlert(ev: Event, fromSnapshot: Boolean) {
        if (!ev.isAlert || ev.ackMs != null) return
        val rx = System.currentTimeMillis()
        synchronized(shown) { if (!shown.add(ev.id)) return }
        val serverNow = Repo.latest.value?.let { it.serverTimeMs + (rx - it.fetchedAtMs) } ?: rx
        if (fromSnapshot && serverNow - ev.tsMs > RECENT_MS) return
        Notifier.showEvent(this, ev)
        // Report the receive time on the SERVER clock: phone clocks drift (measured ~0.4-0.9 s behind here).
        // offset = server time - phone time, estimated from the last /api/latest (error ~ half the LAN round trip).
        val offset = Repo.latest.value?.let { it.serverTimeMs - it.fetchedAtMs } ?: 0L
        scope.launch {
            try {
                Api.from(this@MonitorService).delivered(ev.id, rx + offset)
            } catch (e: Exception) {
                Log.w(TAG, "delivered failed: ${e.message}")
            }
        }
    }

    private suspend fun pollLoop() {
        while (scope.isActive && running) {
            delay(15_000)
            if (Repo.refresh(this)) {
                Repo.latest.value?.unacked?.forEach { onAlert(it, fromSnapshot = true) }
                if (!Repo.live.value) status("Polling: live link down, last update ${Fmt.hms(System.currentTimeMillis())}")
            } else {
                status("Can't reach server. Retrying (${Repo.error.value})")
            }
        }
    }
}

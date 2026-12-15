package edu.msuiit.babymon.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import edu.msuiit.babymon.Event
import edu.msuiit.babymon.Fmt
import edu.msuiit.babymon.Latest
import edu.msuiit.babymon.Repo
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

// Defaults that match the firmware/backend config. The live values are shown read-only in Settings.
private const val T_LOW = 20.0
private const val T_HIGH = 28.0
private const val RH_LOW = 30.0
private const val RH_HIGH = 70.0

@Composable
fun DashboardScreen() {
    val ctx = LocalContext.current
    val latest by Repo.latest.collectAsStateWithLifecycle()
    val err by Repo.error.collectAsStateWithLifecycle()
    val lastOk by Repo.lastOkMs.collectAsStateWithLifecycle()
    val live by Repo.live.collectAsStateWithLifecycle()
    val inference by Repo.lastInference.collectAsStateWithLifecycle()
    var now by remember { mutableLongStateOf(System.currentTimeMillis()) }
    var message by remember { mutableStateOf<String?>(null) }
    val scope = rememberCoroutineScope()
    LaunchedEffect(Unit) {
        while (true) {
            delay(1_000)
            now = System.currentTimeMillis()
        }
    }
    val ack: (Long) -> Unit = { id -> scope.launch { message = Repo.ack(ctx, id) } }

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text("Nursery monitor", style = MaterialTheme.typography.headlineSmall, fontWeight = FontWeight.Bold)
        val e = err
        if (e != null) {
            val auth = e.startsWith("HTTP 401") || e.startsWith("HTTP 403")
            Banner(
                when {
                    auth -> "Server reachable, but the API token is missing or wrong. Open Settings, enter the token, tap Save."
                    lastOk > 0 -> "Can't reach server — showing data from ${Fmt.hm(lastOk)} ($e)"
                    else -> "Can't reach server: $e"
                },
                Bad,
            )
        }
        val l = latest
        if (l == null) {
            Text("No data yet. Open Settings, check the server URL and token, then tap Test connection.")
            return@Column
        }
        StatusRow(l, now, live)
        CryCard(l, inference, ack)
        val r = l.reading
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Metric("Temperature", "${Fmt.num(r?.tC)} °C", rangeLabel(r?.tC, T_LOW, T_HIGH), "OK range ${T_LOW.toInt()}–${T_HIGH.toInt()} °C")
            Metric("Humidity", "${Fmt.num(r?.rh, 0)} %", rangeLabel(r?.rh, RH_LOW, RH_HIGH), "OK range ${RH_LOW.toInt()}–${RH_HIGH.toInt()} %")
        }
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Metric("Light", "${Fmt.num(r?.lux, 0)} lux", null, "ambient light")
            Metric("Tilt", "${Fmt.num(r?.tilt, 0)}°", if (r?.moved == true) "MOVED" to Warn else null, "vs. mounted position")
        }
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Metric("Proximity", r?.prox?.toString() ?: "--", null, "0–1023, high = something close")
            Metric("Wi-Fi signal", r?.rssi?.let { "$it dBm" } ?: "--", r?.rssi?.let { if (it < -80) "WEAK" to Warn else null }, "monitor's RW007 link")
        }
        if (l.unacked.isNotEmpty()) {
            Text("Open alerts (${l.unacked.size})", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
            l.unacked.forEach { AlertRow(it, ack) }
        }
        message?.let { Text(it, style = MaterialTheme.typography.bodyMedium) }
        Text(
            "Server: MQTT ${if (l.mqttConnected) "connected" else "DISCONNECTED"} · cry model ${if (l.modelReady) "ready" else "NOT loaded"} · " +
                if (live) "live updates" else "polling",
            style = MaterialTheme.typography.bodySmall, color = Muted,
        )
    }
}

private fun rangeLabel(v: Double?, lo: Double, hi: Double): Pair<String, Color>? = when {
    v == null -> null
    v > hi -> "HIGH" to Warn
    v < lo -> "LOW" to Warn
    else -> "OK" to Good
}

@Composable
private fun StatusRow(l: Latest, now: Long, live: Boolean) {
    val stale = l.isStale(now)
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        when {
            !l.online -> Badge("MONITOR OFFLINE", Bad)
            else -> Badge("ONLINE", Good)
        }
        if (stale) Badge("STALE", Bad)
        if (live) Badge("LIVE", MaterialTheme.colorScheme.primary)
    }
    val age = l.ageMs(now)
    Text(
        "Last update ${Fmt.hms(l.reading?.tsMs?.takeIf { it > 0 } ?: l.lastReadingMs)}" +
            (age?.let { " (${it / 1000} s ago)" } ?: ""),
        style = MaterialTheme.typography.bodyMedium,
        color = if (stale) Bad else MaterialTheme.colorScheme.onBackground,
        fontWeight = if (stale) FontWeight.Bold else FontWeight.Normal,
    )
}

@Composable
private fun CryCard(l: Latest, inference: Pair<Double, Long>?, onAck: (Long) -> Unit) {
    val crying = l.cryState == "crying"
    val (label, color) = when (l.cryState) {
        "crying" -> "CRYING DETECTED" to Bad
        "acknowledged" -> "Cry acknowledged" to Warn
        "possible_cry" -> "Possible cry (confirming)" to Warn
        "quiet" -> "Quiet" to Good
        else -> "No audio yet" to Muted
    }
    Card(
        Modifier.fillMaxWidth(),
        colors = CardDefaults.cardColors(containerColor = color),
    ) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Text("Baby", color = Color.White, style = MaterialTheme.typography.labelLarge)
            Text(label, color = Color.White, style = MaterialTheme.typography.headlineMedium, fontWeight = FontWeight.Bold)
            val p = inference?.first ?: l.cryProb
            Text(
                "Cry probability ${Fmt.num(p, 2)} (alert needs 2 of 3 one-second windows)",
                color = Color.White, style = MaterialTheme.typography.bodyMedium,
            )
            val id = l.cryEventId
            if (crying && id != null) {
                Button(
                    onClick = { onAck(id) },
                    colors = ButtonDefaults.buttonColors(containerColor = Color.White, contentColor = Bad),
                ) { Text("Acknowledge", fontWeight = FontWeight.Bold) }
            }
        }
    }
}

@Composable
private fun RowScope.Metric(title: String, value: String, badge: Pair<String, Color>?, hint: String) {
    Card(Modifier.weight(1f)) {
        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(title, style = MaterialTheme.typography.labelLarge)
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(value, style = MaterialTheme.typography.headlineSmall, fontWeight = FontWeight.Bold)
                if (badge != null) {
                    Spacer(Modifier.width(6.dp))
                    Badge(badge.first, badge.second)
                }
            }
            Text(hint, style = MaterialTheme.typography.bodySmall, color = Muted)
        }
    }
}

@Composable
fun AlertRow(e: Event, onAck: (Long) -> Unit) {
    Card(Modifier.fillMaxWidth()) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Badge(if (e.severity == "alert") "ALERT" else "WARNING", if (e.severity == "alert") Bad else Warn)
                    Spacer(Modifier.width(8.dp))
                    Text(Fmt.hms(e.tsMs), style = MaterialTheme.typography.bodySmall)
                }
                Text(e.title, style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                if (e.detail.isNotEmpty()) Text(e.detail, style = MaterialTheme.typography.bodySmall)
            }
            OutlinedButton(onClick = { onAck(e.id) }) { Text("Ack") }
        }
    }
}

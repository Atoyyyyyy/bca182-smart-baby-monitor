package edu.msuiit.babymon.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import edu.msuiit.babymon.Api
import edu.msuiit.babymon.BuildConfig
import edu.msuiit.babymon.MonitorService
import edu.msuiit.babymon.Prefs
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject

/** APP-5: server URL, token, connection test, read-only thresholds. */
@Composable
fun SettingsScreen() {
    val ctx = LocalContext.current
    val prefs = remember { Prefs(ctx) }
    var url by rememberSaveable { mutableStateOf(prefs.serverUrl) }
    var token by rememberSaveable { mutableStateOf(prefs.token) }
    var showToken by remember { mutableStateOf(false) }
    var monitor by remember { mutableStateOf(prefs.monitorEnabled) }
    var result by remember { mutableStateOf<String?>(null) }
    var thresholds by remember { mutableStateOf<List<Pair<String, String>>>(emptyList()) }
    var reload by remember { mutableStateOf(0) }
    val scope = rememberCoroutineScope()

    LaunchedEffect(reload) {
        thresholds = try {
            formatSettings(withContext(Dispatchers.IO) { Api.from(ctx).settings() })
        } catch (e: Exception) {
            listOf("Thresholds" to "unavailable (${e.message})")
        }
    }

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text("Settings", style = MaterialTheme.typography.headlineSmall, fontWeight = FontWeight.Bold)
        OutlinedTextField(
            value = url, onValueChange = { url = it }, label = { Text("Server URL") }, singleLine = true,
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri), modifier = Modifier.fillMaxWidth(),
        )
        OutlinedTextField(
            value = token, onValueChange = { token = it }, label = { Text("API token") }, singleLine = true,
            visualTransformation = if (showToken) VisualTransformation.None else PasswordVisualTransformation(),
            trailingIcon = { TextButton(onClick = { showToken = !showToken }) { Text(if (showToken) "Hide" else "Show") } },
            modifier = Modifier.fillMaxWidth(),
        )
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Button(onClick = {
                prefs.serverUrl = url
                prefs.token = token
                result = "Saved."
                MonitorService.restart(ctx)
                reload++
            }) { Text("Save") }
            OutlinedButton(onClick = {
                result = "Testing…"
                scope.launch {
                    val r = testConnection(url, token)
                    if (r.startsWith("OK") && (url != prefs.serverUrl || token != prefs.token)) {
                        prefs.serverUrl = url                  // a working configuration is saved automatically
                        prefs.token = token
                        MonitorService.restart(ctx)
                        reload++
                        result = "$r. Saved."
                    } else {
                        result = r
                    }
                }
            }) { Text("Test connection") }
        }
        if (token.isBlank()) Text("Enter the API token (API_TOKEN in backend/.env on the server laptop).", color = Bad)
        result?.let { Text(it, style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.SemiBold) }
        HorizontalDivider()
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text("Background alerts", style = MaterialTheme.typography.titleSmall)
                Text("Keeps a live connection so alerts arrive while the app is closed", style = MaterialTheme.typography.bodySmall)
            }
            Switch(checked = monitor, onCheckedChange = {
                monitor = it
                prefs.monitorEnabled = it
                if (it) MonitorService.start(ctx) else MonitorService.stop(ctx)
            })
        }
        HorizontalDivider()
        Text("Alert thresholds (read-only, from the server)", style = MaterialTheme.typography.titleSmall)
        thresholds.forEach { (k, v) ->
            Row(Modifier.fillMaxWidth()) {
                Text(k, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium)
                Text(v, style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.SemiBold)
            }
        }
        Text("App ${BuildConfig.VERSION_NAME}", style = MaterialTheme.typography.bodySmall, color = Muted)
    }
}

private suspend fun testConnection(url: String, token: String): String = withContext(Dispatchers.IO) {
    try {
        if (token.isBlank()) return@withContext "Failed: the token is empty."
        val api = Api(url, token)
        val t0 = System.currentTimeMillis()
        val h = api.health()
        val rtt = System.currentTimeMillis() - t0
        api.latest()                                    // checks the token
        "OK: server reachable ($rtt ms), token accepted, MQTT " +
            (if (h.optBoolean("mqtt_connected")) "connected" else "DOWN") +
            ", cry model " + (if (h.optBoolean("model_ready")) "ready" else "NOT ready")
    } catch (e: Exception) {
        val m = e.message ?: ""
        if (m.startsWith("HTTP 401") || m.startsWith("HTTP 403")) "Failed: server reachable, but it rejected the token. Check for typos."
        else "Failed: can't reach $url ($m)"
    }
}

private fun formatSettings(s: JSONObject): List<Pair<String, String>> {
    val a = s.optJSONObject("alerts") ?: JSONObject()
    val m = s.optJSONObject("model") ?: JSONObject()
    fun n(k: String) = a.optDouble(k).let { if (it % 1.0 == 0.0) it.toInt().toString() else "%.1f".format(it) }
    return listOf(
        "Temperature OK range" to "${n("temp_low_c")}–${n("temp_high_c")} °C",
        "Humidity OK range" to "${n("rh_low")}–${n("rh_high")} %",
        "Cry threshold" to "%.2f".format(m.optDouble("threshold", a.optDouble("cry_threshold"))),
        "Cry confirmation" to "${n("confirm_k")} of ${n("confirm_n")} windows",
        "Cry repeat cooldown" to "${n("cry_cooldown_s")} s",
        "Offline / stale after" to "${s.optInt("stale_after_s", 30)} s",
        "Cry model" to m.optString("name", "-"),
    )
}

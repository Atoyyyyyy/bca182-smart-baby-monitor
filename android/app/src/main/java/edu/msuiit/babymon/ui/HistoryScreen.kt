@file:OptIn(ExperimentalMaterial3Api::class)

package edu.msuiit.babymon.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Search
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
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
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import edu.msuiit.babymon.Api
import edu.msuiit.babymon.Event
import edu.msuiit.babymon.Fmt
import edu.msuiit.babymon.Parse
import edu.msuiit.babymon.Reading
import edu.msuiit.babymon.Repo
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private val CATEGORIES = listOf("All", "Cry", "Environment", "Device", "Acks")

/** APP-3: chronological events and readings, category filter, text search; tap an event for details + ack (APP-4). */
@Composable
fun HistoryScreen() {
    val ctx = LocalContext.current
    var showReadings by rememberSaveable { mutableStateOf(false) }
    var category by rememberSaveable { mutableStateOf("All") }
    var query by rememberSaveable { mutableStateOf("") }
    var events by remember { mutableStateOf<List<Event>>(emptyList()) }
    var readings by remember { mutableStateOf<List<Reading>>(emptyList()) }
    var error by remember { mutableStateOf<String?>(null) }
    var loading by remember { mutableStateOf(false) }
    var selected by remember { mutableStateOf<Event?>(null) }
    var message by remember { mutableStateOf<String?>(null) }
    val version by Repo.eventsVersion.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()

    LaunchedEffect(query, version, showReadings) {
        delay(300)                                  // debounce typing
        loading = true
        try {
            if (showReadings) {
                readings = withContext(Dispatchers.IO) { Parse.readings(Api.from(ctx).readings(300)) }
            } else {
                events = withContext(Dispatchers.IO) { Parse.events(Api.from(ctx).events(null, query.ifBlank { null }, 300)) }
            }
            error = null
        } catch (e: Exception) {
            error = e.message
        }
        loading = false
    }

    Column(Modifier.fillMaxSize().padding(horizontal = 16.dp)) {
        Spacer(Modifier.padding(top = 12.dp))
        Text("History", style = MaterialTheme.typography.headlineSmall, fontWeight = FontWeight.Bold)
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(selected = !showReadings, onClick = { showReadings = false }, label = { Text("Events") })
            FilterChip(selected = showReadings, onClick = { showReadings = true }, label = { Text("Readings") })
        }
        if (!showReadings) {
            OutlinedTextField(
                value = query, onValueChange = { query = it }, singleLine = true,
                leadingIcon = { Icon(Icons.Filled.Search, contentDescription = null) },
                label = { Text("Search events") }, modifier = Modifier.fillMaxWidth(),
            )
            Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                CATEGORIES.forEach { c -> FilterChip(selected = category == c, onClick = { category = c }, label = { Text(c) }) }
            }
        }
        if (loading) LinearProgressIndicator(Modifier.fillMaxWidth())
        error?.let { Banner("Can't load history: $it", Bad) }
        message?.let { Text(it, style = MaterialTheme.typography.bodyMedium) }
        if (showReadings) {
            LazyColumn(Modifier.fillMaxSize()) {
                item {
                    Text("Time      Temp     RH     Light   Tilt", style = MaterialTheme.typography.labelMedium,
                        modifier = Modifier.padding(vertical = 6.dp))
                }
                items(readings) { r ->
                    Text(
                        "${Fmt.hms(r.tsMs)}  ${Fmt.num(r.tC)} °C  ${Fmt.num(r.rh, 0)} %  ${Fmt.num(r.lux, 0)} lx  ${Fmt.num(r.tilt, 0)}°" +
                            if (r.moved) "  moved" else "",
                        style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(vertical = 4.dp),
                    )
                    HorizontalDivider()
                }
            }
        } else {
            val shown = events.filter { category == "All" || it.category == category }
            LazyColumn(Modifier.fillMaxSize()) {
                if (shown.isEmpty() && !loading) item { Text("No events.", modifier = Modifier.padding(12.dp)) }
                items(shown, key = { it.id }) { e ->
                    Column(Modifier.fillMaxWidth().clickable { selected = e }.padding(vertical = 8.dp)) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            SeverityBadge(e)
                            Spacer(Modifier.width(8.dp))
                            Text(Fmt.full(e.tsMs), style = MaterialTheme.typography.bodySmall)
                            Spacer(Modifier.weight(1f))
                            Text(
                                when {
                                    !e.isAlert -> ""
                                    e.ackMs != null -> "acked"
                                    else -> "OPEN"
                                },
                                style = MaterialTheme.typography.labelMedium,
                                color = if (e.isAlert && e.ackMs == null) Bad else Muted,
                            )
                        }
                        Text(e.title, style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                        if (e.detail.isNotEmpty()) Text(e.detail, style = MaterialTheme.typography.bodySmall)
                    }
                    HorizontalDivider()
                }
            }
        }
    }

    selected?.let { e ->
        AlertDialog(
            onDismissRequest = { selected = null },
            title = { Text(e.title) },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text("Type: ${e.type} (${e.severity})")
                    Text("Time: ${Fmt.full(e.tsMs)}")
                    if (e.detail.isNotEmpty()) Text("Detail: ${e.detail}")
                    e.prob?.let { Text("Confidence: ${Fmt.num(it, 2)}") }
                    Text("Source: ${e.source}")
                    Text(if (e.ackMs != null) "Acknowledged ${Fmt.full(e.ackMs)} by ${e.ackBy ?: "?"}" else if (e.isAlert) "Not acknowledged" else "Information only")
                }
            },
            confirmButton = {
                if (e.isAlert && e.ackMs == null) {
                    TextButton(onClick = {
                        selected = null
                        scope.launch { message = Repo.ack(ctx, e.id) }
                    }) { Text("Acknowledge") }
                }
            },
            dismissButton = { TextButton(onClick = { selected = null }) { Text("Close") } },
        )
    }
}

@Composable
private fun SeverityBadge(e: Event) = when (e.severity) {
    "alert" -> Badge("ALERT", Bad)
    "warning" -> Badge("WARNING", Warn)
    else -> Badge("INFO", Muted)
}

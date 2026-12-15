package edu.msuiit.babymon

import org.json.JSONArray
import org.json.JSONObject
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Data shown by the app. Parsed from the FastAPI JSON with org.json, so no serialization plugin is needed. */

data class Reading(
    val tsMs: Long,
    val rxMs: Long,
    val tC: Double?,
    val rh: Double?,
    val lux: Double?,
    val prox: Int?,
    val tilt: Double?,
    val moved: Boolean,
    val rssi: Int?,
)

data class Event(
    val id: Long,
    val tsMs: Long,
    val type: String,
    val severity: String,
    val detail: String,
    val prob: Double?,
    val source: String,
    val ackMs: Long?,
    val ackBy: String?,
) {
    val isAlert get() = severity == "alert" || severity == "warning"
    val category: String
        get() = when {
            type == "CRY" -> "Cry"
            type.startsWith("TEMP") || type.startsWith("RH") || type == "ENV_CLEAR" -> "Environment"
            type.lowercase() in setOf("ack", "mute") -> "Acks"
            else -> "Device"
        }
    val title: String
        get() = when (type) {
            "CRY" -> "Possible baby crying"
            "TEMP_HIGH" -> "Room too warm"
            "TEMP_LOW" -> "Room too cold"
            "RH_HIGH" -> "Humidity too high"
            "RH_LOW" -> "Humidity too low"
            "DEVICE_TILTED" -> "Monitor tilted / moved"
            "OBSTRUCTED" -> "Sensor obstructed"
            "FAULT_TEMP_SENSOR" -> "Temperature sensor fault"
            "FAULT_LIGHT_SENSOR" -> "Light sensor fault"
            "FAULT_IMU" -> "Motion sensor fault"
            "DEVICE_OFFLINE" -> "Monitor offline"
            "DEVICE_ONLINE" -> "Monitor back online"
            "boot", "BOOT" -> "Monitor started"
            "self_test", "SELF_TEST" -> "Self-test"
            "ack", "ACK" -> "Acknowledged on the monitor"
            "mute", "MUTE" -> "Alarm muted on the monitor"
            "ENV_CLEAR" -> "Environment back to normal"
            else -> type.replace('_', ' ').lowercase().replaceFirstChar { it.uppercase() }
        }
}

data class Latest(
    val serverTimeMs: Long,
    val fetchedAtMs: Long,
    val online: Boolean,
    val stale: Boolean,
    val lastReadingMs: Long?,
    val reading: Reading?,
    val cryState: String,
    val cryProb: Double?,
    val cryEventId: Long?,
    val modelReady: Boolean,
    val unacked: List<Event>,
    val mqttConnected: Boolean,
) {
    /** Age of the newest reading right now, using the server clock (the phone clock may differ). */
    fun ageMs(nowMs: Long = System.currentTimeMillis()): Long? =
        lastReadingMs?.let { (serverTimeMs - it) + (nowMs - fetchedAtMs) }

    fun isStale(nowMs: Long = System.currentTimeMillis()): Boolean = stale || (ageMs(nowMs) ?: Long.MAX_VALUE) > STALE_MS

    companion object {
        const val STALE_MS = 30_000L
    }
}

private fun JSONObject.dbl(k: String): Double? = if (!has(k) || isNull(k)) null else optDouble(k).takeIf { !it.isNaN() }
private fun JSONObject.int(k: String): Int? = if (!has(k) || isNull(k)) null else optInt(k)
private fun JSONObject.lng(k: String): Long? = if (!has(k) || isNull(k)) null else optLong(k)
private fun JSONObject.str(k: String): String = if (!has(k) || isNull(k)) "" else optString(k)

object Parse {
    fun reading(o: JSONObject?): Reading? = o?.let {
        Reading(
            tsMs = it.lng("ts_ms") ?: 0, rxMs = it.lng("rx_ms") ?: 0, tC = it.dbl("t_c"), rh = it.dbl("rh"),
            lux = it.dbl("lux"), prox = it.int("prox"), tilt = it.dbl("tilt"), moved = (it.int("moved") ?: 0) != 0,
            rssi = it.int("rssi"),
        )
    }

    fun event(o: JSONObject): Event = Event(
        id = o.optLong("id"), tsMs = o.lng("ts_ms") ?: 0, type = o.str("type"), severity = o.str("severity"),
        detail = o.str("detail"), prob = o.dbl("prob"), source = o.str("source"), ackMs = o.lng("ack_ms"),
        ackBy = o.str("ack_by").ifEmpty { null },
    )

    fun events(a: JSONArray): List<Event> = (0 until a.length()).map { event(a.getJSONObject(it)) }

    fun readings(a: JSONArray): List<Reading> = (0 until a.length()).mapNotNull { reading(a.getJSONObject(it)) }

    fun latest(o: JSONObject, fetchedAtMs: Long = System.currentTimeMillis()): Latest {
        val cry = o.optJSONObject("cry") ?: JSONObject()
        val backend = o.optJSONObject("backend") ?: JSONObject()
        return Latest(
            serverTimeMs = o.lng("server_time_ms") ?: fetchedAtMs,
            fetchedAtMs = fetchedAtMs,
            online = o.optBoolean("online"),
            stale = o.optBoolean("stale", true),
            lastReadingMs = o.lng("last_reading_ms"),
            reading = reading(o.optJSONObject("reading")),
            cryState = cry.str("state").ifEmpty { "unknown" },
            cryProb = cry.dbl("prob"),
            cryEventId = cry.lng("event_id"),
            modelReady = cry.optBoolean("model_ready"),
            unacked = o.optJSONArray("unacked")?.let { events(it) } ?: emptyList(),
            mqttConnected = backend.optBoolean("mqtt_connected"),
        )
    }
}

object Fmt {
    private val hms = SimpleDateFormat("HH:mm:ss", Locale.US)
    private val hm = SimpleDateFormat("HH:mm", Locale.US)
    private val full = SimpleDateFormat("MMM d, HH:mm:ss", Locale.US)
    fun hms(ms: Long?): String = ms?.let { synchronized(hms) { hms.format(Date(it)) } } ?: "--:--:--"
    fun hm(ms: Long?): String = ms?.let { synchronized(hm) { hm.format(Date(it)) } } ?: "--:--"
    fun full(ms: Long?): String = ms?.let { synchronized(full) { full.format(Date(it)) } } ?: "-"
    fun num(v: Double?, digits: Int = 1): String = v?.let { String.format(Locale.US, "%.${digits}f", it) } ?: "--"
}

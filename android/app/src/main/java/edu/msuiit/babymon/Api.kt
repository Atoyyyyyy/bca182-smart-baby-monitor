package edu.msuiit.babymon

import android.content.Context
import okhttp3.HttpUrl.Companion.toHttpUrl
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import org.json.JSONArray
import org.json.JSONObject
import java.net.URLEncoder
import java.util.concurrent.TimeUnit

class ApiException(message: String, val code: Int = 0) : Exception(message)

/**
 * REST client for the FastAPI backend. All calls are blocking: callers run them on Dispatchers.IO
 * or a worker thread, never on the main thread (APP-6).
 */
class Api(baseUrl: String, private val token: String) {
    private val base = baseUrl.trim().trimEnd('/')

    companion object {
        val http: OkHttpClient = OkHttpClient.Builder()
            .connectTimeout(5, TimeUnit.SECONDS)
            .readTimeout(10, TimeUnit.SECONDS)
            .writeTimeout(10, TimeUnit.SECONDS)
            .pingInterval(20, TimeUnit.SECONDS)       // keeps the WebSocket alive and detects dead links
            .build()
        private val JSON = "application/json".toMediaType()

        fun from(ctx: Context): Api = Prefs(ctx).let { Api(it.serverUrl, it.token) }
    }

    private fun authed(path: String): Request.Builder =
        Request.Builder().url(base + path).header("Authorization", "Bearer $token")

    private fun exec(r: Request): String = try {
        http.newCall(r).execute().use { resp ->
            val body = resp.body?.string() ?: ""
            if (!resp.isSuccessful) {
                val why = when (resp.code) {
                    401, 403 -> "token rejected (check Settings)"
                    404 -> "not found"
                    else -> body.take(120)
                }
                throw ApiException("HTTP ${resp.code}: $why", resp.code)
            }
            body
        }
    } catch (e: ApiException) {
        throw e
    } catch (e: Exception) {
        throw ApiException(e.message ?: e.javaClass.simpleName)
    }

    fun health(): JSONObject = JSONObject(exec(Request.Builder().url("$base/api/health").build()))

    fun latest(): JSONObject = JSONObject(exec(authed("/api/latest").build()))

    fun settings(): JSONObject = JSONObject(exec(authed("/api/settings").build()))

    fun events(type: String? = null, query: String? = null, limit: Int = 300): JSONArray {
        val url = "$base/api/events".toHttpUrl().newBuilder().apply {
            if (!type.isNullOrBlank()) addQueryParameter("type", type)
            if (!query.isNullOrBlank()) addQueryParameter("q", query)
            addQueryParameter("limit", limit.toString())
        }.build()
        return JSONArray(exec(Request.Builder().url(url).header("Authorization", "Bearer $token").build()))
    }

    fun readings(limit: Int = 120): JSONArray = JSONArray(exec(authed("/api/readings?limit=$limit").build()))

    fun ack(id: Long, by: String): JSONObject =
        JSONObject(exec(authed("/api/events/$id/ack").post(JSONObject().put("by", by).toString().toRequestBody(JSON)).build()))

    fun delivered(id: Long, appRxMs: Long) {
        exec(authed("/api/events/$id/delivered").post(JSONObject().put("app_rx_ms", appRxMs).toString().toRequestBody(JSON)).build())
    }

    fun wsUrl(): String = base.replaceFirst(Regex("^http"), "ws") + "/ws?token=" + URLEncoder.encode(token, "UTF-8")
}

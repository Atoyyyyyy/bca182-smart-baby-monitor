package edu.msuiit.babymon

import android.content.Context

/** Settings + the last good /api/latest response (shown when the server can't be reached). */
class Prefs(ctx: Context) {
    private val sp = ctx.applicationContext.getSharedPreferences("babymon", Context.MODE_PRIVATE)

    var serverUrl: String
        get() = sp.getString("url", null) ?: BuildConfig.DEFAULT_URL
        set(v) = sp.edit().putString("url", v.trim().trimEnd('/')).apply()

    var token: String
        get() = sp.getString("token", "") ?: ""
        set(v) = sp.edit().putString("token", v.trim()).apply()

    var monitorEnabled: Boolean
        get() = sp.getBoolean("monitor", true)
        set(v) = sp.edit().putBoolean("monitor", v).apply()

    var cachedLatest: String?
        get() = sp.getString("latest_json", null)
        set(v) = sp.edit().putString("latest_json", v).apply()

    var cachedAtMs: Long
        get() = sp.getLong("latest_at", 0L)
        set(v) = sp.edit().putLong("latest_at", v).apply()
}

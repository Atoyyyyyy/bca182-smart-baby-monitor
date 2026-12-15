package edu.msuiit.babymon

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.List
import androidx.compose.material.icons.filled.Home
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.Icon
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import edu.msuiit.babymon.ui.AboutScreen
import edu.msuiit.babymon.ui.BabyTheme
import edu.msuiit.babymon.ui.DashboardScreen
import edu.msuiit.babymon.ui.HistoryScreen
import edu.msuiit.babymon.ui.SettingsScreen
import kotlinx.coroutines.delay

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        applySetupExtras(intent)
        Repo.loadCache(this)
        setContent { BabyTheme { AppRoot() } }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        applySetupExtras(intent)
    }

    /**
     * Debug builds only: set the server and token over USB without typing a long token on the phone:
     *   adb shell am start -n edu.msuiit.babymon/.MainActivity --es url http://192.168.1.6:8088 --es token <API_TOKEN>
     */
    private fun applySetupExtras(i: Intent?) {
        if (!BuildConfig.DEBUG || i == null) return
        val p = Prefs(this)
        i.getStringExtra("url")?.let { p.serverUrl = it }
        i.getStringExtra("token")?.let {
            p.token = it
            MonitorService.restart(this)
        }
    }
}

@Composable
private fun AppRoot() {
    val ctx = LocalContext.current
    var tab by rememberSaveable { mutableIntStateOf(0) }

    val notifPermission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {
        MonitorService.start(ctx)
    }
    LaunchedEffect(Unit) {
        if (Build.VERSION.SDK_INT >= 33 &&
            ContextCompat.checkSelfPermission(ctx, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
        ) {
            notifPermission.launch(Manifest.permission.POST_NOTIFICATIONS)
        } else {
            MonitorService.start(ctx)
        }
    }

    // While the app is visible: refresh every 5 s, backing off to 30 s while the server is unreachable (APP-6).
    val owner = LocalLifecycleOwner.current
    LaunchedEffect(owner) {
        owner.repeatOnLifecycle(Lifecycle.State.STARTED) {
            var wait = 5_000L
            while (true) {
                wait = if (Repo.refresh(ctx)) 5_000L else (wait * 2).coerceAtMost(30_000L)
                delay(wait)
            }
        }
    }

    val tabs = listOf(
        "Monitor" to Icons.Filled.Home,
        "History" to Icons.AutoMirrored.Filled.List,
        "Settings" to Icons.Filled.Settings,
        "About" to Icons.Filled.Info,
    )
    Scaffold(
        bottomBar = {
            NavigationBar {
                tabs.forEachIndexed { i, (label, icon) ->
                    NavigationBarItem(
                        selected = tab == i,
                        onClick = { tab = i },
                        icon = { Icon(icon, contentDescription = label) },
                        label = { Text(label) },
                    )
                }
            }
        },
    ) { pad ->
        Box(Modifier.padding(pad)) {
            when (tab) {
                0 -> DashboardScreen()
                1 -> HistoryScreen()
                2 -> SettingsScreen()
                else -> AboutScreen()
            }
        }
    }
}

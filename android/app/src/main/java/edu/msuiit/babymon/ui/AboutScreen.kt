package edu.msuiit.babymon.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp

/** APP-8: disclaimer, privacy note, team. */
@Composable
fun AboutScreen() {
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text("About", style = MaterialTheme.typography.headlineSmall, fontWeight = FontWeight.Bold)
        Banner(
            "Educational prototype. This is NOT a medical device or a certified safety monitor. Never rely on it " +
                "instead of direct supervision of a baby.",
            Bad,
        )
        Text("How it works", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
        Text(
            "An RT-Spark (STM32F407) board in the nursery measures temperature, humidity, light, proximity and tilt, " +
                "and listens with its onboard microphone. It sends 1-second sound windows over Wi-Fi (MQTT) to a server " +
                "on the home network. A machine-learning model on the server estimates whether each window sounds like " +
                "crying. An alert is raised only when 2 of 3 consecutive windows agree. The board also sounds a local " +
                "alarm, which you can acknowledge on the board or in this app.",
        )
        Text("Privacy", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
        Text(
            "Sound is classified in memory and discarded right away. No audio is stored, only the cry probability. " +
                "Quiet windows are not sent by the board at all. Everything stays on the local network.",
        )
        Text("Limitations", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
        Text(
            "Cry detection can miss cries or react to similar sounds (animals, laughing, some speech). The connection uses " +
                "plain HTTP on the local network. Alerts need the phone on the same Wi-Fi as the server.",
        )
        Text("Team", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
        Text("Renato G. Beroy · Sherie Grace L. Lupoz · Mary Grace V. Soronio\nMSU-IIT, BCA182 Project 1: Smart Baby Monitoring System")
    }
}

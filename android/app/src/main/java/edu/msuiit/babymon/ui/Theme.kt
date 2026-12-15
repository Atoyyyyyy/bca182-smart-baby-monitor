package edu.msuiit.babymon.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp

// Status colours are always paired with a text label (APP-8: never colour alone). White text on all three passes WCAG AA.
val Good = Color(0xFF2E7D32)
val Warn = Color(0xFFA65E00)
val Bad = Color(0xFFC62828)
val Muted = Color(0xFF616161)

@Composable
fun BabyTheme(content: @Composable () -> Unit) {
    val scheme = if (isSystemInDarkTheme()) {
        darkColorScheme(primary = Color(0xFF9CC3E8), secondary = Color(0xFFB7C8DA))
    } else {
        lightColorScheme(primary = Color(0xFF1F4E79), secondary = Color(0xFF4A6A8A))
    }
    MaterialTheme(colorScheme = scheme, content = content)
}

/** A coloured pill with a text label, e.g. ONLINE / STALE / HIGH. */
@Composable
fun Badge(text: String, color: Color, modifier: Modifier = Modifier) {
    Box(modifier.background(color, RoundedCornerShape(50)).padding(horizontal = 10.dp, vertical = 3.dp)) {
        Text(text, color = Color.White, style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.Bold)
    }
}

@Composable
fun Banner(text: String, color: Color) {
    Box(Modifier.fillMaxWidth().background(color, RoundedCornerShape(10.dp)).padding(12.dp)) {
        Text(text, color = Color.White, style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.SemiBold)
    }
}

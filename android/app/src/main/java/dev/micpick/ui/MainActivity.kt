package dev.micpick.ui

import android.os.Bundle
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.appcompat.app.AppCompatActivity
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

class MainActivity : AppCompatActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge(SystemBarStyle.dark(android.graphics.Color.TRANSPARENT), SystemBarStyle.dark(android.graphics.Color.TRANSPARENT))
        setContent { MicPickTheme { MicPickRoot() } }
    }
}

/** Colours that mean something; used consistently in both apps. */
object StateColors {
    val Live = Color(0xFFFF5A5F)       // on air
    val Ready = Color(0xFF34C77B)      // connected / OK
    val Busy = Color(0xFFF5B23D)       // connecting / attention
    val Idle = Color(0xFF7A818C)       // nothing happening
}

// Same dark palette as the Windows app. Fixed (not wallpaper-based) so the state colours keep their meaning.
private val Palette = darkColorScheme(
    primary = Color(0xFF4F8CFF),
    onPrimary = Color.White,
    primaryContainer = Color(0xFF1D3A6B),
    onPrimaryContainer = Color(0xFFDCE6FF),
    secondaryContainer = Color(0xFF2A3550),
    onSecondaryContainer = Color(0xFFECEEF1),
    tertiary = Color(0xFFF5B23D),
    tertiaryContainer = Color(0xFF2B2616),
    onTertiaryContainer = Color(0xFFFFE3AE),
    background = Color(0xFF0F1115),
    onBackground = Color(0xFFECEEF1),
    surface = Color(0xFF0F1115),
    onSurface = Color(0xFFECEEF1),
    surfaceVariant = Color(0xFF21252D),
    onSurfaceVariant = Color(0xFF9097A3),
    surfaceContainerLowest = Color(0xFF0F1115),
    surfaceContainerLow = Color(0xFF15181D),
    surfaceContainer = Color(0xFF181B21),
    surfaceContainerHigh = Color(0xFF1C2027),
    surfaceContainerHighest = Color(0xFF181B21),
    outline = Color(0xFF2F343E),
    outlineVariant = Color(0xFF262A33),
    error = Color(0xFFFF5A5F),
    errorContainer = Color(0xFF3A1A1C),
    onErrorContainer = Color(0xFFFFDAD8),
)

@Composable
fun MicPickTheme(content: @Composable () -> Unit) {
    MaterialTheme(colorScheme = Palette, content = content)
}

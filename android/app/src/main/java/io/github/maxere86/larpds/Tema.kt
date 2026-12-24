package io.github.maxere86.larpds

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

private val Oscuro = darkColorScheme(
    primary = Color(0xFFC5BAFF), onPrimary = Color(0xFF2A1C78),
    primaryContainer = Color(0xFF42349A), onPrimaryContainer = Color(0xFFE6DFFF),
    secondaryContainer = Color(0xFF3B3654), onSecondaryContainer = Color(0xFFE5DFF9),
    background = Color(0xFF121218), onBackground = Color(0xFFE5E2EA),
    surface = Color(0xFF121218), onSurface = Color(0xFFE5E2EA),
    surfaceVariant = Color(0xFF2A2933), onSurfaceVariant = Color(0xFFC7C4D2),
    surfaceContainerLowest = Color(0xFF0D0D12), surfaceContainerLow = Color(0xFF1A1A21),
    surfaceContainer = Color(0xFF1E1E26), surfaceContainerHigh = Color(0xFF282831), surfaceContainerHighest = Color(0xFF33333D),
)
private val Claro = lightColorScheme(
    primary = Color(0xFF5B46C9), onPrimary = Color.White,
    primaryContainer = Color(0xFFE6DFFF), onPrimaryContainer = Color(0xFF1A0A63),
    secondaryContainer = Color(0xFFE4DFF7), onSecondaryContainer = Color(0xFF1C1931),
    background = Color(0xFFFCFAFF), onBackground = Color(0xFF1C1B21),
    surface = Color(0xFFFCFAFF), onSurface = Color(0xFF1C1B21),
    surfaceVariant = Color(0xFFE6E2EE), onSurfaceVariant = Color(0xFF494553),
    surfaceContainerLowest = Color.White, surfaceContainerLow = Color(0xFFF6F3FA),
    surfaceContainer = Color(0xFFF1EEF6), surfaceContainerHigh = Color(0xFFEBE8F1), surfaceContainerHighest = Color(0xFFE5E2EB),
)

@Composable
fun Tema(oscuro: Boolean = isSystemInDarkTheme(), contenido: @Composable () -> Unit) =
    MaterialTheme(colorScheme = if (oscuro) Oscuro else Claro, content = contenido)

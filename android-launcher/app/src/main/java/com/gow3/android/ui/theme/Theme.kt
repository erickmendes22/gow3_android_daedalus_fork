package com.gow3.android.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import com.gow3.android.ui.components.LauncherColors

// Fixed Daedalus palette for all Compose controls, menus and dialogs.
// Device wallpaper/light mode must never reintroduce stock Material purple.
private val DaedalusColors = darkColorScheme(
    primary = Color(0xFFD8B27C),
    onPrimary = Color(0xFF271017),
    primaryContainer = Color(0xFF8C1C2D),
    onPrimaryContainer = Color(0xFFFFE9D5),
    secondary = Color(0xFFE29C78),
    onSecondary = Color(0xFF321016),
    secondaryContainer = Color(0xFF4C2129),
    onSecondaryContainer = LauncherColors.textPrimary,
    tertiary = Color(0xFFD5B789),
    background = LauncherColors.backgroundBottom,
    onBackground = LauncherColors.textPrimary,
    surface = Color(0xFF25131A),
    onSurface = LauncherColors.textPrimary,
    surfaceVariant = Color(0xFF3C252B),
    onSurfaceVariant = Color(0xFFCCBEB7),
    outline = Color(0xFF836557),
    outlineVariant = Color(0xFF5C4140),
    error = Color(0xFFFF918A),
    onError = Color(0xFF410008),
    inverseSurface = Color(0xFFE8DFC9),
    inverseOnSurface = Color(0xFF26141B),
    inversePrimary = Color(0xFF971B2B)
)

@Suppress("UNUSED_PARAMETER")
@Composable
fun Gow3LauncherTheme(
    darkTheme: Boolean = true,
    dynamicColor: Boolean = false,
    content: @Composable () -> Unit
) {
    MaterialTheme(colorScheme = DaedalusColors, typography = Typography, content = content)
}

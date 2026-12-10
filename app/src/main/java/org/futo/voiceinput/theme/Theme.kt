package org.futo.voiceinput.theme

import android.app.Activity
import android.content.Context
import android.os.Build
import android.view.WindowManager
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalContext
import org.futo.voiceinput.settings.THEME_KEY
import org.futo.voiceinput.settings.getSetting
import org.futo.voiceinput.settings.useDataStoreValueNullable
import org.futo.voiceinput.theme.presets.VoiceInputTheme

val DarkColorScheme = darkColorScheme(
    primary=Color(0xFF7EAEF2),
    onPrimary=Color(0xFF0E2545),
    primaryContainer=Color(0xFF13325E),
    onPrimaryContainer=Color(0xFFDEEDFC),
    secondary=Color(0xFFC5E0FC),
    onSecondary=Color(0xFF374D6E),
    secondaryContainer=Color(0xFF1B2738),
    onSecondaryContainer=Color(0xFF97B0C9),
    tertiary=Color(0xFFF2CB7D),
    onTertiary=Color(0xFF402D08),
    tertiaryContainer=Color(0xFF735825),
    onTertiaryContainer=Color(0xFFFFF0D1),
    error=Color(0xFFFF8C80),
    onError=Color(0xFF4D2B2B),
    errorContainer=Color(0xFF803B3B),
    onErrorContainer=Color(0xFFFFDFDB),
    outline=Color(0xFF9198A1),
    outlineVariant=Color(0xFF1F2833),
    surface=Color(0xFF0F172A),
    onSurface=Color(0xFFF8FAFC),
    onSurfaceVariant=Color(0xFFB4BABF),
    surfaceContainerHighest=Color(0xFF252E42),
    // Fork 1.12.0: was unset -> Material's baseline (purple-black) behind the slate surface
    background=Color(0xFF0F172A),
    onBackground=Color(0xFFF8FAFC),
).withThemeSurfaces(dark = true).copy(surfaceContainerHighest = Color(0xFF252E42))

fun applyWindowColors(context: Context, backgroundColor: Color) {
    val window = (context as? Activity)?.window ?: return

    val color = backgroundColor.toArgb()

    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
        window.isNavigationBarContrastEnforced = false
    }

    window.statusBarColor = color
    window.navigationBarColor = color

    window.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND)
}

@Composable
fun StatusBarColorSetter() {
    val backgroundColor = MaterialTheme.colorScheme.background
    val context = LocalContext.current
    LaunchedEffect(backgroundColor) {
        applyWindowColors(context, backgroundColor)
    }
}

@Composable
fun UixThemeWrapper(colorScheme: ColorScheme, content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = colorScheme,
        content = content,
    )
}

@Composable
fun UixThemeAuto(useSafeDrawingPadding: Boolean = true, content: @Composable () -> Unit) {
    val context = LocalContext.current

    val initialSetting = remember { context.getSetting(THEME_KEY.key, THEME_KEY.default) }

    val initialThemeOption = remember {
        ThemeOptions[initialSetting].ensureAvailable(context)
    }
    val themeIdx = useDataStoreValueNullable(THEME_KEY.key, THEME_KEY.default)

    val theme: ThemeOption = themeIdx?.let { ThemeOptions[it].ensureAvailable(context) }
        ?: initialThemeOption
        ?: VoiceInputTheme

    val colors = remember(theme.key) { theme.obtainColors(context) }

    UixThemeWrapper(colorScheme = colors, {
        StatusBarColorSetter()
        Box(if(useSafeDrawingPadding) {
            Modifier.background(colors.background).safeDrawingPadding()
        } else {
            Modifier
        }) {
            content()
        }
    })
}
/**
 * Fork 1.12.0 (theme bug, also in upstream): Material 3 1.2 added the surface-container colours (surfaceContainer,
 * …Low/High/Highest, surfaceBright/Dim). Schemes built with darkColorScheme()/lightColorScheme() that do not set them
 * get Material's *baseline purple-grey* values - so cards, tips and dialogs of "AMOLED Dark Purple", "Voice Input",
 * "Classic Material Dark/Light" were drawn in colours that are not part of the theme (grey-purple boxes on black).
 * This derives all of them from the theme's own surface/background, as Material's tonal steps do.
 */
fun ColorScheme.withThemeSurfaces(dark: Boolean): ColorScheme {
    // tint = the theme's text colour, slightly coloured by its primary colour
    val tint = androidx.compose.ui.graphics.lerp(onSurface, primary, 0.25f)
    fun over(alpha: Float) = androidx.compose.ui.graphics.lerp(surface, tint, alpha)
    return if (dark) copy(
        surfaceContainerLowest = androidx.compose.ui.graphics.lerp(surface, Color.Black, 0.4f),
        surfaceContainerLow = over(0.04f),
        surfaceContainer = over(0.07f),
        surfaceContainerHigh = over(0.11f),
        surfaceContainerHighest = over(0.15f),
        surfaceBright = over(0.19f),
        surfaceDim = surface,
        surfaceVariant = over(0.15f),
    ) else copy(
        surfaceContainerLowest = androidx.compose.ui.graphics.lerp(surface, Color.White, 0.6f),
        surfaceContainerLow = over(0.025f),
        surfaceContainer = over(0.045f),
        surfaceContainerHigh = over(0.07f),
        surfaceContainerHighest = over(0.095f),
        surfaceBright = androidx.compose.ui.graphics.lerp(surface, Color.White, 0.5f),
        surfaceDim = over(0.12f),
        surfaceVariant = over(0.095f),
    )
}

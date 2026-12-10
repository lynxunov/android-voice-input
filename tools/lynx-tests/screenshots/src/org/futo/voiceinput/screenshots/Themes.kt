package org.futo.voiceinput.screenshots

import androidx.compose.material3.ColorScheme
import androidx.compose.ui.platform.LocalContext
import androidx.compose.runtime.Composable
import org.futo.voiceinput.theme.ThemeOptions

// Every non-dynamic theme (dynamic ones need a device wallpaper).
val THEMES = listOf("VoiceInputTheme", "AMOLEDDarkPurple", "ClassicMaterialDark", "ClassicMaterialLight", "DevThemeYellow")

@Composable
fun themeColors(key: String): ColorScheme = ThemeOptions[key]!!.obtainColors(LocalContext.current)

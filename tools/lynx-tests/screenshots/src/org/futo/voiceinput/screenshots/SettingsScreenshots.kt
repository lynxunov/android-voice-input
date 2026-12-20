package org.futo.voiceinput.screenshots

import androidx.compose.foundation.layout.Box
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.compose.foundation.layout.fillMaxSize
import androidx.lifecycle.ViewModelStore
import androidx.lifecycle.ViewModelStoreOwner
import androidx.lifecycle.viewmodel.compose.LocalViewModelStoreOwner
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import org.futo.voiceinput.models.ModelPickerScreen
import org.futo.voiceinput.settings.pages.AdvancedScreen
import org.futo.voiceinput.settings.pages.DictionaryScreen
import org.futo.voiceinput.settings.pages.HomeScreen
import org.futo.voiceinput.settings.pages.InputScreen
import org.futo.voiceinput.settings.pages.LanguagesScreen
import org.futo.voiceinput.settings.pages.ModelsScreen
import org.futo.voiceinput.settings.pages.ThemeScreen
import org.futo.voiceinput.theme.UixThemeWrapper
import org.junit.Rule
import androidx.compose.foundation.layout.wrapContentHeight
import androidx.compose.ui.Alignment
import org.futo.voiceinput.models.FileCopiesPrompt
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.ui.unit.dp
import org.futo.voiceinput.settings.ScreenTitle
import org.futo.voiceinput.settings.pages.DictEditState
import org.futo.voiceinput.settings.pages.DictionaryEditContent
import org.futo.voiceinput.settings.pages.DictionaryList
import org.futo.voiceinput.shared.whisper.DictKind
import org.futo.voiceinput.shared.whisper.DictionaryEntry
import org.futo.voiceinput.theme.ThemeOptions
import org.futo.voiceinput.theme.selector.ThemePreview
import org.junit.Test

/** Settings screens as they are shown (long screens are rendered at full height). */
class SettingsScreenshots {
    @get:Rule
    val paparazzi = Paparazzi(
        // a tall phone instead of V_SCROLL (scrolling columns may not be measured with unbounded height)
        deviceConfig = DeviceConfig.PIXEL_6.copy(screenHeight = 7000),
        maxPercentDifference = 0.1,
        useDeviceResolution = true,   // no 1000 px thumbnail scaling: check at real pixels
    )

    @org.junit.Before fun seedSettings() = ShotSettings.seed(paparazzi.context)

    private val owner = object : ViewModelStoreOwner { override val viewModelStore = ViewModelStore() }
    private val registryOwner = object : androidx.activity.result.ActivityResultRegistryOwner {
        override val activityResultRegistry = object : androidx.activity.result.ActivityResultRegistry() {
            override fun <I, O> onLaunch(requestCode: Int, contract: androidx.activity.result.contract.ActivityResultContract<I, O>, input: I, options: androidx.core.app.ActivityOptionsCompat?) {}
        }
    }

    private fun shot(name: String, theme: String = "VoiceInputTheme", content: @Composable () -> Unit) =
        paparazzi.snapshot(name = "$name-$theme") {
            CompositionLocalProvider(
                LocalViewModelStoreOwner provides owner,
                androidx.activity.compose.LocalActivityResultRegistryOwner provides registryOwner,
            ) {
                UixThemeWrapper(themeColors(theme)) {
                    Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) { content() }
                }
            }
        }

    @Test fun home() { for (t in listOf("VoiceInputTheme", "AMOLEDDarkPurple", "ClassicMaterialLight")) shot("home", t) { HomeScreen() } }
    @Test fun advanced() = shot("advanced") { AdvancedScreen() }
    @Test fun input() = shot("input") { InputScreen() }
    @Test fun languages() = shot("languages") { LanguagesScreen() }
    @Test fun models() { for (t in listOf("VoiceInputTheme", "AMOLEDDarkPurple", "ClassicMaterialLight")) shot("models", t) { ModelsScreen() } }
    @Test fun advancedLight() = shot("advanced", "ClassicMaterialLight") { AdvancedScreen() }
    @Test fun dictionary() = shot("dictionary") { DictionaryScreen() }
    @Test fun themes() = shot("themes") { ThemeScreen() }

    private val sample = listOf(
        DictionaryEntry(DictKind.WORD, mapOf(DictionaryEntry.ALL to "Siobhán Ní Bhriain"),
            heardAs = listOf("Shavon Iberian", "Shivaun Neebrian"), heardAsLang = mapOf("de" to listOf("Schiwon Nibrian"))),
        DictionaryEntry(DictKind.WORD, mapOf("de" to "Venlafaxin", "en" to "venlafaxine")),
        DictionaryEntry(DictKind.WORD, mapOf(DictionaryEntry.ALL to "LeanType"), excluded = setOf("de")),
        DictionaryEntry(DictKind.BLOCK, mapOf(DictionaryEntry.ALL to "Subtitles by the Amara.org community")),
    )

    @Test fun dictionaryEntries() {
        for (t in listOf("VoiceInputTheme", "ClassicMaterialLight")) shot("dictionary-entries", t) {
            Column { ScreenTitle("Dictionary", showBack = true); DictionaryList(sample, {}, {}) }
        }
    }

    @Test fun dictionaryEdit() {
        for (t in listOf("VoiceInputTheme", "ClassicMaterialLight", "AMOLEDDarkPurple")) shot("dictionary-edit", t) {
            // the AlertDialog window itself cannot be captured; its body is drawn on the dialog's colour
            Box { Surface(color = MaterialTheme.colorScheme.surfaceContainerHigh, shape = RoundedCornerShape(28.dp),
                modifier = Modifier.padding(24.dp).wrapContentHeight(Alignment.Top)) {
                Column(Modifier.padding(24.dp)) {
                    Text("Edit entry", style = MaterialTheme.typography.headlineSmall, modifier = Modifier.padding(bottom = 16.dp))
                    DictionaryEditContent(DictEditState(sample[0]), listOf("en", "de"))
                }
            } }
        }
    }

    @Test fun fileAccess() {
        for (t in listOf("VoiceInputTheme", "ClassicMaterialLight")) shot("file-access", t) {
            Column(Modifier.padding(16.dp).wrapContentHeight(Alignment.Top), verticalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(12.dp)) {
                FileCopiesPrompt(1_234_000_000L) {}
            }
        }
    }

    @Test fun cpuThreads() = shot("cpu-threads") {
        Column(Modifier.wrapContentHeight(Alignment.Top)) {
            org.futo.voiceinput.settings.SettingRadio(
                "CPU threads for recognition", listOf(0, 2, 4, 6, 8),
                listOf("Auto: the fast cores (6 on this phone)", "2", "4", "6", "8"), org.futo.voiceinput.settings.CPU_THREADS,
            )
        }
    }

    @Test fun themeCards() = shot("theme-cards") {
        Column {
            for (k in listOf("VoiceInputTheme", "AMOLEDDarkPurple", "ClassicMaterialLight")) Row {
                Box(Modifier.weight(1f)) { ThemePreview(ThemeOptions[k]!!, isSelected = k == "VoiceInputTheme") }
                Box(Modifier.weight(1f)) { ThemePreview(ThemeOptions[k]!!, isSelected = k != "VoiceInputTheme") }
            }
        }
    }
    @Test fun modelManager() { for (t in listOf("VoiceInputTheme", "ClassicMaterialLight")) shot("modelmanager", t) { ModelPickerScreen() } }
}

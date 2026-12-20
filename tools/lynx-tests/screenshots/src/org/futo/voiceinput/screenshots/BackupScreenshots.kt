package org.futo.voiceinput.screenshots

import android.net.Uri
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.wrapContentHeight
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModelStore
import androidx.lifecycle.ViewModelStoreOwner
import androidx.lifecycle.viewmodel.compose.LocalViewModelStoreOwner
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import org.futo.voiceinput.backup.BackupFormat
import org.futo.voiceinput.backup.BackupItem
import org.futo.voiceinput.backup.BackupManager
import org.futo.voiceinput.backup.DictionaryImport
import org.futo.voiceinput.settings.ScreenTitle
import org.futo.voiceinput.settings.pages.BackupActions
import org.futo.voiceinput.settings.pages.BackupContent
import org.futo.voiceinput.settings.pages.BackupProgressContent
import org.futo.voiceinput.settings.pages.BackupResultContent
import org.futo.voiceinput.settings.pages.BackupScreen
import org.futo.voiceinput.settings.pages.DictionaryList
import org.futo.voiceinput.settings.pages.ImportPreviewContent
import org.futo.voiceinput.settings.pages.ImportSourceContent
import org.futo.voiceinput.settings.pages.RestoreConfirmContent
import org.futo.voiceinput.shared.whisper.DictKind
import org.futo.voiceinput.shared.whisper.DictionaryEntry
import org.futo.voiceinput.theme.UixThemeWrapper
import org.junit.Rule
import org.junit.Test

/** 1.13.0: Backup & restore page, its dialogs in every state, and the dictionary import (normal phone height). */
class BackupScreenshots {
    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_6,
        maxPercentDifference = 0.1,
        useDeviceResolution = true,
    )

    @org.junit.Before fun seedSettings() = ShotSettings.seed(paparazzi.context)

    private val owner = object : ViewModelStoreOwner { override val viewModelStore = ViewModelStore() }
    private val registryOwner = object : androidx.activity.result.ActivityResultRegistryOwner {
        override val activityResultRegistry = object : androidx.activity.result.ActivityResultRegistry() {
            override fun <I, O> onLaunch(requestCode: Int, contract: androidx.activity.result.contract.ActivityResultContract<I, O>, input: I, options: androidx.core.app.ActivityOptionsCompat?) {}
        }
    }

    @Composable
    private fun Themed(theme: String, content: @Composable () -> Unit) = CompositionLocalProvider(
        LocalViewModelStoreOwner provides owner,
        androidx.activity.compose.LocalActivityResultRegistryOwner provides registryOwner,
    ) {
        UixThemeWrapper(themeColors(theme)) {
            Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) { content() }
        }
    }

    private fun shot(name: String, theme: String = "VoiceInputTheme", content: @Composable () -> Unit) =
        paparazzi.snapshot(name = "$name-$theme") { Themed(theme, content) }

    /** Looks like an AlertDialog (the dialog window itself cannot be captured): title, body, buttons. */
    @Composable
    private fun DialogFrame(title: String, buttons: List<String>, body: @Composable () -> Unit) {
        Box(Modifier.fillMaxSize().padding(24.dp), contentAlignment = Alignment.Center) {
            Surface(color = MaterialTheme.colorScheme.surfaceContainerHigh, shape = RoundedCornerShape(28.dp),
                modifier = Modifier.fillMaxWidth().wrapContentHeight()) {
                Column(Modifier.padding(24.dp)) {
                    Text(title, style = MaterialTheme.typography.headlineSmall, modifier = Modifier.padding(bottom = 16.dp))
                    Box(Modifier.verticalScroll(rememberScrollState()).weight(1f, fill = false)) { body() }
                    Row(Modifier.fillMaxWidth().padding(top = 16.dp), horizontalArrangement = Arrangement.End) {
                        buttons.forEach { TextButton(onClick = {}) { Text(it) } }
                    }
                }
            }
        }
    }

    private val themes = listOf("VoiceInputTheme", "AMOLEDDarkPurple", "ClassicMaterialLight")

    @Test fun page() {
        for (t in themes) shot("backup-page", t) { BackupScreen() }
    }

    @Test fun pageStates() {
        // model files ticked (with their size), an invalid level, nothing selected
        val all = BackupItem.values().toSet()
        shot("backup-page-models") {
            Column(Modifier.fillMaxSize()) {
                Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
                    ScreenTitle("Backup & restore", showBack = true)
                    BackupContent(all, { _, _ -> }, 2 to 1_234_000_000L, 37, "1", {}, 7, true)
                }
                BackupActions(true, {}, {})
            }
        }
        shot("backup-page-invalid") {
            Column(Modifier.fillMaxSize()) {
                Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
                    ScreenTitle("Backup & restore", showBack = true)
                    BackupContent(emptySet(), { _, _ -> }, 0 to 0L, 0, "9", {}, 7, false)
                }
                BackupActions(false, {}, {})
            }
        }
    }

    private val t0 = 1_766_150_000_000L

    @Test fun progressSteps() {
        // every step of a backup with model files, as the user sees it
        val total = 1_234_000_000L
        val steps = listOf(
            "1-preparing" to BackupManager.Progress(BackupManager.Stage.PREPARING),
            "2-settings" to BackupManager.Progress(BackupManager.Stage.SETTINGS, 0, total, startedAt = t0),
            "3-models-early" to BackupManager.Progress(BackupManager.Stage.MODEL_FILES, 12_000_000, total, "small_en_acft_q8_0.bin", t0),
            "4-models-37" to BackupManager.Progress(BackupManager.Stage.MODEL_FILES, 456_580_000, total, "small_en_acft_q8_0.bin", t0),
            "5-models-99" to BackupManager.Progress(BackupManager.Stage.MODEL_FILES, 1_225_000_000, total, "asr4all-m.gguf", t0),
            "6-verifying" to BackupManager.Progress(BackupManager.Stage.VERIFYING, total, total, startedAt = t0),
            "7-finishing" to BackupManager.Progress(BackupManager.Stage.FINISHING, total, total, startedAt = t0),
        )
        for ((name, p) in steps) shot("backup-progress-$name") {
            // elapsed: 40 s
            DialogFrame("Creating backup", listOf("Cancel")) { BackupProgressContent(p, nowMillis = t0 + 40_000) }
        }
        shot("backup-progress-4-models-37", "ClassicMaterialLight") {
            DialogFrame("Creating backup", listOf("Cancel")) { BackupProgressContent(steps[3].second, nowMillis = t0 + 40_000) }
        }
    }

    @Test fun progressAnimation() {
        // the indeterminate bar moves: frames over 1.5 s
        paparazzi.gif("backup-progress-indeterminate", start = 0, end = 1500, fps = 4) {
            Themed("VoiceInputTheme") {
                DialogFrame("Restoring", listOf("Cancel")) { BackupProgressContent(null, nowMillis = t0) }
            }
        }
    }

    private val index = BackupFormat.Index("2026-12-19T14:03:22.418+01:00", "1.14.0-lynx", 50, 6,
        setOf(BackupItem.MODELS, BackupItem.THEMES, BackupItem.DICTIONARY, BackupItem.GENERAL, BackupItem.MODEL_FILES),
        listOf(BackupFormat.ModelFile("a", "small_en_acft_q8_0.bin", "models/small_en_acft_q8_0.bin", 264_000_000),
            BackupFormat.ModelFile("b", "small_en_acft_q8_0.bin", "models/small_en_acft_q8_0.bin", 264_000_000),
            BackupFormat.ModelFile("c", "asr4all-m.gguf", "models/asr4all-m.gguf", 970_000_000)),
        mapOf(BackupItem.DICTIONARY to 37))

    @Test fun restoreConfirm() {
        val sel = BackupItem.values().filter { it != BackupItem.GENERAL }.toSet()
        for (t in listOf("VoiceInputTheme", "ClassicMaterialLight")) shot("restore-confirm", t) {
            DialogFrame("Restore this backup?", listOf("Cancel", "Restore")) {
                RestoreConfirmContent(BackupManager.Inspection(index, index.items, index.modelFiles, 1_100_000_000), sel)
            }
        }
        shot("restore-confirm-no-index") {
            DialogFrame("Restore this backup?", listOf("Cancel", "Restore")) {
                RestoreConfirmContent(BackupManager.Inspection(null, setOf(BackupItem.DICTIONARY, BackupItem.GENERAL), emptyList(), 4_000), sel + BackupItem.GENERAL)
            }
        }
    }

    @Test fun results() {
        shot("backup-done") {
            DialogFrame("Backup saved", listOf("OK")) {
                BackupResultContent(false, BackupManager.Report(true, setOf(BackupItem.MODELS, BackupItem.THEMES, BackupItem.LANGUAGES, BackupItem.DICTIONARY, BackupItem.GENERAL), 18_342),
                    "Lynx-Voice-Input_2026-12-19_14-03-22.tar.xz")
            }
        }
        shot("restore-done-note") {
            DialogFrame("Restored", listOf("OK")) {
                BackupResultContent(true, BackupManager.Report(true, setOf(BackupItem.MODELS, BackupItem.DICTIONARY), notes = listOf("model files must be chosen again")), null)
            }
        }
        shot("restore-failed") {
            DialogFrame("Did not work", listOf("OK")) {
                BackupResultContent(true, BackupManager.Report(false, emptySet(), error = "asr4all-m.gguf is damaged (checksum)"), null)
            }
        }
    }

    @Test fun dictionaryImport() {
        for (t in listOf("VoiceInputTheme", "ClassicMaterialLight")) shot("import-source", t) {
            DialogFrame("Import words", listOf("Cancel")) { ImportSourceContent({}, {}, {}) }
        }
        val existing = listOf(DictionaryEntry(DictKind.WORD, mapOf(DictionaryEntry.ALL to "LeanType")))
        val gboard = DictionaryImport.parse("dictionary.txt",
            "# Gboard Dictionary version:1\n\tLeanType\ten-US\nbtw\tby the way\ten-US\n\tKaffee\tde-DE\n\tSiobhán Ní Bhriain\t\n\tKubernetes\ten\n\tGrüezi\tde-CH\n\tVenlafaxin\tde\n\tYAML\t\n".toByteArray())
        shot("import-preview-gboard") {
            DialogFrame("Import words", listOf("Cancel", "Add 7")) {
                ImportPreviewContent(gboard, "dictionary.txt", DictionaryImport.merge(existing, gboard.words, true), true, {}, null, {})
            }
        }
        val csv = DictionaryImport.parse("words.csv", "word,language,heard_as,kind\nVenlafaxin,de,Wenlafaxin,word\nSubtitles by,,,block\n".toByteArray())
        shot("import-preview-mixed") {
            DialogFrame("Import words", listOf("Cancel", "Add 2")) {
                ImportPreviewContent(csv, "words.csv", DictionaryImport.merge(existing, csv.words, true), true, {}, null, {})
            }
        }
        shot("dictionary-with-import") {
            Column { ScreenTitle("Dictionary", showBack = true); DictionaryList(existing, {}, {}, onImport = {}) }
        }
    }
}

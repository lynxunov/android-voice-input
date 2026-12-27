package org.futo.voiceinput.screenshots

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import org.futo.voiceinput.settings.ScreenTitle
import org.futo.voiceinput.settings.pages.SpeedTestActions
import org.futo.voiceinput.settings.pages.SpeedTestContent
import org.futo.voiceinput.shared.lookupModel
import org.futo.voiceinput.speed.SpeedPlan.Run
import org.futo.voiceinput.speed.SpeedTest
import org.futo.voiceinput.theme.UixThemeWrapper
import org.junit.Rule
import org.junit.Test

/** 1.15.0: Advanced → Speed test in every state. */
class SpeedScreenshots {
    @get:Rule
    val paparazzi = Paparazzi(deviceConfig = DeviceConfig.PIXEL_6, maxPercentDifference = 0.1, useDeviceResolution = true)

    @org.junit.Before fun seedSettings() = ShotSettings.seed(paparazzi.context)

    private val models = listOf("parakeet-ultra", "whisper-multi-small", "asr4all-m").map { lookupModel(it)!! }
    private val text = "The cave is on top of one of the mountains north of Mecca."
    private fun run(m: String, t: Int, ms: Long, ram: Long = 800_000_000) = Run(m, t, 1400, ms, 9180, ram, text)
    private val ultra = listOf(run("parakeet-ultra", 6, 1900), run("parakeet-ultra", 2, 4400), run("parakeet-ultra", 4, 2400), run("parakeet-ultra", 8, 3100))
    private val small = listOf(run("whisper-multi-small", 6, 2900, 330_000_000), run("whisper-multi-small", 2, 6900, 330_000_000), run("whisper-multi-small", 4, 3700, 330_000_000), Run("whisper-multi-small", 8, 0, -1, 9180, 0, ""))

    @Composable
    private fun Page(progress: SpeedTest.Progress?, runs: List<Run>, threads: Int, list: List<org.futo.voiceinput.shared.types.ModelLoader>? = models) =
        Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
            Column(Modifier.fillMaxSize()) {
                Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
                    ScreenTitle("Speed test", showBack = true)
                    SpeedTestContent(list, listOf("parakeet-ultra"), setOf("parakeet-ultra", "whisper-multi-small"), { _, _ -> }, progress, runs, threads, {})
                }
                SpeedTestActions(progress != null, true, {}, {})
            }
        }

    private fun shot(name: String, theme: String = "VoiceInputTheme", content: @Composable () -> Unit) =
        paparazzi.snapshot(name = "$name-$theme") { UixThemeWrapper(themeColors(theme)) { content() } }

    @Test fun speed() {
        shot("speed-1-start") { Page(null, emptyList(), 6) }
        shot("speed-2-preparing") { Page(SpeedTest.Progress(null, 0, 0, 8), emptyList(), 6) }
        shot("speed-3-running") { Page(SpeedTest.Progress("whisper-multi-small", 6, 5, 8), ultra, 6) }
        shot("speed-5-no-models") { Page(null, emptyList(), 6, emptyList()) }
    }
    /** Results scrolled into view: without the model list. */
    @Test fun speedResults() {
        for (t in listOf("VoiceInputTheme", "AMOLEDDarkPurple", "ClassicMaterialLight")) shot("speed-4-results", t) { Page(null, small + ultra, 4, models.take(2)) }
    }
}

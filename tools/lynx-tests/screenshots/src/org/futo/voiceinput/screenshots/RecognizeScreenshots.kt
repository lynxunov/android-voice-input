package org.futo.voiceinput.screenshots

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import org.futo.voiceinput.shared.types.MagnitudeState
import org.futo.voiceinput.shared.ui.InnerRecognize
import org.futo.voiceinput.shared.ui.MicrophoneDeviceState
import org.futo.voiceinput.theme.UixThemeWrapper
import org.futo.voiceinput.RecognizerWindowBody
import org.junit.Rule
import org.junit.Test

class RecognizeScreenshots {
    @get:Rule
    val paparazzi = Paparazzi(deviceConfig = DeviceConfig.PIXEL_6.copy(screenHeight = 1100), maxPercentDifference = 0.1, useDeviceResolution = true, renderingMode = com.android.ide.common.rendering.api.SessionParams.RenderingMode.SHRINK)

    @org.junit.Before fun seedSettings() = ShotSettings.seed(paparazzi.context)

    private fun bt(available: Boolean) = mutableStateOf(MicrophoneDeviceState(
        bluetoothAvailable = available, bluetoothActive = false, setBluetooth = {}, deviceName = "Buds", bluetoothPreferredByUser = false))

    private fun keyboard(theme: String, magnitude: Float, extra: String, btAvailable: Boolean, right: Boolean) = paparazzi.snapshot(name = theme) {
        UixThemeWrapper(themeColors(theme)) {
            RecognizerWindowBody(switchBack = {}, allowClick = true, onPauseVAD = {}, onFinish = {}) {
                InnerRecognize(
                    magnitude = mutableFloatStateOf(magnitude),
                    state = mutableStateOf(MagnitudeState.TALKING),
                    device = bt(btAvailable),
                    partialText = "",
                    paused = false,
                    onTogglePause = {},
                    extraText = extra,
                    pauseOnRight = right,
                )
            }
        }
    }

    @Test fun keyboard_all_themes() {
        for (t in THEMES) keyboard(t, 0.6f, "Background sound detected", btAvailable = true, right = true)
    }

    @Test fun keyboard_pause_left_no_bt() = keyboard("VoiceInputTheme", 0.95f, "", btAvailable = false, right = false)

    // 1.15.0: no text, recording still in memory
    private fun noResult(name: String, theme: String, failed: Boolean, models: List<Pair<String, String>>) = paparazzi.snapshot(name = "$name-$theme") {
        UixThemeWrapper(themeColors(theme)) {
            RecognizerWindowBody(switchBack = {}, allowClick = false, onPauseVAD = {}, onFinish = {}) {
                org.futo.voiceinput.shared.ui.RecognizeNoResult(failed, 83, models, {}, {}, {})
            }
        }
    }
    private val others = listOf("a" to "Whisper 244", "b" to "Nemotron Multilingual-600", "c" to "asr4all M-56")
    @Test fun no_result() { for (t in listOf("VoiceInputTheme", "AMOLEDDarkPurple", "ClassicMaterialLight")) noResult("failed", t, true, others); noResult("empty", "VoiceInputTheme", false, emptyList()) }
}

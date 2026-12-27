package org.futo.voiceinput.shared

import org.futo.voiceinput.shared.types.toWhisperString
import android.content.Context
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.LifecycleCoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.futo.voiceinput.shared.types.AudioRecognizerListener
import org.futo.voiceinput.shared.types.InferenceState
import org.futo.voiceinput.shared.types.Language
import org.futo.voiceinput.shared.types.MagnitudeState
import org.futo.voiceinput.shared.types.ModelLoader
import org.futo.voiceinput.shared.ui.InnerRecognize
import org.futo.voiceinput.shared.ui.MicrophoneDeviceState
import org.futo.voiceinput.shared.ui.RecognizeLoadingCircle
import org.futo.voiceinput.shared.ui.RecognizeMicError
import org.futo.voiceinput.shared.ui.RecognizeNoResult
import org.futo.voiceinput.shared.ui.SelectLanguage
import org.futo.voiceinput.shared.whisper.DecodingConfiguration
import org.futo.voiceinput.shared.whisper.ModelManager
import org.futo.voiceinput.shared.whisper.MultiModelRunConfiguration

data class RecognizerViewSettings(
    val shouldShowVerboseFeedback: Boolean,
    val shouldShowInlinePartialResult: Boolean,
    val shouldAnimateBubble: Boolean,
    val shouldShowLanguageSelector: Boolean,
    val shouldPlaySounds: Boolean,
    val shouldShowDetectedLanguages: Boolean = false,
    val pauseButtonRight: Boolean = true,
    /** Fork 1.15.0: other models with a file, offered when a recording gave no text. Looked up only then (it opens files). */
    val alternativeModels: () -> List<ModelLoader> = { emptyList() },

    val modelRunConfiguration: MultiModelRunConfiguration,
    val decodingConfiguration: DecodingConfiguration,
    val recordingConfiguration: RecordingSettings
)

private val VerboseAnnotations = hashMapOf(
    InferenceState.ExtractingMel to R.string.extracting_features,
    InferenceState.LoadingModel to R.string.loading_model,
    InferenceState.Encoding to R.string.processing,
    InferenceState.DecodingLanguage to R.string.decoding,
    InferenceState.SwitchingModel to R.string.switching_model,
    InferenceState.DecodingStarted to R.string.decoding
)

private val DefaultAnnotations = hashMapOf(
    InferenceState.ExtractingMel to R.string.processing,
    InferenceState.LoadingModel to R.string.processing,
    InferenceState.Encoding to R.string.processing,
    InferenceState.DecodingLanguage to R.string.processing,
    InferenceState.SwitchingModel to R.string.switching_model,
    InferenceState.DecodingStarted to R.string.processing
)

interface RecognizerViewListener {
    fun cancelled()

    fun recordingStarted(device: MicrophoneDeviceState)

    fun finished(result: String)

    fun partialResult(result: String)

    // Return true if a permission modal was shown, otherwise return false
    fun requestPermission(onGranted: () -> Unit, onRejected: () -> Unit): Boolean

    fun openSettings()

    // download must happen
    fun modelNotFound()
}

/** Fork 1.15.0: how long a recording without text is kept (in memory) for another try. */
private const val KEEP_RECORDING_MS = 3 * 60_000L

class RecognizerView(
    private val context: Context,
    private val listener: RecognizerViewListener,
    private val settings: RecognizerViewSettings,
    private val lifecycleScope: LifecycleCoroutineScope,
    private val modelManager: ModelManager
) {
    private val sentinel = Any()
    private val magnitudeState = mutableFloatStateOf(0.0f)
    private val statusState = mutableStateOf(MagnitudeState.NOT_TALKED_YET)

    enum class CurrentView {
        LoadingCircle, InnerRecognize, PermissionError, ModelError, SelectLanguage, NoResult
    }

    private val soundPlayer = when {
        settings.shouldPlaySounds -> SoundPlayer(context)
        else -> null
    }

    // Fork 1.15.0: recording kept in memory after a run without text (failed?, seconds)
    private val noResultState = mutableStateOf(Pair(false, 0))
    private val alternatives = mutableStateOf<List<ModelLoader>>(emptyList())
    private var discardJob: Job? = null

    private val pausedState = mutableStateOf(false)
    private val stoppingState = mutableStateOf(false)
    private val backgroundState = mutableStateOf(false)
    private val detectedLanguages = mutableStateOf<List<String>>(emptyList())
    private fun detectedLabel() =
        if (settings.shouldShowDetectedLanguages && detectedLanguages.value.isNotEmpty())
            detectedLanguages.value.joinToString(" · ") else ""

    private val loadingCircleText = mutableStateOf("")
    private val partialDecodingText = mutableStateOf("")
    private val currentViewState = mutableStateOf(when {
        settings.shouldShowLanguageSelector -> CurrentView.SelectLanguage
        else -> CurrentView.LoadingCircle
    })

    val isFinishable = derivedStateOf {
        currentViewState.value == CurrentView.InnerRecognize
    }

    val currentDeviceState = mutableStateOf(MicrophoneDeviceState(
        bluetoothAvailable = false,
        bluetoothActive = false,
        setBluetooth = { },
        deviceName = "",
        bluetoothPreferredByUser = false
    ))

    @Composable
    fun Content() {
        when (currentViewState.value) {
            CurrentView.SelectLanguage -> {
                SelectLanguage(settings.decodingConfiguration.languages) {
                    initRecognizerWithLanguage(it)
                }
            }

            CurrentView.LoadingCircle -> {
                RecognizeLoadingCircle(
                    text = loadingCircleText.value + detectedLabel().let { if (it.isEmpty()) "" else "\n" + it },
                    partialText = partialDecodingText.value
                )
            }

            CurrentView.InnerRecognize -> {
                InnerRecognize(
                    magnitude = magnitudeState,
                    state = statusState,
                    device = currentDeviceState,
                    partialText = partialDecodingText.value,
                    paused = pausedState.value,
                    onTogglePause = { togglePause() },
                    extraText = listOf(
                        if (stoppingState.value) context.getString(R.string.lynx_stopping) else detectedLabel(),
                        if (backgroundState.value && !stoppingState.value) context.getString(R.string.lynx_background_sound) else ""
                    ).filter { it.isNotEmpty() }.joinToString("\n"),
                    pauseOnRight = settings.pauseButtonRight
                )
            }

            CurrentView.NoResult -> {
                RecognizeNoResult(
                    failed = noResultState.value.first,
                    seconds = noResultState.value.second,
                    models = alternatives.value.map { it.id to stringResource(it.name) },
                    onRetry = { retry(null) },
                    onRetryWith = { id -> retry(alternatives.value.first { it.id == id }) },
                    onDiscard = { cancel() },
                )
            }

            CurrentView.PermissionError -> {
                Column {
                    RecognizeMicError(openSettings = { recognizer?.openPermissionSettings() })
                }
            }

            CurrentView.ModelError -> {
                Box(modifier = Modifier
                    .fillMaxWidth()
                    .clickable(
                        enabled = true,
                        onClickLabel = null,
                        onClick = {
                            listener.openSettings()
                        },
                        role = null,
                        indication = null,
                        interactionSource = remember { MutableInteractionSource() })) {
                    Text(
                        stringResource(R.string.model_load_error),
                        modifier = Modifier
                            .align(Alignment.Center)
                            .padding(8.dp), textAlign = TextAlign.Center)
                }
            }
        }
    }

    private fun retry(model: ModelLoader?) {
        discardJob?.cancel()
        recognizer?.retry(model, afterFailure = noResultState.value.first)
    }

    fun togglePause() {
        val r = recognizer ?: return
        if (pausedState.value) {
            r.resume()
            pausedState.value = false
        } else {
            r.pause()
            pausedState.value = true
        }
    }

    fun finish() {
        pausedState.value = false
        recognizer?.finish()
        startPending = false
    }

    fun cancel() {
        discardJob?.cancel()
        if(recognizer != null) {
            recognizer?.cancel()
        } else {
            // manually triggering the callback to cancel before recognizer is created
            audioRecognizerListener.cancelled()
        }
        startPending = false
        modelManager.finishUse(sentinel)
    }

    private val audioRecognizerListener = object : AudioRecognizerListener {
        override fun cancelled() {
            soundPlayer?.playCancelSound()
            listener.cancelled()
            modelManager.finishUse(sentinel)
        }

        override fun finished(result: String) {
            listener.finished(result)
            modelManager.finishUse(sentinel)
        }

        override fun languageDetected(language: Language) {
            val code = language.toWhisperString().uppercase()
            if (code !in detectedLanguages.value) detectedLanguages.value = detectedLanguages.value + code
        }

        override fun modelLoadingFailed() {
            soundPlayer?.playCancelSound()
            currentViewState.value = CurrentView.ModelError
            modelManager.finishUse(sentinel)
        }

        override fun partialResult(result: String) {
            listener.partialResult(result)
            if (settings.shouldShowInlinePartialResult && result.isNotBlank()) {
                partialDecodingText.value = result
            }
        }


        override fun decodingStatus(status: InferenceState) {
            val text = context.getString(
                when (settings.shouldShowVerboseFeedback) {
                    true -> VerboseAnnotations[status]!!
                    false -> DefaultAnnotations[status]!!
                }
            )

            loadingCircleText.value = text
            currentViewState.value = CurrentView.LoadingCircle
        }

        override fun decodingProgress(part: Int, total: Int) {
            if (total < 2) return
            loadingCircleText.value = context.getString(R.string.lynx_progress_chunk, part, total)
            currentViewState.value = CurrentView.LoadingCircle
        }

        override fun loading() {
            loadingCircleText.value = context.getString(R.string.initializing)
            currentViewState.value = CurrentView.LoadingCircle
        }

        override fun needPermission(onResult: (Boolean) -> Unit) {
            val shown = listener.requestPermission(
                onGranted = {
                    onResult(true)
                },
                onRejected = {
                    onResult(false)
                    currentViewState.value = CurrentView.PermissionError
                }
            )

            if(!shown) {
                currentViewState.value = CurrentView.PermissionError
            }
        }

        override fun recordingStarted(device: MicrophoneDeviceState) {
            soundPlayer?.playStartSound()
            pausedState.value = false
            detectedLanguages.value = emptyList()
            backgroundState.value = false
            updateMagnitude(0.0f, MagnitudeState.NOT_TALKED_YET)
            currentDeviceState.value = device
            listener.recordingStarted(device)
        }

        override fun updateMagnitude(magnitude: Float, state: MagnitudeState) {
            if(settings.shouldAnimateBubble) magnitudeState.floatValue = magnitude
            statusState.value = state
            currentViewState.value = CurrentView.InnerRecognize
        }

        override fun stopping() {
            stoppingState.value = true
        }

        override fun backgroundSound(active: Boolean) {
            backgroundState.value = active
        }

        override fun noResult(failed: Boolean, seconds: Int) {
            noResultState.value = Pair(failed, seconds)
            currentViewState.value = CurrentView.NoResult
            discardJob?.cancel()
            discardJob = lifecycleScope.launch {
                if (alternatives.value.isEmpty()) alternatives.value = withContext(Dispatchers.IO) {
                    try { settings.alternativeModels() } catch (_: Exception) { emptyList() }
                }
                delay(KEEP_RECORDING_MS)   // nobody decided: the recording does not stay in memory for ever
                cancel()
            }
        }

        override fun processing() {
            stoppingState.value = false
            loadingCircleText.value = context.getString(R.string.processing)
            currentViewState.value = CurrentView.LoadingCircle
        }
    }

    private var recognizer: AudioRecognizer? = if(settings.shouldShowLanguageSelector) {
        null
    } else {
        recognizerWithLanguage(null)
    }

    var startPending = false
    private fun recognizerWithLanguage(language: Language?) = try {
        AudioRecognizer(
            context = context,
            lifecycleScope = lifecycleScope,
            modelManager = modelManager,
            listener = audioRecognizerListener,
            settings = AudioRecognizerSettings(
                modelRunConfiguration = settings.modelRunConfiguration.let {
                    if(language != null) {
                        val model = it.languageSpecificModels[language] ?: it.primaryModel
                        it.copy(primaryModel = model, languageSpecificModels = emptyMap())
                    } else it
                },
                decodingConfiguration = settings.decodingConfiguration.let {
                    if(language != null) {
                        it.copy(languages = setOf(language))
                    } else it
                },
                recordingConfiguration = settings.recordingConfiguration
            )
        )
    } catch(e: ModelDoesNotExistException) {
        listener.modelNotFound()
        null
    }

    private fun initRecognizerWithLanguage(language: Language?) {
        recognizer = recognizerWithLanguage(language)

        if(startPending) {
            recognizer?.let {
                it.reset()
                modelManager.startUse(sentinel)
                it.start()
                startPending = false
            }
        }
    }


    fun reset() {
        discardJob?.cancel()
        pausedState.value = false
        recognizer?.reset()
        startPending = false
        modelManager.finishUse(sentinel)
    }

    fun start() {
        modelManager.startUse(sentinel)
        recognizer?.start()
        if(recognizer == null) startPending = true
    }

    fun inhibitAutoStop(inhibit: Boolean) = recognizer?.inhibitAutoStop(inhibit)
}

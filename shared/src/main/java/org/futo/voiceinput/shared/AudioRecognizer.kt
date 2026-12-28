package org.futo.voiceinput.shared

import android.Manifest
import android.content.Context
import android.content.Intent
import android.util.Log
import kotlinx.coroutines.CancellationException
import android.content.pm.PackageManager
import android.hardware.SensorPrivacyManager
import android.media.AudioDeviceInfo
import android.media.AudioFocusRequest
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.MediaRecorder
import android.media.MicrophoneDirection
import android.os.Build
import androidx.lifecycle.LifecycleCoroutineScope
import com.konovalov.vad.Vad
import com.konovalov.vad.config.FrameSize
import com.konovalov.vad.config.Mode
import com.konovalov.vad.config.Model
import com.konovalov.vad.config.SampleRate
import com.konovalov.vad.models.VadModel
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Deferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.channelFlow
import kotlinx.coroutines.flow.receiveAsFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.selects.select
import kotlinx.coroutines.withContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.yield
import org.futo.voiceinput.shared.ggml.InferenceCancelledException
import org.futo.voiceinput.shared.ggml.InvalidModelException
import org.futo.voiceinput.shared.types.AudioRecognizerListener
import org.futo.voiceinput.shared.types.InferenceState
import org.futo.voiceinput.shared.types.Language
import org.futo.voiceinput.shared.types.MagnitudeState
import org.futo.voiceinput.shared.types.ModelInferenceCallback
import org.futo.voiceinput.shared.types.ModelLoader
import org.futo.voiceinput.shared.ui.MicrophoneDeviceState
import org.futo.voiceinput.shared.whisper.DecodingConfiguration
import org.futo.voiceinput.shared.whisper.ModelManager
import org.futo.voiceinput.shared.whisper.MultiModelRunConfiguration
import org.futo.voiceinput.shared.whisper.MultiModelRunner
import org.futo.voiceinput.shared.whisper.isBlankResult
import java.nio.ShortBuffer
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.sqrt

private fun getRecordingDeviceKind(type: Int): String {
    return when (type) {
        AudioDeviceInfo.TYPE_BUILTIN_EARPIECE -> "BUILTIN"
        AudioDeviceInfo.TYPE_BUILTIN_MIC -> "BUILTIN"
        AudioDeviceInfo.TYPE_BLUETOOTH_SCO -> "BLUETOOTH_SCO"
        AudioDeviceInfo.TYPE_BLUETOOTH_A2DP -> "BLUETOOTH_A2DP"
        AudioDeviceInfo.TYPE_WIRED_HEADSET -> "WIRED_HEADSET"
        AudioDeviceInfo.TYPE_HDMI -> "HDMI"
        AudioDeviceInfo.TYPE_TELEPHONY -> "TELEPHONY"
        AudioDeviceInfo.TYPE_DOCK -> "DOCK"
        AudioDeviceInfo.TYPE_USB_ACCESSORY -> "USB_ACCESSORY"
        AudioDeviceInfo.TYPE_USB_DEVICE -> "USB_DEVICE"
        AudioDeviceInfo.TYPE_USB_HEADSET -> "USB_HEADSET"
        AudioDeviceInfo.TYPE_FM_TUNER -> "FM_TUNER"
        AudioDeviceInfo.TYPE_TV_TUNER -> "TV_TUNER"
        AudioDeviceInfo.TYPE_LINE_ANALOG -> "LINE_ANALOG"
        AudioDeviceInfo.TYPE_LINE_DIGITAL -> "LINE_DIGITAL"
        AudioDeviceInfo.TYPE_IP -> "IP"
        AudioDeviceInfo.TYPE_BUS -> "BUS"
        AudioDeviceInfo.TYPE_REMOTE_SUBMIX -> "REMOTE_SUBMIX"
        AudioDeviceInfo.TYPE_BLE_HEADSET -> "BLE_HEADSET"
        AudioDeviceInfo.TYPE_HDMI_ARC -> "HDMI_ARC"
        AudioDeviceInfo.TYPE_HDMI_EARC -> "HDMI_EARC"
        AudioDeviceInfo.TYPE_DOCK_ANALOG -> "DOCK_ANALOG"
        else -> "unknown@${type}"
    }
}

data class RecordingSettings(
    val preferBluetoothMic: Boolean,
    val requestAudioFocus: Boolean,
    val canExpandSpace: Boolean,
    val useVADAutoStop: Boolean,
    /** Fork: max time the recording may continue after Stop while speech is still being detected (0 = off). */
    val stopGraceMs: Int = 0,
)

data class AudioRecognizerSettings(
    val modelRunConfiguration: MultiModelRunConfiguration,
    val decodingConfiguration: DecodingConfiguration,
    val recordingConfiguration: RecordingSettings
)

class ModelDoesNotExistException(val models: List<ModelLoader>) : Throwable()

class AudioRecognizer(
    private val context: Context,
    private val lifecycleScope: LifecycleCoroutineScope,
    private val modelManager: ModelManager,
    private val listener: AudioRecognizerListener,
    private val settings: AudioRecognizerSettings
) {
    @Volatile private var isRecording = false
    @Volatile private var isPaused = false
    @Volatile private var stopRequestedAt = 0L
    @Volatile private var lastSpeechAt = 0L
    private val stopGraceMs = settings.recordingConfiguration.stopGraceMs
    private var recorder: AudioRecord? = null

    private val modelRunner = MultiModelRunner(modelManager)

    private val canExpandSpace = settings.recordingConfiguration.canExpandSpace
    private val useVAD = settings.recordingConfiguration.useVADAutoStop
    private var inhibitVAD = false

    // Fork: per-session (recreated in startRecording) so a reused recognizer can record again
    private var stopSignal = CompletableDeferred<Unit>()
    private var audioChannel = Channel<FloatArray>(Channel.UNLIMITED)
    //private var floatSamples: FloatBuffer = FloatBuffer.allocate(16000 * 30)
    // Fork 1.15.0: the recording, in memory only, until its text has been delivered (see retry)
    private val kept = KeptAudio()
    private var recorderJob: Job? = null
    private var modelJob: Job? = null

    private var focusRequest: AudioFocusRequest? = null

    private var communicationDevice = "unknown"

    private fun focusAudio() {
        unfocusAudio()

        if(!settings.recordingConfiguration.requestAudioFocus) return

        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                val audioManager = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
                focusRequest =
                    AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_EXCLUSIVE)
                        .build()
                audioManager.requestAudioFocus(focusRequest!!)
            }
        }catch(e: Exception) {
            e.printStackTrace()
        }
    }

    private fun unfocusAudio() {
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                val audioManager = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
                if (focusRequest != null) {
                    audioManager.abandonAudioFocusRequest(focusRequest!!)
                }
                focusRequest = null
            }
        }catch(e: Exception) {
            e.printStackTrace()
        }
    }

    private fun isBluetoothAvailable(): Boolean {
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                val audioManager = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
                val devices = audioManager.availableCommunicationDevices

                return devices.firstOrNull {
                    it.type == AudioDeviceInfo.TYPE_BLUETOOTH_SCO
                } != null
            }
        } catch(_: Exception) {}

        return false
    }

    private fun setCommunicationDevice(preferBluetoothMic: Boolean): Pair<Boolean, String> {
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                val audioManager = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
                val devices = audioManager.availableCommunicationDevices
                val tgtDevice =
                    devices.firstOrNull { preferBluetoothMic && it.type == AudioDeviceInfo.TYPE_BLUETOOTH_SCO } ?:
                    devices.firstOrNull { it.type == AudioDeviceInfo.TYPE_BUILTIN_MIC } ?:
                    devices.firstOrNull { it.type != AudioDeviceInfo.TYPE_BLUETOOTH_SCO  } ?:
                    devices.first()

                if (!audioManager.setCommunicationDevice(tgtDevice)) {
                    audioManager.clearCommunicationDevice()
                    return Pair(false, "")
                } else {
                    return Pair(tgtDevice.type == AudioDeviceInfo.TYPE_BLUETOOTH_SCO, tgtDevice.productName.toString())
                }
            }
        } catch(_: Exception) {}
        return Pair(false, "")
    }

    private fun clearCommunicationDevice() {
        val audioManager = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            audioManager.clearCommunicationDevice()
        }
    }

    @Throws(ModelDoesNotExistException::class)
    private fun verifyModelsExist() {
        val modelsThatDoNotExist = mutableListOf<ModelLoader>()

        if (!settings.modelRunConfiguration.primaryModel.exists(context)) {
            modelsThatDoNotExist.add(settings.modelRunConfiguration.primaryModel)
        }

        for (model in settings.modelRunConfiguration.languageSpecificModels.values) {
            if (!model.exists(context)) {
                modelsThatDoNotExist.add(model)
            }
        }

        if (modelsThatDoNotExist.isNotEmpty()) {
            throw ModelDoesNotExistException(modelsThatDoNotExist)
        }
    }

    init {
        verifyModelsExist()
    }

    fun reset() {
        recorder?.stop()
        recorderJob?.cancel()

        recorder?.release()
        recorder = null

        modelJob?.cancel()
        isRecording = false
        isPaused = false

        modelRunner.cancelAll()
        kept.clear()

        unfocusAudio()

        clearCommunicationDevice()
    }

    /**
     * Fork: pause = microphone off; what was said so far is cut into a chunk and keeps being processed
     * in the background. Resume reuses the existing recorder, so there is no start-up delay.
     */
    fun pause() {
        if (isRecording) isPaused = true
    }

    fun resume() {
        isPaused = false
    }

    fun isPausedNow() = isPaused

    fun finish() {
        if(!isRecording) return
        onFinishRecording()
    }

    fun cancel() {
        reset()
        listener.cancelled()
    }

    fun openPermissionSettings() {
        // Upstream f21f80e: small popup that asks for the permission directly (and offers the system
        // settings page if Android will not show the dialog any more).
        val micPermissionRequester = Intent()
        micPermissionRequester.setClassName(context, "org.futo.inputmethod.latin.MicPermissionActivity")
        micPermissionRequester.setFlags(
            Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
        )
        context.startActivity(micPermissionRequester)

        cancel()
    }

    fun start() {
        listener.loading()

        if (context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            requestPermission()
        } else {
            startRecording()
        }
    }

    fun inhibitAutoStop(inhibit: Boolean) {
        this.inhibitVAD = inhibit
    }

    private fun requestPermission() {
        listener.needPermission { wasGranted ->
            if(wasGranted) {
                startRecording()
            }
        }
    }


    @Throws(SecurityException::class)
    private fun createAudioRecorder(): AudioRecord {
        val minBuffer = AudioRecord.getMinBufferSize(
            16000,
            AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_FLOAT
        )

        val recorder = AudioRecord(
            MediaRecorder.AudioSource.VOICE_RECOGNITION,
            16000,
            AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_16BIT,
            minBuffer
        )

        this.recorder = recorder

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            recorder.setPreferredMicrophoneDirection(MicrophoneDirection.MIC_DIRECTION_TOWARDS_USER)
        }

        return recorder
    }

    private suspend fun preloadModels() {
        modelRunner.preload(settings.modelRunConfiguration)
    }

    private suspend fun recordingJob(recorder: AudioRecord, vad: VadModel?) {
        var hasTalked = false
        var anyNoiseAtAll = false

        val canMicBeBlocked = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            (context.getSystemService(SensorPrivacyManager::class.java) as SensorPrivacyManager).supportsSensorToggle(
                SensorPrivacyManager.Sensors.MICROPHONE
            )
        } else {
            false
        }
        var isMicBlocked = false

        val vadSampleBuffer = ShortBuffer.allocate(480)
        // Fork 1.12.0: the animation follows the voice above the background, not the total loudness
        val voiceLevel = VoiceLevel()
        var shownBackground = false
        var numConsecutiveNonSpeech = 0
        var numConsecutiveSpeech = 0

        val samples = ShortArray(1600)
        val recordingStartTime = System.currentTimeMillis()

        var silentAfterStop = 0
        while (isRecording) {
            yield()

            if (stopRequestedAt != 0L) {
                val waited = System.currentTimeMillis() - stopRequestedAt
                if (isPaused || waited >= stopGraceMs || silentAfterStop >= 4) {
                    withContext(Dispatchers.Main) { completeStop() }
                    return
                }
            }

            if (isPaused) {
                // Hand over what is still buffered, close the mic, and mark a chunk boundary.
                while (true) {
                    val rest = recorder.read(samples, 0, 1600, AudioRecord.READ_NON_BLOCKING)
                    if (rest <= 0) break
                    kept.add(samples, rest)
                    audioChannel.trySend(pcmToFloats(samples, rest))
                }
                try { recorder.stop() } catch (_: IllegalStateException) { }
                audioChannel.trySend(FloatArray(0))
                kept.mark()
                vadSampleBuffer.clear()
                numConsecutiveNonSpeech = 0
                numConsecutiveSpeech = 0
                while (isPaused && isRecording) delay(50)
                if (!isRecording) break
                recorder.startRecording()
                continue
            }

            val nRead = recorder.read(samples, 0, 1600, AudioRecord.READ_BLOCKING)
            if (nRead <= 0) break
            yield()

            val hasNotTalkedRecently = hasTalked && (numConsecutiveNonSpeech > 66) && useVAD && !inhibitVAD
            if (hasNotTalkedRecently) {
                yield()
                withContext(Dispatchers.Main) {
                    finish()
                }
                return
            }

            // Run VAD
            if(vad != null) {
                var remainingSamples = nRead
                var offset = 0
                while (remainingSamples > 0) {
                    if (!vadSampleBuffer.hasRemaining()) {
                        val isSpeech = vad.isSpeech(vadSampleBuffer.array())
                        voiceLevel.frame(vadSampleBuffer.array(), 0, 480, isSpeech)
                        vadSampleBuffer.clear()
                        vadSampleBuffer.rewind()

                        if (!isSpeech) {
                            numConsecutiveNonSpeech++
                            numConsecutiveSpeech = 0
                            if (stopRequestedAt != 0L) silentAfterStop++
                        } else {
                            lastSpeechAt = System.currentTimeMillis()
                            kept.speechFrames++
                            silentAfterStop = 0
                            numConsecutiveNonSpeech = 0
                            numConsecutiveSpeech++
                        }
                    }

                    val samplesToRead = min(min(remainingSamples, 480), vadSampleBuffer.remaining())
                    for (i in 0 until samplesToRead) {
                        vadSampleBuffer.put(
                            samples[offset]
                        )
                        offset += 1
                        remainingSamples -= 1
                    }
                }
            }

            kept.add(samples, nRead)
            audioChannel.send(pcmToFloats(samples, nRead))

            // Don't set hasTalked if the start sound may still be playing, otherwise on some
            // devices the rms just explodes and `hasTalked` is always true
            val startSoundPassed = (System.currentTimeMillis() - recordingStartTime) > 600
            if (!startSoundPassed) {
                numConsecutiveSpeech = 0
                numConsecutiveNonSpeech = 0
            }

            // Fork: only the samples of this read (the buffer tail can hold stale samples of an earlier read)
            var sumSq = 0.0
            for (i in 0 until nRead) { val v = samples[i] / Short.MAX_VALUE.toDouble(); sumSq += v * v }
            val rms = sqrt(sumSq / nRead).toFloat()

            if (startSoundPassed && ((rms > 0.01) || (numConsecutiveSpeech > 8))) {
                hasTalked = true
            }

            if (rms > 0.0001) {
                anyNoiseAtAll = true
                isMicBlocked = false
            }

            // Check if mic is blocked
            val blockCheckTimePassed = (System.currentTimeMillis() - recordingStartTime) > 2000
            if (!anyNoiseAtAll && canMicBeBlocked && blockCheckTimePassed) {
                isMicBlocked = true
            }

            val magnitude = if (vad != null) voiceLevel.magnitude() else (1.0f - 0.1f.pow(24.0f * rms))

            val state = if (hasTalked) {
                MagnitudeState.TALKING
            } else if (isMicBlocked) {
                MagnitudeState.MIC_MAY_BE_BLOCKED
            } else {
                MagnitudeState.NOT_TALKED_YET
            }

            val background = voiceLevel.backgroundNotice
            val backgroundChanged = background != shownBackground
            shownBackground = background

            yield()
            withContext(Dispatchers.Main) {
                listener.updateMagnitude(magnitude, state)
                if (backgroundChanged) listener.backgroundSound(background)
            }

            // Skip ahead as much as possible, in case we are behind (taking more than
            // 100ms to process 100ms)
            while (true) {
                yield()
                val nRead2 = recorder.read(
                    samples, 0, 1600, AudioRecord.READ_NON_BLOCKING
                )
                if (nRead2 > 0) {
                    kept.add(samples, nRead2)
                    audioChannel.trySend(pcmToFloats(samples, nRead2))
                } else {
                    break
                }
            }
        }
    }

    private fun createVad(): VadModel {
        return Vad.builder().setModel(Model.WEB_RTC_GMM).setMode(Mode.VERY_AGGRESSIVE)
            .setFrameSize(FrameSize.FRAME_SIZE_480).setSampleRate(SampleRate.SAMPLE_RATE_16K)
            .setSpeechDurationMs(150).setSilenceDurationMs(300).build()
    }

    @Throws(SecurityException::class)
    private fun createRecorderAndJob(preferBluetoothMic: Boolean): MicrophoneDeviceState {
        isRecording = false
        recorder?.stop()

        val bluetoothInfo = setCommunicationDevice(preferBluetoothMic)

        val task = {
            recorder?.release()

            val recorder = createAudioRecorder()

            recorder.startRecording()
            this.recorder = recorder

            isRecording = true

            recorderJob = lifecycleScope.launch {
                withContext(Dispatchers.Default) {
                    // Fork 1.12.0: always - the speech detector also drives the voice-only animation
                    createVad().use { vad ->
                        recordingJob(recorder, vad)
                    }
                }
            }
        }

        if(recorderJob != null) {
            lifecycleScope.launch {
                recorderJob?.cancelAndJoin()
                task()
            }
        } else {
            task()
        }


        return MicrophoneDeviceState(
            bluetoothAvailable = bluetoothInfo.first || isBluetoothAvailable(),
            bluetoothActive = bluetoothInfo.first,
            deviceName = bluetoothInfo.second,
            bluetoothPreferredByUser = settings.recordingConfiguration.preferBluetoothMic,
            setBluetooth = {
                listener.recordingStarted(createRecorderAndJob(it))
            }
        )
    }

    private fun startRecording() {
        stopRequestedAt = 0L
        lastSpeechAt = 0L
        stopSignal = CompletableDeferred()
        audioChannel.close()
        audioChannel = Channel(Channel.UNLIMITED)
        kept.clear()

        // Fork: the models are loaded first ("loading" is on screen); only when everything is ready
        // does the microphone open and the start sound play.
        modelJob = lifecycleScope.launch {
            val loaded = withContext(Dispatchers.Default) {
                try {
                    preloadModels()
                    true
                } catch (_: InvalidModelException) {
                    withContext(Dispatchers.Main) {
                        reset()
                        listener.modelLoadingFailed()
                    }
                    false
                }
            }
            if (!loaded) return@launch

            val device = try {
                // Audio-system setup can be slow on the very first start; keep it off the UI thread.
                withContext(Dispatchers.Default) {
                    createRecorderAndJob(settings.recordingConfiguration.preferBluetoothMic)
                }
            } catch (e: SecurityException) {
                // It's possible we may have lost permission, so let's just ask for permission again
                clearCommunicationDevice()
                requestPermission()
                return@launch
            }

            focusAudio()
            listener.recordingStarted(device)

            withContext(Dispatchers.Default) {
                yield()
                val text = recognize(audioChannel.receiveAsFlow().takeUntil(stopSignal), settings.modelRunConfiguration, settings.decodingConfiguration)
                // The engine gave up while the user is still talking: keep recording, offer the retry after Stop.
                if (text == null) stopSignal.await()
                deliver(text)
            }
        }
    }

    /** The text, "" if there were no words, null if the engine failed. */
    private suspend fun recognize(samples: Flow<FloatArray>, run: MultiModelRunConfiguration, decoding: DecodingConfiguration): String? = try {
        modelRunner.run(samples, run, decoding, runnerCallback)
    } catch (e: InferenceCancelledException) {
        // job should already be canceled by this stage
        yield()
        ""
    } catch (e: CancellationException) {
        throw e
    } catch (e: Exception) {
        // Fork: an engine failure must not take the keyboard process down.
        Log.e("AudioRecognizer", "Recognition failed: ${e.javaClass.simpleName}")
        null
    } catch (e: OutOfMemoryError) {
        Log.e("AudioRecognizer", "Recognition failed: out of memory")
        null
    }

    /** Fork 1.15.0: hands over the text; if there is none although speech was recorded, the recording is offered again. */
    private suspend fun deliver(text: String?) = withContext(Dispatchers.Main) {
        yield()
        val empty = text == null || text.isBlank() || isBlankResult(text)
        if (empty && !kept.isEmpty() && (text == null || kept.hasSpeech || quietSpeech())) {
            listener.noResult(failed = text == null, seconds = kept.seconds)
        } else {
            kept.clear()
            listener.finished(text ?: "")
        }
    }

    /** The live speech detector misses very quiet voices; this check does not (first 30 s). */
    private suspend fun quietSpeech(): Boolean = withContext(Dispatchers.Default) {
        val parts = ArrayList<FloatArray>()
        var n = 0
        kept.asFlow().collect { if (n < 16000 * 30) { parts.add(it); n += it.size } }
        val all = FloatArray(n)
        var at = 0
        for (p in parts) { p.copyInto(all, at); at += p.size }
        org.futo.voiceinput.shared.whisper.chunkContainsSpeech(all)
    }

    /**
     * Fork 1.15.0: recognises the kept recording again, with [model] or (null) the configured one. The engine starts afresh:
     * loaded models are released first, which also makes room for another large model. If the first attempt ran but found
     * no words, the second one drops the filters that could have hidden them (speech check, splitting at pauses).
     */
    fun retry(model: ModelLoader?, afterFailure: Boolean) {
        if (kept.isEmpty() || isRecording) return
        listener.processing()
        val run = if (model == null) settings.modelRunConfiguration else MultiModelRunConfiguration(model, emptyMap())
        val languages = settings.decodingConfiguration.languages
        val decoding = settings.decodingConfiguration.let {
            var d = if (model == null) it else it.copy(languages = languages.filter { l -> l in model.caps.supportedLanguages }.toSet().ifEmpty { languages })
            if (!afterFailure && model == null) d = d.copy(ignoreNonSpeech = false, segmentByPauses = false, cutLongPauses = false)
            d.copy(tier = 3)   // everything is there already: no live decoding
        }
        modelJob = lifecycleScope.launch {
            withContext(Dispatchers.Default) {
                modelManager.releaseAll()
                deliver(recognize(kept.asFlow(), run, decoding))
            }
        }
    }

    private fun <T> Flow<T>.takeUntil(signal: Deferred<Unit>): Flow<T> = channelFlow {
        val collector = launch {
            collect { send(it) }
        }
        select {
            signal.onAwait { }
            collector.onJoin { }
        }

        collector.cancel()
    }


    private val runnerCallback: ModelInferenceCallback = object : ModelInferenceCallback {
        override fun updateStatus(state: InferenceState) {
            // Fork: chunks are processed while still recording; do not cover the recording UI with "Processing…".
            if (isRecording) return
            listener.decodingStatus(state)
        }

        override fun languageDetected(language: Language) {
            listener.languageDetected(language)
        }

        override fun progress(part: Int, total: Int) {
            if (isRecording) return
            listener.decodingProgress(part, total)
        }

        override fun partialResult(string: String) {
            if(isBlankResult(string)) return
            listener.partialResult(string)
        }
    }

    private fun onFinishRecording() {
        // Fork: if speech was heard a moment ago, keep the microphone open briefly so the last syllables
        // are not cut off; stop as soon as speech has ended (or the max delay is reached).
        if (stopGraceMs > 0 && stopRequestedAt == 0L && !isPaused &&
            System.currentTimeMillis() - lastSpeechAt < 400) {
            stopRequestedAt = System.currentTimeMillis()
            listener.stopping()
            return
        }
        completeStop()
    }

    private fun completeStop() {
        stopRequestedAt = 0L
        recorderJob?.cancel()

        if (!isRecording) {
            throw IllegalStateException("Should not call onFinishRecording when not recording")
        }

        isRecording = false
        recorder?.stop()

        listener.processing()
        stopSignal.complete(Unit)
    }
}
package org.futo.voiceinput.shared.ggml


import androidx.annotation.Keep
import kotlinx.coroutines.DelicateCoroutinesApi
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.newSingleThreadContext
import kotlinx.coroutines.withContext
import java.io.File

@OptIn(DelicateCoroutinesApi::class)
val inferenceContext = newSingleThreadContext("whisper-ggml-inference")

enum class DecodingMode(val value: Int) {
    Greedy(0),
    BeamSearch5(5)
}

class BailLanguageException(val language: String, val samples: FloatArray): Exception()
class InferenceCancelledException : Exception()
class InvalidModelException(val fileError: Boolean) : Exception("The Whisper model could not be loaded from the given buffer")

@Keep
class WhisperGGML(
    file: File
) {
    private var handle: Long = 0L
    /** CPU threads this model was opened with (1.13.0). */
    val threadsUsed: Int = threads
    init {
        handle = openNative(file.absolutePath, threadsUsed)

        if(handle == 0L || handle == 1L) {
            throw InvalidModelException(handle == 1L)
        }
    }

    private var partialResultCallback: (String) -> Unit = { }

    /** Fork 1.16.0: Whisper's encoder sees at least this much time (50 = 1 s, 1500 = 30 s), however short the audio is. */
    @Volatile
    var minAudioContext = SHORTEST_AUDIO_CONTEXT

    @Keep
    private fun invokePartialResult(text: String) {
        partialResultCallback(text.trim())
    }

    // empty languages = autodetect any language
    // 1 language = will force that language
    // 2 or more languages = autodetect between those languages
    @Throws(BailLanguageException::class, InferenceCancelledException::class)
    suspend fun infer(
        sampleFlow: Flow<FloatArray>,
        prompt: String,
        languages: Array<String>,
        bailLanguages: Array<String>,
        partialResultCallback: (String) -> Unit,
        tier: Int,
    ): String = withContext(inferenceContext) {
        if(handle == 0L) {
            throw IllegalStateException("WhisperGGML has already been closed, cannot infer")
        }
        this@WhisperGGML.partialResultCallback = partialResultCallback

        if(tier >= 3) return@withContext offlineInfer(sampleFlow, prompt, languages, bailLanguages)

        val streamStatus = startStreamNative(handle, prompt, languages, bailLanguages, tier)
        if(!streamStatus) return@withContext offlineInfer(sampleFlow, prompt, languages, bailLanguages)

        try {
            val frames = mutableListOf<FloatArray>()
            var awaitingOfflineFallback = false
            sampleFlow.collect {
                frames.add(it)
                if(awaitingOfflineFallback) return@collect
                if(!feedStreamNative(handle, it)) {
                    stopStreamNative(handle, false)
                    awaitingOfflineFallback = true
                }
            }

            if(awaitingOfflineFallback) return@withContext offlineInfer(frames, prompt, languages, bailLanguages)

            val finalResult = stopStreamNative(handle, true) ?: "?"
            return@withContext finalResult
        } catch(e: Throwable) {
            stopStreamNative(handle, false)
            throw e
        }
    }

    @Throws(BailLanguageException::class, InferenceCancelledException::class)
    private suspend fun offlineInfer(
        sampleFlow: Flow<FloatArray>,
        prompt: String,
        languages: Array<String>,
        bailLanguages: Array<String>
    ) = offlineInfer(sampleFlow.toList(), prompt, languages, bailLanguages)

    @Throws(BailLanguageException::class, InferenceCancelledException::class)
    private suspend fun offlineInfer(
        sampleList: List<FloatArray>,
        prompt: String,
        languages: Array<String>,
        bailLanguages: Array<String>
    ): String = withContext(inferenceContext) {
        val samples = FloatArray(sampleList.sumOf { it.size })
        var i = 0
        for(sample in sampleList) {
            sample.copyInto(samples, i)
            i += sample.size
        }

        if(samples.isEmpty()) return@withContext ""

        setMinAudioContextNative(handle, minAudioContext)
        val result = offlineInferNative(handle, samples, prompt, languages, bailLanguages)?.trim()
            ?: throw IllegalStateException("Inference failed")

        if(result.startsWith("<>CANCELLED<>")) {
            if(result.contains("flag")) {
                throw InferenceCancelledException()
            } else if(result.contains("lang=")) {
                val language = result.split("lang=")[1]
                throw BailLanguageException(language, samples)
            } else {
                throw IllegalStateException("Cancelled for unknown reason")
            }

        } else {
            return@withContext result
        }
    }

    /** Fork: language the engine detected during the last run, or null if unknown. */
    suspend fun detectedLanguage(): String? = withContext(inferenceContext) {
        if (handle == 0L) null else detectedLanguageNative(handle)?.trim()?.ifBlank { null }
    }

    /** Fork 1.15.0: words of the last [infer] (not live decoding) with their start in ms; empty if the engine gives no times. */
    suspend fun lastWords(): List<Pair<Int, String>> = withContext(inferenceContext) {
        if (handle == 0L) emptyList() else lastWordsNative(handle).orEmpty().lines().mapNotNull { l ->
            val tab = l.indexOf('\t')
            if (tab <= 0) null else l.substring(0, tab).toIntOrNull()?.let { it to l.substring(tab + 1) }
        }
    }

    /** Fork 1.16.0: mean log probability per token of the last [infer] (0 = certain), null if the engine does not say. */
    suspend fun lastConfidence(): Float? = withContext(inferenceContext) {
        if (handle == 0L) null else lastConfidenceNative(handle).takeIf { !it.isNaN() }
    }

    fun cancel() {
        if(handle == 0L) return
        cancelNative(handle)
    }

    suspend fun close() = withContext(inferenceContext) {
        if(handle != 0L) {
            closeNative(handle)
        }
        handle = 0L
    }

    /** [threads] <= 0: the engine's default (half the cores, at most 4). */
    private external fun openNative(path: String, threads: Int): Long

    companion object {
        /** 1.13.0: CPU threads for models loaded from now on (0 = engine default); see [org.futo.voiceinput.shared.CpuThreads]. */
        @Volatile
        var threads: Int = 0

        /** Upstream's value (3.2 s). */
        const val SHORTEST_AUDIO_CONTEXT = 160
    }
    private external fun offlineInferNative(handle: Long, samples: FloatArray, prompt: String, languages: Array<String>, bailLanguages: Array<String>): String?
    private external fun startStreamNative(handle: Long, prompt: String, languages: Array<String>, bailLanguages: Array<String>, tier: Int): Boolean
    private external fun feedStreamNative(handle: Long, samples: FloatArray): Boolean
    private external fun stopStreamNative(handle: Long, finalize: Boolean): String?
    private external fun cancelNative(handle: Long)
    private external fun detectedLanguageNative(handle: Long): String?
    private external fun lastWordsNative(handle: Long): String?
    private external fun setMinAudioContextNative(handle: Long, frames: Int)
    private external fun lastConfidenceNative(handle: Long): Float
    private external fun closeNative(handle: Long)
}
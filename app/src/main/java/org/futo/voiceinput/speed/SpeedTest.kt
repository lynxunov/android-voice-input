package org.futo.voiceinput.speed

import android.content.Context
import android.os.Debug
import android.os.SystemClock
import android.util.Log
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.awaitCancellation
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.futo.voiceinput.LynxVoiceInputApplication
import org.futo.voiceinput.models.withSafStorage
import org.futo.voiceinput.settings.CPU_THREADS
import org.futo.voiceinput.settings.getSetting
import org.futo.voiceinput.shared.ALL_MODELS
import org.futo.voiceinput.shared.CpuThreads
import org.futo.voiceinput.shared.ggml.InferenceCancelledException
import org.futo.voiceinput.shared.ggml.WhisperGGML
import org.futo.voiceinput.shared.types.Language
import org.futo.voiceinput.shared.types.ModelLoader
import org.futo.voiceinput.shared.types.toWhisperString

/**
 * Fork 1.15.0: measures the chosen models on this phone. Uses the engine exactly like a dictation does (whole recording at
 * once), on a bundled sentence (assets/speedtest_*.pcm, 16 kHz 16-bit mono), so nothing has to be recorded.
 */
object SpeedTest {
    data class Progress(val modelId: String?, val threads: Int, val step: Int, val steps: Int)

    /** Models that have a file. */
    fun available(context: Context): List<ModelLoader> = ALL_MODELS.filter { runCatching { it.withSafStorage(context).exists(context) }.getOrDefault(false) }

    private fun sample(context: Context, german: Boolean): FloatArray {
        val b = context.assets.open(if (german) "speedtest_de.pcm" else "speedtest_en.pcm").use { it.readBytes() }
        return FloatArray(b.size / 2) { ((b[2 * it + 1].toInt() shl 8) or (b[2 * it].toInt() and 0xff)) / 32767f }
    }

    /** [onRun] gets every finished measurement. Cancelling the coroutine stops the running decode. */
    suspend fun run(context: Context, models: List<ModelLoader>, languages: Set<Language>, onProgress: (Progress) -> Unit, onRun: (SpeedPlan.Run) -> Unit) =
        withContext(Dispatchers.Default) {
            val auto = CpuThreads.resolve(0)
            val counts = SpeedPlan.threadCounts(Runtime.getRuntime().availableProcessors(), auto)
            onProgress(Progress(null, 0, 0, models.size * counts.size))
            LynxVoiceInputApplication.getModelManager(context)?.cleanUp()   // loads the library, frees models of the last dictation
            try {
                for ((m, model) in models.withIndex()) {
                    val german = Language.German in model.caps.supportedLanguages && (Language.German in languages || Language.English !in model.caps.supportedLanguages)
                    val audio = sample(context, german)
                    val runs = ArrayList<SpeedPlan.Run>()
                    for ((k, threads) in counts.withIndex()) {
                        ensureActive()
                        if (SpeedPlan.giveUp(runs)) break
                        onProgress(Progress(model.id, threads, m * counts.size + k + 1, models.size * counts.size))
                        val r = measure(context, model, threads, audio, if (german) Language.German else Language.English)
                        runs.add(r); onRun(r)
                    }
                }
            } finally {
                WhisperGGML.threads = CpuThreads.resolve(context.getSetting(CPU_THREADS))
            }
        }

    private suspend fun measure(context: Context, model: ModelLoader, threads: Int, audio: FloatArray, language: Language): SpeedPlan.Run {
        val audioMs = audio.size / 16L
        var ggml: WhisperGGML? = null
        try {
            val before = Debug.getPss()
            WhisperGGML.threads = threads
            var t = SystemClock.elapsedRealtime()
            ggml = model.withSafStorage(context).loadGGML(context)
            val load = SystemClock.elapsedRealtime() - t
            var best = Long.MAX_VALUE
            var text = ""
            // the first pass also warms the caches; the better of two counts, unless one already takes ages
            for (pass in 0 until 2) {
                t = SystemClock.elapsedRealtime()
                text = infer(ggml, audio, language)
                best = minOf(best, SystemClock.elapsedRealtime() - t)
                if (best > 2 * audioMs) break
            }
            val ram = (Debug.getPss() - before).coerceAtLeast(0) * 1024
            return SpeedPlan.Run(model.id, threads, load, best, audioMs, ram, text)
        } catch (e: CancellationException) {
            throw e
        } catch (e: InferenceCancelledException) {
            throw CancellationException("stopped")
        } catch (e: Exception) {
            Log.w("SpeedTest", "${model.id}: ${e.javaClass.simpleName}")
            return SpeedPlan.Run(model.id, threads, 0, -1, audioMs, 0, "")
        } finally {
            withContext(NonCancellable) { ggml?.close() }
        }
    }

    /** A cancelled coroutine cannot interrupt native code by itself, so a watcher tells the engine to stop. */
    private suspend fun infer(ggml: WhisperGGML, audio: FloatArray, language: Language): String = coroutineScope {
        val watcher = launch { try { awaitCancellation() } finally { ggml.cancel() } }
        try {
            ggml.infer(flowOf(audio), "", arrayOf(language.toWhisperString()), arrayOf(), {}, tier = 3)
        } finally {
            watcher.cancel()
        }
    }
}

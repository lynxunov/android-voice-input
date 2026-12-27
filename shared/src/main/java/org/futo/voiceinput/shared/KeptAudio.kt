package org.futo.voiceinput.shared

import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.flow

/**
 * Fork 1.15.0: the current recording, kept in memory only, so that it can be recognised again if the engine fails or
 * finds no words. Never written to storage. [clear] overwrites the samples before letting them go.
 * 16-bit samples (32 KB per second); recordings longer than [maxSamples] are not kept.
 */
class KeptAudio(private val maxSamples: Int = 16000 * 60 * 20) {
    private val parts = ArrayList<ShortArray>()
    private var total = 0
    private var overflow = false

    /** Speech heard while recording (30 ms frames of the speech detector). */
    @Volatile var speechFrames = 0

    @Synchronized fun add(samples: ShortArray, n: Int) {
        if (overflow || n <= 0) return
        if (total + n > maxSamples) { wipe(); overflow = true; return }
        parts.add(samples.copyOf(n)); total += n
    }

    /** The pause button: a chunk boundary (an empty part, like in the live stream). */
    @Synchronized fun mark() { if (!overflow && total > 0) parts.add(ShortArray(0)) }

    val seconds: Int @Synchronized get() = total / 16000
    val hasSpeech: Boolean get() = speechFrames >= MIN_SPEECH_FRAMES
    @Synchronized fun isEmpty() = total == 0

    /** The recording as the live stream delivered it. */
    fun asFlow(): Flow<FloatArray> {
        val copy = synchronized(this) { parts.toList() }
        return flow { for (p in copy) emit(pcmToFloats(p, p.size)) }
    }

    @Synchronized fun clear() { wipe(); overflow = false; speechFrames = 0 }

    private fun wipe() { for (p in parts) p.fill(0); parts.clear(); total = 0 }

    companion object { const val MIN_SPEECH_FRAMES = 20 }   // 0.6 s
}

// Fork: 16-bit PCM -> float without boxing (the old slice().map{}.toFloatArray() allocated a List<Float> of
// 1600 boxed values ten times a second while recording).
internal fun pcmToFloats(samples: ShortArray, n: Int): FloatArray {
    val out = FloatArray(n)
    val scale = 1.0f / Short.MAX_VALUE.toFloat()
    for (i in 0 until n) out[i] = samples[i] * scale
    return out
}

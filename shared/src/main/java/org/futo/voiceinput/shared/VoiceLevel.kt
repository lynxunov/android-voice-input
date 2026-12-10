package org.futo.voiceinput.shared

import kotlin.math.log10
import kotlin.math.pow
import kotlin.math.sqrt

/**
 * Fork 1.12.0: loudness of the *voice* for the recording animation, instead of the loudness of everything the
 * microphone hears. Per 30 ms frame:
 *  - background = the level that fills the last 4 s: its 10th percentile in quiet surroundings, its median while
 *    background sound fills the pauses (level range < [BACKGROUND_RANGE_DB], the same check as the pause logic);
 *  - voice = the power above that background, kept only where the speech detector hears speech (a door slam,
 *    a beat or a song without singing does not make the circle grow; a voice above music does).
 * [magnitude] maps the voice level of the frames since the last call to 0..1 with upstream's curve.
 */
class VoiceLevel {
    private val levels = FloatArray(WINDOW)      // dB per frame, ring
    private val sorted = FloatArray(WINDOW)
    private var pos = 0
    private var count = 0
    private var sumVoicePow = 0.0
    private var frames = 0

    /** True while background sound fills the pauses (the same check the pause logic uses); shown while recording. */
    var background = false
        private set

    /** [power] = mean square of one 30 ms frame (samples scaled to -1..1); [speech] = the detector's decision. */
    fun frame(power: Double, speech: Boolean) {
        val db = (10.0 * log10(power + 1e-12)).toFloat()
        levels[pos] = db
        pos = (pos + 1) % WINDOW
        if (count < WINDOW) count++
        levels.copyInto(sorted, 0, 0, count)
        java.util.Arrays.sort(sorted, 0, count)
        val p10 = sorted[(count - 1) / 10]
        val p50 = sorted[(count - 1) / 2]
        val p90 = sorted[((count - 1) * 9) / 10]
        background = count >= MIN_FRAMES && p90 - p10 < BACKGROUND_RANGE_DB
        val floorDb = if (background) p50 else p10
        val floorPow = 10.0.pow(floorDb / 10.0)
        var voice = power - floorPow
        if (voice < 0.0 || count < MIN_FRAMES && !speech) voice = 0.0
        if (!speech) voice *= NON_SPEECH_WEIGHT
        sumVoicePow += voice
        frames++
    }

    /** Frame power of [n] 16-bit samples starting at [off]. */
    fun frame(samples: ShortArray, off: Int, n: Int, speech: Boolean) {
        var s = 0.0
        for (i in off until off + n) { val v = samples[i] / 32767.0; s += v * v }
        frame(if (n > 0) s / n else 0.0, speech)
    }

    /** 0..1 for the frames since the last call (0 if there were none). */
    fun magnitude(): Float {
        val rms = if (frames > 0) sqrt(sumVoicePow / frames) else 0.0
        sumVoicePow = 0.0
        frames = 0
        return (1.0f - 0.1f.pow(24.0f * rms.toFloat())).coerceIn(0f, 1f)
    }

    companion object {
        private const val WINDOW = 133             // 4 s of 30 ms frames
        private const val MIN_FRAMES = 33          // 1 s before the background estimate is used
        const val BACKGROUND_RANGE_DB = 20f
        const val NON_SPEECH_WEIGHT = 0.0       // the circle curve is steep: even 10 % of a loud non-voice sound showed
    }
}

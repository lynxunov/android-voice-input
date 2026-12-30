package org.futo.voiceinput.shared

import kotlin.math.log10
import kotlin.math.pow
import kotlin.math.sqrt

/**
 * Fork 1.12.0 / 1.13.0: loudness of the *voice* for the recording animation, instead of the loudness of everything the
 * microphone hears. Per 30 ms frame:
 *  - background = the level that fills the last 4 s: its 10th percentile in quiet surroundings, its median while
 *    background sound fills the pauses (level range < [BACKGROUND_RANGE_DB], the same check as the pause logic);
 *  - voice = the power above that background, weighted by how voice-like the frame is (1.13.0):
 *      the speech detector (WebRTC VAD) must hear speech - it also fires on clicks, knocks, water, engines … so
 *      the frame must also be *voiced*: periodic with a pitch of 70-400 Hz (normalised autocorrelation of the
 *      70-900 Hz band, at 8 kHz) and with most of its energy below ~1 kHz (whistles, birds, alarms, hiss: no);
 *      a sound that stays voiced for 750 ms without a break (siren, horn, bells, a held tone) is not speech -
 *      speech always has consonants and pauses in between.
 *    Measured on everyday sounds (ESC-50) alone: mean circle size 0.53 -> 0.09; speech between such sounds:
 *    correlation with the true voice 0.59 -> 0.70; clean speech unchanged (see FORK.md 1.13.0, sim2/vl3.py).
 * [magnitude] maps the voice level of the frames since the last call to 0..1 with upstream's curve.
 */
class VoiceLevel {
    private val levels = FloatArray(WINDOW)      // dB per frame, ring
    private val sorted = FloatArray(WINDOW)
    private var pos = 0
    private var count = 0
    private var sumVoicePow = 0.0
    private var frames = 0
    private var lastMagnitude = 0f

    // voicing analysis (1.13.0)
    private val hp = Biquad(0.9807500622457402, -1.9615001244914805, 0.9807500622457402, -1.961129530052878, 0.9618707189300826)
    private val lp1 = Biquad(0.0006390282088877579, 0.0012780564177755159, 0.0006390282088877579, -1.4217492524396778, 0.5154150310306709)
    private val lp2 = Biquad(1.0, 2.0, 1.0, -1.6569184199330862, 0.7660772984051359)
    private val band = DoubleArray(2 * HALF)     // previous + current frame of the 70-900 Hz band at 8 kHz
    private var analysed = 0
    private val work = DoubleArray(2 * HALF)
    private val squares = DoubleArray(2 * HALF + 1)
    private val voicedRun = BooleanArray(RUN_FRAMES)
    private var runPos = 0
    private var voicedInRun = 0

    /** True while something steady fills the pauses, however quiet: also the hiss of a silent room (used for the level only). */
    var background = false
        private set

    /**
     * 1.16.0: background sound worth telling the user about. Before, [background] itself was shown - which is also true in
     * a silent room when nobody speaks, because then nothing changes in level. Now the sound must be audible (its quiet
     * moments above [NOTICE_MIN_DB]) and close enough to the voice to disturb ([NOTICE_BELOW_VOICE_DB]), for 1.5 s.
     */
    var backgroundNotice = false
        private set
    private var voiceDb = Float.NaN     // recent level of voiced frames
    private var noticeRun = 0

    /** Last voicing values (for tests / tuning). */
    var lastPeriodicity = 0.0
        private set
    var lastLowShare = 0.0
        private set

    /** [power] = mean square of one 30 ms frame (samples scaled to -1..1); [speech] = the detector's decision.
     *  Without the samples there is no voicing check: speech frames count fully (1.12.0 behaviour). */
    fun frame(power: Double, speech: Boolean) = addFrame(power, if (speech) 1.0 else 0.0, speech)

    /** One 30 ms frame of [n] (= 480) 16-bit samples starting at [off]; [speech] = the detector's decision. */
    fun frame(samples: ShortArray, off: Int, n: Int, speech: Boolean) {
        var s = 0.0
        var eHp = 0.0
        var eLp = 0.0
        val half = n / 2
        // shift the band history: the current frame becomes the previous one
        System.arraycopy(band, HALF, band, 0, HALF)
        for (i in 0 until n) {
            val v = samples[off + i] / 32767.0
            s += v * v
            val h = hp.step(v)
            val l = lp2.step(lp1.step(h))
            eHp += h * h
            eLp += l * l
            if (i % 2 == 0 && i / 2 < HALF) band[HALF + i / 2] = l
        }
        if (half < HALF) java.util.Arrays.fill(band, HALF + half, 2 * HALF, 0.0)
        analysed++
        val low = if (eHp > 1e-10) eLp / eHp else 0.0     // (filter tails in digital silence: no meaning)
        val periodic = if (analysed >= 2) periodicity() else 0.0
        lastPeriodicity = periodic
        lastLowShare = low

        // a sound that stays voiced for RUN_FRAMES frames without a break is not speech
        val voiced = speech && periodic > 0.7 && low > 0.5
        if (voicedRun[runPos]) voicedInRun--
        voicedRun[runPos] = voiced
        if (voiced) voicedInRun++
        runPos = (runPos + 1) % RUN_FRAMES
        val held = voicedInRun > RUN_FRAMES * 0.9

        val weight = if (!speech || held) 0.0 else VOICE_GAIN * ramp(periodic, 0.6, 0.8) * ramp(low, 0.5, 0.7)
        addFrame(if (n > 0) s / n else 0.0, weight, speech)
    }

    private fun addFrame(power: Double, weight: Double, speech: Boolean) {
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
        if (weight > 0.5) voiceDb = if (voiceDb.isNaN()) db else voiceDb + (db - voiceDb) * 0.05f
        val limit = maxOf(NOTICE_MIN_DB, (if (voiceDb.isNaN()) DEFAULT_VOICE_DB else voiceDb) - NOTICE_BELOW_VOICE_DB)
        noticeRun = if (background && p10 > limit) minOf(noticeRun + 1, NOTICE_ON) else maxOf(noticeRun - 1, 0)
        if (noticeRun == NOTICE_ON) backgroundNotice = true
        if (noticeRun == 0) backgroundNotice = false
        val floorDb = if (background) p50 else p10
        val floorPow = 10.0.pow(floorDb / 10.0)
        var voice = power - floorPow
        if (voice < 0.0 || count < MIN_FRAMES && !speech) voice = 0.0
        sumVoicePow += voice * weight
        frames++
    }

    /** Largest normalised autocorrelation of the band signal over pitch lags 70-400 Hz (at 8 kHz: lags 20-114). */
    private fun periodicity(): Double {
        val n = 2 * HALF
        var mean = 0.0
        for (v in band) mean += v
        mean /= n
        val w = work
        for (i in 0 until n) w[i] = band[i] - mean
        // prefix sums of squares: energy of w[a until b] = sq[b] - sq[a]
        val sq = squares
        sq[0] = 0.0
        for (i in 0 until n) sq[i + 1] = sq[i] + w[i] * w[i]
        if (sq[n] < 1e-12) return 0.0
        var best = 0.0
        for (lag in MIN_LAG..MAX_LAG) {
            var d = 0.0
            for (i in 0 until n - lag) d += w[i] * w[i + lag]
            if (d <= 0.0) continue
            val e1 = sq[n - lag]
            val e2 = sq[n] - sq[lag]
            val v = d / sqrt(e1 * e2 + 1e-30)
            if (v > best) best = v
        }
        return best
    }

    /** 0..1 for the frames since the last call (the previous value if there were none). */
    fun magnitude(): Float {
        if (frames == 0) return lastMagnitude
        val rms = sqrt(sumVoicePow / frames)
        sumVoicePow = 0.0
        frames = 0
        lastMagnitude = (1.0f - 0.1f.pow(24.0f * rms.toFloat())).coerceIn(0f, 1f)
        return lastMagnitude
    }

    /** Direct form II transposed biquad (as scipy's sosfilt), a0 = 1. */
    private class Biquad(val b0: Double, val b1: Double, val b2: Double, val a1: Double, val a2: Double) {
        private var z1 = 0.0
        private var z2 = 0.0
        fun step(x: Double): Double {
            val y = b0 * x + z1
            z1 = b1 * x - a1 * y + z2
            z2 = b2 * x - a2 * y
            return y
        }
    }

    companion object {
        private const val WINDOW = 133             // 4 s of 30 ms frames
        private const val MIN_FRAMES = 33          // 1 s before the background estimate is used
        const val BACKGROUND_RANGE_DB = 20f
        const val NOTICE_MIN_DB = -46f
        const val NOTICE_BELOW_VOICE_DB = 20f
        private const val DEFAULT_VOICE_DB = -18f  // before anybody has spoken
        private const val NOTICE_ON = 50           // frames (1.5 s) to switch the notice on, and off again
        private const val HALF = 240               // one 30 ms frame at 8 kHz
        private const val MIN_LAG = 20             // 400 Hz at 8 kHz
        private const val MAX_LAG = 114            // 70 Hz
        private const val RUN_FRAMES = 25          // 750 ms
        /** Voiced frames are only part of speech (consonants and pauses count 0): +3 dB keeps the circle as large as before. */
        private const val VOICE_GAIN = 2.0

        private fun ramp(v: Double, lo: Double, hi: Double) = ((v - lo) / (hi - lo)).coerceIn(0.0, 1.0)
    }
}

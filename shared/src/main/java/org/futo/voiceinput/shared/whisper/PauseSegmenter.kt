package org.futo.voiceinput.shared.whisper

import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.map
import kotlin.math.max

/**
 * Fork addition: splits a live 16 kHz mono sample stream into chunks at pauses between phrases.
 * Each chunk can then be language-detected and transcribed on its own (mixed-language dictation).
 *
 * The pause decision uses WebRTC speech detection (not loudness): quiet or fast speech is never mistaken
 * for silence, and only audio the detector calls non-speech is discarded. An empty array in the input is a
 * "pause marker" and closes the current chunk immediately.
 *
 * Background music or noise keeps the detector saying "speech" through the speaker's pauses, so a recording
 * would only be cut at the 25 s limit - and a chunk that holds two languages is transcribed in one of them.
 * Once a chunk is longer than [LEVEL_GATE_AFTER_MS], a pause is also accepted where the level stays
 * [LEVEL_GATE_DB] dB below the recent speech level (90th percentile of the last 4 s). Such a cut keeps every
 * sample (nothing is dropped, since the detector still calls it speech).
 *
 * 1.10.0: the gate only acts while background sound fills the pauses, i.e. while the level range of the last
 * 4 s (90th minus 10th percentile) is below [LEVEL_GATE_MAX_RANGE_DB]. In quiet surroundings the pauses are
 * real silence (range 31-46 dB median in the simulation) and the detector alone decides, as without the gate: there the gate only cut
 * phrases at soft syllables (more, shorter chunks, less context; simulation: WER 0.111 -> 0.099 on real speech).
 */
private const val SAMPLE_RATE = 16000
private const val FRAME = 480                          // 30 ms, the detector's frame size
private const val DEFAULT_GAP_MS = 350
private const val MIN_SPEECH_FRAMES = 27               // a chunk needs >= 0.8 s of speech, else it merges forward
// 1.16.0: after a long pause a phrase stands on its own even if it is shorter than that ("Bis morgen." is 0.6 s): merged with
// the next one, which may be in another language, both were written in one language
private const val SHORT_PHRASE_FRAMES = 9              // 0.27 s of speech
const val SHORT_PHRASE_GAP_MS = 700
/**
 * 1.17.0, several languages in one recording: any phrase of 0.27 s or more stands on its own after a pause of this length
 * (and pauses hidden by background sound count after [LANGUAGE_GATE_AFTER_MS]). Whoever speaks briskly says "Dies ist ein
 * Test." in 0.7 s; with less than 0.8 s it was glued to the next phrase unless the pause was 0.7 s. Phrases of the same
 * language are put together again afterwards (LanguageGrouper, PhraseGroup).
 * Measured with Parakeet Ultra, brisk sentences, 0.5-0.7 s between them: 17.6 -> 6.4 % word errors. 240 ms / 1.5 s cut more
 * words off longer sentences (real callers 11.4 % instead of 9.9 %).
 */
const val LANGUAGE_GAP_MS = 300
const val LANGUAGE_GATE_AFTER_MS = 3000
private const val TAIL_SAMPLES = SAMPLE_RATE / 10      // 100 ms of silence kept after speech
private const val HEAD_SAMPLES = SAMPLE_RATE * 3 / 20  // 150 ms of silence kept before the next chunk
private const val MAX_CHUNK_SAMPLES = SAMPLE_RATE * 25
const val LEVEL_GATE_DB = 9f                              // 1.9.0 simulation: 6 dB cut too often, 12 dB too rarely
// 1.10.0: 5 s -> 8 s (fewer short chunks under background sound; simulation: dictation over music 0.337 -> 0.321,
// real speech and songs unchanged, fewer decoder passes)
const val LEVEL_GATE_AFTER_MS = 8000
// 1.10.0 simulation (p90 - p10 over 4 s): music / songs / speech over music 7-16 dB (median), clean speech 31-46 dB
const val LEVEL_GATE_MAX_RANGE_DB = 20f
private const val LEVEL_WINDOW_FRAMES = 133               // 4 s of 30 ms frames
private const val MIN_LEVEL_FRAMES = 33                   // 1 s of levels before the situation check is trusted
// 1.11.0: automatic pause length under background sound (simulation: 250 ms best there, 350 ms in quiet surroundings)
const val AUTO_BACKGROUND_GAP_MS = 250

/**
 * 1.15.0: gain for the speech detector (not for recognition). WebRTC's detector has a fixed idea of loudness: speech that
 * peaks below about -30 dBFS (whispering, phone on the table, a quiet microphone) counted as "no speech", so phrases
 * were cut to bits or dropped. Quiet audio is raised to a peak of -20 dBFS, by 30 dB at most; anything louder is untouched.
 */
internal fun detectorGain(peak: Float): Float = if (peak <= 0f || peak >= 0.1f) 1f else minOf(32f, 0.1f / peak)
private const val PEAK_DECAY = 0.997f                     // per 30 ms frame: a knock is forgotten after ~10 s

private class FloatBuf {
    var data = FloatArray(SAMPLE_RATE * 8)
    var size = 0

    fun append(chunk: FloatArray) {
        if (size + chunk.size > data.size) data = data.copyOf(max(data.size * 2, size + chunk.size))
        chunk.copyInto(data, size)
        size += chunk.size
    }

    fun copy(from: Int, to: Int) = data.copyOfRange(from, to)

    fun dropFirst(n: Int) {
        data.copyInto(data, 0, n, size)
        size -= n
    }
}

/** Frame-wise speech decision for 30 ms frames (480 samples, 16 kHz, 16-bit). Pluggable so the logic is testable on the JVM. */
interface FrameSpeechDetector : AutoCloseable {
    fun isSpeech(frame: ShortArray): Boolean
}

/** A chunk of speech plus the pause (ms) between the end of the previous speech and its start. */
class TimedChunk(val samples: FloatArray, val gapBeforeMs: Int)

/** Gap reported after the pause button was used: a deliberate break, not a thinking pause. */
const val GAP_AFTER_PAUSE_BUTTON_MS = 60_000

fun Flow<FloatArray>.segmentByPauses(
    gapMs: Int = DEFAULT_GAP_MS,
    accept: ((FloatArray) -> Boolean)? = null,
): Flow<FloatArray> = segmentByPausesTimed(gapMs, accept).map { it.samples }

/**
 * [accept] may veto a finished chunk (e.g. "not speech"). If every chunk of a recording is vetoed, the
 * longest vetoed one is still emitted, so a wrong veto can never swallow a whole recording.
 */
fun Flow<FloatArray>.segmentByPausesTimed(
    gapMs: Int = DEFAULT_GAP_MS,
    accept: ((FloatArray) -> Boolean)? = null,
    levelGateDb: Float = LEVEL_GATE_DB,
    levelGateAfterMs: Int = LEVEL_GATE_AFTER_MS,
    levelGateMaxRangeDb: Float = LEVEL_GATE_MAX_RANGE_DB,
    backgroundGapMs: Int = 0,
    shortPhraseGapMs: Int = max(gapMs, SHORT_PHRASE_GAP_MS),
    detectorFactory: () -> FrameSpeechDetector = ::createWebRtcSpeechDetector,
): Flow<TimedChunk> {
    val upstream = this
    val frameMs = FRAME * 1000 / SAMPLE_RATE
    val gapFrames = max(2, (gapMs + frameMs - 1) / frameMs)
    // 1.11.0 automatic pause length: under background sound (same check as the level gate) a shorter pause splits
    val bgGapFrames = if (backgroundGapMs > 0) minOf(gapFrames, max(2, (backgroundGapMs + frameMs - 1) / frameMs)) else gapFrames
    val longPauseFrames = max(2, shortPhraseGapMs / frameMs)
    val trackLevels = levelGateDb > 0f || bgGapFrames < gapFrames
    val levelGateAfterSamples = levelGateAfterMs.toLong() * SAMPLE_RATE / 1000
    return flow {
        val vad = detectorFactory()
        val frame = ShortArray(FRAME)
        val buf = FloatBuf()
        // level gate (see the class comment): recent frame levels in dB, a ring of LEVEL_WINDOW_FRAMES
        val levels = FloatArray(LEVEL_WINDOW_FRAMES)
        val sorted = FloatArray(LEVEL_WINDOW_FRAMES)
        var levelCount = 0
        var peak = 0f                 // recent peak level, for [detectorGain]
        var levelPos = 0
        var gatedSilentRun = 0
        var gatedSpeechEnd = 0
        var absBase = 0L              // absolute index (samples since the start) of buf[0]
        var scanned = 0
        var speechFrames = 0
        var silentRun = 0
        var lastSpeechEnd = 0
        var firstSpeechAbs = -1L      // absolute start of the first speech frame of the current chunk
        var prevSpeechEndAbs = -1L    // absolute end of the speech of the last emitted chunk
        var afterPauseButton = false
        var shortRefused = 0          // speech frames of a short phrase [accept] refused: it stays with what follows
        var emitted = 0
        var vetoed: TimedChunk? = null

        fun gapFor(chunkFirstSpeechAbs: Long): Int = when {
            afterPauseButton -> GAP_AFTER_PAUSE_BUTTON_MS
            prevSpeechEndAbs < 0 || chunkFirstSpeechAbs < 0 -> 0
            else -> ((chunkFirstSpeechAbs - prevSpeechEndAbs) * 1000 / SAMPLE_RATE).toInt().coerceAtLeast(0)
        }

        suspend fun offer(chunk: FloatArray, speechEndAbs: Long) {
            val timed = TimedChunk(chunk, gapFor(firstSpeechAbs))
            if (accept == null || accept(chunk)) {
                emit(timed)
                emitted++
                prevSpeechEndAbs = speechEndAbs
                afterPauseButton = false
            } else if (chunk.size > (vetoed?.samples?.size ?: 0)) {
                vetoed = timed
            }
        }

        fun resetChunk() { shortRefused = 0; speechFrames = 0; silentRun = 0; lastSpeechEnd = 0; firstSpeechAbs = -1L; gatedSilentRun = 0; gatedSpeechEnd = 0 }

        fun frameLevelDb(from: Int): Float {
            var sum = 0.0
            for (i in from until from + FRAME) { val v = buf.data[i]; sum += v * v }
            return (10.0 * kotlin.math.log10(sum / FRAME + 1e-12)).toFloat()
        }

        // Sorts the recent levels; then sorted[p90] is the recent speech level and sorted[p10] the floor.
        fun sortRecentLevels() {
            levels.copyInto(sorted, 0, 0, levelCount)
            java.util.Arrays.sort(sorted, 0, levelCount)
        }

        fun standsAlone(): Boolean {
            if (speechFrames < SHORT_PHRASE_FRAMES || silentRun < longPauseFrames || speechFrames == shortRefused) return false
            if (accept == null || accept(buf.copy(0, minOf(buf.size, lastSpeechEnd + TAIL_SAMPLES)))) return true
            shortRefused = speechFrames
            return false
        }

        try {
            upstream.collect { chunk ->
                if (chunk.isEmpty()) {
                    // Pause marker: close the current chunk now, whatever its length.
                    if (speechFrames > 0 && buf.size > 0) offer(buf.copy(0, buf.size), absBase + lastSpeechEnd)
                    absBase += buf.size
                    buf.dropFirst(buf.size)
                    scanned = 0; resetChunk()
                    afterPauseButton = true
                    return@collect
                }
                buf.append(chunk)
                while (buf.size - scanned >= FRAME) {
                    peak *= PEAK_DECAY
                    for (i in 0 until FRAME) peak = max(peak, kotlin.math.abs(buf.data[scanned + i]))
                    val gain = detectorGain(peak)
                    for (i in 0 until FRAME) frame[i] = ((buf.data[scanned + i] * gain).coerceIn(-1f, 1f) * Short.MAX_VALUE).toInt().toShort()
                    val speech = vad.isSpeech(frame)
                    val level = if (trackLevels) frameLevelDb(scanned) else 0f
                    val frameStartAbs = absBase + scanned
                    scanned += FRAME
                    if (speech) {
                        if (firstSpeechAbs < 0) firstSpeechAbs = frameStartAbs
                        speechFrames++
                        silentRun = 0
                        lastSpeechEnd = scanned
                    } else {
                        silentRun++
                    }
                    var curGap = gapFrames
                    if (trackLevels) {
                        levels[levelPos] = level
                        levelPos = (levelPos + 1) % LEVEL_WINDOW_FRAMES
                        if (levelCount < LEVEL_WINDOW_FRAMES) levelCount++
                        sortRecentLevels()
                        val p90 = sorted[((levelCount - 1) * 9) / 10]
                        val p10 = sorted[(levelCount - 1) / 10]
                        // quiet surroundings (large range): the detector alone decides (<= 0 turns this check off)
                        val quiet = levelGateMaxRangeDb > 0f && p90 - p10 >= levelGateMaxRangeDb
                        if (!quiet && levelGateMaxRangeDb > 0f && levelCount >= MIN_LEVEL_FRAMES) curGap = bgGapFrames
                        val loud = speech && (level > p90 - levelGateDb || quiet)
                        if (levelGateDb <= 0f) {
                            // gate off: only the automatic pause length uses the levels
                        } else if (loud) {
                            gatedSilentRun = 0
                            gatedSpeechEnd = scanned
                        } else {
                            gatedSilentRun++
                        }
                    }

                    if (levelGateDb > 0f && speechFrames >= MIN_SPEECH_FRAMES && silentRun < curGap &&
                        gatedSilentRun >= curGap && scanned >= levelGateAfterSamples && gatedSpeechEnd > 0) {
                        // Pause under background sound: cut after the louder speech, keep every sample.
                        val cut = minOf(scanned, gatedSpeechEnd + TAIL_SAMPLES)
                        offer(buf.copy(0, cut), absBase + gatedSpeechEnd)
                        buf.dropFirst(cut)
                        absBase += cut
                        scanned -= cut
                        resetChunk()
                    } else if (silentRun >= curGap && speechFrames >= MIN_SPEECH_FRAMES || standsAlone()) {
                        val cut = minOf(buf.size, lastSpeechEnd + TAIL_SAMPLES)
                        val speechEndAbs = absBase + lastSpeechEnd
                        offer(buf.copy(0, cut), speechEndAbs)
                        val keepFrom = maxOf(cut, scanned - HEAD_SAMPLES).coerceAtMost(scanned)
                        buf.dropFirst(keepFrom)
                        absBase += keepFrom
                        scanned -= keepFrom
                        resetChunk()
                    } else if (scanned >= MAX_CHUNK_SAMPLES) {
                        offer(buf.copy(0, scanned), absBase + max(lastSpeechEnd, 0))
                        absBase += scanned
                        buf.dropFirst(scanned)
                        scanned = 0
                        resetChunk()
                    } else if (speechFrames == 0 && scanned > HEAD_SAMPLES) {
                        // Long silence before the next phrase: keep only a short lead-in instead of seconds of nothing.
                        val drop = scanned - HEAD_SAMPLES
                        buf.dropFirst(drop)
                        absBase += drop
                        scanned -= drop
                    }
                }
            }

            // Remainder: keep it if it holds speech (or if nothing was emitted at all, like the classic path).
            if (buf.size > 0 && (speechFrames > 0 || (emitted == 0 && vetoed == null))) offer(buf.copy(0, buf.size), absBase + max(lastSpeechEnd, 0))
            if (emitted == 0) vetoed?.let { emit(it) }
        } finally {
            try { vad.close() } catch (_: Exception) { }
        }
    }
}

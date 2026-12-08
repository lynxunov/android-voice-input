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
 */
private const val SAMPLE_RATE = 16000
private const val FRAME = 480                          // 30 ms, the detector's frame size
private const val DEFAULT_GAP_MS = 350
private const val MIN_SPEECH_FRAMES = 27               // a chunk needs >= 0.8 s of speech, else it merges forward
private const val TAIL_SAMPLES = SAMPLE_RATE / 10      // 100 ms of silence kept after speech
private const val HEAD_SAMPLES = SAMPLE_RATE * 3 / 20  // 150 ms of silence kept before the next chunk
private const val MAX_CHUNK_SAMPLES = SAMPLE_RATE * 25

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
    detectorFactory: () -> FrameSpeechDetector = ::createWebRtcSpeechDetector,
): Flow<TimedChunk> {
    val upstream = this
    val gapFrames = max(2, (gapMs + FRAME * 1000 / SAMPLE_RATE - 1) / (FRAME * 1000 / SAMPLE_RATE))
    return flow {
        val vad = detectorFactory()
        val frame = ShortArray(FRAME)
        val buf = FloatBuf()
        var absBase = 0L              // absolute index (samples since the start) of buf[0]
        var scanned = 0
        var speechFrames = 0
        var silentRun = 0
        var lastSpeechEnd = 0
        var firstSpeechAbs = -1L      // absolute start of the first speech frame of the current chunk
        var prevSpeechEndAbs = -1L    // absolute end of the speech of the last emitted chunk
        var afterPauseButton = false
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

        fun resetChunk() { speechFrames = 0; silentRun = 0; lastSpeechEnd = 0; firstSpeechAbs = -1L }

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
                    for (i in 0 until FRAME) frame[i] = (buf.data[scanned + i].coerceIn(-1f, 1f) * Short.MAX_VALUE).toInt().toShort()
                    val speech = vad.isSpeech(frame)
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

                    if (speechFrames >= MIN_SPEECH_FRAMES && silentRun >= gapFrames) {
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

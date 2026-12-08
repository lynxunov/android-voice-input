package org.futo.voiceinput.shared.whisper

import com.konovalov.vad.Vad
import com.konovalov.vad.config.FrameSize
import com.konovalov.vad.config.Mode
import com.konovalov.vad.config.Model
import com.konovalov.vad.config.SampleRate

/** WebRTC GMM voice-activity detector (same library and settings the segmenter used before it became pluggable). */
internal fun createWebRtcSpeechDetector(): FrameSpeechDetector {
    val vad = Vad.builder().setModel(Model.WEB_RTC_GMM).setMode(Mode.NORMAL)
        .setFrameSize(FrameSize.FRAME_SIZE_480).setSampleRate(SampleRate.SAMPLE_RATE_16K)
        .setSpeechDurationMs(60).setSilenceDurationMs(90).build()
    return object : FrameSpeechDetector {
        override fun isSpeech(frame: ShortArray) = vad.isSpeech(frame)
        override fun close() = vad.close()
    }
}

package org.futo.voiceinput.shared.whisper
// JVM test stand-in for the native WebRTC detector: energy threshold.
internal fun createWebRtcSpeechDetector(): FrameSpeechDetector = object : FrameSpeechDetector {
    override fun isSpeech(frame: ShortArray) = frame.maxOf { kotlin.math.abs(it.toInt()) } > 0.05f * 32767
    override fun close() {}
}

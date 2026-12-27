package com.konovalov.vad
import com.konovalov.vad.config.*
interface VadModel : AutoCloseable { fun isSpeech(audio: ShortArray): Boolean }
object NativeVad {
    @JvmStatic external fun create(mode: Int): Long
    @JvmStatic external fun process(h: Long, f: ShortArray): Boolean
    @JvmStatic external fun free(h: Long)
}
class VadBuilder {
    private var mode = 0; private var speechMs = 0; private var silenceMs = 0
    fun setModel(m: Model) = this
    fun setMode(m: Mode) = apply { mode = m.value }
    fun setFrameSize(f: FrameSize) = this
    fun setSampleRate(s: SampleRate) = this
    fun setSpeechDurationMs(ms: Int) = apply { speechMs = ms }
    fun setSilenceDurationMs(ms: Int) = apply { silenceMs = ms }
    fun build(): VadModel = object : VadModel {
        val h = NativeVad.create(mode); val maxSpeech = speechMs / 30; val maxSilence = silenceMs / 30
        var speech = 0; var silence = 0
        override fun isSpeech(audio: ShortArray): Boolean {
            if (NativeVad.process(h, audio)) {
                if (speech <= maxSpeech) speech++
                if (speech > maxSpeech) { silence = 0; return true }
            } else {
                if (silence <= maxSilence) silence++
                if (silence > maxSilence) { speech = 0; return false } else if (speech > maxSpeech) return true
            }
            return false
        }
        override fun close() = NativeVad.free(h)
    }
}
object Vad { @JvmStatic fun builder() = VadBuilder() }

package com.konovalov.vad
import com.konovalov.vad.config.*
import com.konovalov.vad.models.VadModel
class VadBuilder {
    fun setModel(m: Model) = this
    fun setMode(m: Mode) = this
    fun setFrameSize(f: FrameSize) = this
    fun setSampleRate(s: SampleRate) = this
    fun setSpeechDurationMs(ms: Int) = this
    fun setSilenceDurationMs(ms: Int) = this
    fun build(): VadModel = object : VadModel { override fun isSpeech(audio: ShortArray) = true; override fun close() {} }
}
object Vad { @JvmStatic fun builder() = VadBuilder() }

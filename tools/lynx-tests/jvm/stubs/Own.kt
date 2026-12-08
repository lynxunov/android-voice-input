package org.futo.voiceinput.shared.whisper
fun chunkContainsSpeech(chunk: FloatArray): Boolean = true
internal fun createWebRtcSpeechDetector(): FrameSpeechDetector = object : FrameSpeechDetector { override fun isSpeech(frame: ShortArray) = true; override fun close() {} }

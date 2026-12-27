// The app's WebRTC detector (android-vad) on the host: the real WebRTC GMM code through vad_jni.c + android-vad's hysteresis.
package com.konovalov.vad.config
enum class FrameSize { FRAME_SIZE_480 }
enum class Mode(val value: Int) { NORMAL(0), LOW_BITRATE(1), AGGRESSIVE(2), VERY_AGGRESSIVE(3) }
enum class Model { WEB_RTC_GMM }
enum class SampleRate { SAMPLE_RATE_16K }

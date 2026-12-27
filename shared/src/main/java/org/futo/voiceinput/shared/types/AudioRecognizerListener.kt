package org.futo.voiceinput.shared.types

import org.futo.voiceinput.shared.ui.MicrophoneDeviceState

enum class MagnitudeState {
    NOT_TALKED_YET, MIC_MAY_BE_BLOCKED, TALKING
}

interface AudioRecognizerListener {
    fun cancelled()
    fun finished(result: String)
    fun languageDetected(language: Language)
    fun partialResult(result: String)
    fun decodingStatus(status: InferenceState)
    fun modelLoadingFailed()

    /** Fork: chunk progress of a pause-segmented recording. */
    fun decodingProgress(part: Int, total: Int) {}

    fun loading()
    fun needPermission(onResult: (Boolean) -> Unit)

    fun recordingStarted(device: MicrophoneDeviceState)
    fun updateMagnitude(magnitude: Float, state: MagnitudeState)

    fun processing()

    /** Fork: Stop pressed while speech was still being heard; recording ends within the max stop delay. */
    fun stopping() {}

    /** Fork 1.12.0: background sound (music, noise) fills the pauses, or no longer does. */
    fun backgroundSound(active: Boolean) {}

    /** Fork 1.15.0: no text, but the recording is still there ([failed]: the engine gave up; else it found no words). */
    fun noResult(failed: Boolean, seconds: Int) {}
}

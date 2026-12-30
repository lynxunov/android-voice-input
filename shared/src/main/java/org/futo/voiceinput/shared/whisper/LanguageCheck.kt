package org.futo.voiceinput.shared.whisper

/**
 * Fork 1.16.0: which language is a short phrase in?
 *
 * Whisper is trained mostly on English and leans towards it. In the test recordings (180 pieces of 1-3 s from real callers,
 * 96 short synthetic phrases; English, German, French) practically every wrong decision was "English": "Dies ist ein Test."
 * was taken for English in 10 of 12 cases by the "base" model and then written as "this scientist". The other way round
 * happened once. So "German" or "French" is believed, while "English" for a short phrase is checked: the phrase is also
 * written in the most likely other language, and the version the model is more certain of wins - unless Whisper wrote
 * English all the same ("This is a test." although told that it is German): then it was English.
 *   right language, base: 84 % -> 97 % (synthetic), 91 % -> 96 % (callers); small: 96 % -> 100 %, 91 % -> 94 %
 */
internal object LanguageCheck {
    const val FAVOURED = "en"
    /** Longer phrases are hardly ever misjudged. */
    const val SHORT_SAMPLES = 16000 * 4
    /**
     * Audio context (see WhisperGGML.minAudioContext) with several languages: 10 s. With less, Whisper takes short phrases for
     * English more often and misreads them. Word errors of three short phrases in three languages, "base", 160 / 320 / 500:
     * 25.2 / 24.8 / 23.1 % (synthetic), 39.5 / 36.4 / 34.4 % (real callers). With one known language it brings nothing
     * (33 -> 36 % "base", 17 -> 18 % "small", 60 phrases) and costs time, so there it stays at 160.
     */
    const val AUDIO_CONTEXT = 500
    /** English wins from this lead on (mean log probability per token); anything from 0 to 0.08 gives nearly the same results. */
    const val ENGLISH_LEAD = 0.03f
    /** From these differences on the decision is certain. */
    const val SURE_LEAD = 0.2f
    const val NOT_ENGLISH_LEAD = 0.05f

    class Attempt(val language: String?, val text: String, val confidence: Float?)
    /** [text]: what the phrase says in that language, if it had to be written for the check; [sure]: practically certain. */
    class Decision(val language: String?, val text: String?, val sure: Boolean)

    fun needsCheck(samples: Int, detected: String?, candidates: Collection<String>): Boolean =
        detected == FAVOURED && samples < SHORT_SAMPLES && candidates.size > 1

    fun decide(english: Attempt, other: Attempt): Decision {
        val e = english.confidence
        val o = other.confidence
        if (e == null || o == null || other.language == null || NonSpeech.isBlank(other.text)) return Decision(english.language, english.text, false)
        if (NonSpeech.isBlank(english.text)) return Decision(other.language, other.text, false)
        if (TextLanguage.guess(other.text, listOf(FAVOURED, other.language)) == FAVOURED) return Decision(english.language, english.text, true)
        val lead = e - o
        return if (lead >= ENGLISH_LEAD) Decision(english.language, english.text, lead >= SURE_LEAD)
        else Decision(other.language, other.text, lead <= -NOT_ENGLISH_LEAD)
    }
}

package org.futo.voiceinput.shared.whisper

/**
 * Fork 1.15.0: phrases (chunks between pauses) that are recognised in one go.
 *
 * Whisper has to get mixed-language speech phrase by phrase, because it writes a whole recording in one language. Parakeet
 * follows the language itself and reads much better with the whole sentence in view: phrases cut at thinking pauses on
 * their own gave 8.4 % word errors, the same recordings in one piece 3.8 % (real engine, FLEURS sentences with pauses).
 * Only where the text shows more than one language are the phrases of the group decoded again, one language at a time.
 */
internal class PhraseGroup(first: TimedChunk) {
    val phrases = arrayListOf(first)
    val gapBeforeMs = first.gapBeforeMs
    var samples = first.samples.size
        private set

    fun add(chunk: TimedChunk) { phrases.add(chunk); samples += chunk.samples.size }

    /** Does [next] start a new group? After a long break, after a pause once there is enough to go by, or when it gets too long. */
    fun endsBefore(next: TimedChunk): Boolean =
        next.gapBeforeMs >= BREAK_MS || samples + next.samples.size > MAX_SAMPLES || samples >= ENOUGH_SAMPLES && next.gapBeforeMs >= SENTENCE_GAP_MS

    fun audio(from: Int = 0, to: Int = phrases.size): FloatArray {
        val out = FloatArray((from until to).sumOf { phrases[it].samples.size })
        var at = 0
        for (i in from until to) { phrases[i].samples.copyInto(out, at); at += phrases[i].samples.size }
        return out
    }

    /** The recognised words of each phrase ([words]: start in ms from the beginning of the group). */
    fun textOfPhrases(words: List<Pair<Int, String>>): List<String> {
        val ends = IntArray(phrases.size)
        var sum = 0
        for (i in phrases.indices) { sum += phrases[i].samples.size; ends[i] = sum / 16 }
        val out = List(phrases.size) { StringBuilder() }
        for ((ms, w) in words) {
            val i = ends.indexOfFirst { ms < it }.let { if (it < 0) phrases.size - 1 else it }
            if (out[i].isNotEmpty()) out[i].append(' ')
            out[i].append(w)
        }
        return out.map { it.toString() }
    }

    /** 1.16.0: the group cut at its pauses, as ranges [from, to), to see whether the language changes there. 1.17.0: at short ones, too. */
    fun blocks(): List<IntRange> {
        val out = ArrayList<IntRange>()
        var start = 0
        for (i in 1 until phrases.size) if (phrases[i].gapBeforeMs >= LANGUAGE_GAP_MS) { out.add(start until i); start = i }
        out.add(start until phrases.size)
        return out
    }

    /** Neighbouring phrases of the same language as ranges [from, to); an undecided phrase goes with the one before it. */
    fun languageRuns(texts: List<String>, candidates: Collection<String>): List<IntRange> {
        val langs = texts.map { TextLanguage.lean(it, candidates) }
        val runs = ArrayList<IntRange>()
        var start = 0
        var current = langs[0]
        for (i in 1 until langs.size) {
            val l = langs[i] ?: continue
            if (current == null) { current = l; continue }
            if (l != current) { runs.add(start until i); start = i; current = l }
        }
        runs.add(start until langs.size)
        return runs
    }

    /**
     * Is [text] far too short for this much speech? Whisper sometimes stops at a pause and leaves out the sentences after it.
     * Read speech has 12 (slow) to 16 letters a second, German and English; about half of that is suspicious.
     */
    fun looksCutShort(text: String): Boolean = phrases.size > 1 && text.length < samples / 16000f * MIN_LETTERS_PER_SECOND

    companion object {
        const val MIN_LETTERS_PER_SECOND = 9f
        const val MAX_SAMPLES = 16000 * 25
        const val ENOUGH_SAMPLES = 16000 * 12
        const val SENTENCE_GAP_MS = 700
        const val BREAK_MS = 3000
    }
}

/**
 * Fork 1.15.0: collects phrases of one language (Whisper reports it per phrase). A short phrase that differs from the
 * phrases before *and* after it was almost certainly misjudged (one or two words are hard to tell apart) and goes along.
 * 1.16.0: not if [LanguageCheck] is sure of it: then somebody did say one sentence in the other language.
 */
internal class LanguageGrouper {
    private var group: PhraseGroup? = null
    private var lang: String? = null
    private var odd: Pair<TimedChunk, String?>? = null

    /** Adds a phrase; returns the groups that are complete now. */
    fun add(chunk: TimedChunk, language: String?, sure: Boolean = false): List<Pair<PhraseGroup, String?>> {
        val g = group
        if (g == null) { start(chunk, language); return emptyList() }
        val done = ArrayList<Pair<PhraseGroup, String?>>()
        val o = odd
        if (o != null) {
            odd = null
            val fits = !g.endsBefore(o.first) && g.samples + o.first.samples.size + chunk.samples.size <= PhraseGroup.MAX_SAMPLES && chunk.gapBeforeMs < PhraseGroup.BREAK_MS
            if (language == lang && fits) { g.add(o.first); g.add(chunk); return done }
            done.add(g to lang)
            start(o.first, o.second)
            return done + add(chunk, language, sure)
        }
        when {
            g.endsBefore(chunk) -> { done.add(g to lang); start(chunk, language) }
            language == lang -> g.add(chunk)
            !sure && chunk.samples.size < SHORT_SAMPLES -> odd = chunk to language
            else -> { done.add(g to lang); start(chunk, language) }
        }
        return done
    }

    fun finish(): List<Pair<PhraseGroup, String?>> = listOfNotNull(group?.let { it to lang }, odd?.let { PhraseGroup(it.first) to it.second })

    private fun start(chunk: TimedChunk, language: String?) { group = PhraseGroup(chunk); lang = language }

    companion object { const val SHORT_SAMPLES = 16000 * 2 }
}

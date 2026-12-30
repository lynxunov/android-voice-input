package org.futo.voiceinput.shared.whisper

/*
 * Fork addition: text-level helpers that run after the speech model. Pure Kotlin (no Android classes) so they
 * can be unit-tested on the JVM.
 *
 *  - ChunkJoiner      : pauses inside a sentence must not become full stops
 *  - Disfluency       : fillers, stutters, repeated phrases, explicit self-corrections ("sorry, I mean …")
 *  - SpokenPunctuation: "comma", "new line", "open parenthesis" … (opt-in); 1.13.0: "command plus" -> "+", escape words
 *  - FuzzyDictionary  : dictionary terms also fix near-miss spellings ("canobidiol" -> "cannabidiol")
 *  - Hallucinations   : subtitle-credit lines Whisper invents on noise
 */

/** Text of one transcribed chunk plus the pause (ms) that preceded it. */
data class ChunkText(val text: String, val lang: String?, val gapBeforeMs: Int)

internal object FunctionWords {
    // Words that are never capitalised in the middle of a sentence. Used to repair "Sentence. And so on" when a
    // pause only interrupted the sentence, and to keep fuzzy dictionary matching away from everyday words.
    val en = setOf(
        "a", "an", "the", "and", "or", "but", "so", "because", "which", "that", "who", "whom", "whose", "where", "when",
        "while", "if", "then", "than", "of", "to", "in", "on", "at", "by", "for", "with", "from", "as", "into", "about",
        "also", "not", "no", "is", "are", "was", "were", "be", "been", "it", "its", "this", "these", "those", "there",
        "he", "she", "we", "they", "you", "my", "your", "our", "their", "his", "her", "me", "us", "them", "do", "does",
        "did", "has", "have", "had", "will", "would", "can", "could", "should", "may", "might", "must", "just", "very",
        "more", "most", "some", "any", "all", "each", "both", "what", "how", "why", "yet", "still", "even", "only",
        "again", "too", "up", "out", "over", "under", "after", "before", "like", "make", "show", "please", "check",
        "add", "get", "let", "see", "use", "want", "need", "think", "mean", "said", "say", "one", "two", "three",
        "first", "second", "third", "new", "old", "good", "bad", "same", "other", "many", "much", "well", "here", "now",
    )
    val de = setOf(
        "und", "oder", "aber", "dass", "weil", "wenn", "als", "ob", "wie", "was", "wer", "wo", "wann", "warum", "dann",
        "doch", "auch", "noch", "nur", "schon", "sehr", "nicht", "kein", "keine", "der", "die", "das", "den", "dem",
        "des", "ein", "eine", "einen", "einem", "einer", "ich", "du", "er", "sie", "es", "wir", "ihr", "mein", "dein",
        "sein", "ihre", "unser", "ist", "sind", "war", "waren", "bin", "bist", "hat", "haben", "hatte", "wird", "werden",
        "kann", "können", "soll", "sollen", "muss", "müssen", "will", "wollen", "mit", "von", "zu", "zum", "zur", "in",
        "im", "an", "am", "auf", "aus", "bei", "nach", "für", "über", "unter", "vor", "durch", "gegen", "ohne", "um",
        "bitte", "außerdem", "also", "dazu", "damit", "dafür", "sondern", "denn", "sodass", "obwohl", "während",
        "jetzt", "hier", "da", "so", "mal", "ja", "nein", "genau", "gut", "wieder", "immer", "dort", "danach", "davor",
    )
    val fr = setOf(
        "et", "ou", "mais", "donc", "car", "que", "qui", "quand", "où", "si", "comme", "le", "la", "les", "un", "une",
        "des", "du", "de", "à", "au", "aux", "en", "dans", "sur", "sous", "avec", "sans", "pour", "par", "ne", "pas",
        "je", "tu", "il", "elle", "nous", "vous", "ils", "elles", "ce", "cette", "ces", "est", "sont", "était",
        "avoir", "être", "aussi", "alors", "puis", "ensuite", "très", "plus", "moins", "bien", "oui", "non",
    )
    val es = setOf(
        "y", "o", "pero", "porque", "que", "cuando", "donde", "si", "como", "el", "la", "los", "las", "un", "una",
        "de", "del", "en", "con", "sin", "para", "por", "no", "yo", "tú", "él", "ella", "nosotros", "es", "son",
        "también", "entonces", "luego", "muy", "más", "menos", "bien", "sí",
    )
    private val all = en + de + fr + es
    fun forLang(lang: String?): Set<String> = when (lang?.lowercase()?.take(2)) {
        "en" -> en
        "de" -> de
        "fr" -> fr
        "es" -> es
        else -> all
    }
    fun isEverydayWord(word: String) = word.lowercase() in all
}


object ChunkJoiner {
    private const val OTHER_LANGUAGE_GAP_MS = 450   // 1.17.0: was 700

    // Words a sentence cannot end on: if the speaker paused right after one, the sentence is still going on.
    private val dangling = mapOf(
        "en" to setOf("a", "an", "the", "of", "to", "in", "on", "at", "by", "for", "with", "from", "as", "into", "about",
            "and", "or", "but", "because", "which", "who", "whose", "where", "when", "while", "if", "than", "is", "are",
            "was", "were", "be", "been", "has", "have", "had", "will", "would", "can", "could", "should", "may", "might",
            "must", "my", "your", "our", "their", "his", "her", "its", "this", "these", "those", "not", "very", "between",
            "through", "during", "without", "within", "per", "via", "like", "such", "also"),
        "de" to setOf("ein", "eine", "einen", "einem", "einer", "eines", "dem", "des", "und", "oder", "aber", "weil", "dass",
            "wenn", "als", "ob", "damit", "obwohl", "während", "denn", "sondern", "sodass", "in", "im", "an", "am", "auf",
            "aus", "bei", "mit", "nach", "von", "vor", "zu", "zum", "zur", "über", "unter", "durch", "für", "gegen", "ohne",
            "um", "bis", "seit", "mein", "meine", "dein", "deine", "sein", "seine", "ihre", "unser", "unsere", "nicht", "sehr",
            "auch", "zwischen", "wie"),
        "fr" to setOf("le", "la", "les", "un", "une", "des", "du", "de", "au", "aux", "en", "dans", "sur", "sous", "avec",
            "sans", "pour", "par", "et", "ou", "mais", "donc", "car", "que", "qui", "quand", "où", "si", "comme", "ne", "ce",
            "cette", "ces", "mon", "ma", "mes", "ton", "ta", "tes", "son", "sa", "ses", "notre", "votre", "leur", "très"),
        "es" to setOf("el", "la", "los", "las", "un", "una", "de", "del", "en", "con", "sin", "para", "por", "y", "o",
            "pero", "porque", "que", "cuando", "donde", "si", "como", "no", "mi", "tu", "su", "muy"),
    )
    private val allDangling = dangling.values.flatten().toSet()

    // Words that (almost) only start a clause that belongs to the sentence before.
    private val clauseStarters = mapOf(
        "en" to setOf("because", "which", "who", "whose", "whom", "while", "than", "whereas", "unless", "nor", "whether"),
        "de" to setOf("weil", "dass", "damit", "obwohl", "sodass", "sondern", "welche", "welcher", "welches", "wobei", "falls"),
        "fr" to setOf("qui", "lequel", "laquelle", "dont", "puisque", "parce"),
        "es" to setOf("porque", "cuyo", "mientras"),
    )
    private val allStarters = clauseStarters.values.flatten().toSet()

    // Scripts without upper/lower case give no capitalisation evidence.
    private fun lowerStartEvidence(next: String): Boolean {
        val first = Regex("^[\\p{L}\\p{N}][\\p{L}\\p{N}'’\\-]*").find(next.trimStart()) ?: return false
        val w = first.value
        if (!w[0].isLowerCase()) return false
        if (w.drop(1).any { it.isUpperCase() || it.isDigit() }) return false // "iPhone", "eBay"
        return true
    }

    private fun firstWord(text: String) = Regex("^[^\\p{L}]*([\\p{L}][\\p{L}'’\\-]*)").find(text)?.groupValues?.get(1)?.lowercase()
    private fun lastWord(text: String) = Regex("([\\p{L}][\\p{L}'’\\-]*)[^\\p{L}]*$").find(text)?.groupValues?.get(1)?.lowercase()

    private fun set(map: Map<String, Set<String>>, all: Set<String>, lang: String?) =
        map[lang?.lowercase()?.take(2)] ?: all

    /** Removes a trailing full stop / ellipsis; "?" and "!" stay (they carry meaning). */
    fun stripSentenceEnd(text: String): String {
        var t = text.trimEnd()
        while (t.isNotEmpty() && (t.last() == '.' || t.last() == '…' || t.last() == '。')) t = t.dropLast(1).trimEnd()
        return t
    }

    /** True if the text ends with a word a sentence cannot end on ("... a rendered molecule when the user asks about"). */
    fun endsOpen(text: String, lang: String?): Boolean {
        val w = lastWord(stripSentenceEnd(text)) ?: return false
        if (text.trimEnd().lastOrNull()?.let { it == '?' || it == '!' } == true) return false
        return w in set(dangling, allDangling, lang)
    }

    /** Lower-cases the first word when it is a plain function word ("And", "But", "Der") – never names, nouns, "I". */
    fun lowerFirstIfContinuation(text: String, lang: String?): String {
        val m = Regex("^([\\p{L}]+)").find(text) ?: return text
        val word = m.value
        if (word.length == 1 && word != "A") return text
        if (word.drop(1).any { it.isUpperCase() }) return text // "NASA", "McDonald"
        val lower = word.lowercase()
        return if (lower in FunctionWords.forLang(lang) && lower != "i" && word[0].isUpperCase()) lower + text.substring(word.length) else text
    }

    /**
     * Whether the full stop at the end of [prev] was only caused by a pause and the sentence continues in [next].
     * Evidence: the earlier chunk ends on a word no sentence can end on, the next chunk was written in lower case
     * (the model saw the earlier text without a full stop and judged it a continuation), or it opens with a word
     * that only starts a subordinate clause. 1.16.0: another language after a clear pause is a new sentence.
     */
    fun continues(prev: String, next: String, nextLang: String?, gapMs: Int, prevLang: String? = nextLang): Boolean {
        if (prev.isBlank() || next.isBlank()) return false
        val p = prev.trimEnd()
        if (p.last() == '?' || p.last() == '!') return false
        if (prevLang != null && nextLang != null && prevLang != nextLang && gapMs >= OTHER_LANGUAGE_GAP_MS) return false
        if (endsOpen(p, prevLang)) return true
        if (lowerStartEvidence(next)) return true
        val fw = firstWord(next)
        return fw != null && gapMs < 1500 && fw in set(clauseStarters, allStarters, nextLang)
    }

    /**
     * Joins chunk texts. If [pauseSentenceFix] is on, a full stop caused by nothing but a pause inside a
     * sentence is removed (see [continues]) and the next chunk continues in lower case.
     */
    fun join(chunks: List<ChunkText>, pauseSentenceFix: Boolean = true): String {
        val parts = chunks.filter { it.text.isNotBlank() }
        if (parts.isEmpty()) return ""
        val sb = StringBuilder(parts[0].text.trim())
        for (i in 1 until parts.size) {
            val c = parts[i]
            var next = c.text.trim()
            if (pauseSentenceFix && continues(sb.toString(), next, c.lang, c.gapBeforeMs, parts[i - 1].lang)) {
                val stripped = stripSentenceEnd(sb.toString())
                if (stripped.isNotEmpty()) { sb.setLength(0); sb.append(stripped) }
                next = lowerFirstIfContinuation(next, c.lang)
            }
            sb.append(' ').append(next)
        }
        return sb.toString()
    }

    /**
     * Text the model gets as context for the next chunk: the text so far, punctuation included.
     * (Measured with Whisper base/small: a context that is stripped of its final full stop makes the model copy that
     * style and leave the full stop off every following chunk, so the context keeps its punctuation; mid-sentence
     * stops are repaired afterwards by [join].) The cut at [maxChars] starts at a word boundary.
     */
    fun context(previous: List<ChunkText>, pauseSentenceFix: Boolean = true, maxChars: Int = 200): String {
        if (previous.isEmpty()) return ""
        val text = join(previous, pauseSentenceFix)
        if (text.length <= maxChars) return text
        val tail = text.takeLast(maxChars)
        val space = tail.indexOf(' ')
        return if (space in 0 until tail.length - 1) tail.substring(space + 1) else tail
    }
}

enum class CleanupLevel { OFF, LIGHT, SMART;
    companion object { fun fromInt(i: Int) = entries.getOrElse(i) { LIGHT } }
}

object Disfluency {
    private val fillersEn = setOf("um", "umm", "uh", "uhh", "uhm", "er", "erm", "ehm")
    private val fillersDe = setOf("äh", "ähm", "ähem", "öh", "öhm", "ehm", "uhm", "um" /* "um" is a real German word */)
    private val fillersFr = setOf("euh", "heu", "euhh")
    // "um"/"er" are real words in German, so they only count as fillers when the language is known to be English
    private val fillersAny = setOf("umm", "uh", "uhh", "uhm", "erm", "äh", "ähm", "öh", "öhm", "euh")

    private fun fillers(lang: String?): Set<String> = when (lang?.lowercase()?.take(2)) {
        "en" -> fillersEn
        "de" -> fillersDe - "um"
        "fr" -> fillersFr
        "es", "it" -> emptySet() // fillers there are real words
        else -> fillersAny
    }

    // Single words that are only ever repeated by accident when they are short function words.
    private val stutterable = setOf(
        "the", "a", "an", "i", "to", "of", "in", "on", "at", "and", "but", "or", "so", "is", "it", "we", "you", "he",
        "she", "they", "my", "your", "for", "with", "that's", "i'm", "it's",
        "der", "die", "das", "ein", "eine", "und", "ich", "wir", "ist", "in", "zu", "es", "dass", "mit", "von", "auf",
        "le", "la", "les", "un", "une", "et", "je", "il", "de", "du",
    )

    private data class Cue(val words: List<String>, val delete: Boolean)

    private val cuesEn = listOf(
        Cue(listOf("sorry", "i", "mean"), false), Cue(listOf("sorry", "i", "meant"), false),
        Cue(listOf("no", "i", "mean"), false), Cue(listOf("no", "i", "meant"), false),
        Cue(listOf("i", "mean", "sorry"), false), Cue(listOf("or", "rather"), false),
        Cue(listOf("no", "wait"), false), Cue(listOf("wait", "no"), false),
        Cue(listOf("scratch", "that"), true), Cue(listOf("delete", "that"), true), Cue(listOf("strike", "that"), true),
    )
    private val cuesDe = listOf(
        Cue(listOf("nein", "ich", "meine"), false), Cue(listOf("nee", "ich", "meine"), false),
        Cue(listOf("sorry", "ich", "meine"), false), Cue(listOf("sorry", "ich", "meinte"), false),
        Cue(listOf("nein", "ich", "meinte"), false), Cue(listOf("oder", "besser"), false),
        Cue(listOf("besser", "gesagt"), false), Cue(listOf("nee", "warte"), false), Cue(listOf("nein", "warte"), false),
        Cue(listOf("warte", "nein"), false), Cue(listOf("streich", "das"), true), Cue(listOf("streiche", "das"), true),
        Cue(listOf("lösch", "das"), true), Cue(listOf("vergiss", "das"), true),
    )
    private val cuesFr = listOf(
        Cue(listOf("non", "je", "veux", "dire"), false), Cue(listOf("pardon", "je", "veux", "dire"), false),
        Cue(listOf("efface", "ça"), true), Cue(listOf("oublie", "ça"), true),
    )
    private fun cues(lang: String?) = when (lang?.lowercase()?.take(2)) {
        "en" -> cuesEn
        "de" -> cuesDe
        "fr" -> cuesFr
        else -> cuesEn + cuesDe + cuesFr
    }

    private fun core(token: String) = token.trim { !it.isLetterOrDigit() && it != '\'' && it != '’' }.lowercase()
    private fun hasClauseEnd(token: String) = token.lastOrNull()?.let { it in ".!?;:…" } == true

    fun clean(text: String, lang: String?, level: CleanupLevel): String {
        if (level == CleanupLevel.OFF || text.isBlank()) return text
        var tokens = text.split(Regex("[ \\t]+")).filter { it.isNotEmpty() }.toMutableList()

        // 1) fillers: drop them together with the comma that separated them
        val fl = fillers(lang)
        val out = ArrayList<String>(tokens.size)
        var capitalizeNext = false
        for (t in tokens) {
            if (core(t) in fl) {
                // "... and then uh." : the sentence end that was attached to the filler moves to the word before it
                val tail = t.trimEnd().takeLastWhile { it in ".!?…" }
                if (tail.isNotEmpty() && out.isNotEmpty()) out[out.lastIndex] = out.last().trimEnd(',', ';') + tail
                if (out.isEmpty() || hasClauseEnd(out.last())) capitalizeNext = true
                continue
            }
            if (capitalizeNext && t.isNotEmpty() && t[0].isLowerCase()) out.add(t.replaceFirstChar { it.uppercase() }) else out.add(t)
            capitalizeNext = false
        }
        tokens = out

        // 2) stutters: "I- I want", "th-the", "the the", and repeated phrases ("I want to I want to go")
        var i = 0
        val res = ArrayList<String>(tokens.size)
        while (i < tokens.size) {
            val t = tokens[i]
            val c = core(t)
            val hyph = Regex("^(\\p{L}{1,3})[-–—]$").find(t)
            if (hyph != null && i + 1 < tokens.size && core(tokens[i + 1]).startsWith(hyph.groupValues[1].lowercase())) { i++; continue }
            if (t.endsWith("...") && c.length <= 3 && i + 1 < tokens.size && core(tokens[i + 1]).startsWith(c) && c.isNotEmpty()) { i++; continue }
            // phrase repeat, longest first
            var collapsed = false
            for (n in 4 downTo 2) {
                if (i + 2 * n <= tokens.size) {
                    var same = true
                    for (k in 0 until n) if (core(tokens[i + k]) != core(tokens[i + n + k]) || core(tokens[i + k]).isEmpty()) { same = false; break }
                    // 1.15.0: digits said twice are a phone number or code ("null eins null eins"), not a stutter
                    if (same && (0 until n).all { SpokenNumbers.isNumber(tokens[i + it]) }) same = false
                    // the first copy must not end in a sentence terminator ("Yes. Yes." stays)
                    if (same && (0 until n - 1).none { hasClauseEnd(tokens[i + it]) } && !hasClauseEnd(tokens[i + n - 1])) {
                        i += n; collapsed = true; break
                    }
                }
            }
            if (collapsed) continue
            if (i + 1 < tokens.size && c.isNotEmpty() && c in stutterable && core(tokens[i + 1]) == c && !hasClauseEnd(t)) { i++; continue }
            res.add(t); i++
        }
        tokens = res
        if (level == CleanupLevel.LIGHT) return tidy(tokens.joinToString(" "))

        // 3) explicit self-corrections
        return tidy(applyCorrections(tokens, lang).joinToString(" "))
    }

    private fun applyCorrections(input: List<String>, lang: String?): List<String> {
        val cueList = cues(lang).sortedByDescending { it.words.size }
        var tokens = input.toMutableList()
        var guard = 0
        var idx = 0
        while (idx < tokens.size && guard++ < 50) {
            var matched: Cue? = null
            for (cue in cueList) {
                if (idx + cue.words.size > tokens.size) continue
                if (cue.words.indices.all { core(tokens[idx + it]) == cue.words[it] }) { matched = cue; break }
            }
            if (matched == null) { idx++; continue }
            val cueEnd = idx + matched.words.size // exclusive
            // start of the current sentence
            var sentStart = idx
            while (sentStart > 0 && !hasClauseEnd(tokens[sentStart - 1])) sentStart--
            if (matched.delete) {
                // "…. Scratch that." refers to the sentence before the cue
                if (sentStart == idx && idx > 0) {
                    sentStart = idx - 1
                    while (sentStart > 0 && !hasClauseEnd(tokens[sentStart - 1])) sentStart--
                }
                // drop the clause before the cue (and the cue); text after the cue stays
                val before = tokens.subList(0, sentStart)
                val after = tokens.subList(cueEnd, tokens.size)
                tokens = (before + after).toMutableList()
                idx = before.size
                continue
            }
            // replacement: the words after the cue (up to the clause end, max 4) replace the same number of words before it
            var corrEnd = cueEnd
            while (corrEnd < tokens.size && corrEnd - cueEnd < 4) {
                corrEnd++
                if (hasClauseEnd(tokens[corrEnd - 1]) || tokens[corrEnd - 1].endsWith(",")) break
            }
            val corrLen = corrEnd - cueEnd
            if (corrLen == 0) { // nothing follows: just drop the cue
                tokens = (tokens.subList(0, idx) + tokens.subList(cueEnd, tokens.size)).toMutableList(); continue
            }
            val avail = idx - sentStart
            if (avail == 0) { idx = cueEnd; continue } // nothing to correct in this sentence: leave the text alone
            val drop = minOf(corrLen, avail)
            val keepBefore = tokens.subList(0, idx - drop).toMutableList()
            val correction = tokens.subList(cueEnd, corrEnd)
            val rest = tokens.subList(corrEnd, tokens.size)
            tokens = (keepBefore + correction + rest).toMutableList()
            idx = keepBefore.size + correction.size
        }
        return tokens
    }

    private fun tidy(s: String): String = s
        .replace(Regex("\\s+([,.;:!?…])"), "$1")
        .replace(Regex("([,;])\\s*([,;.!?])"), "$2")
        .replace(Regex("\\s{2,}"), " ")
        .trim()
}

/** 1.13.0: options for [SpokenPunctuation.apply]. */
data class SpokenOptions(
    /** "comma", "new line" … -> symbols (the 1.6.0 option). */
    val punctuation: Boolean = true,
    /** "<keyword> plus" -> "+": symbols whose names are ordinary words, only right after a keyword. */
    val symbols: Boolean = false,
    /** Keywords for [symbols] ("command"); several words each allowed ("symbol sign"). */
    val keywords: List<String> = listOf("command"),
    /** "<escape> comma" -> the word "comma"; "<escape> <keyword> plus" -> "command plus". */
    val escapes: List<String> = DEFAULT_ESCAPES,
) {
    companion object {
        val DEFAULT_ESCAPES = listOf("escape", "escaped", "backslash", "back slash", "back-slash", "written", "wörtlich", "ausgeschrieben")
        /** "command, Befehl" / one per line -> lower-case phrases. */
        fun parseList(text: String): List<String> =
            text.split(',', ';', '\n').map { it.trim().lowercase().replace(Regex("\\s+"), " ") }.filter { it.isNotEmpty() }.distinct()
    }
}

object SpokenPunctuation {
    private data class Tok(val words: List<String>, val out: String, val kind: Kind)
    /** CLOSE: attaches to the word before; OPEN: to the word after; INLINE: to both; BREAK: line break;
     *  SPACED: a space on both sides ("She + me"). */
    private enum class Kind { CLOSE, OPEN, INLINE, BREAK, SPACED }

    private fun t(out: String, kind: Kind, vararg phrases: String) = phrases.map { Tok(it.split(" "), out, kind) }

    // Said on their own (option "spoken punctuation"): only words that are practically never used in normal speech.
    private val common: List<Tok> =
        t("\n", Kind.BREAK, "new line", "newline", "neue zeile", "nouvelle ligne", "à la ligne", "nueva línea") +
        t("\n\n", Kind.BREAK, "new paragraph", "neuer absatz", "nouveau paragraphe", "nuevo párrafo") +
        t("?", Kind.CLOSE, "question mark", "fragezeichen", "point d'interrogation", "signo de interrogación") +
        t("!", Kind.CLOSE, "exclamation mark", "exclamation point", "ausrufezeichen", "point d'exclamation", "signo de exclamación") +
        t(",", Kind.CLOSE, "comma", "virgule", "coma") +
        t(";", Kind.CLOSE, "semicolon", "strichpunkt", "semikolon", "point-virgule", "punto y coma") +
        t(":", Kind.CLOSE, "colon", "doppelpunkt", "deux-points", "dos puntos") +
        t("(", Kind.OPEN, "open parenthesis", "open bracket", "klammer auf", "ouvrir la parenthèse", "abrir paréntesis") +
        t(")", Kind.CLOSE, "close parenthesis", "close bracket", "klammer zu", "fermer la parenthèse", "cerrar paréntesis") +
        t("\"", Kind.OPEN, "open quote", "begin quote", "anführungszeichen auf", "ouvrir les guillemets") +
        t("\"", Kind.CLOSE, "close quote", "end quote", "anführungszeichen zu", "fermer les guillemets") +
        t("-", Kind.INLINE, "hyphen", "bindestrich", "trait d'union") +
        t("/", Kind.INLINE, "slash", "schrägstrich", "barre oblique") +
        t("\\", Kind.INLINE, "backslash") +
        t("@", Kind.INLINE, "at sign", "klammeraffe", "at-zeichen", "arobase") +
        t("#", Kind.INLINE, "hashtag", "hash sign", "raute", "rautezeichen", "dièse") +
        t("&", Kind.INLINE, "ampersand", "und-zeichen", "esperluette") +
        t("*", Kind.INLINE, "asterisk", "sternchen", "astérisque") +
        t("_", Kind.INLINE, "underscore", "unterstrich", "tiret bas") +
        t("%", Kind.INLINE, "percent sign", "prozentzeichen")

    // 1.13.0: only after a keyword ("command plus"): the names are ordinary words, so they never convert on their own.
    // Everything in [common] works after a keyword as well (and then also with "spoken punctuation" off).
    private val keyed: List<Tok> =
        t("+", Kind.SPACED, "plus", "plus sign", "pluszeichen", "plus-zeichen", "más") +
        t("-", Kind.SPACED, "minus", "minus sign", "minuszeichen", "moins", "menos") +
        t("=", Kind.SPACED, "equals", "equal", "equal sign", "equals sign", "gleich", "ist gleich", "gleichheitszeichen", "égal", "igual") +
        t("*", Kind.SPACED, "star", "times", "stern", "mal", "étoile", "fois", "asterisco", "por") +
        t("/", Kind.SPACED, "divided by", "geteilt durch", "durch", "divisé par", "dividido por") +
        t("<", Kind.SPACED, "less than", "smaller than", "kleiner als", "kleiner", "inférieur à", "menor que") +
        t(">", Kind.SPACED, "greater than", "bigger than", "größer als", "größer", "supérieur à", "mayor que") +
        t("&", Kind.SPACED, "and", "and sign", "und", "et", "y") +
        t("|", Kind.SPACED, "pipe", "vertical bar", "senkrechter strich", "barre verticale") +
        t("→", Kind.SPACED, "arrow", "pfeil", "flèche", "flecha") +
        t("~", Kind.OPEN, "tilde", "about", "ungefähr", "environ") +
        t("#", Kind.OPEN, "hash", "pound sign", "number sign", "hashtag", "raute") +
        t("@", Kind.OPEN, "at", "at sign", "at-zeichen", "arobase", "arroba") +
        t("$", Kind.OPEN, "dollar", "dollar sign", "dollarzeichen") +
        t("€", Kind.SPACED, "euro", "euro sign", "eurozeichen") +
        t("£", Kind.OPEN, "pound", "pfund") +
        t("§", Kind.OPEN, "section sign", "section", "paragraph sign", "paragraf", "paragraph", "paragrafenzeichen", "paragraphenzeichen") +
        t("%", Kind.CLOSE, "percent", "per cent", "prozent", "pour cent", "por ciento") +
        t("°", Kind.CLOSE, "degree", "degrees", "grad") +
        t("^", Kind.INLINE, "caret", "hat", "zirkumflex", "dach") +
        t("`", Kind.INLINE, "backtick", "back tick", "backquote", "gravis") +
        t("'", Kind.INLINE, "apostrophe", "single quote", "apostroph", "hochkomma") +
        t(".", Kind.INLINE, "dot", "point", "punto") +
        t(",", Kind.CLOSE, "komma") +
        t("[", Kind.OPEN, "open square bracket", "left square bracket", "eckige klammer auf") +
        t("]", Kind.CLOSE, "close square bracket", "right square bracket", "eckige klammer zu") +
        t("{", Kind.OPEN, "open brace", "open curly bracket", "left brace", "geschweifte klammer auf") +
        t("}", Kind.CLOSE, "close brace", "close curly bracket", "right brace", "geschweifte klammer zu") +
        t("(", Kind.OPEN, "open paren", "left paren", "runde klammer auf") +
        t(")", Kind.CLOSE, "close paren", "right paren", "runde klammer zu") +
        t("\"", Kind.INLINE, "quote", "quotation mark", "anführungszeichen") +
        t(".", Kind.CLOSE, "period", "full stop", "punkt") +
        t("…", Kind.CLOSE, "ellipsis", "dot dot dot", "auslassungspunkte")

    private val sorted = common.sortedByDescending { it.words.size }
    private val sortedKeyed = (keyed + common).sortedByDescending { it.words.size }
    private val keyedChars: Map<String, Tok> = (common + keyed).groupBy { it.out }.mapValues { it.value.first() }

    private fun core(token: String) = token.trim { !it.isLetterOrDigit() && it != '\'' && it != '-' }.lowercase()

    private fun matchAt(list: List<Tok>, tokens: List<String>, i: Int): Tok? {
        for (tk in list) {
            if (i + tk.words.size > tokens.size) continue
            if (tk.words.indices.all { core(tokens[i + it]) == tk.words[it] }) return tk
        }
        return null
    }

    /** Length of the phrase from [phrases] (each lower-case, words separated by single spaces) at [i], 0 if none. */
    private fun phraseAt(phrases: List<String>, tokens: List<String>, i: Int): Int {
        var best = 0
        for (p in phrases) {
            val w = p.split(' ')
            if (w.size > best && i + w.size <= tokens.size && w.indices.all { core(tokens[i + it]) == w[it] }) best = w.size
        }
        return best
    }

    /** Replaces spoken symbols (the 1.6.0 behaviour: spoken punctuation only, no keywords). */
    fun apply(text: String): String = apply(text, SpokenOptions())

    fun apply(text: String, o: SpokenOptions): String {
        val tokens = text.split(Regex("\\s+")).filter { it.isNotEmpty() }
        val sb = StringBuilder()
        var i = 0
        var needSpace = false
        var capNext = false
        var pendingOpen = false
        fun emitWord(w: String) {
            var word = w
            if (capNext && word.isNotEmpty() && word[0].isLowerCase()) word = word.replaceFirstChar { it.uppercase() }
            capNext = false
            if (needSpace && !pendingOpen) sb.append(' ')
            sb.append(word); needSpace = true; pendingOpen = false
        }
        fun emitSymbol(hit: Tok, last: String) {
            // keep punctuation the model attached to the spoken symbol only if it is sentence-final
            val trailing = last.takeLastWhile { it in ".!?…" }
            when (hit.kind) {
                Kind.BREAK -> { while (sb.isNotEmpty() && sb.last() == ' ') sb.setLength(sb.length - 1); sb.append(hit.out); needSpace = false; capNext = true; pendingOpen = true }
                Kind.CLOSE -> {
                    val commaLike = hit.out == "," || hit.out == ";" || hit.out == ":"
                    // the model may already have punctuated around the spoken symbol ("eggs, comma, flour")
                    if (commaLike || hit.out == "?" || hit.out == "!") while (sb.isNotEmpty() && sb.last() in ",;:.") sb.setLength(sb.length - 1)
                    sb.append(hit.out); needSpace = true; pendingOpen = false
                    if (hit.out == "?" || hit.out == "!") capNext = true
                }
                Kind.OPEN -> { if (needSpace && !pendingOpen) sb.append(' '); sb.append(hit.out); needSpace = false; pendingOpen = true }
                Kind.INLINE -> { sb.append(hit.out); needSpace = false; pendingOpen = true }
                Kind.SPACED -> { if (needSpace && !pendingOpen) sb.append(' '); sb.append(hit.out); needSpace = true; pendingOpen = false }
            }
            val commaLikeOut = hit.out == "," || hit.out == ";" || hit.out == ":"
            if (trailing.isNotEmpty() && (hit.kind == Kind.CLOSE || hit.kind == Kind.SPACED) && !commaLikeOut &&
                hit.out != "?" && hit.out != "!" && hit.out != "." && hit.out != "…") {
                sb.append(trailing); needSpace = true; capNext = true; pendingOpen = false
            }
        }
        fun emitLiteral(from: Int, n: Int) { for (k in from until from + n) emitWord(tokens[k]) }

        while (i < tokens.size) {
            // 1) escape word: the following symbol name / keyword is meant as a word
            val esc = if (o.punctuation || o.symbols) phraseAt(o.escapes, tokens, i) else 0
            if (esc > 0) {
                val j = i + esc
                val kw = if (o.symbols) phraseAt(o.keywords, tokens, j) else 0
                if (kw > 0) {
                    val sym = matchAt(sortedKeyed, tokens, j + kw)?.words?.size ?: 0
                    emitLiteral(j, kw + sym); i = j + kw + sym; continue
                }
                val p = if (o.punctuation) matchAt(sorted, tokens, j) else null
                if (p != null) { emitLiteral(j, p.words.size); i = j + p.words.size; continue }
                // nothing to escape: the escape word is an ordinary word (or a symbol itself, e.g. "backslash")
            }
            // 2) keyword + symbol name ("command plus") or keyword + the symbol the model already wrote ("command +")
            val kw = if (o.symbols) phraseAt(o.keywords, tokens, i) else 0
            if (kw > 0 && i + kw < tokens.size) {
                val hit = matchAt(sortedKeyed, tokens, i + kw)
                if (hit != null) { emitSymbol(hit, tokens[i + kw + hit.words.size - 1]); i += kw + hit.words.size; continue }
                val raw = tokens[i + kw].trimEnd('.', '!', '?').ifEmpty { tokens[i + kw] }
                val ready = keyedChars[raw]
                if (ready != null) { emitSymbol(ready, tokens[i + kw]); i += kw + 1; continue }
            }
            // 3) spoken punctuation on its own
            val hit = if (o.punctuation) matchAt(sorted, tokens, i) else null
            if (hit == null) { emitWord(tokens[i]); i++; continue }
            emitSymbol(hit, tokens[i + hit.words.size - 1])
            i += hit.words.size
        }
        return sb.toString().replace(Regex("[ \\t]+\n"), "\n").replace(Regex("\n[ \\t]+"), "\n").trim()
    }
}

/**
 * Whisper-style decoders sometimes get stuck in noise and repeat one phrase until the token limit
 * ("und in den Norden und in den Norden und in den Norden …"). A phrase of 2–12 words that repeats at
 * least 3 times in a row (a single word: at least 5 times) is cut back to one copy. Legitimate speech
 * almost never repeats a phrase three times in a row, so real content is not affected.
 */
object LoopGuard {
    private const val MAX_UNIT_WORDS = 40
    private const val LONG_UNIT_WORDS = 7
    private fun key(w: String) = w.filter { it.isLetterOrDigit() }.lowercase()

    /** True if keys[from until from+n] consists of a shorter unit repeated ("a b a b"). */
    private fun isPeriodic(keys: List<String>, from: Int, n: Int): Boolean {
        for (p in 1..n / 2) {
            if (n % p != 0) continue
            if ((p until n).all { keys[from + it] == keys[from + it % p] }) return true
        }
        return false
    }

    // A short unit repeated 5+ times without spaces ("9,9,9,9,9,9", "lalalalala"). Digit runs and thousands
    // groups (",000") are numbers, not loops.
    private val unitRun = Regex("(\\S{1,8}?)\\1{4,}")
    private val numberUnit = Regex("\\d+|[.,'’ ]?\\d{3}[.,'’ ]?")

    private fun collapseUnits(text: String): String = unitRun.replace(text) { m ->
        val unit = m.groupValues[1]
        if (unit.isBlank() || numberUnit.matches(unit)) m.value else unit
    }

    fun collapse(input: String): String {
        val text = collapseUnits(input)
        val parts = text.split(' ', '\n', '\t').filter { it.isNotEmpty() }
        if (parts.size < 6) return text
        var w = parts
        var keys = w.map(::key)          // computed once per change, not per comparison
        var everChanged = false
        var changed = true
        while (changed) {
            changed = false
            val nMax = minOf(MAX_UNIT_WORDS, w.size / 2)
            for (n in nMax downTo 1) {
                // Shorter phrases need 3 copies in a row, single words 5. A whole sentence (>= 7 words) also needs 3
                // copies - or 2 when a cut-off third copy ends the text ("... attack. Cause you know it"), the
                // signature of a decoding loop stopped mid-way. 1.10.0 simulation: 2 copies alone also removed
                // genuinely repeated lines (song choruses; songs 0.422 vs 0.434). A unit that is itself a repetition
                // of a shorter one is left to that shorter unit.
                val need = when { n == 1 -> 5; else -> 3 }
                val low = if (n >= LONG_UNIT_WORDS) 2 else need
                var i = 0
                while (i + n * low <= w.size) {
                    if (n > 1 && isPeriodic(keys, i, n)) { i++; continue }
                    var reps = 1
                    while (i + n * (reps + 1) <= w.size &&
                        (0 until n).all { k -> keys[i + k].let { it.isNotEmpty() && it == keys[i + reps * n + k] } }) reps++
                    // a cut-off copy at the very end of the text belongs to the loop too
                    var tail = 0
                    val after = i + n * reps
                    while (after + tail < w.size && tail < n && keys[after + tail].let { k ->
                            k.isNotEmpty() && (k == keys[i + tail] ||
                                (after + tail == w.size - 1 && keys[i + tail].startsWith(k)))   // cut off mid-word
                        }) tail++
                    val cutOff = tail >= 2 && after + tail == w.size
                    if (reps >= need || (n >= LONG_UNIT_WORDS && reps >= 2 && cutOff)) {
                        val end = if (cutOff) after + tail else after
                        val lastRemoved = w[end - 1]
                        var kept = w.subList(0, i + n) + w.subList(end, w.size)
                        // the repeated block may carry the sentence end: keep it
                        val endPunct = lastRemoved.takeLastWhile { it in ".!?…" }
                        if (endPunct.isNotEmpty() && !w[i + n - 1].last().let { it in ".!?…" }) {
                            kept = kept.toMutableList().also { it[i + n - 1] = it[i + n - 1].trimEnd(',', ';', ':') + endPunct }
                        }
                        w = kept; keys = w.map(::key); changed = true; everChanged = true
                    } else i++
                }
                if (changed) break
            }
        }
        return if (everChanged) w.joinToString(" ") else text
    }
}

/**
 * 1.11.0: "sounds like" match for dictionary words the model spells very differently (names: "Siobhán" ->
 * "Shavon"). Both sides are reduced to a rough sound key (consonant classes, vowel runs as one symbol) and
 * compared; a run of 1..(words+2) transcribed words replaces the term when the keys are close. Conservative:
 * only terms with a key of >= 5 symbols, runs without everyday words, same first sound, both spellings at least
 * loosely alike.
 */
object SoundsLike {
    private fun fold(s: String): String {
        val n = java.text.Normalizer.normalize(s.lowercase()
            .replace("ß", "ss").replace("æ", "ae").replace("ø", "o").replace("ł", "l").replace("đ", "d")
            .replace("ð", "d").replace("þ", "th").replace("œ", "oe"), java.text.Normalizer.Form.NFD)
        return n.filter { it in 'a'..'z' }
    }

    /** Rough sound key: sibilants S, k/g/c/q K, f/v/w/ph F, b/p P, d/t T, m/n N, l L, r R, vowel run A, h dropped. */
    internal fun key(word: String): String {
        val w = fold(word)
        val sb = StringBuilder()
        var i = 0
        fun at(k: Int) = if (k < w.length) w[k] else ' '
        while (i < w.length) {
            val c = w[i]
            val two = if (i + 1 < w.length) w.substring(i, i + 2) else ""
            var adv = 1
            val sym: Char? = when {
                w.startsWith("sch", i) -> { adv = 3; 'S' }
                two == "sh" || two == "sz" || two == "cz" || two == "zh" || two == "ch" || two == "rz" || two == "cs" -> { adv = 2; 'S' }
                two == "ph" -> { adv = 2; 'F' }
                two == "th" -> { adv = 2; 'T' }
                two == "gh" -> { adv = 2; if (i == 0) 'K' else null }
                two == "ck" || two == "qu" -> { adv = 2; 'K' }
                c == 'x' -> { sb.append('K'); 'S' }
                c == 'c' -> if (at(i + 1) in "eiy") 'S' else 'K'
                c in "kgq" -> 'K'
                c in "sz" -> 'S'
                c in "fvw" -> 'F'
                c in "bp" -> 'P'
                c in "dt" -> 'T'
                c in "mn" -> 'N'
                c == 'l' -> 'L'
                c == 'r' -> 'R'
                c == 'j' -> 'I'
                c == 'h' -> null
                c in "aeiouy" -> 'A'
                else -> null
            }
            if (sym != null && (sb.isEmpty() || sb[sb.length - 1] != sym)) sb.append(sym)
            i += adv
        }
        return sb.toString()
    }

    private val wordRe = Regex("[\\p{L}\\p{N}][\\p{L}\\p{N}'’]*")

    fun apply(text: String, terms: List<String>): String {
        val usable = terms.map { it.trim() }.filter { it.isNotEmpty() }.distinct()
            .map { Triple(it, key(it.replace(" ", "")), fold(it)) }.filter { it.second.length >= 5 }
        if (usable.isEmpty() || text.isBlank()) return text
        val exact = terms.map { fold(it) }.toSet()
        val spans = wordRe.findAll(text).map { it.range to it.value }.toList()
        if (spans.isEmpty()) return text
        val sb = StringBuilder()
        var pos = 0
        var i = 0
        while (i < spans.size) {
            var best: String? = null
            var bestN = 0
            var bestScore = Double.MAX_VALUE
            for ((term, tk, tf) in usable) {
                val termWords = term.split(Regex("\\s+")).size
                for (n in minOf(termWords + 2, 5) downTo 1) {
                    if (i + n > spans.size) continue
                    var ok = true
                    for (k in 0 until n - 1) {
                        val gap = text.substring(spans[i + k].first.last + 1, spans[i + k + 1].first.first)
                        if (gap.isNotBlank() && gap.trim() != "-") { ok = false; break }
                    }
                    if (!ok) continue
                    val run = (0 until n).map { spans[i + it].second }
                    if (run.any { FunctionWords.isEverydayWord(it) }) continue
                    val rf = fold(run.joinToString(""))
                    if (rf == tf || rf in exact) continue          // already a dictionary word ("GitHub" is not "GitLab")
                    if ((0 until n).any { fold(run[it]) in exact }) continue
                    // a 1-2 letter word ("split I") only if the term has one too ("Aoife Ó …", "Ní")
                    if (n > 1 && run.any { fold(it).length <= 2 } && term.split(Regex("\\s+")).none { fold(it).length <= 2 }) continue
                    val rk = key(run.joinToString(""))
                    if (rk.isEmpty() || rk[0] != tk[0]) continue
                    if (kotlin.math.abs(rk.length - tk.length) > 2) continue
                    val d = FuzzyDictionary.distance(rk, tk)
                    val limit = if (tk.length <= 6) 1 else 2
                    if (d > limit) continue
                    val spell = 1.0 - FuzzyDictionary.distance(rf, tf).toDouble() / maxOf(rf.length, tf.length)
                    // a single word, or more words than the term has, must also look alike ("söhren" is not "Zorin",
                    // "weiß mir" is not "Whisper")
                    if (spell < (if (n == 1 || n > termWords) 0.6 else 0.45)) continue
                    val score = d - spell
                    if (score < bestScore - 1e-9 || (kotlin.math.abs(score - bestScore) < 1e-9 && n > bestN)) { bestScore = score; best = term; bestN = n }
                }
            }
            if (best == null) { i++; continue }
            // words right before the run that already are the term's first words belong to it
            // ("Aoife Ó Okut Súilleabháin": the match starts at "Ó", "Aoife" must not stay in front of the name)
            val tw = best.split(Regex("\\s+"))
            var start = i
            for (k in minOf(tw.size - 1, i) downTo 1) {
                val before = (0 until k).map { spans[i - k + it] }
                if (before[0].first.first < pos) continue
                if ((0 until k).all { fold(before[it].second) == fold(tw[it]) }) { start = i - k; break }
            }
            sb.append(text, pos, spans[start].first.first).append(best)
            pos = spans[i + bestN - 1].first.last + 1
            i += bestN
        }
        sb.append(text, pos, text.length)
        return sb.toString()
    }
}

object Hallucinations {
    private val credit = listOf(
        Regex("(?i)untertitel(ung)?\\b.*(amara|zdf|swr|ard|funk|im auftrag)"),
        Regex("(?i)amara\\.org"),
        Regex("(?i)subtitles? (by|from|made)\\b"),
        Regex("(?i)sous-titres?.*(amara|société|radio-canada|réalisés)"),
        Regex("(?i)thanks? for watching"),
        Regex("(?i)(vielen|besten) dank fürs? (zuschauen|zuhören)"),
        Regex("(?i)danke fürs? (zuschauen|zuhören)"),
        Regex("(?i)merci d'avoir regardé"),
        Regex("(?i)like and subscribe"),
        Regex("(?i)please subscribe"),
        Regex("(?i)abonnez-vous"),
    )

    /** True if the whole text is one of the subtitle-credit lines the model invents for noise. */
    fun isHallucination(text: String): Boolean {
        val t = text.trim()
        if (t.isEmpty() || t.length > 120) return false
        return credit.any { it.containsMatchIn(t) }
    }
}

/**
 * Outputs Whisper produces for audio that carries no dictation (music intros, noise, a breath): a lone "you",
 * "♪", "(music)", interjections. Measured (1.9.0 simulation, Whisper small on songs): such a chunk that is
 * kept poisons the context of every later chunk ("you you you" → the model answers "you" for real speech too),
 * which wiped out whole recordings. They are dropped before they reach the text or the context.
 */
object NonSpeech {
    private val blank = setOf(
        "you", "oh", "ooh", "ah", "aah", "uh", "um", "hmm", "mm", "mmm", "mhm", "mm hmm", "uh huh", "huh", "la", "la la",
        "la la la", "na na", "na na na", "oh oh", "ooh ooh", "whoa", "ha", "ha ha",
        "music", "music playing", "upbeat music", "soft music", "dramatic music", "blank audio", "silence", "inaudible",
        "beep", "bell", "bell dings", "applause", "laughter", "laughs", "laughing", "cheering", "noise", "static",
        "musik", "applaus", "lachen", "stille", "musique", "rires", "música", "risas", "the end",
    )
    // A bracketed span is a sound annotation if every word is one of these and at least one is a sound word.
    private val soundWords = setOf(
        "music", "musik", "musique", "música", "blank", "audio", "silence", "stille", "inaudible", "unintelligible",
        "unverständlich", "indistinct", "applause", "applaus", "laughter", "laughs", "laughing", "lachen", "lacht", "gelächter",
        "chuckles", "chuckling", "giggles", "cheering", "cheers", "noise", "static", "beep", "beeps", "bell", "bells",
        "dings", "ringing", "rings", "coughs", "coughing", "husten", "sighs", "sighing", "seufzt", "breathing", "breath",
        "breathes", "sniffs", "throat", "räuspern", "footsteps", "knocking", "vibrates", "vibrating", "thunder", "chirping",
        "barking", "honking", "singing", "sings", "humming", "hums", "whistling", "whistles", "clapping", "claps",
        "klatschen", "gasps", "groans", "screams", "yelling", "shouting", "crying", "sobbing", "rires", "toux", "soupir",
        "risas", "aplausos", "instrumental",
    )
    private val annotationFiller = setOf(
        "soft", "upbeat", "dramatic", "gentle", "loud", "background", "sad", "intense", "eerie", "suspenseful", "calm",
        "cheerful", "electronic", "piano", "guitar", "rock", "pop", "jazz", "classical", "ominous", "mellow", "light",
        "playing", "plays", "continues", "fades", "out", "in", "and", "the", "a", "of", "with", "clears", "door", "phone",
        "wind", "rain", "birds", "dog", "engine", "traffic", "horn", "crowd", "speaking", "speaks", "foreign", "language",
        "spielt", "leise", "laute", "fröhliche", "traurige",
    )

    private fun isAnnotation(content: String): Boolean {
        val words = content.lowercase().split(Regex("[^\\p{L}]+")).filter { it.isNotEmpty() }
        if (words.isEmpty() || words.size > 6) return false
        return words.all { it in soundWords || it in annotationFiller } && words.any { it in soundWords }
    }

    private fun core(text: String): String =
        text.lowercase().replace(Regex("[^\\p{L}\\p{N}\\s']"), " ").replace(Regex("\\s+"), " ").trim()

    // Interjections; a chunk of two or more of them and nothing else ("Yeah, yeah, yeah", "la la la") is singing
    // or a loop, never dictation.
    private val interjections = setOf(
        "yeah", "oh", "ooh", "ah", "aah", "la", "na", "hey", "ha", "mm", "mmm", "hmm", "uh", "um", "whoa", "woah",
        "yo", "huh", "eh", "da", "doo", "ba",
    )

    /** True if the whole chunk text is one of the outputs above (nothing a user dictates as a chunk of its own). */
    fun isBlank(text: String): Boolean {
        val c = core(text)
        if (c.isEmpty() || c in blank) return true
        val words = text.lowercase().split(Regex("[^\\p{L}'’]+")).filter { it.isNotEmpty() }
        return words.size >= 2 && words.all { it in interjections }
    }

    /** 1.15.0: is [text] (3+ words) a passage of [earlier]? Whisper copies its context when a part holds hardly any speech. */
    fun isPassageOf(text: String, earlier: String): Boolean {
        fun words(t: String) = t.lowercase().split(Regex("[^\\p{L}\\p{N}]+")).filter { it.isNotEmpty() }
        val w = words(text)
        return w.size >= 3 && (" " + words(earlier).joinToString(" ") + " ").contains(" " + w.joinToString(" ") + " ")
    }

    /** Same words (case and punctuation ignored): a chunk that only repeats the one before is the model copying its context. */
    fun sameWords(a: String, b: String): Boolean {
        val x = core(a)
        return x.isNotEmpty() && x == core(b)
    }

    /**
     * Whether a chunk's text may be given to the model as context for the next chunk. Not if it is
     *  - sparse: < 0.5 words/s over >= 4 s (mostly music or noise with a stray word, e.g. a hallucinated "The End"),
     *  - mostly numbers (a counted intro "1,2,3,4,…", or a dictated phone number).
     * Such text stays in the result. Measured on songs: one bad chunk used as context was copied into every
     * following chunk and wiped out the rest of the recording. (Repetitive text is NOT excluded: real lyrics as
     * context helped the next chunks more than a repeated chorus hurt.)
     */
    fun isGoodContext(text: String, seconds: Float): Boolean {
        val words = text.lowercase().split(Regex("[^\\p{L}\\p{N}'’]+")).filter { it.isNotEmpty() }
        if (seconds >= 4f && words.size < 0.5f * seconds) return false
        if (words.size >= 6 && words.count { w -> w.all { it.isDigit() } } * 2 > words.size) return false
        return true
    }

    /**
     * Removes music symbols and bracketed sound annotations ("[Music]", "(laughs)", "*applause*", "♪ … ♪" keeps the
     * words between the notes). Bracketed text that is not a sound description is left alone.
     */
    fun stripAnnotations(text: String): String {
        if (text.isEmpty()) return text
        var t = text.replace(Regex("[♪♫♬♩🎵🎶]+"), " ")
        t = Regex("[\\[(*]([^\\[\\]()*]{1,60})[\\])*]").replace(t) { m ->
            if (isAnnotation(m.groupValues[1])) " " else m.value
        }
        return if (t == text) text else t.replace(Regex("[ \\t]{2,}"), " ").replace(Regex(" +([,.!?;:])"), "$1").trim()
    }
}

/** Small typography fixes on the final text. */
object Typography {
    // abbreviations after which a lower-case word is normal ("etc. and", "bzw. die")
    private val abbreviations = setOf(
        "etc", "usw", "bzw", "vgl", "ggf", "inkl", "exkl", "evtl", "bspw", "sog", "ca", "approx", "vs", "resp", "incl",
        "excl", "min", "max", "nr", "no", "vol", "ref", "fig", "abb", "geb", "gest", "str", "tel", "zzgl", "abzgl", "mio",
        "mrd", "jh", "jhd", "chr", "sek", "std", "mind", "dt", "engl", "frz", "lat", "dgl", "hrsg", "ff", "cf", "al",
    )
    private val sentenceEnd = Regex("(?<=(?:^|\\s)(\\p{L}{2,40}))([.!?])(\\s+)([\"'„“‚‘(]?)(\\p{Ll})")

    /**
     * "Great!! Really??" → "Great! Really?" (runs of the same !/? are model noise in dictation); "#####" runs (a
     * decoding artefact on music) are removed.
     */
    fun collapsePunctuation(text: String): String {
        var t = text.replace(Regex("([!?])\\1+"), "$1").replace(Regex(",{2,}"), ",").replace(Regex("(?<![.])\\.\\.(?![.])"), ".")
        if (t.contains("###")) t = t.replace(Regex("#{3,}"), " ").replace(Regex("[ \\t]{2,}"), " ").replace(Regex(" +([,.!?;:])"), "$1").trim()
        return t
    }

    /**
     * Capitalises a word that follows a sentence end ("… known. laughing" → "… known. Laughing"). Not after
     * abbreviations, single letters ("z. B. das"), numbers ("3. mai") or dotted forms ("e.g. this").
     */
    fun capitalizeSentences(text: String): String = sentenceEnd.replace(text) { m ->
        val word = m.groupValues[1]
        val punct = m.groupValues[2]
        if (punct == "." && (word.lowercase() in abbreviations || word.length < 3)) m.value
        else punct + m.groupValues[3] + m.groupValues[4] + m.groupValues[5].uppercase()
    }
}

object FuzzyDictionary {
    private fun fold(s: String): String {
        val sb = StringBuilder()
        for (ch in s.lowercase()) sb.append(when (ch) {
            'ä' -> 'a'; 'ö' -> 'o'; 'ü' -> 'u'; 'é', 'è', 'ê', 'ë' -> 'e'; 'à', 'â', 'á' -> 'a'
            'î', 'ï', 'í' -> 'i'; 'ô', 'ó' -> 'o'; 'ù', 'û', 'ú' -> 'u'; 'ç' -> 'c'; 'ñ' -> 'n'; 'ß' -> 's'
            else -> ch
        })
        return sb.toString().filter { it.isLetterOrDigit() }
    }

    internal fun distance(a: String, b: String): Int {
        if (a == b) return 0
        val n = a.length; val m = b.length
        if (n == 0) return m
        if (m == 0) return n
        var p2 = IntArray(m + 1)
        var p1 = IntArray(m + 1) { it }
        var cur = IntArray(m + 1)
        for (i in 1..n) {
            cur[0] = i
            for (j in 1..m) {
                val cost = if (a[i - 1] == b[j - 1]) 0 else 1
                var v = minOf(p1[j] + 1, cur[j - 1] + 1, p1[j - 1] + cost)
                if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) v = minOf(v, p2[j - 2] + 1)
                cur[j] = v
            }
            val tmp = p2; p2 = p1; p1 = cur; cur = tmp
        }
        return p1[m]
    }

    // first letters that sound alike
    private fun cls(c: Char) = when (c) { 'c', 'k', 'q' -> 'k'; 's', 'z' -> 's'; 'f', 'v', 'p' -> if (c == 'p') 'p' else 'f'; 'i', 'y', 'j' -> 'i'; else -> c }

    private val wordRe = Regex("[\\p{L}\\p{N}][\\p{L}\\p{N}'’]*")

    /**
     * Replaces words (or 2–3 word runs) of [text] that are a near miss of a dictionary term by the term itself.
     * Conservative: terms and candidates need >= 4 letters, everyday words are never touched, and the first
     * letter has to sound alike.
     */
    fun apply(text: String, terms: List<String>, lang: String? = null): String {
        val usable = terms.map { it.trim() }.filter { fold(it).length >= 4 }.distinct()
        if (usable.isEmpty() || text.isBlank()) return text
        val exact = usable.map { fold(it) }.toSet()
        val spans = wordRe.findAll(text).map { it.range to it.value }.toList()
        if (spans.isEmpty()) return text
        val folded = usable.map { fold(it) }
        val sb = StringBuilder()
        var pos = 0
        var i = 0
        while (i < spans.size) {
            var bestN = 0
            var bestTerm: String? = null
            var bestD = Int.MAX_VALUE
            var unchanged = false
            for ((ti, term) in usable.withIndex()) {
                val t = folded[ti]
                val termWords = term.split(Regex("\\s+")).size
                for (n in minOf(3, termWords + 1) downTo maxOf(1, termWords - 1)) {
                    if (i + n > spans.size) continue
                    var contiguous = true
                    for (k in 0 until n - 1) {
                        val gap = text.substring(spans[i + k].first.last + 1, spans[i + k + 1].first.first)
                        if (gap.isNotBlank()) { contiguous = false; break }
                    }
                    if (!contiguous) continue
                    val runWords = (0 until n).map { spans[i + it].second }
                    val joined = fold(runWords.joinToString(""))
                    val d: Int
                    if (joined == t) {
                        d = 0
                        if (runWords.joinToString(" ") == term) { bestTerm = term; bestN = n; bestD = -1; unchanged = true; break }
                    } else {
                        if (joined.length < 4 || joined in exact) continue
                        if (n == 1 && FunctionWords.isEverydayWord(runWords[0])) continue
                        if (cls(joined[0]) != cls(t[0])) continue
                        d = distance(joined, t)
                        val longest = maxOf(joined.length, t.length)
                        val limit = when { longest <= 5 -> 1; longest <= 8 -> 2; else -> 3 }
                        val sim = 1.0 - d.toDouble() / longest
                        val minSim = if (longest <= 5) 0.75 else 0.78
                        if (d == 0 || d > limit || sim < minSim) continue
                        if (abs(joined.length - t.length) > 2) continue
                    }
                    if (d < bestD || (d == bestD && n > bestN)) { bestD = d; bestTerm = term; bestN = n }
                }
                if (unchanged) break
            }
            if (bestTerm == null) { i++; continue }
            if (!unchanged) {
                sb.append(text, pos, spans[i].first.first)
                sb.append(bestTerm)
                pos = spans[i + bestN - 1].first.last + 1
            }
            i += bestN
        }
        sb.append(text, pos, text.length)
        return sb.toString()
    }

    private fun abs(x: Int) = if (x < 0) -x else x
}

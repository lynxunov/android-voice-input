package org.futo.voiceinput.shared.whisper

/**
 * Fork 1.15.0: language of a recognised text, from its small words. Parakeet detects the language itself but does not say
 * which one it was; the clean-up rules, the dictionary and the "detected languages" line need to know.
 * Deliberately undecided (null) for short or balanced texts: the rules then use every enabled language, as before.
 */
object TextLanguage {
    private fun w(s: String) = s.split(' ').toSet()
    // Frequent function words; words shared by two of the languages are left out of both ("in", "die", "was", "war", "so", "an", "am", "on", "a", "me", "son").
    private val words: Map<String, Set<String>> = mapOf(
        "en" to w("the and of to is that it for with you this are be not have from or by but they his her she he we what were which there their been has had will would can could when who my your i do does if about out up all than them then some our its into"),
        "de" to w("und der das ist nicht ich zu mit sich auf für von dem den ein eine einen einem einer es wir sie er auch wie bei nach aus noch nur oder aber wenn als dass wird sind haben hat ihr mir mich dich uns kann schon mal vom zum zur über durch werden wurde sein seine ihre keine kein mehr dann doch hier jetzt sehr immer bis gegen zwischen"),
        "fr" to w("le les des du est et une que qui pas je tu il elle nous vous ils dans pour sur avec au aux ce cette ces mais ou où sont être avoir fait plus comme tout leur ne ça sa ses mon ma mes très aussi"),
        "es" to w("el los las una y es que en con por para del al lo su sus se más pero como muy está están fue ha hay este esta esto yo tú él ella nosotros porque cuando donde también ya sin sobre entre"),
        "it" to w("il gli di è e che non per una sono con del della dei delle nel nella ma come più anche questo questa ha hanno io lui lei noi perché quando dove molto sul alla al ho"),
        "nl" to w("het een van en niet ik je dat zijn voor met op aan er maar om hij ze ook als dan naar bij uit wat worden heeft hebben deze nog wel kan geen wij jullie"),
        "pt" to w("o os uma não do da dos das em para com por mais mas foi ao ele ela você são está isso muito já também quando nós seu sua pelo pela"),
        "pl" to w("i w nie na się z do jest to że jak ale o co po tak za od czy tylko już przez dla są być jego jej my wy oni bardzo"),
    )

    /** For every candidate with a word list: how many of its own small words the text has. */
    fun evidence(text: String, candidates: Collection<String>): Map<String, Int> {
        val lists = candidates.distinct().mapNotNull { c -> words[c]?.let { c to it } }
        val tokens = tokens(text)
        return lists.associate { (c, l) -> c to tokens.count { t -> t in l && lists.none { (o, ol) -> o != c && t in ol } } }
    }

    private fun tokens(text: String) = text.lowercase().split(Regex("[^\\p{L}'’]+")).filter { it.isNotEmpty() }

    /** The language among [candidates] the text is clearly in, else null. */
    fun guess(text: String, candidates: Collection<String>): String? {
        val all = candidates.distinct()
        val size = tokens(text).size
        val scores = evidence(text, all).entries.sortedByDescending { it.value }
        val n = scores.firstOrNull()?.value ?: return null
        val second = scores.getOrNull(1)?.value ?: 0
        // candidates without a word list could be the language too: then ask for more evidence
        val need = if (scores.size < all.size) 3 else 1
        return if (n >= need && n >= 3 * second && n * 8 >= size) scores[0].key else null
    }

    /** 1.16.0: are these texts, each written on its own, in more than one language? Undecided ones do not count. */
    fun differ(texts: List<String>, candidates: Collection<String>): Boolean = texts.mapNotNull { lean(it, candidates) }.distinct().size > 1

    /** The language most small words belong to; null without any or if two languages have the same number. */
    fun lean(text: String, candidates: Collection<String>): String? {
        val e = evidence(text, candidates).entries.filter { it.value > 0 }.sortedByDescending { it.value }
        return if (e.isEmpty() || e.size > 1 && e[0].value == e[1].value) null else e[0].key
    }

    /**
     * Do these parts of one recording look like different languages? Either two parts lean to different ones, or one part
     * mixes them (Parakeet drifting: "Traffic flow ist the study of … und …").
     */
    fun mixed(parts: List<String>, candidates: Collection<String>): Boolean {
        val leaning = HashSet<String>()
        for (p in parts) {
            val e = evidence(p, candidates).entries.filter { it.value > 0 }.sortedByDescending { it.value }
            if (e.isEmpty()) continue
            leaning.add(e[0].key)
            if (e.size > 1 && e[1].value >= 2 && e[1].value * 6 >= e[0].value) return true
        }
        return leaning.size > 1
    }
}

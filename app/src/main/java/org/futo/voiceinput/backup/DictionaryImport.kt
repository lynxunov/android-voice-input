package org.futo.voiceinput.backup

import org.futo.voiceinput.shared.whisper.DictKind
import org.futo.voiceinput.shared.whisper.DictionaryEntry
import org.futo.voiceinput.shared.whisper.DictionaryJson
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayInputStream
import java.util.zip.ZipInputStream

/**
 * 1.13.0: words for the Dictionary from other places. Pure Kotlin + org.json (tested on the JVM).
 *
 * Supported:
 *  - plain lists (.txt / .lst): one word or phrase per line, "#" starts a comment;
 *  - CSV: columns word[, language][, heard as (several separated by "|")][, kind (word/block)], with or without a
 *    header row (word/term, language/lang/locale, heard_as/heard, kind/type); "," ";" or tab separated;
 *  - JSON: this app's dictionary file, a list of words, or a list of objects {word, language, heardAs, kind};
 *    also {"words": [...]} / {"entries": [...]};
 *  - JSONL: one word (JSON string) or object per line;
 *  - Gboard: the exported PersonalDictionary.zip or its dictionary.txt ("# Gboard Dictionary" header, tab separated
 *    shortcut / word / language; the column order is taken from a "# Gboard Dictionary format:" line if present);
 *  - LeanType / HeliBoard backup .zip: their blocked words (blacklists/<language>.txt) as blocked words;
 *  - Android's personal dictionary (used by LeanType, HeliBoard, AOSP keyboards): rows read by the app.
 */
object DictionaryImport {
    enum class Source { TEXT, CSV, JSON, JSONL, GBOARD, LEANTYPE_BACKUP, ANDROID_PERSONAL }

    data class Word(
        val text: String,
        /** null: all languages */
        val lang: String? = null,
        val kind: DictKind = DictKind.WORD,
        val heardAs: List<String> = emptyList(),
    )

    data class Result(val source: Source, val words: List<Word>, val skipped: Int, val entries: List<DictionaryEntry> = emptyList()) {
        /** Words with a language given by the source. */
        val withLanguage: Int get() = words.count { it.lang != null }
    }

    const val MAX_WORD_LENGTH = 100
    const val MAX_WORDS = 20000

    /** [name] = file name (for the extension), [data] = file content. */
    fun parse(name: String, data: ByteArray): Result {
        val lower = name.lowercase()
        if (isZip(data)) return parseZip(data)
        val text = decode(data)
        return when {
            text.trimStart('\uFEFF').startsWith("# Gboard Dictionary") -> parseGboard(text)
            lower.endsWith(".jsonl") || lower.endsWith(".ndjson") -> parseJsonLines(text)
            lower.endsWith(".json") -> parseJson(text)
            lower.endsWith(".csv") || lower.endsWith(".tsv") -> parseCsv(text)
            else -> sniff(text)
        }
    }

    private fun sniff(text: String): Result {
        val t = text.trimStart('\uFEFF').trimStart()
        if (t.startsWith("[") || t.startsWith("{")) {
            val firstLine = t.lineSequence().first().trim()
            return if (firstLine.startsWith("{") && firstLine.endsWith("}") && t.lines().count { it.isNotBlank() } > 1) parseJsonLines(text) else parseJson(text)
        }
        return parseText(text)
    }

    private fun isZip(d: ByteArray) = d.size > 4 && d[0] == 'P'.code.toByte() && d[1] == 'K'.code.toByte() && d[2].toInt() == 3 && d[3].toInt() == 4

    private fun decode(d: ByteArray): String {
        // UTF-16 with BOM (Windows exports), else UTF-8
        if (d.size >= 2 && d[0] == 0xFF.toByte() && d[1] == 0xFE.toByte()) return String(d, 2, d.size - 2, Charsets.UTF_16LE)
        if (d.size >= 2 && d[0] == 0xFE.toByte() && d[1] == 0xFF.toByte()) return String(d, 2, d.size - 2, Charsets.UTF_16BE)
        return String(d, Charsets.UTF_8).removePrefix("\uFEFF")
    }

    /** "en-US", "en_US", "EN" -> "en"; "" / "all" / "*" -> null (all languages). */
    fun normLang(tag: String?): String? {
        val t = tag?.trim()?.lowercase() ?: return null
        if (t.isEmpty() || t == "*" || t == "all" || t == "zz" || t == "und" || t == "null") return null
        val base = t.split('-', '_').first()
        return if (base.length in 2..3 && base.all { it in 'a'..'z' }) base else null
    }

    private fun cleanWord(w: String?): String? {
        val s = w?.replace(Regex("\\s+"), " ")?.trim() ?: return null
        if (s.isEmpty() || s.length > MAX_WORD_LENGTH) return null
        if (s.any { it.isISOControl() }) return null
        return s
    }

    private fun kindOf(s: String?): DictKind {
        val k = s?.trim()?.lowercase() ?: return DictKind.WORD
        return if (k in setOf("block", "blocked", "b", "blacklist", "blocklist", "ban", "never")) DictKind.BLOCK else DictKind.WORD
    }

    private fun splitHeard(s: String?): List<String> =
        s?.split('|')?.mapNotNull { cleanWord(it) } ?: emptyList()

    private fun finish(source: Source, raw: List<Word?>, extraSkipped: Int = 0): Result {
        val ok = raw.filterNotNull()
        val unique = ok.distinctBy { Triple(it.text.lowercase(), it.lang, it.kind) }
        val limited = unique.take(MAX_WORDS)
        // skipped = invalid + duplicates + over the limit
        return Result(source, limited, raw.size - limited.size + extraSkipped)
    }

    // ---------- text

    fun parseText(text: String): Result {
        val raw = text.lines().map { it.trim() }.filter { it.isNotEmpty() && !it.startsWith("#") && !it.startsWith("//") }
        return finish(Source.TEXT, raw.map { line -> cleanWord(line)?.let { Word(it) } })
    }

    // ---------- CSV

    fun parseCsv(text: String): Result {
        val lines = text.lines().filter { it.isNotBlank() && !it.trimStart().startsWith("#") }
        if (lines.isEmpty()) return Result(Source.CSV, emptyList(), 0)
        val delim = listOf('\t', ';', ',').maxByOrNull { d -> lines.take(20).sumOf { l -> splitCsv(l, d).size - 1 } } ?: ','
        val rows = lines.map { splitCsv(it, delim) }
        val head = rows.first().map { it.trim().lowercase().replace(' ', '_') }
        val wordCol = head.indexOfFirst { it in setOf("word", "term", "words", "expression", "phrase", "wort") }
        val hasHeader = wordCol >= 0
        val idx = if (hasHeader) mapOf(
            "word" to wordCol,
            "lang" to head.indexOfFirst { it in setOf("language", "lang", "locale", "language_tag", "sprache") },
            "heard" to head.indexOfFirst { it in setOf("heard_as", "heardas", "heard", "sounds_like", "gehört_als") },
            "kind" to head.indexOfFirst { it in setOf("kind", "type", "blocked", "art") },
        ) else mapOf("word" to 0, "lang" to 1, "heard" to 2, "kind" to 3)
        val data = if (hasHeader) rows.drop(1) else rows
        fun col(r: List<String>, k: String) = idx[k]?.takeIf { it >= 0 && it < r.size }?.let { r[it] }
        val words = data.map { r ->
            val w = cleanWord(col(r, "word")) ?: return@map null
            val langRaw = col(r, "lang")
            // without a header, a second column only counts as a language if it looks like one
            val lang = normLang(langRaw)
            val kindRaw = col(r, "kind")
            val kind = if (hasHeader && idx["kind"]?.let { head.getOrNull(it) } == "blocked")
                (if (kindRaw?.trim()?.lowercase() in setOf("1", "true", "yes", "ja", "x")) DictKind.BLOCK else DictKind.WORD)
            else kindOf(kindRaw)
            Word(w, lang, kind, splitHeard(col(r, "heard")).filter { !it.equals(w, ignoreCase = true) })
        }
        return finish(Source.CSV, words)
    }

    /** RFC 4180 fields of one line ("" inside quotes = one quote). */
    internal fun splitCsv(line: String, d: Char): List<String> {
        val out = ArrayList<String>()
        val sb = StringBuilder()
        var quoted = false
        var i = 0
        while (i < line.length) {
            val c = line[i]
            when {
                quoted && c == '"' && i + 1 < line.length && line[i + 1] == '"' -> { sb.append('"'); i++ }
                c == '"' -> quoted = !quoted
                !quoted && c == d -> { out.add(sb.toString()); sb.setLength(0) }
                else -> sb.append(c)
            }
            i++
        }
        out.add(sb.toString())
        return out
    }

    // ---------- JSON / JSONL

    private fun wordFromJson(v: Any?): Word? = when (v) {
        is String -> cleanWord(v)?.let { Word(it) }
        is JSONObject -> {
            val w = cleanWord(v.optString("word").ifEmpty { v.optString("term").ifEmpty { v.optString("text") } })
            if (w == null) null else {
                val lang = normLang(v.optString("language").ifEmpty { v.optString("lang").ifEmpty { v.optString("locale") } })
                val heard = when (val h = v.opt("heardAs") ?: v.opt("heard_as") ?: v.opt("heard")) {
                    is JSONArray -> (0 until h.length()).mapNotNull { cleanWord(h.optString(it)) }
                    is String -> splitHeard(h)
                    else -> emptyList()
                }
                val kind = if (v.optBoolean("blocked", false)) DictKind.BLOCK else kindOf(v.optString("kind").ifEmpty { v.optString("type") })
                Word(w, lang, kind, heard.filter { !it.equals(w, ignoreCase = true) })
            }
        }
        else -> null
    }

    fun parseJson(text: String): Result {
        val t = text.trim()
        return try {
            if (t.startsWith("{")) {
                val o = JSONObject(t)
                // this app's own format (also inside a backup): keep the entries exactly
                val entriesArr = o.optJSONArray("entries")
                if (entriesArr != null && entriesArr.length() > 0 && entriesArr.optJSONObject(0)?.has("variants") == true) {
                    val entries = DictionaryJson.parse(t)
                    return Result(Source.JSON, emptyList(), entriesArr.length() - entries.size, entries)
                }
                val arr = o.optJSONArray("words") ?: entriesArr ?: o.optJSONArray("dictionary") ?: JSONArray()
                finish(Source.JSON, (0 until arr.length()).map { wordFromJson(arr.opt(it)) })
            } else {
                val arr = JSONArray(t)
                finish(Source.JSON, (0 until arr.length()).map { wordFromJson(arr.opt(it)) })
            }
        } catch (_: Exception) {
            Result(Source.JSON, emptyList(), 1)
        }
    }

    fun parseJsonLines(text: String): Result {
        val lines = text.lines().map { it.trim() }.filter { it.isNotEmpty() }
        val words = lines.map { l ->
            try {
                when {
                    l.startsWith("{") -> wordFromJson(JSONObject(l))
                    l.startsWith("\"") -> wordFromJson(JSONArray("[$l]").opt(0))
                    else -> null
                }
            } catch (_: Exception) {
                null
            }
        }
        return finish(Source.JSONL, words)
    }

    // ---------- Gboard

    fun parseGboard(text: String): Result {
        var wordCol = 1
        var langCol = 2
        val rows = ArrayList<Word?>()
        for (raw in text.removePrefix("\uFEFF").lines()) {
            val line = raw.trimEnd('\r')
            if (line.isBlank()) continue
            if (line.startsWith("#")) {
                val f = Regex("#\\s*Gboard Dictionary format:\\s*(.*)").find(line)
                if (f != null) {
                    val cols = f.groupValues[1].split('\t', ' ').map { it.trim().lowercase() }.filter { it.isNotEmpty() }
                    cols.indexOf("word").takeIf { it >= 0 }?.let { wordCol = it }
                    (cols.indexOf("language_tag").takeIf { it >= 0 } ?: cols.indexOf("locale").takeIf { it >= 0 })?.let { langCol = it }
                }
                continue
            }
            val c = line.split('\t')
            val word = if (c.size == 1) c[0] else c.getOrNull(wordCol)
            rows.add(cleanWord(word)?.let { Word(it, normLang(c.getOrNull(langCol))) })
        }
        return finish(Source.GBOARD, rows)
    }

    // ---------- ZIP (Gboard export, LeanType/HeliBoard backup)

    fun parseZip(data: ByteArray): Result {
        val files = LinkedHashMap<String, ByteArray>()
        ZipInputStream(ByteArrayInputStream(data)).use { z ->
            var total = 0L
            while (true) {
                val e = z.nextEntry ?: break
                if (e.isDirectory) continue
                val n = e.name.replace('\\', '/')
                val interesting = n.endsWith("dictionary.txt", ignoreCase = true) || Regex("(^|/)blacklists/[^/]+\\.txt$").containsMatchIn(n)
                if (!interesting) continue
                val bytes = z.readBytes()
                total += bytes.size
                if (total > 32L shl 20) break   // a word list is never this big
                files[n] = bytes
            }
        }
        files.entries.firstOrNull { it.key.endsWith("dictionary.txt", ignoreCase = true) }?.let {
            return parseGboard(decode(it.value))
        }
        val blocked = files.filterKeys { it.contains("blacklists/") }
        if (blocked.isNotEmpty()) {
            val words = blocked.flatMap { (path, bytes) ->
                val lang = normLang(path.substringAfterLast('/').removeSuffix(".txt"))
                decode(bytes).lines().map { it.trim() }.filter { it.isNotEmpty() && !it.startsWith("#") }
                    .map { w -> cleanWord(w)?.let { Word(it, lang, DictKind.BLOCK) } }
            }
            return finish(Source.LEANTYPE_BACKUP, words)
        }
        return Result(Source.GBOARD, emptyList(), 0)
    }

    // ---------- Android's personal dictionary rows (word, locale)

    fun fromPersonalDictionary(rows: List<Pair<String?, String?>>): Result =
        finish(Source.ANDROID_PERSONAL, rows.map { (w, l) -> cleanWord(w)?.let { Word(it, normLang(l)) } })

    // ---------- merge

    data class Merge(val entries: List<DictionaryEntry>, val added: Int, val updated: Int, val unchanged: Int)

    /**
     * Adds [words] to [existing]. [useLanguages] false: every word for all languages. [kindOverride] forces the kind.
     * A word that is already there (same kind, same spelling for the same language or for all languages) is not added
     * twice; new "heard as" spellings are added to it.
     */
    fun merge(existing: List<DictionaryEntry>, words: List<Word>, useLanguages: Boolean, kindOverride: DictKind? = null): Merge {
        val out = existing.toMutableList()
        var added = 0
        var updated = 0
        var unchanged = 0
        for (w in words) {
            val kind = kindOverride ?: w.kind
            val lang = if (useLanguages) w.lang ?: DictionaryEntry.ALL else DictionaryEntry.ALL
            val i = out.indexOfFirst { e ->
                e.kind == kind && (e.variants[lang]?.equals(w.text, ignoreCase = true) == true ||
                    e.variants[DictionaryEntry.ALL]?.equals(w.text, ignoreCase = true) == true)
            }
            if (i < 0) {
                out.add(DictionaryEntry(kind, mapOf(lang to w.text), heardAs = if (kind == DictKind.WORD) w.heardAs else emptyList()))
                added++
            } else {
                val e = out[i]
                val newHeard = if (kind == DictKind.WORD) w.heardAs.filter { h -> e.heardAs.none { it.equals(h, ignoreCase = true) } } else emptyList()
                if (newHeard.isEmpty()) unchanged++ else { out[i] = e.copy(heardAs = e.heardAs + newHeard); updated++ }
            }
        }
        return Merge(out, added, updated, unchanged)
    }

    /** Entries in this app's own format (from a .json export/backup): added unless an equal entry exists. */
    fun mergeEntries(existing: List<DictionaryEntry>, entries: List<DictionaryEntry>): Merge {
        val out = existing.toMutableList()
        var added = 0
        var unchanged = 0
        for (e in entries) {
            val same = out.any { o -> o.kind == e.kind && o.variants.mapValues { it.value.lowercase() } == e.variants.mapValues { it.value.lowercase() } }
            if (same) unchanged++ else { out.add(e); added++ }
        }
        return Merge(out, added, 0, unchanged)
    }
}

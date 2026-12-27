package org.futo.voiceinput.shared.whisper

/**
 * Fork 1.15.0: numbers the model wrote as words -> digits, German and English.
 *   "neunzehn Uhr fünfzehn" -> "19:15 Uhr", "zweiundzwanzig Euro fünfzig" -> "22,50 €", "at five thirty pm" -> "at 5:30 pm"
 * Cautious on purpose, because a wrong digit is worse than a spelled-out number:
 *  - one ("ein", "eine", "one") is never converted on its own; small numbers (up to twelve) only where a figure is
 *    clearly meant (before a unit, in a time, a price, a decimal, a date, after "Seite", "page", …),
 *  - a list or count ("eins zwei drei") stays; four or more single digits in a row are a code or phone number,
 *  - numbers with punctuation between them are never combined.
 * Pure Kotlin, JVM-tested (tools/lynx-tests/jvm/SpokenNumbersTest.kt).
 */
object SpokenNumbers {
    // ---- number words ------------------------------------------------------------------------------------------
    private val deUnits = mapOf("ein" to 1, "eins" to 1, "zwei" to 2, "zwo" to 2, "drei" to 3, "vier" to 4, "fünf" to 5,
        "sechs" to 6, "sieben" to 7, "acht" to 8, "neun" to 9)
    private val deTeens = mapOf("zehn" to 10, "elf" to 11, "zwölf" to 12, "dreizehn" to 13, "vierzehn" to 14, "fünfzehn" to 15,
        "sechzehn" to 16, "siebzehn" to 17, "achtzehn" to 18, "neunzehn" to 19)
    private val deTens = mapOf("zwanzig" to 20, "dreissig" to 30, "vierzig" to 40, "fünfzig" to 50, "sechzig" to 60,
        "siebzig" to 70, "achtzig" to 80, "neunzig" to 90)
    private val enUnits = mapOf("one" to 1, "two" to 2, "three" to 3, "four" to 4, "five" to 5, "six" to 6, "seven" to 7, "eight" to 8, "nine" to 9)
    private val enTeens = mapOf("ten" to 10, "eleven" to 11, "twelve" to 12, "thirteen" to 13, "fourteen" to 14, "fifteen" to 15,
        "sixteen" to 16, "seventeen" to 17, "eighteen" to 18, "nineteen" to 19)
    private val enTens = mapOf("twenty" to 20, "thirty" to 30, "forty" to 40, "fifty" to 50, "sixty" to 60, "seventy" to 70, "eighty" to 80, "ninety" to 90)

    /** "zweihundertfünfzig" -> 250, null if [w] is not a German number written as one word. "hundert"/"tausend" alone: null. */
    internal fun german(w: String): Int? {
        val s = w.lowercase().replace("ß", "ss")
        if (s == "null") return 0
        if (s == "hundert" || s == "tausend") return null
        return deBelowMillion(s)
    }

    private fun deBelow100(s: String): Int? {
        (deUnits[s] ?: deTeens[s] ?: deTens[s])?.let { return it }
        val u = s.indexOf("und")
        if (u <= 0) return null
        val unit = deUnits[s.substring(0, u)] ?: return null
        val tens = deTens[s.substring(u + 3)] ?: return null
        return tens + unit
    }

    private fun deBelowMillion(s: String): Int? {
        val k = s.indexOf("tausend")
        if (k >= 0) {
            val left = if (k == 0) 1 else deBelow1000(s.substring(0, k)) ?: return null
            val rest = s.substring(k + 7).let { if (it.startsWith("und") && it.length > 3) it.substring(3) else it }
            if (rest.isEmpty()) return left * 1000
            val right = deBelow1000(rest) ?: return null
            return if (right < 1000) left * 1000 + right else null
        }
        return deBelow1000(s)
    }

    /** Also "neunzehnhundertneunundachtzig" (1989). */
    private fun deBelow1000(s: String): Int? {
        val h = s.indexOf("hundert")
        if (h < 0) return deBelow100(s)
        val left = if (h == 0) 1 else deBelow100(s.substring(0, h)) ?: return null
        if (left > 19 || left == 10) return null
        val rest = s.substring(h + 7).let { if (it.startsWith("und") && it.length > 3) it.substring(3) else it }
        return left * 100 + if (rest.isEmpty()) 0 else deBelow100(rest) ?: return null
    }

    /** True for a number word or a figure; used so that repeated digits ("null eins null eins") are not taken for a stutter. */
    fun isNumber(word: String): Boolean {
        val w = word.trim { !it.isLetterOrDigit() }.lowercase()
        return w.isNotEmpty() && (w.all { it.isDigit() } || german(w) != null || w in enUnits || w in enTeens || w in enTens || w == "zero" ||
            w.split('-').let { it.size == 2 && it[0] in enTens && it[1] in enUnits })
    }

    // ---- context words -----------------------------------------------------------------------------------------
    private val deMeasures = setOf("prozent", "grad", "kilometer", "kilometern", "meter", "metern", "zentimeter", "zentimetern", "millimeter",
        "quadratmeter", "quadratmetern", "kubikmeter", "kilo", "kilogramm", "gramm", "milligramm", "liter", "litern", "milliliter", "euro", "cent", "dollar",
        "franken", "pfund", "volt", "watt", "kilowatt", "kilowattstunden", "ampere", "hertz", "gigahertz", "megahertz", "megabyte", "gigabyte", "terabyte",
        "millionen", "milliarden", "uhr", "stundenkilometer", "stundenkilometern", "pixel", "zoll",
        "km", "m", "cm", "mm", "kg", "g", "l", "ml", "km/h", "kmh", "kwh", "kw", "mb", "gb", "tb", "€", "%", "°c", "°")
    private val enMeasures = setOf("percent", "degrees", "kilometers", "kilometres", "miles", "meters", "metres", "centimeters", "centimetres",
        "millimeters", "millimetres", "inches", "kilos", "kilograms", "grams", "milligrams", "ounces", "liters", "litres", "milliliters", "millilitres",
        "dollars", "euros", "pounds", "cents", "volts", "watts", "kilowatts", "amps", "hertz", "gigahertz", "megahertz", "megabytes", "gigabytes", "terabytes",
        "million", "billion", "o'clock", "o’clock", "pixels", "km", "cm", "mm", "kg", "mph", "mb", "gb", "tb", "%", "°c", "°f")
    private val deLabels = setOf("seite", "kapitel", "version", "nummer", "zimmer", "gleis", "hausnummer", "paragraf", "paragraph", "artikel",
        "raum", "stufe", "level", "etage", "platz", "schritt", "folge", "staffel", "kanal", "linie", "bus", "android", "windows", "python")
    private val enLabels = setOf("page", "chapter", "version", "episode", "season", "level", "platform", "gate", "flight", "android", "windows", "python", "channel")
    private val deMonths = setOf("januar", "jänner", "februar", "märz", "april", "mai", "juni", "juli", "august", "september", "oktober", "november", "dezember")
    private val enMonths = setOf("january", "february", "march", "april", "may", "june", "july", "august", "september", "october", "november", "december")
    private val atWords = setOf("at", "by", "until", "till", "around", "about", "from", "before", "after", "to", "past")

    private val deOrdinals: Map<String, Int> = HashMap<String, Int>().apply {
        val stems = mutableMapOf("erst" to 1, "zweit" to 2, "dritt" to 3, "viert" to 4, "fünft" to 5, "sechst" to 6, "siebt" to 7, "siebent" to 7, "acht" to 8, "neunt" to 9)
        for ((w, v) in deTeens) stems[w + "t"] = v
        for (v in 20..31) { val t = if (v < 30) "zwanzig" else "dreissig"; stems[(if (v % 10 == 0) "" else deUnits.entries.first { it.value == v % 10 }.key + "und") + t + "st"] = v }
        for ((st, v) in stems) for (e in listOf("e", "en", "er", "es", "em")) put(st + e, v)
    }
    private val enOrdinals: Map<String, Int> = HashMap<String, Int>().apply {
        listOf("first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth", "ninth", "tenth", "eleventh", "twelfth", "thirteenth", "fourteenth",
            "fifteenth", "sixteenth", "seventeenth", "eighteenth", "nineteenth", "twentieth").forEachIndexed { i, w -> put(w, i + 1) }
        for (u in 1..9) put("twenty-" + entries.first { it.value == u }.key, 20 + u)
        put("thirtieth", 30); put("thirty-first", 31)
    }

    // ---- tokens ------------------------------------------------------------------------------------------------
    /** [lead] punctuation, [core] word, [tail] punctuation; [sep] = white space before the token. */
    private class Tok(val sep: String, val lead: String, val core: String, val tail: String) {
        val low = core.lowercase()
        /** The next token can belong to the same number / phrase: nothing but white space between them. */
        fun joins(next: Tok) = tail.isEmpty() && next.lead.isEmpty() && next.sep.isNotEmpty() && '\n' !in next.sep
    }

    private fun tokens(text: String): List<Tok> = Regex("(\\s*)(\\S+)").findAll(text).map {
        val raw = it.groupValues[2]
        val isEdge = { c: Char -> !c.isLetterOrDigit() && c !in "%€$£°" }
        val a = raw.indexOfFirst { c -> !isEdge(c) }
        if (a < 0) Tok(it.groupValues[1], raw, "", "") else {
            val b = raw.indexOfLast { c -> !isEdge(c) } + 1
            Tok(it.groupValues[1], raw.substring(0, a), raw.substring(a, b), raw.substring(b))
        }
    }.toList()

    /** A number at tokens[i]: its value, the first token after it, and whether the model had already written figures. */
    private class Num(val value: Long, val next: Int, val figures: Boolean, val text: String? = null)

    private class Run(val t: List<Tok>, val de: Boolean, val en: Boolean) {
        val n = t.size
        fun joined(i: Int) = i in 1 until n && t[i - 1].joins(t[i])
        fun low(i: Int) = if (i in 0 until n) t[i].low else ""
    }

    private fun figures(r: Run, i: Int): Num? {
        val c = r.t[i].core
        return if (c.isNotEmpty() && c.length <= 9 && c.all { it in '0'..'9' }) Num(c.toLong(), i + 1, true, c) else null
    }

    private fun deNum(r: Run, i: Int): Num? {
        if (!r.de) return null
        // "zwei tausend vierundzwanzig" written apart: join while one side of the gap is a hundred/thousand
        var best: Num? = german(r.t[i].low)?.let { Num(it.toLong(), i + 1, false) }
        var s = r.t[i].low
        var j = i + 1
        while (j < r.n && j - i < 5 && r.joined(j)) {
            val w = r.t[j].low
            val big = { x: String -> x.endsWith("hundert") || x.endsWith("tausend") }
            if (!big(r.t[j - 1].low) && !(w.startsWith("hundert") || w.startsWith("tausend")) && w != "und") break
            if (w == "und" && !big(r.t[j - 1].low)) break
            s += w
            german(s)?.let { best = Num(it.toLong(), j + 1, false) }
            j++
        }
        return best
    }

    private fun enBelow100(r: Run, i: Int): Num? {
        val w = r.low(i)
        val dash = w.indexOf('-')
        if (dash > 0) {
            val a = enTens[w.substring(0, dash)]; val b = enUnits[w.substring(dash + 1)]
            return if (a != null && b != null) Num((a + b).toLong(), i + 1, false) else null
        }
        enTens[w]?.let { tens ->
            val u = if (r.joined(i + 1)) enUnits[r.low(i + 1)] else null
            return if (u != null) Num((tens + u).toLong(), i + 2, false) else Num(tens.toLong(), i + 1, false)
        }
        return (enUnits[w] ?: enTeens[w])?.let { Num(it.toLong(), i + 1, false) }
    }

    private fun enNum(r: Run, i: Int): Num? {
        if (!r.en) return null
        if (r.low(i) == "zero") return Num(0, i + 1, false)
        fun below1000(at: Int): Num? {
            val a = enBelow100(r, at) ?: return null
            if (a.next < r.n && r.joined(a.next) && r.low(a.next) == "hundred" && a.value in 1..99 && a.value % 10 != 0L) {
                var k = a.next + 1
                if (k + 1 < r.n && r.joined(k) && r.low(k) == "and" && r.joined(k + 1)) k++
                val b = if (k < r.n && r.joined(k)) enBelow100(r, k) else null
                return if (b != null) Num(a.value * 100 + b.value, b.next, false) else Num(a.value * 100, a.next + 1, false)
            }
            return a
        }
        val a = below1000(i) ?: return null
        if (a.value < 1000 && a.next < r.n && r.joined(a.next) && r.low(a.next) == "thousand") {
            var k = a.next + 1
            if (k + 1 < r.n && r.joined(k) && r.low(k) == "and" && r.joined(k + 1)) k++
            val b = if (k < r.n && r.joined(k)) below1000(k) else null
            return if (b != null && b.value < 1000) Num(a.value * 1000 + b.value, b.next, false) else Num(a.value * 1000, a.next + 1, false)
        }
        // years in pairs: "nineteen eighty-nine", "twenty twenty-four", "nineteen oh five"
        if ((a.value == 19L || a.value == 20L) && a.next == i + 1 && r.joined(a.next)) {
            val b = enBelow100(r, a.next)
            if (b != null && b.value in 10..99) return Num(a.value * 100 + b.value, b.next, false, "${a.value * 100 + b.value}")
            if (a.value == 19L && r.low(a.next) in setOf("oh", "o") && r.joined(a.next + 1))
                enUnits[r.low(a.next + 1)]?.let { return Num(1900L + it, a.next + 2, false, "${1900 + it}") }
        }
        return a
    }

    private fun group(v: Long, sep: String): String {
        val s = v.toString()
        return if (s.length < 5) s else s.reversed().chunked(3).joinToString(sep.reversed()).reversed()
    }

    /** Capitalised word straight after a number: in German a noun it counts ("neunzehn Uhr fünfzehn Gäste"), so nothing is merged. */
    private fun nounFollows(r: Run, i: Int) = i < r.n && r.joined(i) && r.t[i].core.firstOrNull()?.isUpperCase() == true

    fun apply(text: String, languages: Collection<String>): String {
        val de = "de" in languages; val en = "en" in languages
        if ((!de && !en) || text.isBlank()) return text
        val r = Run(tokens(text), de, en)
        val out = StringBuilder()
        var i = 0
        fun put(from: Int, next: Int, s: String) { out.append(r.t[from].sep).append(r.t[from].lead).append(s).append(r.t[next - 1].tail); i = next }
        while (i < r.n) {
            val t = r.t[i]
            if (t.core.isEmpty()) { out.append(t.sep).append(t.lead); i++; continue }
            val run = digitRun(r, i)
            if (run != null) { put(i, run.next, run.text!!); continue }
            val done = date(r, i) ?: phrase(r, i)
            if (done != null) { put(i, done.next, done.text!!); continue }
            out.append(t.sep).append(t.lead).append(t.core).append(t.tail); i++
        }
        return out.toString()
    }

    /** Four or more single digits said one after the other: phone number, code, PIN. Counting ("eins zwei drei vier") stays. */
    private fun digitRun(r: Run, i: Int): Num? {
        fun digit(k: Int, german: Boolean): Int? = if (german) (if (r.low(k) == "null") 0 else deUnits[r.low(k)].takeIf { r.low(k) != "ein" })
            else (if (r.low(k) == "zero" || r.low(k) == "oh") 0 else enUnits[r.low(k)])
        for (german in listOf(true, false)) {
            if (german && !r.de || !german && !r.en) continue
            if (!german && r.low(i) == "oh") continue
            val d = ArrayList<Int>()
            var k = i
            while (k < r.n && (k == i || r.joined(k))) { d.add(digit(k, german) ?: break); k++ }
            if (d.size >= 4 && !(d.zipWithNext().all { (a, b) -> b == a + 1 } || d.zipWithNext().all { (a, b) -> b == a - 1 }))
                return Num(0, k, false, d.joinToString(""))
        }
        return null
    }

    private fun date(r: Run, i: Int): Num? {
        val w = r.low(i).replace("ß", "ss")
        if (r.de && r.joined(i + 1) && r.low(i + 1) in deMonths && r.t[i + 1].core[0].isUpperCase()) deOrdinals[w]?.let { return Num(it.toLong(), i + 1, false, "$it.") }
        if (r.en && i > 0 && r.joined(i) && r.low(i - 1) in enMonths && r.t[i - 1].core[0].isUpperCase()) {
            var next = i + 1
            var v = enOrdinals[w]
            if (v == null && (w == "twenty" || w == "thirty") && r.joined(i + 1)) v = enOrdinals[w + "-" + r.low(i + 1)]?.also { next = i + 2 }
            if (v != null) return Num(v.toLong(), next, false, "$v" + (if (v in 11..13) "th" else when (v % 10) { 1 -> "st"; 2 -> "nd"; 3 -> "rd"; else -> "th" }))
        }
        return null
    }

    private fun phrase(r: Run, i: Int): Num? {
        val fig = figures(r, i)
        val g = fig ?: deNum(r, i)
        if (g != null && r.de) german(r, i, g)?.let { return it }
        val e = fig ?: enNum(r, i)
        if (e != null && r.en) english(r, i, e)?.let { return it }
        return null
    }

    private fun follow(r: Run, a: Num) = a.next < r.n && r.joined(a.next)

    private fun german(r: Run, i: Int, a: Num): Num? {
        val unit = if (follow(r, a)) r.low(a.next) else ""
        val isEin = !a.figures && a.next == i + 1 && r.low(i) == "ein"
        // time: "neunzehn Uhr fünfzehn"
        if (unit == "uhr" && a.value in 0..24) {
            val m = if (a.next + 1 < r.n && r.joined(a.next + 1)) figures(r, a.next + 1) ?: deNum(r, a.next + 1) else null
            if (m != null && m.value in 1..59 && !(r.low(a.next + 1) == "ein" && !m.figures) && !nounFollows(r, m.next) && !(follow(r, m) && r.low(m.next) in deMeasures))
                return Num(0, m.next, false, "${a.value}:${m.value.toString().padStart(2, '0')} Uhr")
            return if (a.figures) null else Num(0, a.next, false, "${a.value}")
        }
        // price: "zweiundzwanzig Euro fünfzig"
        if (unit in setOf("euro", "dollar", "franken") && !isEin) {
            val c = if (a.next + 1 < r.n && r.joined(a.next + 1)) figures(r, a.next + 1) ?: deNum(r, a.next + 1) else null
            if (c != null && c.value in 1..99 && !(r.low(a.next + 1) == "ein" && !c.figures) && !nounFollows(r, c.next) && !(follow(r, c) && r.low(c.next) in deMeasures)) {
                val sign = when (unit) { "euro" -> "€"; "dollar" -> "$"; else -> "CHF" }
                return Num(0, c.next, false, "${group(a.value, ".")},${c.value.toString().padStart(2, '0')} $sign")
            }
        }
        if (isEin) return null
        // decimal: "drei Komma eins vier"
        if (unit == "komma" && !a.figures && !(r.joined(i) && r.low(i - 1) == "komma")) {
            val d = StringBuilder(); var k = a.next + 1
            while (k < r.n && r.joined(k)) { val x = deNum(r, k) ?: break; if (r.low(k) == "ein" || x.value > 99 || d.isNotEmpty() && x.value > 9) break; d.append(x.value); k = x.next }
            if (d.isNotEmpty() && !(k < r.n && r.joined(k) && r.low(k) == "komma")) return Num(0, k, false, "${group(a.value, ".")},$d")
        }
        if (a.figures) return null
        val label = i > 0 && r.joined(i) && r.low(i - 1) in deLabels
        return if (a.value >= 13 || unit in deMeasures && a.value != 1L || label) Num(0, a.next, false, a.text ?: group(a.value, ".")) else null
    }

    private fun english(r: Run, i: Int, a: Num): Num? {
        val unit = if (follow(r, a)) r.low(a.next) else ""
        val before = if (i > 0 && r.joined(i)) r.low(i - 1) else ""
        fun half(k: Int): String? = if (k < r.n && r.joined(k)) r.low(k).takeIf { it in setOf("am", "pm", "a.m", "p.m") } else null
        // time: "five thirty pm", "at five thirty"; "five pm"
        val oneWord = a.next == i + 1
        if (oneWord && a.value in 1..12 && !a.figures) {
            val m = if (r.joined(a.next)) enBelow100(r, a.next) else null
            if (m != null && m.value in 10..59) {
                val h = half(m.next)
                val counted = follow(r, m) && (r.low(m.next) in enMeasures || r.low(m.next) in setOf("hundred", "thousand"))
                if (h != null || before in setOf("at", "by", "until", "till") && !counted) return Num(0, m.next, false, "${a.value}:${m.value.toString().padStart(2, '0')}")
            }
            val h = half(a.next)
            if (h != null && (h.startsWith("p") || before in atWords)) return Num(0, a.next, false, "${a.value}")
        }
        // price: "twenty-two dollars fifty", "twenty-two dollars and fifty cents"
        val sign = when (unit) { "dollars" -> "$"; "euros" -> "€"; "pounds" -> "£"; else -> null }
        if (sign != null) {
            var k = a.next + 1
            val and = k < r.n && r.joined(k) && r.low(k) == "and"
            if (and) k++
            val c = if (k < r.n && r.joined(k)) figures(r, k) ?: enBelow100(r, k) else null
            if (c != null && c.value in 1..99) {
                val cents = follow(r, c) && r.low(c.next) in setOf("cents", "cent", "pence")
                if (cents || !and && !(follow(r, c))) return Num(0, if (cents) c.next + 1 else c.next, false, "$sign${group(a.value, ",")}.${c.value.toString().padStart(2, '0')}")
            }
        }
        // decimal: "three point five"
        if (unit == "point" && !a.figures && !(r.joined(i) && r.low(i - 1) == "point")) {
            val d = StringBuilder(); var k = a.next + 1
            while (k < r.n && r.joined(k)) { val x = if (r.low(k) == "zero" || r.low(k) == "oh") 0 else enUnits[r.low(k)] ?: break; d.append(x); k++ }
            if (d.isEmpty() && k < r.n && r.joined(k)) enBelow100(r, k)?.let { d.append(it.value); k = it.next }
            if (d.isNotEmpty() && !(k < r.n && r.joined(k) && r.low(k) == "point")) return Num(0, k, false, "${group(a.value, ",")}.$d")
        }
        if (a.figures) return null
        val label = before in enLabels
        return if (a.value >= 13 || unit in enMeasures && a.value != 1L || label) Num(0, a.next, false, a.text ?: group(a.value, ",")) else null
    }
}

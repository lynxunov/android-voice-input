import org.futo.voiceinput.shared.whisper.TextLanguage
import org.futo.voiceinput.shared.whisper.*
import java.io.File
// checks + (args: a .ref file and its language) accuracy on real sentences
fun main(a: Array<String>) {
    var n = 0; var bad = 0
    fun t(s: String, want: String?, c: List<String> = listOf("en", "de")) { n++; val g = TextLanguage.guess(s, c); if (g != want) { bad++; println("FAIL [$s] got $g want $want") } }
    t("Ich habe das nicht verstanden.", "de"); t("I did not understand this.", "en"); t("Okay.", null); t("", null)
    t("Das Meeting ist on Monday and the deadline is tomorrow.", null)
    t("Wir brauchen ein Update für den Server.", "de"); t("Je ne sais pas.", "fr", listOf("en", "de", "fr")); t("Hyvää päivää kaikille", null, listOf("en", "fi"))
    // --- mixed languages in the phrases of a group
    fun ok(name: String, c: Boolean) { n++; if (!c) { bad++; println("FAIL $name") } }
    val ed = listOf("en", "de")
    ok("two languages", TextLanguage.mixed(listOf("Ich habe das nicht.", "What do you think of it?"), ed))
    ok("one language", !TextLanguage.mixed(listOf("Löwen sind die sozialsten", "Katzen. Sie leben in großen Gruppen,", "Okay."), ed))
    ok("drift inside a phrase", TextLanguage.mixed(listOf("Traffic flow ist the study of the movement und the interactions they make"), ed))
    ok("a borrowed word is not a mix", !TextLanguage.mixed(listOf("Das ist ein Update für die App und das Meeting ist the best."), ed))
    // --- phrase groups
    fun c(sec: Double, gap: Int) = TimedChunk(FloatArray((sec * 16000).toInt()) { 1f }, gap)
    val g = PhraseGroup(c(2.0, 0)); g.add(c(3.0, 500)); g.add(c(1.0, 400))
    ok("audio", g.audio().size == 6 * 16000 && g.audio(1, 3).size == 4 * 16000 && g.samples == 6 * 16000)
    ok("words to phrases", g.textOfPhrases(listOf(0 to "a", 1999 to "b", 2000 to "c", 4999 to "d", 5000 to "e", 9999 to "f")) == listOf("a b", "c d", "e f"))
    ok("no words", g.textOfPhrases(emptyList()) == listOf("", "", ""))
    ok("goes on after a thinking pause", !g.endsBefore(c(5.0, 2000))); ok("long break", g.endsBefore(c(5.0, 3000))); ok("too long", g.endsBefore(c(20.0, 400)))
    ok("enough + sentence pause", PhraseGroup(c(12.0, 0)).let { it.endsBefore(c(2.0, 700)) && !it.endsBefore(c(2.0, 600)) })
    ok("runs", g.languageRuns(listOf("Ich habe das nicht", "Kaffee", "what is it"), ed) == listOf(0..1, 2..2))
    ok("undecided first", g.languageRuns(listOf("Kaffee", "what is it", "ich nicht"), ed) == listOf(0..1, 2..2))
    ok("all undecided", g.languageRuns(listOf("Kaffee", "", "Tee"), ed) == listOf(0..2))
    // --- phrases of one language (Whisper)
    fun group(vararg p: Triple<Double, Int, String>): List<String> {
        val l = LanguageGrouper(); val out = ArrayList<Pair<PhraseGroup, String?>>()
        for ((sec, gap, lang) in p) out.addAll(l.add(c(sec, gap), lang)); out.addAll(l.finish())
        return out.map { (g, lang) -> lang + g.phrases.joinToString("") { "+" + it.samples.size / 16000 } }
    }
    ok("same language", group(Triple(3.0, 0, "de"), Triple(3.0, 500, "de"), Triple(4.0, 500, "de")) == listOf("de+3+3+4"))
    ok("sentence pause after 12 s", group(Triple(6.0, 0, "de"), Triple(6.0, 500, "de"), Triple(4.0, 800, "de")) == listOf("de+6+6", "de+4"))
    ok("cut short", PhraseGroup(c(5.0, 0)).also { it.add(c(5.0, 500)) }.let { it.looksCutShort("x".repeat(80)) && !it.looksCutShort("x".repeat(100)) } && !PhraseGroup(c(9.0, 0)).looksCutShort("x"))
    ok("switch", group(Triple(3.0, 0, "de"), Triple(3.0, 500, "en"), Triple(4.0, 800, "en")) == listOf("de+3", "en+3+4"))
    ok("short odd one goes along", group(Triple(3.0, 0, "de"), Triple(1.0, 500, "en"), Triple(4.0, 800, "de")) == listOf("de+3+1+4"))
    ok("short switch that lasts", group(Triple(3.0, 0, "de"), Triple(1.0, 500, "en"), Triple(4.0, 800, "en")) == listOf("de+3", "en+1+4"))
    ok("short one at the end keeps its language", group(Triple(3.0, 0, "de"), Triple(1.0, 500, "en")) == listOf("de+3", "en+1"))
    ok("long break", group(Triple(3.0, 0, "de"), Triple(3.0, 60000, "de")) == listOf("de+3", "de+3"))
    ok("limit 25 s", group(Triple(11.0, 0, "de"), Triple(11.0, 500, "de"), Triple(11.0, 500, "de")) == listOf("de+11+11", "de+11"))
    // 1.16.0: a decision that is certain is not overruled by the neighbours
    fun sure(sure: Boolean) = LanguageGrouper().let { l -> val o = ArrayList<String?>(); for ((s, la) in listOf(3.0 to "de", 1.0 to "en", 4.0 to "de")) l.add(c(s, 900), la, sure && la == "en").forEach { o.add(it.second) }; l.finish().forEach { o.add(it.second) }; o }
    ok("certain short phrase stays", sure(true) == listOf("de", "en", "de")); ok("uncertain one goes along", sure(false) == listOf("de"))
    // --- LanguageCheck: English is only believed if it is the better reading
    fun at(l: String?, conf: Float?, s: String = if (l == "en") "This is it." else "Das ist es nicht.") = LanguageCheck.Attempt(l, s, conf)
    val eds = listOf("en", "de", "fr")
    ok("check English", LanguageCheck.needsCheck(16000, "en", eds)); ok("believe German", !LanguageCheck.needsCheck(16000, "de", eds))
    ok("believe long English", !LanguageCheck.needsCheck(LanguageCheck.SHORT_SAMPLES, "en", eds)); ok("English only", !LanguageCheck.needsCheck(16000, "en", listOf("en"))); ok("unknown", !LanguageCheck.needsCheck(16000, null, eds))
    LanguageCheck.decide(at("en", -0.12f), at("de", -0.10f, "Dies ist ein Test.")).let { ok("German reads better", it.language == "de" && it.text == "Dies ist ein Test." && !it.sure) }
    LanguageCheck.decide(at("en", -0.12f), at("de", -0.13f)).let { ok("about equal: not English", it.language == "de" && !it.sure) }
    LanguageCheck.decide(at("en", -0.55f), at("de", -0.30f)).let { ok("clearly German", it.language == "de" && it.sure) }
    LanguageCheck.decide(at("en", -0.05f), at("de", -0.40f)).let { ok("clearly English", it.language == "en" && it.sure) }
    LanguageCheck.decide(at("en", -0.10f), at("de", -0.20f)).let { ok("probably English", it.language == "en" && !it.sure) }
    LanguageCheck.decide(at("en", -0.12f), at("de", -0.05f, "This is a test.")).let { ok("English although told German", it.language == "en" && it.sure) }
    ok("engine without confidence", LanguageCheck.decide(at("en", null), at("de", -0.1f)).language == "en"); ok("empty reading loses", LanguageCheck.decide(at("en", -0.5f), at("de", -0.01f, "")).language == "en" && LanguageCheck.decide(at("en", -0.01f, " "), at("de", -0.5f)).language == "de")
    // --- Parakeet: sentences written one by one show a change of language
    val b = PhraseGroup(c(1.0, 0)); b.add(c(1.0, 200)); b.add(c(1.0, 300)); b.add(c(1.0, 2000)); b.add(c(1.0, 100))
    ok("blocks", b.blocks() == listOf(0..1, 2..2, 3..4)); ok("one block", PhraseGroup(c(3.0, 0)).blocks() == listOf(0..0))
    ok("differ", TextLanguage.differ(listOf("This is a test.", "Dies ist ein Test.", "Okay."), eds) && !TextLanguage.differ(listOf("Das ist gut.", "Okay.", "Kaffee."), eds))
    println("text language + phrase groups: ${n - bad} of $n checks ok")
    for (i in 0 until a.size / 2) {
        var ok = 0; var none = 0; var all = 0
        for (l in File(a[2 * i]).readLines()) { val g = TextLanguage.guess(l.split("\t")[1], listOf("en", "de")); all++; if (g == a[2 * i + 1]) ok++ else if (g == null) none++ else println("wrong ($g): $l") }
        println("${a[2 * i]}: $ok right, $none undecided, ${all - ok - none} wrong of $all")
    }
    if (bad > 0) System.exit(1)
}

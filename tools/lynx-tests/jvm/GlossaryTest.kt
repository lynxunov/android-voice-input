import android.content.Context
import org.futo.voiceinput.shared.ggml.WhisperGGML
import org.futo.voiceinput.shared.types.*
import org.futo.voiceinput.shared.whisper.GlossaryProcessor
import org.futo.voiceinput.shared.whisper.*

// Tests the real GlossaryProcessor (dictionary entries are user text: symbols, `$`, `\`, empty parts).
var fails = 0
var total = 0
fun eq(n: String, g: String, w: String) { total++; if (g != w) { fails++; println("FAIL $n\n   got [$g]\n   want[$w]") } }

class FakeModel(special: Boolean) : ModelLoader {
    override val id = "fake"
    override val legacyId = LegacyId.None
    override val name = 0
    override val caps = ModelCapabilities(setOf(Language.English), true, true, false, requiresPersonalDictSpecialCharacterProcessing = special)
    override fun exists(context: Context) = true
    override fun getRequiredDownloadList(context: Context, forUpgrade: Boolean) = emptyList<String>()
    override fun loadGGML(context: Context): WhisperGGML = throw NotImplementedError()
    override fun key(context: Context): Any = "fake"
}

fun fix(words: List<String>, text: String, special: Boolean = false, langs: Set<Language> = setOf(Language.English)) =
    GlossaryProcessor.compileGlossary(FakeModel(special), langs, words).processResult(text)

fun main() {
    eq("c++", fix(listOf("C++"), "i use c++ daily"), "i use C++ daily")
    eq("dollar", fix(listOf("\$HOME"), "echo \$home now"), "echo \$HOME now")
    eq("backslash", fix(listOf("C:\\Users"), "path c:\\users ok"), "path C:\\Users ok")
    eq("node.js", fix(listOf("Node.js"), "run node.js now"), "run Node.js now")
    eq("no partial", fix(listOf("Node.js"), "run nodexjs now"), "run nodexjs now")
    eq("inside word", fix(listOf("Jason"), "jasonville"), "jasonville")
    eq("multi word", fix(listOf("New York Times"), "the new, york times"), "the New York Times")
    eq("umlaut", fix(listOf("Müller"), "herr müller kam"), "herr Müller kam")
    eq("blank entry", fix(listOf("", "  ", "Qwen"), "hello qwen"), "hello Qwen")
    eq("special chars en", fix(listOf("a-b"), "a minus b", special = true), "a-b")
    eq("brackets", fix(listOf("[B]"), "a [b] c"), "a [B] c")
    // ---------- "heard as" (1.11.0)
    val name = DictionaryEntry(DictKind.WORD, mapOf(DictionaryEntry.ALL to "Siobhán Ní Bhriain"), heardAs = listOf("Shavon Iberian", "Chevon Brian"))
    val med = DictionaryEntry(DictKind.WORD, mapOf("de" to "Venlafaxin", "en" to "venlafaxine"), heardAs = listOf("when la fax in"))
    val blocked = DictionaryEntry(DictKind.BLOCK, mapOf(DictionaryEntry.ALL to "um"), heardAs = listOf("x"))
    val dict = listOf(name, med, blocked)
    val pairsEn = dict.heardAsFor(listOf("en", DictionaryEntry.ALL))
    eq("pairs en", pairsEn.joinToString(";") { it.first + ">" + it.second }, "Shavon Iberian>Siobhán Ní Bhriain;Chevon Brian>Siobhán Ní Bhriain;when la fax in>venlafaxine")
    eq("pairs de", dict.heardAsFor(listOf("de", DictionaryEntry.ALL)).last().second, "Venlafaxin")
    eq("heard basic", HeardAs.apply("Please send it to Shavon Iberian before Friday.", pairsEn), "Please send it to Siobhán Ní Bhriain before Friday.")
    eq("heard case+punct", HeardAs.apply("I met shavon, iberian today", pairsEn), "I met Siobhán Ní Bhriain today")
    eq("heard hyphen/joined", HeardAs.apply("Shavon-Iberian and ShavonIberian", pairsEn), "Siobhán Ní Bhriain and Siobhán Ní Bhriain")
    eq("heard whole words", HeardAs.apply("Shavonne Iberians stay", pairsEn), "Shavonne Iberians stay")
    eq("heard multi", HeardAs.apply("take when la fax in daily", pairsEn), "take venlafaxine daily")
    eq("heard keeps correct", HeardAs.apply("Siobhán Ní Bhriain is here", listOf("Bhriain" to "Siobhán Ní Bhriain")), "Siobhán Ní Bhriain is here")
    eq("heard part replaced", HeardAs.apply("Bhriain is here", listOf("Bhriain" to "Siobhán Ní Bhriain")), "Siobhán Ní Bhriain is here")
    eq("heard regex chars", HeardAs.apply("call c++ guy", listOf("c++ guy" to "Cplusplus Guy")), "call Cplusplus Guy")
    eq("heard none", HeardAs.apply("nothing here", emptyList()), "nothing here")
    eq("heard same as term skipped", DictionaryEntry(DictKind.WORD, mapOf("*" to "Qwen"), heardAs = listOf("qwen")).let { listOf(it).heardAsFor(listOf("*")).size.toString() }, "0")
    // ---------- per-language "heard as" + JSON round trip (1.12.0)
    val multi = DictionaryEntry(DictKind.WORD, mapOf(DictionaryEntry.ALL to "Siobhán", "de" to "Siobhán"),
        heardAs = listOf("Shavon", "Chevon"), heardAsLang = mapOf("de" to listOf("Schiwon"), "en" to listOf("Shiv on")))
    val med2 = DictionaryEntry(DictKind.WORD, mapOf("de" to "Venlafaxin", "en" to "venlafaxine"), heardAsLang = mapOf("de" to listOf("Wenla Faxin"), "en" to listOf("when la fax in")))
    val d2 = listOf(multi, med2)
    val de = d2.heardAsFor(listOf("de", DictionaryEntry.ALL))
    eq("lang pairs de", de.joinToString(";") { it.first + ">" + it.second }, "Shavon>Siobhán;Chevon>Siobhán;Schiwon>Siobhán;Wenla Faxin>Venlafaxin")
    eq("lang pairs en", d2.heardAsFor(listOf("en", DictionaryEntry.ALL)).joinToString(";") { it.first + ">" + it.second }, "Shavon>Siobhán;Chevon>Siobhán;Shiv on>Siobhán;when la fax in>venlafaxine")
    eq("lang-specific not applied elsewhere", HeardAs.apply("call Schiwon now", d2.heardAsFor(listOf("en", DictionaryEntry.ALL))), "call Schiwon now")
    eq("lang-specific applied", HeardAs.apply("ruf Schiwon an", de), "ruf Siobhán an")
    eq("unknown language: all", d2.heardAsFor(listOf("de", "en", DictionaryEntry.ALL)).size.toString(), "6")
    val json = DictionaryJson.toJson(listOf(multi, med2, name))
    val back = DictionaryJson.parse(json)
    eq("json round trip", back.toString(), listOf(multi, med2, name).toString())
    eq("json old format (no heardLang)", DictionaryJson.parse("""{"entries":[{"kind":"word","variants":{"*":"Qwen"},"heard":["queen"]}]}""").first().heardAs.joinToString(), "queen")
    eq("json broken -> empty", DictionaryJson.parse("{not json").size.toString(), "0")
    println(if (fails == 0) "glossary ok ($total checks)" else "glossary FAILS=$fails of $total")
    if (fails > 0) kotlin.system.exitProcess(1)
}

import android.content.Context
import org.futo.voiceinput.shared.ggml.WhisperGGML
import org.futo.voiceinput.shared.types.*
import org.futo.voiceinput.shared.whisper.GlossaryProcessor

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
    println(if (fails == 0) "glossary ok ($total checks)" else "glossary FAILS=$fails of $total")
    if (fails > 0) kotlin.system.exitProcess(1)
}

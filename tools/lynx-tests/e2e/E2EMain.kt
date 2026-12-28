// End-to-end run of the app's real recognition path on the host: MultiModelRunner + PauseSegmenter + TextPolish (Kotlin, unchanged)
// -> WhisperGGML -> voiceinput.cpp (unchanged) -> transcribe.cpp -> a real model file.
//   java ... E2EMainKt MODEL_ID MODEL_FILE CLIPS.tsv OUT.tsv [key=value ...]
// CLIPS.tsv: id <TAB> 16 kHz mono f32 file <TAB> languages (de | en,de). OUT.tsv: id, seconds audio, ms, detected languages, text.
// keys: threads, seg(1/0), group(1/0), ctx, gap, bggap, cut, num, polish(CleanupLevel name), pair(1/0), tier, spec=lang:id:file, partial,
//       feed(ms), dict=a|b, words=FILE (word times of the last engine run per clip, Parakeet; use with seg=0 group=0)
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.runBlocking
import org.futo.voiceinput.shared.*
import org.futo.voiceinput.shared.ggml.WhisperGGML
import org.futo.voiceinput.shared.types.*
import org.futo.voiceinput.shared.whisper.*
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

class HostModel(private val base: ModelLoader, private val file: File) : ModelLoader by base {
    override fun exists(context: android.content.Context) = true
    override fun loadGGML(context: android.content.Context) = WhisperGGML(file)
    override fun key(context: android.content.Context): Any = file.path
    override fun getPresence(context: android.content.Context) = ModelPresence.Exists
}

fun readF32(f: File): FloatArray {
    val b = ByteBuffer.wrap(f.readBytes()).order(ByteOrder.LITTLE_ENDIAN).asFloatBuffer()
    return FloatArray(b.remaining()).also { b.get(it) }
}

fun main(a: Array<String>) {
    System.load(System.getProperty("lib") + "/liblynxvad.so")
    System.load(System.getProperty("lib") + "/libvoiceinput.so")
    val kv = a.drop(4).associate { it.substringBefore('=') to it.substringAfter('=') }
    fun on(k: String, d: Boolean) = kv[k]?.let { it == "1" } ?: d
    WhisperGGML.threads = (kv["threads"] ?: "2").toInt()
    val ctx = android.content.Context()
    val primary = HostModel(lookupModel(a[0]) ?: error("unknown model id ${a[0]}"), File(a[1]))
    val spec = kv["spec"]?.split(";")?.associate { s -> val (l, id, f) = s.split(":", limit = 3); getLanguageFromWhisperString(l)!! to (HostModel(lookupModel(id)!!, File(f)) as ModelLoader) } ?: emptyMap()
    val manager = ModelManager(ctx)
    val runner = MultiModelRunner(manager)
    val words = kv["words"]?.let { File(it).printWriter() }
    val out = File(a[3]).printWriter()
    runBlocking {
        for (line in File(a[2]).readLines()) {
            val c = line.split("\t"); if (c.size < 3) continue
            val x = readF32(File(c[1]))
            val langs = c[2].split(",").mapNotNull { getLanguageFromWhisperString(it) }.toSet()
            val conf = DecodingConfiguration(
                glossary = emptyList(), languages = langs, suppressSymbols = true, tier = (kv["tier"] ?: "1").toInt(),
                segmentByPauses = on("seg", true), pauseGapMs = (kv["gap"] ?: "350").toInt(), pauseGapBackgroundMs = (kv["bggap"] ?: "250").toInt(),
                cutLongPauses = on("cut", false), useChunkContext = on("ctx", true), perLanguageModelsInMixed = on("permodel", false),
                primaryLanguages = if (on("pair", false)) langs else emptySet(),
                dictionary = kv["dict"]?.split("|")?.map { DictionaryEntry(DictKind.WORD, mapOf(DictionaryEntry.ALL to it)) } ?: emptyList(),
                spokenNumbers = on("num", false), groupPhrases = on("group", true),
                cleanupLevel = when (kv["polish"]) { null -> CleanupLevel.SMART; else -> CleanupLevel.valueOf(kv["polish"]!!) },
            )
            val seen = arrayListOf<String>()
            val cb = object : ModelInferenceCallback {
                override fun updateStatus(state: InferenceState) {}
                override fun languageDetected(language: Language) { seen.add(language.toWhisperString()) }
                override fun partialResult(string: String) { if (kv["partial"] == "1") System.err.println("  … $string") }
            }
            val step = 16000 * (kv["feed"] ?: "100").toInt() / 1000
            val t0 = System.nanoTime()
            val text = try {
                runner.run(flow { var i = 0; while (i < x.size) { emit(x.copyOfRange(i, minOf(x.size, i + step))); i += step } }, MultiModelRunConfiguration(primary, spec), conf, cb)
            } catch (e: Exception) { "<ERROR ${e.javaClass.simpleName} ${e.message}>" }
            val ms = (System.nanoTime() - t0) / 1_000_000
            words?.println(c[0] + "\t" + manager.obtainModel(primary).lastWords().joinToString(" ") { "${it.first}:${it.second}" })
            out.println("${c[0]}\t${"%.2f".format(java.util.Locale.ROOT, x.size / 16000.0)}\t$ms\t${seen.joinToString(",")}\t${text.replace("\n", "⏎")}"); out.flush()
        }
    }
    out.close(); words?.close(); System.exit(0)
}

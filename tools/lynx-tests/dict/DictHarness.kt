// JVM harness for names_eval.py: text<TAB>terms(|-separated) -> FuzzyDictionary, SoundsLike, both. Build:
//   kotlinc DictHarness.kt ../../../shared/src/main/java/org/futo/voiceinput/shared/whisper/TextPolish.kt -include-runtime -d dict.jar
import org.futo.voiceinput.shared.whisper.*
fun main(args: Array<String>) {
    val out = StringBuilder()
    for (l in java.io.File(args[0]).readLines()) {
        val (text, ts) = l.split("\t")
        val terms = ts.split("|").filter { it.isNotEmpty() }
        val fz = FuzzyDictionary.apply(text, terms)
        out.append(fz).append('\t').append(SoundsLike.apply(text, terms)).append('\t').append(SoundsLike.apply(fz, terms)).append('\n')
    }
    java.io.File(args[1]).writeText(out.toString())
}

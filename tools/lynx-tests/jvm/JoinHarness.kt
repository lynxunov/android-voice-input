import org.futo.voiceinput.shared.whisper.*
import java.io.File
fun main(args: Array<String>) {
    val rows = File(args[0]).readLines().filter { it.isNotBlank() }.map { it.split('\t') }
    val groups = rows.groupBy { it[0] + "\t" + it[1] }
    val out = StringBuilder()
    for ((key, g) in groups) {
        val chunks = g.sortedBy { it[2].toInt() }.map { ChunkText(it[5], it[4], it[3].toInt()) }
        for (fix in listOf(false, true)) {
            var t = ChunkJoiner.join(chunks, fix)
            t = Disfluency.clean(t, chunks.map { it.lang }.distinct().singleOrNull(), CleanupLevel.SMART)
            out.append(key).append('\t').append(if (fix) 1 else 0).append('\t').append(t.replace('\n', ' ')).append('\n')
        }
    }
    File(args[1]).writeText(out.toString())
}

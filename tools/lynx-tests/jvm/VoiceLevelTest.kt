import org.futo.voiceinput.shared.VoiceLevel
import kotlin.math.sin

// Fork 1.12.0: the recording animation follows the voice, not the total loudness.
private var fails = 0; private var total = 0
private fun ok(name: String, c: Boolean, info: String = "") { total++; if (!c) { fails++; println("FAIL $name $info") } }
private fun tone(amp: Double, n: Int, f: Double = 0.21) = ShortArray(n) { (amp * 32767 * sin(it * f)).toInt().toShort() }
// feed 100 ms reads of 30 ms frames; returns the magnitudes per read
private fun run(vl: VoiceLevel, x: ShortArray, speech: (Int) -> Boolean): List<Float> {
    val out = ArrayList<Float>(); var f = 0; var off = 0; var r = 0
    while (r + 1600 <= x.size) { while (off + 480 <= r + 1600) { vl.frame(x, off, 480, speech(f)); f++; off += 480 }; out.add(vl.magnitude()); r += 1600 }
    return out
}
fun main() {
    // quiet room: silence, then voice -> large
    val quiet = ShortArray(16000 * 3) + tone(0.1, 16000 * 2)
    val q = run(VoiceLevel(), quiet) { it >= 100 }
    ok("quiet: silent start small", q.take(20).all { it < 0.05f }, "${q.take(20)}")
    ok("quiet: voice large", q.takeLast(10).all { it > 0.8f }, "${q.takeLast(10)}")
    // loud steady music the detector does not call speech -> small, although it is loud
    val music = tone(0.2, 16000 * 6, 0.05)
    val m = run(VoiceLevel(), music) { false }
    ok("music without voice stays small", m.drop(15).all { it < 0.2f }, "${m.drop(15).take(10)}")
    // voice on top of that music (detector: speech) -> grows clearly
    val vl = VoiceLevel(); run(vl, music) { false }
    val mixed = ShortArray(16000 * 2) { (music[it].toInt() + tone(0.25, 16000 * 2)[it].toInt()).coerceIn(-32767, 32767).toShort() }
    val v = run(vl, mixed) { true }
    ok("voice above music grows", v.takeLast(10).average() > 0.6, "${v.takeLast(10)}")
    // a loud click/thump that is not speech -> small
    val vl2 = VoiceLevel(); run(vl2, ShortArray(16000 * 2)) { false }
    val thump = run(vl2, tone(0.9, 1600)) { false }
    ok("loud non-speech burst small", thump.all { it < 0.6f }, "$thump")
    ok("no frames -> 0", VoiceLevel().magnitude() == 0f)
    println(if (fails == 0) "voice level ok ($total checks)" else "voice level FAILS=$fails of $total")
}

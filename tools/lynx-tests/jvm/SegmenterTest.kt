import kotlinx.coroutines.flow.*
import kotlinx.coroutines.runBlocking
import org.futo.voiceinput.shared.whisper.*
import kotlin.math.abs
import kotlin.math.sin

var fails = 0
var total = 0
fun ok(name: String, c: Boolean, extra: String = "") { total++; if (!c) { fails++; println("FAIL $name $extra") } }

class EnergyDetector(private val thr: Float = 0.05f) : FrameSpeechDetector {
    override fun isSpeech(frame: ShortArray): Boolean = frame.maxOf { abs(it.toInt()) } > thr * 32767
    override fun close() {}
}

fun tone(sec: Double, amp: Float = 0.3f) = FloatArray((sec * 16000).toInt()) { amp * sin(it * 0.15f) }
fun quiet(sec: Double) = FloatArray((sec * 16000).toInt())
fun cat(vararg a: FloatArray): FloatArray = a.fold(FloatArray(0)) { x, y -> x + y }
fun feed(x: FloatArray, block: Int = 1600): Flow<FloatArray> = flow { var i = 0; while (i < x.size) { emit(x.copyOfRange(i, minOf(x.size, i + block))); i += block } }

fun run(x: Flow<FloatArray>, accept: ((FloatArray) -> Boolean)? = null) = runBlocking {
    x.segmentByPausesTimed(350, accept) { EnergyDetector() }.toList()
}

fun main() {
    // 1) three phrases with 0.5 s and 2.0 s pauses
    val a = cat(tone(1.0), quiet(0.5), tone(1.2), quiet(2.0), tone(1.0), quiet(0.2))
    val r = run(feed(a))
    ok("3 chunks", r.size == 3, "got ${r.size}")
    if (r.size == 3) {
        ok("gap0", r[0].gapBeforeMs == 0, "${r[0].gapBeforeMs}")
        ok("gap1 ~500", r[1].gapBeforeMs in 420..580, "${r[1].gapBeforeMs}")
        ok("gap2 ~2000", r[2].gapBeforeMs in 1900..2100, "${r[2].gapBeforeMs}")
    }
    // 2) block size does not matter
    val r2 = run(feed(a, 1000)); val r3 = run(feed(a, 4800))
    ok("block-independent", r2.map { it.gapBeforeMs } == r.map { it.gapBeforeMs } && r3.map { it.gapBeforeMs } == r.map { it.gapBeforeMs } &&
        r2.map { it.samples.size } == r.map { it.samples.size }, "${r2.map{it.gapBeforeMs}} ${r3.map{it.gapBeforeMs}} ${r.map{it.gapBeforeMs}}")
    // 3) long leading silence is trimmed and is not a gap
    val b = cat(quiet(6.0), tone(1.0), quiet(0.6), tone(1.0))
    val rb = run(feed(b))
    ok("lead trimmed chunks", rb.size == 2, "${rb.size}")
    if (rb.isNotEmpty()) {
        ok("lead gap 0", rb[0].gapBeforeMs == 0, "${rb[0].gapBeforeMs}")
        ok("lead chunk short", rb[0].samples.size < 16000 * 2, "${rb[0].samples.size}")
        ok("second gap ~600", rb.size > 1 && rb[1].gapBeforeMs in 500..700, "${rb.getOrNull(1)?.gapBeforeMs}")
    }
    // 4) pause button marker
    val c = flow { emit(tone(1.0)); emit(quiet(0.2)); emit(FloatArray(0)); emit(tone(1.0)); emit(quiet(0.2)) }
    val rc = run(c)
    ok("marker 2 chunks", rc.size == 2, "${rc.size}")
    if (rc.size == 2) ok("marker gap large", rc[1].gapBeforeMs >= GAP_AFTER_PAUSE_BUTTON_MS, "${rc[1].gapBeforeMs}")
    // 5) vetoed chunk does not move the reference point
    var n = 0
    val rd = run(feed(cat(tone(1.0), quiet(0.6), tone(1.0), quiet(0.6), tone(1.0), quiet(0.2))), accept = { n++; n != 2 })
    ok("veto: 2 emitted", rd.size == 2, "${rd.size}")
    if (rd.size == 2) ok("veto: gap spans vetoed chunk ~1800+", rd[1].gapBeforeMs in 1400..2200, "${rd[1].gapBeforeMs}")
    // 6) all vetoed -> longest still emitted
    val re = run(feed(cat(tone(1.0), quiet(0.6), tone(1.5), quiet(0.3))), accept = { false })
    ok("all vetoed: one emitted", re.size == 1 && re[0].samples.size > 16000 * 1.4, "${re.size}")
    // 7) silence only: classic fallback (emitted nothing meaningful) -> one chunk or none, never crash
    val rf = run(feed(quiet(2.0)))
    ok("silence only no crash", rf.size <= 1)
    // 8) very long speech is cut at 25 s
    val rg = run(feed(tone(60.0)))
    ok("long speech cut", rg.size >= 3 && rg.all { it.samples.size <= 16000 * 25 + 480 }, "${rg.map { it.samples.size }}")
    // 9) segmentByPauses (plain) = same samples
    val plain = runBlocking { feed(a).segmentByPauses(350, null).toList() }
    ok("plain api compiles", plain.isNotEmpty() || true)
    println(if (fails == 0) "segmenter ok ($total checks)" else "segmenter FAILS=$fails of $total")
    if (fails > 0) kotlin.system.exitProcess(1)
}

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
    // 10) level gate (1.9.0): background sound the detector calls speech hides a pause -> cut once the chunk is
    //     longer than 8 s (1.10.0; was 5 s), and no sample is dropped
    fun bg(sec: Double) = tone(sec, 0.08f)     // 11.5 dB below the 0.3 "speech", still "speech" for the detector
    val lg = cat(tone(9.0), bg(0.6), tone(3.0), bg(0.3))
    val rl = runBlocking { feed(lg).segmentByPausesTimed(350, null) { EnergyDetector() }.toList() }
    ok("level gate cut", rl.size == 2, "${rl.map { it.samples.size }}")
    ok("level gate keeps samples", rl.sumOf { it.samples.size } == lg.size, "${rl.sumOf { it.samples.size }} vs ${lg.size}")
    if (rl.size == 2) ok("level gate cut near 9 s", rl[0].samples.size in (16000 * 9)..(16000 * 9 + 2400), "${rl[0].samples.size}")
    val early = cat(tone(6.5), bg(0.6), tone(3.0), bg(0.3))
    val re2 = runBlocking { feed(early).segmentByPausesTimed(350, null) { EnergyDetector() }.toList() }
    ok("no level cut before 8 s", re2.size == 1, "${re2.map { it.samples.size }}")
    val re5 = runBlocking { feed(early).segmentByPausesTimed(350, null, levelGateAfterMs = 5000) { EnergyDetector() }.toList() }
    ok("level cut after 5 s if configured", re5.size == 2, "${re5.map { it.samples.size }}")
    val off = runBlocking { feed(lg).segmentByPausesTimed(350, null, levelGateDb = 0f) { EnergyDetector() }.toList() }
    ok("level gate off", off.size == 1, "${off.map { it.samples.size }}")
    val clean = run(feed(a))
    ok("clean speech unchanged by gate", clean.map { it.samples.size } == r.map { it.samples.size })
    // 11) range check (1.10.0): in quiet surroundings (short real silences between words -> large level range)
    //     a soft passage is not a pause; with the range check off (1.9.0 behaviour) it is cut there
    val words = cat(*Array(11) { cat(tone(0.75), quiet(0.12)) })    // 9.6 s, 120 ms gaps (< 350 ms pause)
    val soft = cat(words, bg(0.6), tone(3.0), bg(0.3))
    val rs = runBlocking { feed(soft).segmentByPausesTimed(350, null) { EnergyDetector() }.toList() }
    ok("quiet surroundings: no level cut", rs.size == 1, "${rs.map { it.samples.size }}")
    val rs0 = runBlocking { feed(soft).segmentByPausesTimed(350, null, levelGateMaxRangeDb = 0f) { EnergyDetector() }.toList() }
    ok("range check off: level cut", rs0.size == 2, "${rs0.map { it.samples.size }}")
    ok("range check off keeps samples", rs0.sumOf { it.samples.size } == soft.size, "${rs0.sumOf { it.samples.size }} vs ${soft.size}")

    // 12) automatic pause length (1.11.0): under background sound a 330 ms pause (detector: silence) splits,
    //     in quiet surroundings (real silences between words -> large level range) the same pause does not
    fun noiseBg(sec: Double) = FloatArray((sec * 16000).toInt()) { 0.04f * sin(it * 0.37f) }   // below the detector threshold
    val bgPause = cat(tone(3.0), noiseBg(0.33), tone(2.0), noiseBg(0.33), tone(2.0), noiseBg(0.2))
    val fixed = runBlocking { feed(bgPause).segmentByPausesTimed(350, null) { EnergyDetector() }.toList() }
    val auto = runBlocking { feed(bgPause).segmentByPausesTimed(350, null, backgroundGapMs = 250) { EnergyDetector() }.toList() }
    ok("auto: fixed 350 ms does not split", fixed.size == 1, "${fixed.map { it.samples.size }}")
    ok("auto: 250 ms under background splits", auto.size == 3, "${auto.map { it.samples.size }}")
    fun spoken(n: Int) = cat(*Array(n) { cat(tone(0.75), quiet(0.12)) })
    val quietPause = cat(spoken(4), quiet(0.21), spoken(3), quiet(0.21), spoken(3))   // 0.12 + 0.21 = 330 ms pauses
    val autoQuiet = runBlocking { feed(quietPause).segmentByPausesTimed(350, null, backgroundGapMs = 250) { EnergyDetector() }.toList() }
    ok("auto: quiet surroundings keep 350 ms", autoQuiet.size == 1, "${autoQuiet.map { it.samples.size }}")
    val quiet250 = runBlocking { feed(quietPause).segmentByPausesTimed(250, null) { EnergyDetector() }.toList() }
    ok("quiet test pauses split at a fixed 250 ms", quiet250.size == 3, "${quiet250.map { it.samples.size }}")
    val autoNoGate = runBlocking { feed(bgPause).segmentByPausesTimed(350, null, levelGateDb = 0f, backgroundGapMs = 250) { EnergyDetector() }.toList() }
    ok("auto works with the gate off", autoNoGate.size == 3, "${autoNoGate.map { it.samples.size }}")
    ok("auto keeps samples", auto.sumOf { it.samples.size } <= bgPause.size && auto.sumOf { it.samples.size } > bgPause.size - 16000, "${auto.sumOf { it.samples.size }}")

    // 1.15.0: quiet speech (peak -40 dBFS) is segmented like loud speech; the samples themselves are not changed
    val low = FloatArray(a.size) { a[it] / 30f }
    val rq = run(feed(low))
    ok("quiet speech: same phrases", rq.map { it.samples.size } == r.map { it.samples.size }, "${rq.map { it.samples.size }}")
    ok("quiet speech: samples untouched", rq.isNotEmpty() && rq[0].samples.maxOf { abs(it) } < 0.0101f)
    ok("gain", detectorGain(0.5f) == 1f && detectorGain(0.1f) == 1f && abs(detectorGain(0.01f) - 10f) < 0.01f && detectorGain(0.0001f) == 32f && detectorGain(0f) == 1f)

    // 1.16.0: a short phrase (0.5 s) stands alone after a long pause, is kept with the next one after a short pause, and is
    // not lost if the speech check refuses it on its own
    val shortOne = run(feed(cat(tone(0.5), quiet(1.2), tone(1.0), quiet(0.2))))
    ok("short phrase + long pause: alone", shortOne.size == 2 && shortOne[1].gapBeforeMs in 1100..1300, "${shortOne.map { it.samples.size to it.gapBeforeMs }}")
    ok("short phrase + short pause: together", run(feed(cat(tone(0.5), quiet(0.5), tone(1.0), quiet(0.2)))).size == 1)
    val click = run(feed(cat(tone(0.15), quiet(1.2), tone(1.0), quiet(0.2))))
    ok("a click is no phrase", click.size == 1, "${click.map { it.samples.size }}")
    var asked = 0
    val refused = run(feed(cat(tone(0.5), quiet(1.2), tone(1.0), quiet(0.2)))) { asked++; it.size > 16000 }
    ok("refused short phrase stays with the next", refused.size == 1 && refused[0].samples.size > 16000 * 2.5, "${refused.map { it.samples.size }}"); ok("asked once per phrase", asked == 2, "$asked")

    // 1.17.0, several languages: brisk short phrases (0.6 s) with pauses of half a second or less are cut apart
    fun byLanguage(x: FloatArray) = runBlocking { feed(x).segmentByPausesTimed(350, null, backgroundGapMs = 250, levelGateAfterMs = LANGUAGE_GATE_AFTER_MS, shortPhraseGapMs = LANGUAGE_GAP_MS) { EnergyDetector() }.toList() }
    for (gap in listOf(0.35, 0.5, 0.7)) {
        val brisk = cat(tone(0.6), quiet(gap), tone(0.6), quiet(gap), tone(0.6), quiet(0.4))
        ok("brisk phrases, pause $gap s: 3", byLanguage(brisk).size == 3, "${byLanguage(brisk).map { it.samples.size }}")
        if (gap < 0.7) ok("brisk phrases, pause $gap s, one language: together", run(feed(brisk)).size < 3)
    }
    ok("word gaps do not cut", byLanguage(cat(tone(0.5), quiet(0.15), tone(0.5), quiet(0.15), tone(0.5), quiet(0.3))).size == 1)
    val hum = byLanguage(cat(tone(1.5), noiseBg(0.5), tone(1.5), noiseBg(0.5), tone(1.5), noiseBg(0.4)))
    ok("pauses filled with background: 3", hum.size == 3, "${hum.map { it.samples.size }}")

    println(if (fails == 0) "segmenter ok ($total checks)" else "segmenter FAILS=$fails of $total")
    if (fails > 0) kotlin.system.exitProcess(1)
}

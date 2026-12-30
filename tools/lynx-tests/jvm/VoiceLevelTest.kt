import org.futo.voiceinput.shared.VoiceLevel
import kotlin.math.PI
import kotlin.math.exp
import kotlin.math.sin
import kotlin.random.Random

// Fork 1.12.0 / 1.13.0: the recording animation follows the voice, not the total loudness.
private var fails = 0; private var total = 0
private fun ok(name: String, c: Boolean, info: String = "") { total++; if (!c) { fails++; println("FAIL $name $info") } }
private fun tone(amp: Double, n: Int, f: Double = 0.21) = ShortArray(n) { (amp * 32767 * sin(it * f)).toInt().toShort() }

/** Speech-like test signal: syllables of a glottal pulse train (pitch around [f0] Hz, gliding) through two formant
 *  resonators, [on] ms voiced / [off] ms silent. */
private fun voice(amp: Double, seconds: Double, f0: Double = 140.0, on: Int = 220, off: Int = 110, seed: Int = 1): ShortArray {
    val n = (16000 * seconds).toInt(); val out = DoubleArray(n); val rnd = Random(seed)
    var phase = 0.0
    // two resonators (formants ~600 and ~1200 Hz)
    fun res(f: Double, bw: Double): DoubleArray { val r = exp(-PI * bw / 16000); return doubleArrayOf(2 * r * kotlin.math.cos(2 * PI * f / 16000), -r * r) }
    val r1 = res(600.0, 90.0); val r2 = res(1200.0, 120.0)
    var a1 = 0.0; var a2 = 0.0; var b1 = 0.0; var b2 = 0.0
    val period = 16 * (on + off)
    for (i in 0 until n) {
        val inSyl = (i % period) < 16 * on
        val f = f0 * (1.0 + 0.15 * sin(2 * PI * i / 16000.0 * 1.3))
        phase += f / 16000
        val pulse = if (inSyl && phase >= 1.0) { phase -= 1.0; 1.0 } else { if (phase >= 1.0) phase -= 1.0; 0.0 }
        val x = pulse + 0.002 * (rnd.nextDouble() - 0.5)
        val y1 = x + r1[0] * a1 + r1[1] * a2; a2 = a1; a1 = y1
        val y2 = y1 + r2[0] * b1 + r2[1] * b2; b2 = b1; b1 = y2
        out[i] = y2
    }
    val peak = out.maxOf { kotlin.math.abs(it) }.coerceAtLeast(1e-9)
    return ShortArray(n) { (out[it] / peak * amp * 32767).toInt().toShort() }
}
private fun noiseBursts(amp: Double, seconds: Double, seed: Int = 2): ShortArray {
    val n = (16000 * seconds).toInt(); val rnd = Random(seed)
    return ShortArray(n) { i -> if (i % 4000 < 320) ((rnd.nextDouble() * 2 - 1) * amp * 32767 * exp(-(i % 4000) / 80.0)).toInt().toShort() else 0 }
}
private fun mix(a: ShortArray, b: ShortArray) = ShortArray(minOf(a.size, b.size)) { (a[it] + b[it]).coerceIn(-32767, 32767).toShort() }

// feed 100 ms reads of 30 ms frames; returns the magnitudes per read
private fun run(vl: VoiceLevel, x: ShortArray, speech: (Int) -> Boolean): List<Float> {
    val out = ArrayList<Float>(); var f = 0; var off = 0; var r = 0
    while (r + 1600 <= x.size) { while (off + 480 <= r + 1600) { vl.frame(x, off, 480, speech(f)); f++; off += 480 }; out.add(vl.magnitude()); r += 1600 }
    return out
}
fun main() {
    // quiet room: silence, then voice -> large
    val quiet = ShortArray(16000 * 3) + voice(0.3, 3.0)
    val q = run(VoiceLevel(), quiet) { it >= 100 }
    ok("quiet: silent start small", q.take(20).all { it < 0.05f }, "${q.take(20)}")
    ok("quiet: voice large", q.drop(32).average() > 0.6, "${q.drop(32)}")
    // loud steady background (band noise, like a busy song) the detector does not call speech -> small, although it is loud
    val rndM = Random(5); var lpM = 0.0
    val music = ShortArray(16000 * 6) { lpM = 0.9 * lpM + 0.1 * (rndM.nextDouble() * 2 - 1); (lpM * 0.6 * 32767).toInt().toShort() }
    val m = run(VoiceLevel(), music) { false }
    ok("music without voice stays small", m.drop(15).all { it < 0.2f }, "${m.drop(15).take(10)}")
    // voice on top of that music (detector: speech) -> grows clearly
    val vl = VoiceLevel(); run(vl, music) { false }
    val v = run(vl, mix(music, voice(0.5, 3.0))) { true }
    ok("voice above music grows", v.drop(3).average() > 0.5, "${v.drop(3)}")
    // a loud click/thump that is not speech -> small
    val vl2 = VoiceLevel(); run(vl2, ShortArray(16000 * 2)) { false }
    val thump = run(vl2, tone(0.9, 1600)) { false }
    ok("loud non-speech burst small", thump.all { it < 0.6f }, "$thump")
    // 1.13.0: the detector wrongly says "speech" ...
    // ... for clicks / typing (not periodic)
    val vl3 = VoiceLevel(); run(vl3, ShortArray(16000 * 2)) { false }
    val clicks = run(vl3, noiseBursts(0.8, 3.0)) { true }
    ok("clicks marked as speech stay small", clicks.average() < 0.15, "$clicks")
    // ... for a high beep (periodic, but no energy in the voice band)
    val vl4 = VoiceLevel(); run(vl4, ShortArray(16000 * 2)) { false }
    val beep = ShortArray(16000 * 2) { i -> if (i % 8000 < 2400) (0.4 * 32767 * sin(i * 2 * PI * 2500 / 16000)).toInt().toShort() else 0 }
    val b = run(vl4, beep) { true }
    ok("high beep marked as speech stays small", b.average() < 0.15, "$b")
    // ... for a held low tone (siren / horn): voiced without a break -> small after 750 ms
    val vl5 = VoiceLevel(); run(vl5, ShortArray(16000 * 2)) { false }
    val horn = ShortArray(16000 * 3) { i -> (0.3 * 32767 * (sin(i * 2 * PI * 220 / 16000) + 0.5 * sin(i * 2 * PI * 440 / 16000)) / 1.5).toInt().toShort() }
    val h = run(vl5, horn) { true }
    ok("held tone grows at first", h.take(5).maxOrNull()!! > 0.3f, "${h.take(8)}")
    ok("held tone small after 750 ms", h.drop(9).all { it < 0.05f }, "${h.drop(9)}")
    // voicing values for real-ish voice
    val vl6 = VoiceLevel(); run(vl6, voice(0.3, 0.2)) { true }
    ok("voice is periodic", vl6.lastPeriodicity > 0.7, "${vl6.lastPeriodicity}")
    ok("voice is low band", vl6.lastLowShare > 0.5, "${vl6.lastLowShare}")
    ok("no frames -> 0", VoiceLevel().magnitude() == 0f)
    val vl7 = VoiceLevel(); val last = run(vl7, quiet) { it >= 100 }.last()
    ok("no new frames -> previous value", vl7.magnitude() == last, "$last")
    // 1.16.0: the "background sound" notice: not in a silent room, however long nobody speaks; not for a quiet hiss
    fun hiss(db: Double, seconds: Double, seed: Int = 7): ShortArray { val r = Random(seed); val amp = Math.pow(10.0, db / 20) * kotlin.math.sqrt(3.0); return ShortArray((16000 * seconds).toInt()) { ((r.nextDouble() * 2 - 1) * amp * 32767).toInt().toShort() } }
    fun notices(vararg parts: Pair<ShortArray, Boolean>): List<Boolean> { val l = VoiceLevel(); return parts.flatMap { (x, sp) -> val o = ArrayList<Boolean>(); var i = 0; while (i + 480 <= x.size) { l.frame(x, i, 480, sp); o.add(l.backgroundNotice); i += 480 }; o } }
    ok("silence: no notice", notices(ShortArray(16000 * 10) to false).none { it })
    for (db in listOf(-70.0, -60.0, -50.0, -42.0)) ok("quiet room $db dB, nobody speaks: no notice", notices(hiss(db, 10.0) to false).none { it })
    ok("quiet room, speech, then silence: no notice", notices(hiss(-60.0, 3.0) to false, mix(voice(0.3, 3.0), hiss(-60.0, 3.0)) to true, hiss(-60.0, 8.0) to false).none { it })
    val loudBg = notices(hiss(-28.0, 8.0) to false)
    ok("loud background: notice", loudBg.last() && loudBg.count { it } > 100, "${loudBg.count { it }}"); ok("not at once", loudBg.take(60).none { it })
    val over = notices(hiss(-28.0, 6.0) to false, hiss(-65.0, 12.0) to false); ok("goes away with the noise", over[190] && !over.last(), "${over.lastIndexOf(true)}")
    println(if (fails == 0) "voice level ok ($total checks)" else "voice level FAILS=$fails of $total")
}

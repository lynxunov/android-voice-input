import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.runBlocking
import org.futo.voiceinput.shared.KeptAudio
import org.futo.voiceinput.speed.SpeedPlan
import org.futo.voiceinput.speed.SpeedPlan.Run
private var n = 0; private var bad = 0
private fun ok(name: String, c: Boolean) { n++; if (!c) { bad++; println("FAIL $name") } }
fun main() = runBlocking {
    // --- recording kept for a retry
    val k = KeptAudio(maxSamples = 5000)
    ok("starts empty", k.isEmpty() && !k.hasSpeech)
    k.mark(); ok("a pause before any audio is not kept", k.asFlow().toList().isEmpty())
    val buf = ShortArray(1600) { (it - 800).toShort() }
    k.add(buf, 1600); buf.fill(7); k.add(buf, 100); k.mark(); k.add(buf, 0); k.add(buf, 50)
    val f = k.asFlow().toList()
    ok("parts as delivered", f.map { it.size } == listOf(1600, 100, 0, 50))
    ok("copied, not referenced", f[0][0] == -800 * (1f / 32767f) && f[1][0] == 7 * (1f / 32767f))
    ok("can be read again", k.asFlow().toList().size == 4)
    repeat(20) { k.speechFrames++ }; ok("speech", k.hasSpeech)
    val flow = k.asFlow()
    k.clear(); ok("cleared", k.isEmpty() && !k.hasSpeech && k.seconds == 0 && k.asFlow().toList().isEmpty())
    ok("wiped, not only dropped", flow.toList().all { p -> p.all { it == 0f } })
    k.add(buf, 1600); k.add(buf, 1600); k.add(buf, 1600); k.add(buf, 1600)
    ok("too long: nothing is kept", k.isEmpty()); k.add(buf, 10); ok("… and stays so", k.isEmpty())
    k.clear(); k.add(buf, 10); ok("until the next recording", !k.isEmpty())
    val s = KeptAudio(); s.add(ShortArray(16000 * 3), 16000 * 3); ok("seconds", s.seconds == 3)

    // --- speed test plan
    ok("S24+: auto first", SpeedPlan.threadCounts(10, 6) == listOf(6, 2, 4, 8))
    ok("4 cores", SpeedPlan.threadCounts(4, 2) == listOf(2, 4)); ok("1 core", SpeedPlan.threadCounts(1, 0) == listOf(2))
    ok("auto unknown", SpeedPlan.threadCounts(8, 0) == listOf(2, 4, 6, 8)); ok("odd auto", SpeedPlan.threadCounts(8, 5) == listOf(2, 4, 6, 8))
    fun r(t: Int, ms: Long) = Run("m", t, 100, ms, 5000, 0, "")
    ok("fastest", SpeedPlan.best(listOf(r(2, 900), r(4, 500), r(6, 400), r(8, 700)))?.threads == 6)
    ok("within 5 %: fewer threads", SpeedPlan.best(listOf(r(2, 900), r(4, 415), r(6, 400), r(8, 401)))?.threads == 4)
    ok("failed runs ignored", SpeedPlan.best(listOf(r(2, -1), r(4, 500)))?.threads == 4); ok("nothing worked", SpeedPlan.best(listOf(r(2, -1))) == null)
    ok("per 10 s", r(2, 1000).secondsPer10 == 2.0)
    ok("give up", SpeedPlan.giveUp(listOf(r(2, -1))) && SpeedPlan.giveUp(listOf(r(2, 10001), r(4, 10001))) && !SpeedPlan.giveUp(listOf(r(2, 10001))) && !SpeedPlan.giveUp(listOf(r(2, 10001), r(4, 900))))
    println("kept audio + speed plan: ${n - bad} of $n checks ok"); if (bad > 0) System.exit(1)
}

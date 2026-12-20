import org.futo.voiceinput.shared.CpuThreads

// 1.13.0: engine threads = cores outside the slowest group (2..8), 0 = unknown.
fun main() {
    var fails = 0
    fun eq(name: String, got: Int, want: Int) { if (got != want) { fails++; println("FAIL $name: $got (want $want)") } }
    val k = 1000L
    eq("Exynos 2400 (4 A520, 5 A720, 1 X4)", CpuThreads.fromMaxFrequencies(List(4) { 1950 * k } + List(3) { 2600 * k } + List(2) { 2900 * k } + listOf(3207 * k)), 6)
    eq("Snapdragon 8 Gen 3 (2 A520, 5 A720, 1 X4)", CpuThreads.fromMaxFrequencies(List(2) { 2265 * k } + List(3) { 3149 * k } + List(2) { 2960 * k } + listOf(3302 * k)), 6)
    eq("4+4 big.LITTLE", CpuThreads.fromMaxFrequencies(List(4) { 1800 * k } + List(4) { 2400 * k }), 4)
    eq("1+3+4 (Snapdragon 888)", CpuThreads.fromMaxFrequencies(List(4) { 1800 * k } + List(3) { 2420 * k } + listOf(2840 * k)), 4)
    eq("6+2 low-end (2 fast)", CpuThreads.fromMaxFrequencies(List(6) { 1800 * k } + List(2) { 2000 * k }), 2)
    eq("all alike, 8", CpuThreads.fromMaxFrequencies(List(8) { 2000 * k }), 4)
    eq("all alike, 2", CpuThreads.fromMaxFrequencies(List(2) { 2000 * k }), 2)
    eq("16 fast cores capped", CpuThreads.fromMaxFrequencies(List(2) { 1000 * k } + List(16) { 3000 * k }), 8)
    eq("unreadable", CpuThreads.fromMaxFrequencies(emptyList()), 0)
    eq("partly unreadable", CpuThreads.fromMaxFrequencies(listOf(0L, 2000 * k)), 0)
    eq("user choice", CpuThreads.resolve(3), 3)
    println(if (fails == 0) "cpu threads ok (11 checks)" else "cpu threads FAILS=$fails")
}

package org.futo.voiceinput.shared

import java.io.File

/**
 * Fork 1.13.0: how many CPU threads the engine uses.
 *
 * Upstream used half the cores, at most 4. Phones have 2-3 kinds of cores (e.g. Exynos 2400: 1 X4 + 5 A720 +
 * 4 A520; Snapdragon 8 Gen 3: 1 X4 + 5 A720 + 2 A520). The engine splits each step evenly over its threads, so a
 * thread on a slow efficiency core holds back the others, while unused fast cores are wasted. "Auto" therefore uses
 * every core that is not in the slowest group - the rule of whisper.cpp's own Android example
 * (cores whose highest clock is above the lowest one) - between 2 and 8 threads.
 */
object CpuThreads {
    /** [setting] 0 = auto, else the user's number. */
    fun resolve(setting: Int): Int = if (setting > 0) setting.coerceIn(1, 16) else autoCached

    // the core layout does not change while the app runs
    private val autoCached by lazy { auto() }

    /** 0 = could not tell (the engine then keeps its own default). */
    fun auto(): Int = fromMaxFrequencies(readMaxFrequencies())

    fun fromMaxFrequencies(freqs: List<Long>): Int {
        val known = freqs.filter { it > 0 }
        if (known.isEmpty() || known.size < freqs.size) return 0
        val min = known.minOrNull()!!
        val fast = known.count { it > min }
        // all cores alike: half of them, as upstream
        val n = if (fast == 0) known.size / 2 else fast
        return n.coerceIn(2, 8)
    }

    private fun readMaxFrequencies(): List<Long> = try {
        val n = Runtime.getRuntime().availableProcessors()
        val cpus = File("/sys/devices/system/cpu").listFiles { f -> f.name.matches(Regex("cpu\\d+")) }?.size ?: n
        (0 until maxOf(n, cpus)).map { i ->
            File("/sys/devices/system/cpu/cpu$i/cpufreq/cpuinfo_max_freq").takeIf { it.canRead() }
                ?.readText()?.trim()?.toLongOrNull() ?: 0L
        }
    } catch (_: Exception) {
        emptyList()
    }
}

package org.futo.voiceinput.speed

/** Fork 1.15.0: the arithmetic of the speed test (pure Kotlin, JVM-tested). */
object SpeedPlan {
    /** One measurement. [inferMs] < 0: the model could not be loaded or run. */
    data class Run(val modelId: String, val threads: Int, val loadMs: Long, val inferMs: Long, val audioMs: Long, val ramBytes: Long, val text: String) {
        val ok get() = inferMs >= 0
        /** Seconds needed for 10 s of speech. */
        val secondsPer10 get() = inferMs * 10.0 / audioMs
    }

    /** Thread counts worth trying: the choices of the "CPU threads" setting up to the number of cores, the automatic one first. */
    fun threadCounts(cores: Int, auto: Int): List<Int> {
        val all = listOf(2, 4, 6, 8).filter { it <= maxOf(2, cores) }
        return if (auto in all) listOf(auto) + (all - auto) else all
    }

    /** Fewest threads whose time is within 5 % of the best: the rest would only cost battery. Null if nothing worked. */
    fun best(runs: List<Run>): Run? {
        val ok = runs.filter { it.ok }
        val fastest = ok.minOfOrNull { it.inferMs } ?: return null
        return ok.filter { it.inferMs <= fastest * 1.05 }.minByOrNull { it.threads }
    }

    /** Stop trying more thread counts for a model that is hopeless on this phone (slower than half real time twice). */
    fun giveUp(runs: List<Run>) = runs.count { !it.ok } > 0 || runs.size >= 2 && runs.all { it.inferMs > 2 * it.audioMs }
}

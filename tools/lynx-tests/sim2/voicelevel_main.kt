@file:JvmName("VKt")
import org.futo.voiceinput.shared.VoiceLevel
import java.io.*
import java.nio.*
fun main(a: Array<String>) {
    // in: float32 LE pcm file, flags file (one byte per 480-sample frame); out: per 1600-sample read: old new
    val pcmB = File(a[0]).readBytes(); val fb = ByteBuffer.wrap(pcmB).order(ByteOrder.LITTLE_ENDIAN).asFloatBuffer()
    val x = FloatArray(fb.remaining()); fb.get(x)
    val flags = File(a[1]).readBytes()
    val vl = VoiceLevel(); val sb = StringBuilder(); var frame = 0
    val s = ShortArray(x.size) { (x[it].coerceIn(-1f, 1f) * 32767).toInt().toShort() }
    var nextFrameStart = 0
    var r = 0
    while (r + 1600 <= s.size) {
        while (nextFrameStart + 480 <= r + 1600 && frame < flags.size) { vl.frame(s, nextFrameStart, 480, flags[frame].toInt() == 1); frame++; nextFrameStart += 480 }
        var sum = 0.0; for (i in r until r + 1600) { val v = s[i] / 32767.0; sum += v * v }
        val old = 1.0f - Math.pow(0.1, 24.0 * Math.sqrt(sum / 1600)).toFloat()
        sb.append(old).append(' ').append(vl.magnitude()).append('\n'); r += 1600
    }
    File(a[2]).writeText(sb.toString())
}

package org.futo.voiceinput.backup

import java.io.EOFException
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream

/**
 * 1.13.0 backups: a small streaming tar (POSIX ustar + pax for long names) - enough for regular files, readable by
 * GNU tar, bsdtar, 7-Zip and every archive app. Pure Kotlin (no Android), so the JVM tests use it unchanged.
 */
class TarWriter(private val out: OutputStream) {
    private var remaining = 0L
    private var written = 0L

    /** Starts a regular file of exactly [size] bytes; write the data with [write], then call [closeEntry]. */
    fun putFile(name: String, size: Long, mtimeSeconds: Long, mode: Int = 0b110_100_100) {
        check(remaining == 0L) { "previous entry not complete" }
        require(size >= 0)
        val clean = cleanName(name)
        val bytes = clean.toByteArray(Charsets.UTF_8)
        // ustar: name (100) + prefix (155), ASCII only and size < 8 GiB; otherwise a pax header carries the values
        val split = if (bytes.size == clean.length) splitUstar(clean) else null
        val pax = LinkedHashMap<String, String>()
        if (split == null) pax["path"] = clean
        if (size >= MAX_OCTAL_SIZE) pax["size"] = size.toString()
        if (pax.isNotEmpty()) writePax(pax, mtimeSeconds)
        val (prefix, short) = split ?: ("" to asciiFallback(clean))
        out.write(header(short, prefix, if (size >= MAX_OCTAL_SIZE) 0 else size, mtimeSeconds, mode, '0'))
        remaining = size
        written = 0
        if (size == 0L) remaining = 0
    }

    fun write(b: ByteArray, off: Int = 0, len: Int = b.size) {
        if (len.toLong() > remaining) throw IOException("more data than announced for the tar entry")
        out.write(b, off, len)
        remaining -= len
        written += len
    }

    fun closeEntry() {
        if (remaining != 0L) throw IOException("tar entry is $remaining bytes short")
        val pad = ((BLOCK - written % BLOCK) % BLOCK).toInt()
        if (pad > 0) out.write(ByteArray(pad))
        written = 0
    }

    /** Small files in one call. */
    fun putBytes(name: String, data: ByteArray, mtimeSeconds: Long) {
        putFile(name, data.size.toLong(), mtimeSeconds)
        write(data)
        closeEntry()
    }

    /** Two zero blocks end the archive (does not close [out]). */
    fun finish() {
        check(remaining == 0L) { "last entry not complete" }
        out.write(ByteArray(2 * BLOCK))
        out.flush()
    }

    private fun writePax(values: Map<String, String>, mtime: Long) {
        val body = StringBuilder()
        values.forEach { (k, v) -> body.append(paxRecord(k, v)) }
        val data = body.toString().toByteArray(Charsets.UTF_8)
        out.write(header("PaxHeader", "", data.size.toLong(), mtime, 0b110_100_100, 'x'))
        out.write(data)
        val pad = ((BLOCK - data.size % BLOCK) % BLOCK)
        if (pad > 0) out.write(ByteArray(pad))
    }

    companion object {
        const val BLOCK = 512
        private const val MAX_OCTAL_SIZE = 8L * 1024 * 1024 * 1024 // 11 octal digits

        /** "len key=value\n" where len counts the whole record including itself. */
        internal fun paxRecord(key: String, value: String): String {
            val rest = " $key=$value\n".toByteArray(Charsets.UTF_8).size
            var len = rest + 1
            while ((len.toString().length + rest) != len) len = len.toString().length + rest
            return "$len $key=$value\n"
        }

        internal fun cleanName(name: String): String {
            val parts = name.replace('\\', '/').split('/').filter { it.isNotEmpty() && it != "." }
            require(parts.none { it == ".." }) { "'..' in tar entry name" }
            require(parts.isNotEmpty()) { "empty tar entry name" }
            return parts.joinToString("/")
        }

        private fun splitUstar(name: String): Pair<String, String>? {
            if (name.length <= 100) return "" to name
            // prefix (<= 155) + "/" + name (<= 100), split at a slash
            var i = name.lastIndexOf('/', 155)
            while (i > 0) {
                if (name.length - i - 1 <= 100) return name.substring(0, i) to name.substring(i + 1)
                i = name.lastIndexOf('/', i - 1)
            }
            return null
        }

        private fun asciiFallback(name: String): String {
            val base = name.substringAfterLast('/')
            val ascii = base.map { if (it.code in 32..126) it else '_' }.joinToString("")
            return ascii.takeLast(100)
        }

        private fun header(name: String, prefix: String, size: Long, mtime: Long, mode: Int, type: Char): ByteArray {
            val h = ByteArray(BLOCK)
            fun put(s: String, off: Int, len: Int) {
                val b = s.toByteArray(Charsets.US_ASCII)
                System.arraycopy(b, 0, h, off, minOf(b.size, len))
            }
            fun octal(v: Long, off: Int, len: Int) = put(v.toString(8).padStart(len - 1, '0'), off, len - 1)
            put(name, 0, 100)
            octal(mode.toLong(), 100, 8)
            octal(0, 108, 8)            // uid
            octal(0, 116, 8)            // gid
            octal(size, 124, 12)
            octal(maxOf(0, mtime), 136, 12)
            for (i in 148 until 156) h[i] = ' '.code.toByte()
            h[156] = type.code.toByte()
            put("ustar", 257, 6)       // "ustar\0"
            put("00", 263, 2)
            put(prefix, 345, 155)
            val sum = h.sumOf { it.toInt() and 0xff }
            put(sum.toString(8).padStart(6, '0'), 148, 6)
            h[154] = 0
            h[155] = ' '.code.toByte()
            return h
        }
    }
}

/** Reads a tar stream entry by entry; ustar, pax ('x', 'g'), GNU long names ('L'). Only regular files are returned. */
class TarReader(private val input: InputStream) {
    class Entry(val name: String, val size: Long)

    private var remaining = 0L
    private var padding = 0L

    /** Next regular file, or null at the end. The previous entry's unread data is skipped. */
    fun next(): Entry? {
        skipRest()
        var paxPath: String? = null
        var paxSize: Long? = null
        var longName: String? = null
        while (true) {
            val h = ByteArray(TarWriter.BLOCK)
            if (!readFully(h)) return null
            if (h.all { it.toInt() == 0 }) return null
            if (!checksumOk(h)) throw IOException("damaged tar header")
            val type = h[156].toInt().toChar()
            var size = parseNumber(h, 124, 12)
            val name = cString(h, 0, 100)
            val prefix = if (cString(h, 257, 5) == "ustar") cString(h, 345, 155) else ""
            when (type) {
                'x', 'g' -> {
                    val data = readData(size)
                    if (type == 'x') parsePax(data).let { paxPath = it["path"] ?: paxPath; paxSize = it["size"]?.toLongOrNull() ?: paxSize }
                    continue
                }
                'L' -> { longName = String(readData(size), Charsets.UTF_8).trimEnd('\u0000'); continue }
            }
            paxSize?.let { size = it }
            val full = paxPath ?: longName ?: (if (prefix.isNotEmpty()) "$prefix/$name" else name)
            remaining = size
            padding = (TarWriter.BLOCK - size % TarWriter.BLOCK) % TarWriter.BLOCK
            if (type == '0' || type == '\u0000' || type == '7') return Entry(full, size)
            // directories, links …: skip
            skipRest()
            paxPath = null; paxSize = null; longName = null
        }
    }

    /** Data of the current entry (ends at its size; closing it does not close the archive). */
    fun stream(): InputStream = object : InputStream() {
        override fun read(): Int {
            val b = ByteArray(1)
            return if (read(b, 0, 1) <= 0) -1 else b[0].toInt() and 0xff
        }
        override fun read(b: ByteArray, off: Int, len: Int): Int {
            if (remaining <= 0) return -1
            val n = input.read(b, off, minOf(len.toLong(), remaining).toInt())
            if (n < 0) throw EOFException("tar entry cut off")
            remaining -= n
            return n
        }
        override fun available(): Int = minOf(remaining, Int.MAX_VALUE.toLong()).toInt()
        override fun close() {}
    }

    /** Reads the rest of the underlying stream (an xz stream checks its integrity only at its end). */
    fun drain() {
        skipRest()
        val buf = ByteArray(64 * 1024)
        while (input.read(buf) >= 0) { /* zero padding after the end blocks */ }
    }

    fun readEntryBytes(limit: Int = 64 shl 20): ByteArray {
        if (remaining > limit) throw IOException("entry too large ($remaining bytes)")
        return readData(remaining).also { remaining = 0 }
    }

    private fun skipRest() {
        var left = remaining + padding
        val buf = ByteArray(64 * 1024)
        while (left > 0) {
            val n = input.read(buf, 0, minOf(left, buf.size.toLong()).toInt())
            if (n < 0) throw EOFException("tar cut off")
            left -= n
        }
        remaining = 0
        padding = 0
    }

    private fun readData(size: Long): ByteArray {
        if (size > Int.MAX_VALUE) throw IOException("tar entry too large")
        val data = ByteArray(size.toInt())
        if (!readFully(data)) throw EOFException("tar cut off")
        val pad = ((TarWriter.BLOCK - size % TarWriter.BLOCK) % TarWriter.BLOCK).toInt()
        if (pad > 0 && !readFully(ByteArray(pad))) throw EOFException("tar cut off")
        // this data was consumed completely
        remaining = 0
        padding = 0
        return data
    }

    private fun readFully(b: ByteArray): Boolean {
        var off = 0
        while (off < b.size) {
            val n = input.read(b, off, b.size - off)
            if (n < 0) { if (off == 0) return false; throw EOFException("tar cut off") }
            off += n
        }
        return true
    }

    companion object {
        private fun cString(h: ByteArray, off: Int, len: Int): String {
            var end = off
            while (end < off + len && h[end].toInt() != 0) end++
            return String(h, off, end - off, Charsets.UTF_8)
        }

        private fun parseNumber(h: ByteArray, off: Int, len: Int): Long {
            if (h[off].toInt() and 0x80 != 0) { // GNU base-256
                var v = 0L
                for (i in off + 1 until off + len) v = (v shl 8) or (h[i].toLong() and 0xff)
                return v
            }
            val s = cString(h, off, len).trim { it == ' ' || it == '\u0000' }
            return if (s.isEmpty()) 0 else s.toLong(8)
        }

        private fun checksumOk(h: ByteArray): Boolean {
            val stored = cString(h, 148, 8).trim { it == ' ' || it == '\u0000' }.toLongOrNull(8) ?: return false
            var unsigned = 0L
            var signed = 0L
            for (i in h.indices) {
                val b = if (i in 148 until 156) ' '.code.toByte() else h[i]
                unsigned += b.toInt() and 0xff
                signed += b.toInt()
            }
            return stored == unsigned || stored == signed
        }

        internal fun parsePax(data: ByteArray): Map<String, String> {
            val out = HashMap<String, String>()
            var i = 0
            while (i < data.size) {
                var sp = i
                while (sp < data.size && data[sp] != ' '.code.toByte()) sp++
                val len = String(data, i, sp - i, Charsets.US_ASCII).toIntOrNull() ?: break
                if (len <= 0 || i + len > data.size) break
                val rec = String(data, sp + 1, i + len - sp - 2, Charsets.UTF_8) // without trailing \n
                val eq = rec.indexOf('=')
                if (eq > 0) out[rec.substring(0, eq)] = rec.substring(eq + 1)
                i += len
            }
            return out
        }
    }
}

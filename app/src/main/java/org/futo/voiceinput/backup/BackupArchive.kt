package org.futo.voiceinput.backup

import org.tukaani.xz.LZMA2Options
import org.tukaani.xz.XZInputStream
import org.tukaani.xz.XZOutputStream
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.FilterOutputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.security.MessageDigest

/**
 * 1.13.0: writing and reading a backup archive (tar.xz, layout in [BackupFormat]). Pure Java/Kotlin: the app's
 * [BackupManager] plugs in the Android parts (documents, settings store); the JVM tests run this unchanged.
 */
object BackupArchive {
    class ModelInput(val path: String, val size: Long, val open: () -> InputStream)

    /** Everything small, collected while reading; model files go to the caller while reading. */
    class Content(
        val index: BackupFormat.Index?,
        val settings: Map<BackupItem, Map<String, Any>>,
        val dictionaryJson: String?,
        val legacyDictionary: String?,
        val modelMap: List<BackupFormat.ModelFile>,
        val checksums: Map<String, String>,
        /** sha256 of every model file that was written out while reading (archive path -> hex) */
        val modelHashes: Map<String, String>,
        val paths: List<String>,
    ) {
        val items: Set<BackupItem> get() = index?.items ?: BackupFormat.itemsFromPaths(paths)
        val modelFiles: List<BackupFormat.ModelFile> get() = index?.modelFiles?.takeIf { it.isNotEmpty() } ?: modelMap

        /** Model files whose checksum does not match (empty = all fine or no checksums in the archive). */
        fun damagedModels(): List<String> = modelHashes.filter { (p, h) -> checksums[p] != null && checksums[p] != h }.keys.toList()
    }

    private fun hex(d: ByteArray) = d.joinToString("") { "%02x".format(it) }

    /**
     * Writes the archive to [out] (not closed). [small] = settings/dictionary files (path -> bytes), written after the
     * index; then models/models.json, the model files and their checksums. Returns the number of bytes written.
     */
    fun write(
        out: OutputStream, preset: Int, indexJson: String, small: Map<String, ByteArray>, modelMapJson: String?,
        models: List<ModelInput>, mtime: Long, onModelBytes: (path: String, doneTotal: Long) -> Unit = { _, _ -> },
        checkCancel: () -> Unit = {},
    ): Long {
        var bytes = 0L
        val counting = object : FilterOutputStream(BufferedOutputStream(out, 1 shl 16)) {
            override fun write(b: ByteArray, off: Int, len: Int) { this.out.write(b, off, len); bytes += len }
            override fun write(b: Int) { this.out.write(b); bytes++ }
        }
        val xz = XZOutputStream(counting, LZMA2Options(preset.coerceIn(0, 9)))
        val tar = TarWriter(xz)
        tar.putBytes(BackupFormat.INDEX, indexJson.toByteArray(Charsets.UTF_8), mtime)
        small.forEach { (path, data) -> tar.putBytes(path, data, mtime) }
        if (models.isNotEmpty()) {
            if (modelMapJson != null) tar.putBytes(BackupFormat.MODEL_MAP, modelMapJson.toByteArray(Charsets.UTF_8), mtime)
            val sums = LinkedHashMap<String, String>()
            val buf = ByteArray(1 shl 16)
            var done = 0L
            for (m in models) {
                val digest = MessageDigest.getInstance("SHA-256")
                m.open().use { ins ->
                    tar.putFile(m.path, m.size, mtime)
                    var left = m.size
                    while (left > 0) {
                        checkCancel()
                        val n = ins.read(buf, 0, minOf(buf.size.toLong(), left).toInt())
                        if (n < 0) throw IOException("${m.path.removePrefix(BackupFormat.MODELS_DIR)} became shorter while it was saved")
                        tar.write(buf, 0, n)
                        digest.update(buf, 0, n)
                        left -= n
                        done += n
                        onModelBytes(m.path, done)
                    }
                    tar.closeEntry()
                }
                sums[m.path] = hex(digest.digest())
            }
            tar.putBytes(BackupFormat.CHECKSUMS, BackupFormat.checksumsText(sums).toByteArray(Charsets.UTF_8), mtime)
        }
        tar.finish()
        xz.finish()
        counting.flush()
        return bytes
    }

    /** Reads only the first entry if it is the index (fast). */
    fun readIndex(input: InputStream): BackupFormat.Index? {
        val tar = TarReader(XZInputStream(BufferedInputStream(input, 1 shl 16)))
        val first = tar.next() ?: return null
        if (first.name != BackupFormat.INDEX) return null
        return BackupFormat.parseIndex(String(tar.readEntryBytes(), Charsets.UTF_8))
    }

    /**
     * Reads the whole archive and checks the xz integrity at its end. [modelTarget] returns where a model file goes
     * (null: skip it); it is closed after the file was written. Settings are collected, not applied.
     */
    fun read(
        input: InputStream,
        modelTarget: (path: String, size: Long) -> OutputStream? = { _, _ -> null },
        onModelBytes: (path: String, n: Long) -> Unit = { _, _ -> },
        checkCancel: () -> Unit = {},
    ): Content {
        val tar = TarReader(XZInputStream(BufferedInputStream(input, 1 shl 16)))
        var index: BackupFormat.Index? = null
        val settings = LinkedHashMap<BackupItem, Map<String, Any>>()
        var dictionary: String? = null
        var legacy: String? = null
        var modelMap: List<BackupFormat.ModelFile> = emptyList()
        var sums: Map<String, String> = emptyMap()
        val hashes = LinkedHashMap<String, String>()
        val paths = ArrayList<String>()
        val buf = ByteArray(1 shl 16)
        fun text() = String(tar.readEntryBytes(), Charsets.UTF_8)
        while (true) {
            checkCancel()
            val e = tar.next() ?: break
            paths.add(e.name)
            when {
                e.name == BackupFormat.INDEX -> index = BackupFormat.parseIndex(text())
                e.name == BackupFormat.LEGACY_DICTIONARY -> legacy = text()
                e.name == BackupItem.DICTIONARY.file -> dictionary = text()
                e.name == BackupFormat.MODEL_MAP -> modelMap = BackupFormat.parseModelMap(text())
                e.name == BackupFormat.CHECKSUMS -> sums = BackupFormat.parseChecksums(text())
                e.name.startsWith(BackupFormat.MODELS_DIR) -> {
                    val target = modelTarget(e.name, e.size) ?: continue
                    val digest = MessageDigest.getInstance("SHA-256")
                    var n = 0L
                    target.use { os ->
                        val bos = BufferedOutputStream(os, 1 shl 16)
                        val ins = tar.stream()
                        while (true) {
                            checkCancel()
                            val r = ins.read(buf)
                            if (r < 0) break
                            bos.write(buf, 0, r)
                            digest.update(buf, 0, r)
                            n += r
                            onModelBytes(e.name, n)
                        }
                        bos.flush()
                    }
                    hashes[e.name] = hex(digest.digest())
                }
                else -> {
                    val item = BackupItem.values().firstOrNull { it.file == e.name && it != BackupItem.DICTIONARY } ?: continue
                    settings[item] = BackupFormat.parseSettings(text())
                }
            }
        }
        tar.drain()   // xz checks its integrity at the end of the stream
        return Content(index, settings, dictionary, legacy, modelMap, sums, hashes, paths)
    }
}

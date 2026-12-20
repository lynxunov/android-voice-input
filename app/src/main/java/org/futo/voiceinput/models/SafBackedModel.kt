package org.futo.voiceinput.models

import android.content.Context
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import android.util.Log
import org.futo.voiceinput.settings.ALWAYS_PRIVATE_COPY
import org.futo.voiceinput.settings.getSetting
import org.futo.voiceinput.shared.ggml.InvalidModelException
import org.futo.voiceinput.shared.ggml.WhisperGGML
import org.futo.voiceinput.shared.types.ModelCapabilities
import org.futo.voiceinput.shared.types.ModelDownloadable
import org.futo.voiceinput.shared.types.ModelLoader
import org.futo.voiceinput.shared.types.ModelPresence
import java.io.File
import java.io.IOException
import java.util.concurrent.ConcurrentHashMap

/** Outcome of the most recent attempt to load a model (kept in memory, shown in the Model Manager). */
data class LoadReport(val ok: Boolean, val summary: String)

/**
 * Wraps one of upstream's model entries so that it is loaded from the file the user picked with the
 * system file picker (Storage Access Framework) instead of from the app's private download folder.
 *
 * Everything upstream does with a model (settings screens, the recognizer, streaming, language
 * switching) keeps working unchanged because this is still a [ModelLoader].
 *
 * Loading strategy:
 *  1. Direct: the picked file is handed to the engine as `/proc/self/fd/N`; since 1.13.0 the engine reads it
 *     through that descriptor (lynx_fd_files.c) instead of re-opening the path, which Android refuses for
 *     non-media files. No copy, no extra storage, no storage permission.
 *  2. Fallback: if that is not possible (provider without a regular file, "always keep a private copy"),
 *     a private copy is made once in app storage and reused. It is shown in the Model Manager.
 */
class SafBackedModel internal constructor(
    private val inner: ModelLoader,
    private val uri: Uri?,
) : ModelLoader {
    override val id: String get() = inner.id
    override val legacyId get() = inner.legacyId
    override val name: Int get() = inner.name
    override val caps: ModelCapabilities get() = inner.caps

    private val expectedFileName: String =
        (inner as? ModelDownloadable)?.ggmlFile ?: "model file"

    override fun exists(context: Context): Boolean =
        uri != null && context.hasPersistedReadAccess(uri)

    // Reuses upstream's "missing files" plumbing: non-empty means "the user still has to pick a file".
    override fun getRequiredDownloadList(context: Context, forUpgrade: Boolean): List<String> =
        if (exists(context)) emptyList() else listOf(expectedFileName)

    override fun getPresence(context: Context): ModelPresence =
        if (exists(context)) ModelPresence.Exists else ModelPresence.Missing

    override fun key(context: Context): Any = "saf:${inner.key(context)}:$uri"

    // Same underlying model => same model. Upstream compares loaders with == to decide whether a
    // language needs a different model, so the wrapper must not make identical models look different.
    override fun equals(other: Any?) = other is SafBackedModel && other.inner === inner
    override fun hashCode() = System.identityHashCode(inner)

    override fun loadGGML(context: Context): WhisperGGML {
        val source = uri ?: fail("none", "no file has been selected for this model")
        val id = inner.storageId(context)
        val started = SystemClock.elapsedRealtime()

        val (model, how) = load(context, source, id)

        val summary = "$how, ${SystemClock.elapsedRealtime() - started} ms"
        reports[id] = LoadReport(true, summary)
        Log.i(TAG, "$expectedFileName loaded: $summary")
        return model
    }

    private fun load(context: Context, source: Uri, id: String): Pair<WhisperGGML, String> {
        val pfd = try {
            context.contentResolver.openFileDescriptor(source, "r")
        } catch (e: Exception) {
            null
        } ?: fail(id, "the selected file cannot be opened any more (deleted, moved, or access revoked)")

        // The descriptor is handed over (kept open in [openDescriptors]) only after a successful direct load;
        // every other way out of this function – including unexpected exceptions – closes it.
        var handedOver = false
        try {
        // ---- 1) direct, zero-copy ----
        // 1.13.0: the engine reads "/proc/self/fd/N" through the descriptor itself (app/src/main/cpp/lynx_fd_files.c),
        // so Android's refusal to re-open a picked file by path no longer matters and no storage permission is needed.
        val directProblem: String
        if (context.getSetting(ALWAYS_PRIVATE_COPY)) {
            directProblem = "\"always keep a private copy\" is on"
        } else if (pfd.statSize <= 0) {
            directProblem = "the storage provider did not give a regular file"
        } else {
            try {
                val model = WhisperGGML(File("/proc/self/fd/${pfd.fd}"))
                // Keep the descriptor open while the model may be in use (one per model; replaced on reload).
                openDescriptors.put(id, pfd)?.close()
                handedOver = true
                // A private copy from an earlier version is not needed any more.
                if (privateCopySize(context, id) > 0) {
                    deleteCopyFiles(context, id)
                    Log.i(TAG, "$expectedFileName: read in place, deleted the old private copy")
                }
                return model to "direct from the selected file"
            } catch (e: InvalidModelException) {
                if (e.fileError) {
                    // The engine read it and rejects it: not a model this engine supports.
                    fail(id, "the engine rejected the file (not a valid or supported model file)", fileError = true)
                }
                directProblem = "the engine could not read the file through its descriptor"
            }
        }

        // ---- 2) fallback: private copy (made once, then reused) ----
        val copy = ensurePrivateCopy(context, source, id, pfd, directProblem)
        val model = try {
            WhisperGGML(copy)
        } catch (e: InvalidModelException) {
            fail(id, "$directProblem; the engine also rejected the private copy (fileError=${e.fileError})", e.fileError)
        }
        return model to "private copy of ${copy.length() / (1024 * 1024)} MB because $directProblem"
        } finally {
            if (!handedOver) try { pfd.close() } catch (_: Exception) { }
        }
    }

    private fun ensurePrivateCopy(context: Context, source: Uri, id: String, pfd: ParcelFileDescriptor, why: String): File {
        val dir = File(context.filesDir, COPY_DIR).apply { mkdirs() }
        val target = File(dir, id)
        val meta = File(dir, "$id.meta")
        val size = pfd.statSize
        val expectedMeta = "$source|$size"

        if (target.isFile && (size <= 0 || target.length() == size) && meta.isFile && meta.readText() == expectedMeta) {
            return target
        }

        meta.delete()
        val part = File(dir, "$id.part")
        if (size > 0 && dir.usableSpace < size + (64L shl 20)) {
            fail(id, "$why; and there is not enough free storage for a private copy (${size / (1024 * 1024)} MB needed)")
        }
        try {
            ParcelFileDescriptor.AutoCloseInputStream(pfd).use { input -> part.outputStream().use { input.copyTo(it) } }
        } catch (e: IOException) {
            part.delete()
            fail(id, "$why; and copying the file failed (${e.message})")
        }
        target.delete()
        if (!part.renameTo(target)) fail(id, "$why; and the private copy could not be stored")
        meta.writeText(expectedMeta)
        Log.w(TAG, "Made a private copy of $expectedFileName (${target.length()} bytes): $why")
        return target
    }

    private fun fail(id: String, detail: String, fileError: Boolean = false): Nothing {
        Log.e(TAG, "$expectedFileName: $detail")
        reports[id] = LoadReport(false, detail)
        throw InvalidModelException(fileError)
    }

    companion object {
        private const val TAG = "SafBackedModel"
        private const val COPY_DIR = "selected-models"
        private val openDescriptors = ConcurrentHashMap<String, ParcelFileDescriptor>()
        private val reports = ConcurrentHashMap<String, LoadReport>()

        fun lastReport(id: String): LoadReport? = reports[id]

        fun privateCopySize(context: Context, id: String): Long =
            File(File(context.filesDir, COPY_DIR), id).takeIf { it.isFile }?.length() ?: 0L

        /** Closes the descriptor kept for a directly loaded model (call when its file is replaced or removed). */
        fun releaseDescriptor(id: String) {
            try { openDescriptors.remove(id)?.close() } catch (_: Exception) { }
        }

        fun deletePrivateCopy(context: Context, id: String) {
            releaseDescriptor(id)
            deleteCopyFiles(context, id)
        }

        private fun deleteCopyFiles(context: Context, id: String) {
            val dir = File(context.filesDir, COPY_DIR)
            File(dir, id).delete(); File(dir, "$id.meta").delete(); File(dir, "$id.part").delete()
        }

        /** Bytes used by private copies of all models (copies are only made when reading in place fails). */
        fun privateCopiesTotal(context: Context): Long =
            File(context.filesDir, COPY_DIR).listFiles()?.filter { it.isFile && !it.name.contains('.') }?.sumOf { it.length() } ?: 0L
    }
}

/** Resolves an upstream model entry to the file the user picked for it (if any). */
fun ModelLoader.withSafStorage(context: Context): ModelLoader =
    SafBackedModel(this, context.getModelUri(this))

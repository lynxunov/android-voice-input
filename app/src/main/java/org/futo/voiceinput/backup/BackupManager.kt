package org.futo.voiceinput.backup

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.doublePreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.floatPreferencesKey
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.longPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.core.stringSetPreferencesKey
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.withContext
import org.futo.voiceinput.BuildConfig
import org.futo.voiceinput.models.getModelUri
import org.futo.voiceinput.models.hasPersistedReadAccess
import org.futo.voiceinput.models.setModelUri
import org.futo.voiceinput.models.storageId
import org.futo.voiceinput.settings.dataStore
import org.futo.voiceinput.shared.ALL_MODELS
import org.futo.voiceinput.shared.whisper.DictionaryJson
import org.json.JSONObject
import java.io.FilterInputStream
import java.io.IOException
import java.io.InputStream

/**
 * 1.13.0: "Backup & restore". Writes / reads a .tar.xz (layout in [BackupFormat]) through the system file picker's
 * documents - no storage permission. Settings and the dictionary are applied only after the whole archive was read
 * and its xz checksums were verified; model files are written while reading and removed again if anything fails.
 */
object BackupManager {
    enum class Stage { PREPARING, SETTINGS, MODEL_FILES, VERIFYING, FINISHING }

    data class Progress(val stage: Stage, val done: Long = 0, val total: Long = 0, val file: String? = null, val startedAt: Long = 0)

    /** A picked model file that would go into the backup (several models may share one file). */
    data class ModelSource(val modelIds: List<String>, val uri: Uri, val name: String, val size: Long)

    data class Report(val ok: Boolean, val items: Set<BackupItem>, val bytes: Long = 0, val notes: List<String> = emptyList(), val error: String? = null)

    data class Inspection(
        val index: BackupFormat.Index?,
        val items: Set<BackupItem>,
        val modelFiles: List<BackupFormat.ModelFile>,
        val archiveSize: Long,
    )

    // ------------------------------------------------------------------ helpers

    fun modelSources(context: Context): List<ModelSource> {
        val byUri = LinkedHashMap<Uri, MutableList<String>>()
        for (m in ALL_MODELS) {
            val uri = context.getModelUri(m) ?: continue
            if (!context.hasPersistedReadAccess(uri)) continue
            val ids = byUri.getOrPut(uri) { ArrayList() }
            val id = m.storageId(context)
            if (id !in ids) ids.add(id)
        }
        return byUri.mapNotNull { (uri, ids) ->
            try {
                context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)?.use { c ->
                    if (!c.moveToFirst()) return@use null
                    val name = c.getString(0) ?: uri.lastPathSegment ?: "model.bin"
                    val size = if (c.isNull(1)) -1L else c.getLong(1)
                    if (size <= 0) null else ModelSource(ids, uri, name, size)
                }
            } catch (_: Exception) {
                null
            }
        }
    }

    private suspend fun snapshot(context: Context): Map<String, Any> =
        context.dataStore.data.first().asMap().mapKeys { it.key.name }

    // minSdk 24: no java.time
    private fun now(): String = java.text.SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss.SSSXXX", java.util.Locale.ROOT).format(java.util.Date())

    private class Counting(input: InputStream, val onRead: (Long) -> Unit) : FilterInputStream(input) {
        var count = 0L
        override fun read(): Int = super.read().also { if (it >= 0) { count++; onRead(count) } }
        override fun read(b: ByteArray, off: Int, len: Int): Int = super.read(b, off, len).also { if (it > 0) { count += it; onRead(count) } }
    }

    // ------------------------------------------------------------------ backup

    suspend fun backup(
        context: Context, target: Uri, items: Set<BackupItem>, preset: Int, onProgress: (Progress) -> Unit,
    ): Report = withContext(Dispatchers.IO) {
        val started = System.currentTimeMillis()
        val notes = ArrayList<String>()
        try {
            onProgress(Progress(Stage.PREPARING, startedAt = started))
            val prefs = snapshot(context)
            val sources = if (BackupItem.MODEL_FILES in items) modelSources(context) else emptyList()
            val total = sources.sumOf { it.size }
            val mtime = System.currentTimeMillis() / 1000

            // model files: paths in the archive
            val taken = HashSet<String>()
            val files = ArrayList<BackupFormat.ModelFile>()
            val pathOf = HashMap<Uri, String>()
            for (s in sources) {
                val path = BackupFormat.archiveName(s.name, taken)
                taken.add(path)
                pathOf[s.uri] = path
                s.modelIds.forEach { files.add(BackupFormat.ModelFile(it, s.name, path, s.size)) }
            }
            val written = LinkedHashSet<BackupItem>()
            val counts = HashMap<BackupItem, Int>()
            val settingsFiles = LinkedHashMap<String, ByteArray>()
            for (item in listOf(BackupItem.MODELS, BackupItem.THEMES, BackupItem.LANGUAGES, BackupItem.GENERAL)) {
                if (item !in items) continue
                val values = prefs.filterKeys { BackupFormat.itemOf(it) == item }
                settingsFiles[item.file!!] = BackupFormat.settingsJson(item, values).toByteArray()
                counts[item] = values.size
                written.add(item)
            }
            if (BackupItem.DICTIONARY in items) {
                val entries = DictionaryJson.parse(prefs[BackupFormat.KEY_DICTIONARY] as? String ?: "")
                val json = JSONObject(DictionaryJson.toJson(entries)).put("format", "lynx-dictionary").put("version", 1).toString(2)
                settingsFiles[BackupItem.DICTIONARY.file!!] = json.toByteArray()
                (prefs[BackupFormat.KEY_LEGACY_DICTIONARY] as? String)?.takeIf { it.isNotBlank() }?.let {
                    settingsFiles[BackupFormat.LEGACY_DICTIONARY] = it.toByteArray()
                }
                counts[BackupItem.DICTIONARY] = entries.size
                written.add(BackupItem.DICTIONARY)
            }
            if (sources.isNotEmpty()) written.add(BackupItem.MODEL_FILES)
            else if (BackupItem.MODEL_FILES in items) notes.add("no model files chosen")

            val index = BackupFormat.Index(now(), BuildConfig.VERSION_NAME, BuildConfig.VERSION_CODE.toLong(), preset, written, files, counts)

            val raw = context.contentResolver.openOutputStream(target, "wt") ?: throw IOException("cannot write the chosen file")
            onProgress(Progress(Stage.SETTINGS, 0, total, startedAt = started))
            val ctx = currentCoroutineContext()
            val bytesOut = raw.use { os ->
                BackupArchive.write(
                    os, preset, BackupFormat.indexJson(index), settingsFiles,
                    if (sources.isNotEmpty()) BackupFormat.modelMapJson(files) else null,
                    sources.map { src ->
                        BackupArchive.ModelInput(pathOf[src.uri]!!, src.size) {
                            context.contentResolver.openInputStream(src.uri) ?: throw IOException("cannot read ${src.name}")
                        }
                    },
                    mtime,
                    onModelBytes = { path, done -> onProgress(Progress(Stage.MODEL_FILES, done, total, path.removePrefix(BackupFormat.MODELS_DIR), started)) },
                    checkCancel = { ctx.ensureActive() },
                ).also { onProgress(Progress(Stage.FINISHING, total, total, startedAt = started)) }
            }
            Report(true, written, bytesOut, notes)
        } catch (e: Throwable) {
            // a cancelled or failed backup must not leave a half file behind
            try { DocumentsContract.deleteDocument(context.contentResolver, target) } catch (_: Exception) { }
            if (e is kotlinx.coroutines.CancellationException) throw e
            Report(false, emptySet(), error = e.message ?: e.javaClass.simpleName)
        }
    }

    // ------------------------------------------------------------------ inspect

    /** Reads the index (first entry); without one, reads the archive once to see what it contains. */
    suspend fun inspect(context: Context, source: Uri): Inspection = withContext(Dispatchers.IO) {
        val size = archiveSize(context, source)
        val index = open(context, source).use { BackupArchive.readIndex(it) }
        if (index != null) return@withContext Inspection(index, index.items, index.modelFiles, size)
        val ctx = currentCoroutineContext()
        val content = open(context, source).use { BackupArchive.read(it, checkCancel = { ctx.ensureActive() }) }
        val items = content.items
        if (items.isEmpty()) throw IOException("this is not a Lynx Voice Input backup")
        Inspection(null, items, content.modelFiles, size)
    }

    private fun open(context: Context, uri: Uri): InputStream =
        context.contentResolver.openInputStream(uri) ?: throw IOException("cannot open the chosen file")

    private fun archiveSize(context: Context, uri: Uri): Long = try {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.SIZE), null, null, null)?.use { c ->
            if (c.moveToFirst() && !c.isNull(0)) c.getLong(0) else -1L
        } ?: -1L
    } catch (_: Exception) {
        -1L
    }

    // ------------------------------------------------------------------ restore

    suspend fun restore(
        context: Context, source: Uri, items: Set<BackupItem>, modelFolder: Uri?, onProgress: (Progress) -> Unit,
    ): Report = withContext(Dispatchers.IO) {
        val started = System.currentTimeMillis()
        val notes = ArrayList<String>()
        val created = ArrayList<Uri>()                // model files written by this restore
        val restoredModels = ArrayList<Pair<String, Uri>>()  // model id -> new file
        try {
            onProgress(Progress(Stage.PREPARING, startedAt = started))
            val total = archiveSize(context, source)
            val folderDoc = modelFolder?.let { DocumentsContract.buildDocumentUriUsingTree(it, DocumentsContract.getTreeDocumentId(it)) }
            val docs = HashMap<String, Uri>()   // archive path -> new file
            val ctx = currentCoroutineContext()
            val content = open(context, source).use { rawIn ->
                val counting = Counting(rawIn) { n -> onProgress(Progress(Stage.SETTINGS, n, total, startedAt = started)) }
                BackupArchive.read(
                    counting,
                    modelTarget = { path, _ ->
                        if (BackupItem.MODEL_FILES !in items || folderDoc == null) null else {
                            val name = path.removePrefix(BackupFormat.MODELS_DIR).substringAfterLast('/')
                            val doc = DocumentsContract.createDocument(context.contentResolver, folderDoc, "application/octet-stream", name)
                                ?: throw IOException("cannot create $name in the chosen folder")
                            created.add(doc)
                            docs[path] = doc
                            context.contentResolver.openOutputStream(doc, "wt") ?: throw IOException("cannot write $name")
                        }
                    },
                    onModelBytes = { path, _ ->
                        onProgress(Progress(Stage.MODEL_FILES, counting.count, total, path.removePrefix(BackupFormat.MODELS_DIR), started))
                    },
                    checkCancel = { ctx.ensureActive() },
                )
            }
            onProgress(Progress(Stage.VERIFYING, total, total, startedAt = started))
            content.damagedModels().firstOrNull()?.let { throw IOException("${it.removePrefix(BackupFormat.MODELS_DIR)} is damaged (checksum)") }
            for ((path, doc) in docs) content.modelFiles.filter { it.path == path }.forEach { restoredModels.add(it.modelId to doc) }
            val settings = content.settings
            val dictionaryJson = content.dictionaryJson
            val legacyDictionary = content.legacyDictionary

            // everything was read and checked: apply
            onProgress(Progress(Stage.FINISHING, total, total, startedAt = started))
            val done = LinkedHashSet<BackupItem>()
            val validUris = HashSet<String>()
            context.dataStore.edit { prefs ->
                for ((item, values) in settings) {
                    if (item !in items) continue
                    // replace: remove the current values of this item first (model file picks are kept: they are
                    // permissions on this phone, not settings)
                    prefs.asMap().keys.filter { BackupFormat.itemOf(it.name) == item && !it.name.startsWith(BackupFormat.MODEL_URI_PREFIX) }
                        .forEach { prefs.remove(it) }
                    for ((k, v) in values) {
                        if (k.startsWith(BackupFormat.MODEL_URI_PREFIX)) {
                            // a pick only counts if this phone still lets the app read that file
                            val uri = (v as? String)?.let { runCatching { Uri.parse(it) }.getOrNull() } ?: continue
                            if (!context.hasPersistedReadAccess(uri)) continue
                            validUris.add(k)
                        }
                        put(prefs, k, v)
                    }
                    done.add(item)
                }
                if (BackupItem.DICTIONARY in items && (dictionaryJson != null || legacyDictionary != null)) {
                    val entries = DictionaryJson.parse(dictionaryJson ?: "")
                    prefs[stringPreferencesKey(BackupFormat.KEY_DICTIONARY)] = DictionaryJson.toJson(entries)
                    prefs[stringPreferencesKey(BackupFormat.KEY_LEGACY_DICTIONARY)] = legacyDictionary ?: ""
                    done.add(BackupItem.DICTIONARY)
                }
            }
            if (restoredModels.isNotEmpty() && modelFolder != null) {
                try {
                    context.contentResolver.takePersistableUriPermission(modelFolder, Intent.FLAG_GRANT_READ_URI_PERMISSION)
                } catch (_: Exception) { }
                for ((id, doc) in restoredModels) {
                    val model = ALL_MODELS.firstOrNull { it.storageId(context) == id } ?: continue
                    context.setModelUri(model, doc)
                }
                done.add(BackupItem.MODEL_FILES)
            }
            if (BackupItem.MODELS in done) {
                val picks = settings[BackupItem.MODELS]?.keys?.count { it.startsWith(BackupFormat.MODEL_URI_PREFIX) } ?: 0
                if (picks > validUris.size && BackupItem.MODEL_FILES !in done) notes.add("model files must be chosen again")
            }
            Report(true, done, notes = notes)
        } catch (e: Throwable) {
            created.forEach { try { DocumentsContract.deleteDocument(context.contentResolver, it) } catch (_: Exception) { } }
            if (e is kotlinx.coroutines.CancellationException) throw e
            Report(false, emptySet(), error = e.message ?: e.javaClass.simpleName)
        }
    }

    private fun put(prefs: androidx.datastore.preferences.core.MutablePreferences, k: String, v: Any) {
        when (v) {
            is Boolean -> prefs[booleanPreferencesKey(k)] = v
            is Int -> prefs[intPreferencesKey(k)] = v
            is Long -> prefs[longPreferencesKey(k)] = v
            is Float -> prefs[floatPreferencesKey(k)] = v
            is Double -> prefs[doublePreferencesKey(k)] = v
            is String -> prefs[stringPreferencesKey(k)] = v
            is Set<*> -> prefs[stringSetPreferencesKey(k)] = v.filterIsInstance<String>().toSet()
        }
    }

    @Suppress("unused")
    private fun keyName(k: Preferences.Key<*>) = k.name
}

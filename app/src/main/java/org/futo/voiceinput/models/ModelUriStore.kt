package org.futo.voiceinput.models

import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.datastore.preferences.core.stringPreferencesKey
import kotlinx.coroutines.delay
import org.futo.voiceinput.settings.MODEL_OPTIONS
import org.futo.voiceinput.settings.getSetting
import org.futo.voiceinput.settings.setSetting
import org.futo.voiceinput.shared.ALL_MODELS
import org.futo.voiceinput.shared.RETIRED_MODELS
import org.futo.voiceinput.shared.types.ModelLoader

/**
 * Remembers which file the user picked for which model.
 *
 * Models are identified by [ModelLoader.key] (stable across upstream list reordering, and shared when
 * the same model appears in both the English and multilingual lists). Only the URI string is stored;
 * the file itself stays wherever the user keeps it and is never copied.
 */
internal fun ModelLoader.storageId(context: Context): String =
    key(context).toString().replace(Regex("[^A-Za-z0-9_.-]"), "_")

private fun uriKey(id: String) = stringPreferencesKey("model_uri_$id")

fun Context.getModelUri(model: ModelLoader): Uri? =
    getSetting(uriKey(model.storageId(this)), "").takeIf { it.isNotBlank() }?.let { Uri.parse(it) }

suspend fun Context.setModelUri(model: ModelLoader, uri: Uri) {
    setSetting(uriKey(model.storageId(this)), uri.toString())
    awaitModelUri(model, uri)
}

suspend fun Context.clearModelUri(model: ModelLoader) {
    setSetting(uriKey(model.storageId(this)), "")
    awaitModelUri(model, null)
}

/**
 * 1.19.0: models that are no longer offered: whoever uses one gets the entry that takes its place; its file permission and
 * any private copy are given back (the file itself is the user's and stays).
 */
internal suspend fun Context.retireModels() {
    val options = getSetting(MODEL_OPTIONS)
    val updated = replaceRetired(options, RETIRED_MODELS.entries.associate { it.key.id to it.value })
    if (updated != options) setSetting(MODEL_OPTIONS, updated)
    for (old in RETIRED_MODELS.keys) {
        val uri = getModelUri(old) ?: continue
        clearModelUri(old)
        SafBackedModel.deletePrivateCopy(this, old.storageId(this))
        if (ALL_MODELS.none { getModelUri(it) == uri }) try {
            contentResolver.releasePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
        } catch (_: Exception) { }
    }
}

/** [options] ("en:model-id") with the ids in [replacements] exchanged. */
internal fun replaceRetired(options: Set<String>, replacements: Map<String, String>): Set<String> =
    options.map { o -> replacements[o.substringAfter(':', "")]?.let { o.substringBefore(':') + ":" + it } ?: o }.toSet()

/** getSetting() reads a snapshot that is refreshed asynchronously after a write; wait (max ~2 s) for it. */
private suspend fun Context.awaitModelUri(model: ModelLoader, expected: Uri?) {
    repeat(100) {
        if (getModelUri(model) == expected) return
        delay(20)
    }
}

/** True if the system still lets this app read [uri] (permission was persisted and not revoked). */
fun Context.hasPersistedReadAccess(uri: Uri): Boolean =
    contentResolver.persistedUriPermissions.any { it.isReadPermission && (it.uri == uri || isInsideTree(it.uri, uri)) }

/** 1.13.0: a file restored from a backup lives in a folder the user granted ("tree"); its document URI is
 *  .../tree/<folder>/document/<file> and is covered by the folder's permission. */
internal fun isInsideTree(tree: Uri, doc: Uri): Boolean = try {
    tree.authority == doc.authority &&
        tree.pathSegments.size == 2 && tree.pathSegments[0] == "tree" &&
        doc.pathSegments.size >= 4 && doc.pathSegments[0] == "tree" && doc.pathSegments[2] == "document" &&
        doc.pathSegments[1] == tree.pathSegments[1]
} catch (_: Exception) {
    false
}

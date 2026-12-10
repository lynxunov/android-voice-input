package org.futo.voiceinput.models

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
import android.text.format.Formatter
import android.util.Log
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ElevatedCard
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.futo.voiceinput.LynxVoiceInputApplication
import org.futo.voiceinput.R
import org.futo.voiceinput.openURI
import org.futo.voiceinput.settings.MODEL_OPTIONS
import org.futo.voiceinput.settings.getSetting
import org.futo.voiceinput.settings.setSetting
import org.futo.voiceinput.shared.ALL_MODELS
import org.futo.voiceinput.shared.types.Language
import org.futo.voiceinput.shared.ggml.InvalidModelException
import org.futo.voiceinput.shared.types.ModelDownloadable
import org.futo.voiceinput.shared.types.ModelLoader
import org.futo.voiceinput.shared.types.toWhisperString
import org.futo.voiceinput.theme.UixThemeAuto
import java.security.MessageDigest

private const val MODEL_INFO_URL = "https://github.com/futo-org/whisper-acft"
private const val MODEL_DOWNLOAD_BASE = "https://dl.voiceinput.futo.org/VoiceInput/"

/**
 * Replaces upstream's DownloadActivity. The app has no INTERNET permission, so the user downloads model
 * files with a browser and selects them here with the system file picker. A persistable permission is
 * taken so the file stays readable after a reboot; the file is used in place and never copied.
 */
class ModelPickerActivity : ComponentActivity() {
    companion object {
        /** Incremented whenever a file is chosen or removed, so other screens can refresh. */
        val picksCompleted = mutableIntStateOf(0)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            UixThemeAuto {
                Surface(modifier = Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
                    ModelPickerScreen()
                }
            }
        }
    }
}

private fun Context.displayName(uri: Uri): String? = try {
    contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
        if (it.moveToFirst()) it.getString(0) else null
    }
} catch (e: Exception) { null }

private fun sha256Hex(context: Context, uri: Uri): String? = try {
    context.contentResolver.openInputStream(uri)?.use { stream ->
        val digest = MessageDigest.getInstance("SHA-256")
        val buffer = ByteArray(1 shl 16)
        while (true) {
            val n = stream.read(buffer)
            if (n < 0) break
            digest.update(buffer, 0, n)
        }
        digest.digest().joinToString("") { "%02x".format(it) }
    }
} catch (e: Exception) { null }

/** Another model that currently points at [uri] (several models must never share one file permission). */
private fun Context.otherModelUsing(uri: Uri, model: ModelLoader): ModelLoader? {
    val id = model.storageId(this)
    return ALL_MODELS.firstOrNull { it.storageId(this) != id && getModelUri(it) == uri }
}

/** Gives the permission back to Android, but only if no other model still needs that file. */
private fun Context.releaseUriIfUnused(uri: Uri, except: ModelLoader) {
    if (otherModelUsing(uri, except) != null) return
    try { contentResolver.releasePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION) }
    catch (_: Exception) { }
}

/** Compares the chosen file with the official checksum. Null if this model has no known checksum. */
private fun verifyMessage(context: Context, model: ModelLoader, known: String? = null): String? {
    val expected = (model as? ModelDownloadable)?.checksum ?: return null
    val actual = known ?: context.getModelUri(model)?.let { sha256Hex(context, it) }
    return when {
        actual == null -> context.getString(R.string.lynx_verify_failed)
        actual.equals(expected, ignoreCase = true) -> context.getString(R.string.lynx_verify_ok)
        else -> context.getString(R.string.lynx_verify_bad)
    }
}

/** Really loads the model once (then frees it) and reports how it went. */
private suspend fun testLoad(context: Context, model: ModelLoader): String {
    val id = model.storageId(context)
    return try {
        LynxVoiceInputApplication.getModelManager(context) // makes sure the native library is loaded
        model.withSafStorage(context).loadGGML(context).close()
        context.getString(R.string.lynx_test_ok, SafBackedModel.lastReport(id)?.summary.orEmpty())
    } catch (e: CancellationException) {
        throw e
    } catch (e: InvalidModelException) {
        context.getString(R.string.lynx_test_failed, SafBackedModel.lastReport(id)?.summary ?: e.message.orEmpty())
    } catch (e: Throwable) {
        context.getString(R.string.lynx_test_failed, e.toString())
    }
}

/**
 * Saves the user a second trip into "Model options": for every slot (multilingual, or a language that
 * has its own override) that currently points at a model with no file, point it at the one just picked
 * instead – but only if the picked model actually supports that slot.
 */
private suspend fun Context.selectIfCurrentIsMissing(picked: ModelLoader) {
    val options = getSetting(MODEL_OPTIONS).toMutableSet()
    var changed = false

    val updated = options.map { entry ->
        val (prefix, modelId) = entry.split(':', limit = 2).let { it[0] to it.getOrElse(1) { "" } }
        val currentModel = modelId.takeIf { it.isNotEmpty() }?.let { org.futo.voiceinput.shared.lookupModel(it) }
        val currentIsUsable = currentModel != null && currentModel.withSafStorage(this).exists(this)
        val pickedFitsSlot = if (prefix == "multi") picked.caps.supportedLanguages.size > 1 else picked.caps.supportedLanguages.any { it.toWhisperString() == prefix }

        // Empty modelId = "use the multilingual model". A language-specific model that was just picked
        // (e.g. English-only) takes over its own language's slot in that case; a multilingual pick must not.
        val pickedIsLanguageSpecific = picked.caps.supportedLanguages.size == 1
        val slotIsEmptyOverride = modelId.isEmpty() && prefix != "multi" && pickedIsLanguageSpecific
        if ((modelId.isNotEmpty() || slotIsEmptyOverride) && !currentIsUsable && pickedFitsSlot && modelId != picked.id) {
            changed = true
            "$prefix:${picked.id}"
        } else entry
    }.toMutableSet()

    if (changed) setSetting(MODEL_OPTIONS, updated)
}

@Composable
internal fun ModelPickerScreen() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val refresh = ModelPickerActivity.picksCompleted.intValue
    // Which model the file picker was opened for. Saved, so it survives rotation / process death while the picker is open.
    val pending = rememberSaveable { mutableStateOf<String?>(null) }
    val notes = remember { mutableStateMapOf<String, String>() }
    val verify = remember { mutableStateMapOf<String, String>() }
    val tests = remember { mutableStateMapOf<String, String>() }

    // Mirrors the grouping in settings/pages/Models.kt (upstream no longer has separate fixed lists).
    // Grouped by family (first word of the name, e.g. "Whisper"), smallest family first, then by size.
    fun List<ModelLoader>.byFamily(): List<ModelLoader> {
        fun family(m: ModelLoader) = context.getString(m.name).substringBefore(' ')
        val smallest = groupBy { family(it) }.mapValues { (_, v) -> v.minOf { it.caps.paramCount } }
        return sortedWith(compareBy({ smallest[family(it)] }, { family(it) }, { it.caps.paramCount }))
    }
    val english = ALL_MODELS.filter { it.caps.supportedLanguages == setOf(Language.English) }.byFamily()
    val multilingual = ALL_MODELS.filter { it.caps.supportedLanguages.size > 1 }.byFamily()

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        val model = pending.value?.let { org.futo.voiceinput.shared.lookupModel(it) }
        pending.value = null
        if (uri == null || model == null) return@rememberLauncherForActivityResult

        scope.launch(Dispatchers.IO) {
            val id = model.storageId(context)
            val previous = context.getModelUri(model)

            // 1) The very same file is already in use for another model: do not import it twice.
            context.otherModelUsing(uri, model)?.let { dup ->
                notes[id] = context.getString(R.string.lynx_already_assigned, context.getString(dup.name))
                withContext(Dispatchers.Main) { ModelPickerActivity.picksCompleted.intValue++ }
                return@launch
            }

            // 2) Check what the file really is *before* storing anything. A known file of a different model is refused.
            notes[id] = ""
            verify[id] = context.getString(R.string.lynx_verify_running)
            val hash = sha256Hex(context, uri)
            val expectedHash = (model as? ModelDownloadable)?.checksum
            val actualOwner = hash?.let { h ->
                ALL_MODELS.firstOrNull { m ->
                    m.storageId(context) != id && (m as? ModelDownloadable)?.checksum.equals(h, ignoreCase = true)
                }
            }
            if (actualOwner != null && expectedHash?.equals(hash, ignoreCase = true) != true) {
                verify.remove(id)
                notes[id] = context.getString(R.string.lynx_file_is_other_model, context.getString(actualOwner.name))
                withContext(Dispatchers.Main) { ModelPickerActivity.picksCompleted.intValue++ }
                return@launch
            }

            var permanent = true
            try {
                context.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            } catch (e: SecurityException) {
                permanent = false
                Log.w("ModelPicker", "Could not persist read permission: ${e.message}")
            }
            SafBackedModel.deletePrivateCopy(context, id) // a different file => any old private copy is stale
            context.setModelUri(model, uri)
            if (previous != null && previous != uri) context.releaseUriIfUnused(previous, model)
            tests.remove(id)

            val shown = context.displayName(uri)
            val expected = (model as? ModelDownloadable)?.let { listOf(it.ggmlFile) + it.backwardsCompatFiles }
            notes[id] = listOfNotNull(
                if (expected != null && shown != null && shown !in expected)
                    context.getString(R.string.lynx_name_mismatch, shown, expected.first()) else null,
                if (!permanent) context.getString(R.string.lynx_not_permanent) else null,
            ).joinToString("\n")

            context.selectIfCurrentIsMissing(model)
            withContext(Dispatchers.Main) { ModelPickerActivity.picksCompleted.intValue++ }

            // One automatic checksum check for a newly chosen file. Informational only: it never undoes the choice.
            verify[id] = if (model is ModelDownloadable) verifyMessage(context, model, hash).orEmpty() else ""
        }
    }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        Text(stringResource(R.string.lynx_model_manager), style = MaterialTheme.typography.headlineMedium, fontWeight = FontWeight.Bold)

        FileAccessCard(refresh)

        ElevatedCard(modifier = Modifier.fillMaxWidth()) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(stringResource(R.string.lynx_models_intro), style = MaterialTheme.typography.bodyMedium)
                Button(onClick = { context.openURI(MODEL_INFO_URL, newTask = true) }, modifier = Modifier.fillMaxWidth()) {
                    Text(stringResource(R.string.lynx_open_model_info))
                }
            }
        }

        Text(stringResource(R.string.lynx_models_english), style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.primary)
        english.forEach { model ->
            ModelRow(model, refresh, notes, verify, tests, onChoose = { pending.value = model.id; picker.launch(arrayOf("*/*")) })
        }

        Text(stringResource(R.string.lynx_models_multilingual), style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.primary)
        multilingual.forEach { model ->
            ModelRow(model, refresh, notes, verify, tests, onChoose = { pending.value = model.id; picker.launch(arrayOf("*/*")) })
        }

        Spacer(Modifier.height(32.dp))
    }
}

/**
 * 1.12.0: offers "All files access" when models had to be copied because Android refused opening them in place,
 * and frees the copies once they are no longer needed.
 */
@Composable
private fun FileAccessCard(refresh: Int) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var resumed by remember { mutableIntStateOf(0) }
    val lifecycle = androidx.lifecycle.compose.LocalLifecycleOwner.current.lifecycle
    androidx.compose.runtime.DisposableEffect(lifecycle) {
        val observer = androidx.lifecycle.LifecycleEventObserver { _, event ->
            if (event == androidx.lifecycle.Lifecycle.Event.ON_RESUME) resumed++
        }
        lifecycle.addObserver(observer)
        onDispose { lifecycle.removeObserver(observer) }
    }
    val hasAccess = remember(refresh, resumed) { StorageAccess.hasFileAccess(context) }
    val copies = remember(refresh, resumed) {
        ALL_MODELS.map { it.storageId(context) }.distinct().sumOf { SafBackedModel.privateCopySize(context, it) }
    }
    val refused = remember(refresh, resumed) {
        ALL_MODELS.any { SafBackedModel.lastReport(it.storageId(context))?.summary?.contains("re-open") == true }
    }
    val alwaysCopy = remember(refresh, resumed) { context.getSetting(org.futo.voiceinput.settings.ALWAYS_PRIVATE_COPY) }
    val askLegacy = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { resumed++ }

    // Android 11+ almost always refuses opening a picked file in place, so offer access as soon as a file is chosen,
    // not only after the first copy was made.
    val anyChosen = remember(refresh, resumed) {
        ALL_MODELS.any { runCatching { it.withSafStorage(context).exists(context) }.getOrDefault(false) }
    }

    if (alwaysCopy) {
        // the user wants copies: nothing to offer
    } else if (!hasAccess && (copies > 0 || refused || anyChosen)) {
        FileAccessPrompt(copies) {
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R) {
                StorageAccess.openAllFilesSettings(context)
            } else {
                askLegacy.launch(android.Manifest.permission.READ_EXTERNAL_STORAGE)
            }
        }
    } else if (hasAccess && copies > 0) {
        FileCopiesPrompt(copies) {
            scope.launch(Dispatchers.IO) {
                // The selected files stay selected; the next load opens them in place.
                ALL_MODELS.map { it.storageId(context) }.distinct().forEach { SafBackedModel.deletePrivateCopy(context, it) }
                LynxVoiceInputApplication.getModelManager(context)?.cleanUp()   // loaded copies are released, reloaded in place
                withContext(Dispatchers.Main) { ModelPickerActivity.picksCompleted.intValue++ }
            }
        }
    }
}

/** "Allow All files access" card (stateless; [copies] = bytes already used by private copies). */
@Composable
internal fun FileAccessPrompt(copies: Long, onAllow: () -> Unit) {
    val context = LocalContext.current
    Card(
        modifier = Modifier.fillMaxWidth(),
        colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.primaryContainer),
    ) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(stringResource(R.string.lynx_file_access_title), style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
            Text(stringResource(R.string.lynx_file_access_body), style = MaterialTheme.typography.bodyMedium)
            if (copies > 0) Text(
                stringResource(R.string.lynx_file_access_used, Formatter.formatShortFileSize(context, copies)),
                style = MaterialTheme.typography.bodySmall
            )
            Button(onClick = onAllow, modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.lynx_file_access_allow)) }
        }
    }
}

/** Shown once files are read in place: frees the now unneeded private copies. */
@Composable
internal fun FileCopiesPrompt(copies: Long, onDelete: () -> Unit) {
    val context = LocalContext.current
    ElevatedCard(modifier = Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(stringResource(R.string.lynx_file_access_copies, Formatter.formatShortFileSize(context, copies)), style = MaterialTheme.typography.bodyMedium)
            FilledTonalButton(onClick = onDelete, modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.lynx_file_access_delete_copies)) }
        }
    }
}

@Composable
private fun ModelRow(
    model: ModelLoader,
    refresh: Int,
    notes: MutableMap<String, String>,
    verify: MutableMap<String, String>,
    tests: MutableMap<String, String>,
    onChoose: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val id = model.storageId(context)
    val ready = remember(refresh) { model.withSafStorage(context).exists(context) }
    val copyBytes = remember(refresh) { SafBackedModel.privateCopySize(context, id) }
    val lastFailure = remember(refresh) { SafBackedModel.lastReport(id)?.takeIf { !it.ok }?.summary }
    val fileName = (model as? ModelDownloadable)?.ggmlFile

    ElevatedCard(modifier = Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(stringResource(model.name), style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
            Text(
                stringResource(if (ready) R.string.lynx_status_ready else R.string.lynx_status_missing),
                style = MaterialTheme.typography.bodyMedium,
                color = if (ready) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.error
            )
            if (fileName != null) {
                Text(stringResource(R.string.lynx_expected_file, fileName), style = MaterialTheme.typography.bodySmall)
            }
            notes[id]?.takeIf { it.isNotBlank() }?.let {
                Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
            verify[id]?.takeIf { it.isNotBlank() }?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
            (tests[id] ?: lastFailure?.let { context.getString(R.string.lynx_last_load_failed, it) })
                ?.takeIf { it.isNotBlank() }
                ?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
            if (copyBytes > 0) {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = androidx.compose.ui.Alignment.CenterVertically) {
                    Text(
                        stringResource(R.string.lynx_private_copy, Formatter.formatShortFileSize(context, copyBytes)),
                        style = MaterialTheme.typography.bodySmall,
                        modifier = Modifier.weight(1f)
                    )
                    TextButton(onClick = {
                        scope.launch(Dispatchers.IO) {
                            // Deleting the copy also removes the model, so it is not left half-configured.
                            val old = context.getModelUri(model)
                            context.clearModelUri(model)
                            if (old != null) context.releaseUriIfUnused(old, model)
                            SafBackedModel.deletePrivateCopy(context, id)
                            notes.remove(id); verify.remove(id); tests.remove(id)
                            withContext(Dispatchers.Main) { ModelPickerActivity.picksCompleted.intValue++ }
                        }
                    }) { Text(stringResource(R.string.lynx_delete_copy)) }
                }
            }

            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                FilledTonalButton(onClick = onChoose) {
                    Text(stringResource(if (ready) R.string.lynx_replace_file else R.string.lynx_choose_file))
                }
                if (ready) {
                    TextButton(onClick = {
                        scope.launch(Dispatchers.IO) {
                            val old = context.getModelUri(model)
                            context.clearModelUri(model)
                            if (old != null) context.releaseUriIfUnused(old, model)
                            SafBackedModel.deletePrivateCopy(context, id)
                            notes.remove(id); verify.remove(id); tests.remove(id)
                            withContext(Dispatchers.Main) { ModelPickerActivity.picksCompleted.intValue++ }
                        }
                    }) { Text(stringResource(R.string.lynx_remove)) }
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                if (fileName != null) {
                    TextButton(onClick = { context.openURI(MODEL_DOWNLOAD_BASE + fileName, newTask = true) }) {
                        Text(stringResource(R.string.lynx_download_link))
                    }
                }
                if (ready && model is ModelDownloadable) {
                    TextButton(onClick = {
                        verify[id] = context.getString(R.string.lynx_verify_running)
                        scope.launch(Dispatchers.IO) { verify[id] = verifyMessage(context, model).orEmpty() }
                    }) { Text(stringResource(R.string.lynx_verify)) }
                }
                if (ready) {
                    TextButton(onClick = {
                        tests[id] = context.getString(R.string.lynx_test_running)
                        scope.launch(Dispatchers.IO) {
                            val message = testLoad(context, model)
                            tests[id] = message
                            withContext(Dispatchers.Main) { ModelPickerActivity.picksCompleted.intValue++ }
                        }
                    }) { Text(stringResource(R.string.lynx_test_load)) }
                }
            }
        }
    }
}

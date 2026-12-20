package org.futo.voiceinput.settings.pages

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import android.provider.UserDictionary
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.futo.voiceinput.R
import org.futo.voiceinput.backup.DictionaryImport
import org.futo.voiceinput.shared.whisper.DictKind
import org.futo.voiceinput.shared.whisper.DictionaryEntry
import org.futo.voiceinput.theme.Typography
import java.io.IOException

/** 1.13.0: import flow state. */
sealed class ImportOp {
    object ChooseSource : ImportOp()
    object Reading : ImportOp()
    data class Preview(val result: DictionaryImport.Result, val name: String) : ImportOp()
    data class Done(val merge: DictionaryImport.Merge) : ImportOp()
    data class Failed(val message: String) : ImportOp()
}

private const val MAX_IMPORT_BYTES = 32L shl 20

private fun readPicked(context: Context, uri: Uri): Pair<String, ByteArray> {
    var name = uri.lastPathSegment ?: "file"
    var size = -1L
    context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)?.use { c ->
        if (c.moveToFirst()) {
            c.getString(0)?.let { name = it }
            if (!c.isNull(1)) size = c.getLong(1)
        }
    }
    if (size > MAX_IMPORT_BYTES) throw IOException("too large")
    val data = context.contentResolver.openInputStream(uri)?.use { ins ->
        val out = java.io.ByteArrayOutputStream()
        val buf = ByteArray(1 shl 16)
        while (true) {
            val n = ins.read(buf)
            if (n < 0) break
            out.write(buf, 0, n)
            if (out.size() > MAX_IMPORT_BYTES) throw IOException("too large")
        }
        out.toByteArray()
    } ?: throw IOException("cannot open")
    return name to data
}

/** Android's personal dictionary (LeanType, HeliBoard, AOSP keyboards). Android shows it only to enabled keyboards. */
private fun readPersonalDictionary(context: Context): DictionaryImport.Result {
    val rows = ArrayList<Pair<String?, String?>>()
    context.contentResolver.query(
        UserDictionary.Words.CONTENT_URI, arrayOf(UserDictionary.Words.WORD, UserDictionary.Words.LOCALE), null, null, null
    )?.use { c ->
        while (c.moveToNext()) rows.add(c.getString(0) to (if (c.isNull(1)) null else c.getString(1)))
    }
    return DictionaryImport.fromPersonalDictionary(rows)
}

/**
 * The whole import flow as dialogs over the Dictionary page: choose a source -> read -> preview with options -> add.
 * [entries] = the current dictionary, [onMerged] saves the new list.
 */
@Composable
fun DictionaryImportFlow(op: ImportOp?, setOp: (ImportOp?) -> Unit, entries: List<DictionaryEntry>, onMerged: (List<DictionaryEntry>) -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val failRead = stringResource(R.string.lynx_import_failed_read)
    val failEmpty = stringResource(R.string.lynx_import_failed_empty)
    val failPersonal = stringResource(R.string.lynx_import_failed_personal)

    fun read(block: suspend () -> Pair<DictionaryImport.Result, String>) {
        setOp(ImportOp.Reading)
        scope.launch {
            val next = try {
                val (r, name) = withContext(Dispatchers.IO) { block() }
                if (r.words.isEmpty() && r.entries.isEmpty()) ImportOp.Failed(if (r.source == DictionaryImport.Source.ANDROID_PERSONAL) failPersonal else failEmpty)
                else ImportOp.Preview(r, name)
            } catch (e: Exception) {
                ImportOp.Failed(failRead)
            }
            setOp(next)
        }
    }

    val pickFile = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) { setOp(null); return@rememberLauncherForActivityResult }
        read { val (name, data) = readPicked(context, uri); DictionaryImport.parse(name, data) to name }
    }

    when (op) {
        null -> {}
        ImportOp.ChooseSource -> AlertDialog(
            onDismissRequest = { setOp(null) },
            title = { Text(stringResource(R.string.lynx_import_title)) },
            text = {
                ImportSourceContent(
                    onFile = { pickFile.launch(arrayOf("*/*")) },
                    onGboard = { pickFile.launch(arrayOf("application/zip", "application/x-zip-compressed", "text/plain", "application/octet-stream")) },
                    onPersonal = { read { readPersonalDictionary(context) to "" } },
                )
            },
            confirmButton = {},
            dismissButton = { TextButton(onClick = { setOp(null) }) { Text(stringResource(android.R.string.cancel)) } },
        )
        ImportOp.Reading -> {
            var visible by remember { mutableStateOf(false) }
            LaunchedEffect(Unit) { delay(300); visible = true }
            if (visible) AlertDialog(
                onDismissRequest = {},
                title = { Text(stringResource(R.string.lynx_import_reading)) },
                text = { LinearProgressIndicator(Modifier.fillMaxWidth()) },
                confirmButton = {},
            )
        }
        is ImportOp.Preview -> {
            var useLanguages by remember(op) { mutableStateOf(true) }
            var kind by remember(op) {
                mutableStateOf(if (op.result.words.isNotEmpty() && op.result.words.all { it.kind == DictKind.BLOCK }) DictKind.BLOCK else null)
            }
            val merge = remember(op, useLanguages, kind, entries) {
                if (op.result.entries.isNotEmpty()) DictionaryImport.mergeEntries(entries, op.result.entries)
                else DictionaryImport.merge(entries, op.result.words, useLanguages, kind)
            }
            AlertDialog(
                onDismissRequest = { setOp(null) },
                title = { Text(stringResource(R.string.lynx_import_preview_title)) },
                text = {
                    Column(Modifier.verticalScroll(rememberScrollState())) {
                        ImportPreviewContent(op.result, op.name, merge, useLanguages, { useLanguages = it }, kind, { kind = it })
                    }
                },
                confirmButton = {
                    val n = merge.added + merge.updated
                    TextButton(enabled = n > 0, onClick = { onMerged(merge.entries); setOp(ImportOp.Done(merge)) }) {
                        Text(stringResource(R.string.lynx_import_add, n))
                    }
                },
                dismissButton = { TextButton(onClick = { setOp(null) }) { Text(stringResource(android.R.string.cancel)) } },
            )
        }
        is ImportOp.Done -> AlertDialog(
            onDismissRequest = { setOp(null) },
            title = { Text(stringResource(R.string.lynx_import_done_title)) },
            text = { Text(stringResource(R.string.lynx_import_done_body, op.merge.added, op.merge.updated, op.merge.unchanged)) },
            confirmButton = { TextButton(onClick = { setOp(null) }) { Text(stringResource(android.R.string.ok)) } },
        )
        is ImportOp.Failed -> AlertDialog(
            onDismissRequest = { setOp(null) },
            title = { Text(stringResource(R.string.lynx_import_failed_title)) },
            text = { Text(op.message) },
            confirmButton = { TextButton(onClick = { setOp(null) }) { Text(stringResource(android.R.string.ok)) } },
        )
    }
}

@Composable
private fun SourceRow(icon: Int, title: String, subtitle: String, onClick: () -> Unit) {
    Surface(
        onClick = onClick, shape = RoundedCornerShape(12.dp), color = MaterialTheme.colorScheme.surfaceContainerHighest,
        modifier = Modifier.fillMaxWidth()
    ) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(painterResource(icon), contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(24.dp))
            Spacer(Modifier.width(12.dp))
            Column {
                Text(title, style = Typography.Body.MediumMl, color = MaterialTheme.colorScheme.onSurface)
                Text(subtitle, style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

/** Choose where the words come from (stateless, for the screenshot tests). */
@Composable
fun ImportSourceContent(onFile: () -> Unit, onGboard: () -> Unit, onPersonal: () -> Unit) {
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        SourceRow(R.drawable.book, stringResource(R.string.lynx_import_src_file), stringResource(R.string.lynx_import_src_file_sub), onFile)
        SourceRow(R.drawable.globe, stringResource(R.string.lynx_import_src_gboard), stringResource(R.string.lynx_import_src_gboard_sub), onGboard)
        SourceRow(R.drawable.shift, stringResource(R.string.lynx_import_src_personal), stringResource(R.string.lynx_import_src_personal_sub), onPersonal)
    }
}

/** What was found, the options, and a few examples (stateless, for the screenshot tests). */
@Composable
fun ImportPreviewContent(
    result: DictionaryImport.Result, name: String, merge: DictionaryImport.Merge,
    useLanguages: Boolean, onUseLanguages: (Boolean) -> Unit, kind: DictKind?, onKind: (DictKind?) -> Unit,
) {
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        val source = when (result.source) {
            DictionaryImport.Source.GBOARD -> stringResource(R.string.lynx_import_src_gboard)
            DictionaryImport.Source.LEANTYPE_BACKUP -> stringResource(R.string.lynx_import_src_leantype_backup)
            DictionaryImport.Source.ANDROID_PERSONAL -> stringResource(R.string.lynx_import_src_personal)
            else -> name
        }
        val found = if (result.entries.isNotEmpty()) result.entries.size else result.words.size
        Text(stringResource(R.string.lynx_import_found, found, source), style = Typography.Body.RegularMl)
        Text(
            stringResource(R.string.lynx_import_new_existing, merge.added, merge.updated + merge.unchanged) +
                (if (result.skipped > 0) " · " + stringResource(R.string.lynx_import_skipped, result.skipped) else ""),
            style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        if (result.entries.isEmpty()) {
            if (result.withLanguage > 0) Row(
                Modifier.fillMaxWidth().toggleable(useLanguages, role = Role.Checkbox, onValueChange = onUseLanguages),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Checkbox(checked = useLanguages, onCheckedChange = null, modifier = Modifier.padding(end = 8.dp))
                Text(pluralStringResource(R.plurals.lynx_import_use_languages, result.withLanguage, result.withLanguage), style = Typography.Body.RegularMl)
            } else Text(stringResource(R.string.lynx_import_all_languages), style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant)

            Text(stringResource(R.string.lynx_import_add_as), style = Typography.Body.MediumMl, color = MaterialTheme.colorScheme.primary,
                modifier = Modifier.padding(top = 4.dp))
            val mixed = result.words.any { it.kind == DictKind.BLOCK } && result.words.any { it.kind == DictKind.WORD }
            val options = buildList {
                if (mixed) add(null to R.string.lynx_import_kind_as_file)
                add(DictKind.WORD to R.string.lynx_import_kind_words)
                add(DictKind.BLOCK to R.string.lynx_import_kind_blocked)
            }
            val current = if (!mixed && kind == null) DictKind.WORD else kind
            options.forEach { (k, label) ->
                Row(
                    Modifier.fillMaxWidth().selectable(selected = current == k, role = Role.RadioButton) { onKind(k) },
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    RadioButton(selected = current == k, onClick = null, modifier = Modifier.padding(end = 8.dp))
                    Text(stringResource(label), style = Typography.Body.RegularMl)
                }
            }
        }
        // examples
        val examples = if (result.entries.isNotEmpty()) result.entries.take(6).map { e -> e.variants.values.joinToString(" / ") }
            else result.words.take(6).map { w -> if (useLanguages && w.lang != null) "${w.text}  (${w.lang.uppercase()})" else w.text }
        Surface(shape = RoundedCornerShape(12.dp), color = MaterialTheme.colorScheme.surfaceContainerHighest, modifier = Modifier.fillMaxWidth()) {
            Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                examples.forEach { Text(it, style = Typography.Body.RegularMl, color = MaterialTheme.colorScheme.onSurface) }
                if (found > examples.size) Text(stringResource(R.string.lynx_import_more, found - examples.size),
                    style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

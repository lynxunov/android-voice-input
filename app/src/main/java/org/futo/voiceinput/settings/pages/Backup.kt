package org.futo.voiceinput.settings.pages

import android.text.format.Formatter
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.systemBars
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsBottomHeight
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Checkbox
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import androidx.navigation.NavHostController
import androidx.navigation.compose.rememberNavController
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.futo.voiceinput.R
import org.futo.voiceinput.backup.BackupFormat
import org.futo.voiceinput.backup.BackupItem
import org.futo.voiceinput.backup.BackupManager
import org.futo.voiceinput.settings.BACKUP_ITEMS
import org.futo.voiceinput.settings.BACKUP_LEVEL
import org.futo.voiceinput.settings.DICTIONARY_V2
import org.futo.voiceinput.settings.ScreenTitle
import org.futo.voiceinput.settings.useDataStore
import org.futo.voiceinput.shared.whisper.DictionaryJson
import org.futo.voiceinput.theme.Typography
import java.util.Calendar

/** What the page shows in a dialog. */
sealed class BackupOp {
    data class Running(val restore: Boolean, val progress: BackupManager.Progress?) : BackupOp()
    data class Confirm(val inspection: BackupManager.Inspection, val source: android.net.Uri) : BackupOp()
    data class AskFolder(val inspection: BackupManager.Inspection, val source: android.net.Uri) : BackupOp()
    data class Done(val restore: Boolean, val report: BackupManager.Report, val fileName: String?) : BackupOp()
}

@Composable
private fun itemTitle(item: BackupItem) = stringResource(
    when (item) {
        BackupItem.MODEL_FILES -> R.string.lynx_backup_item_model_files
        BackupItem.MODELS -> R.string.lynx_backup_item_models
        BackupItem.THEMES -> R.string.lynx_backup_item_themes
        BackupItem.LANGUAGES -> R.string.lynx_backup_item_languages
        BackupItem.DICTIONARY -> R.string.lynx_backup_item_dictionary
        BackupItem.GENERAL -> R.string.lynx_backup_item_general
    }
)

/** Display order: the light items first, the large one last. */
val BACKUP_ORDER = listOf(BackupItem.MODELS, BackupItem.THEMES, BackupItem.LANGUAGES, BackupItem.DICTIONARY, BackupItem.GENERAL, BackupItem.MODEL_FILES)

@Composable
fun BackupScreen(navController: NavHostController = rememberNavController()) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val itemsStore = useDataStore(BACKUP_ITEMS)
    val levelStore = useDataStore(BACKUP_LEVEL)
    val selected = itemsStore.value.mapNotNull { BackupItem.byId(it) }.toSet()
    val dictionary = useDataStore(DICTIONARY_V2).value
    val dictCount = remember(dictionary) { DictionaryJson.parse(dictionary).size }
    var models by remember { mutableStateOf<List<BackupManager.ModelSource>?>(null) }
    LaunchedEffect(Unit) { models = withContext(Dispatchers.IO) { BackupManager.modelSources(context) } }
    val maxLevel = remember { BackupFormat.maxPreset(Runtime.getRuntime().maxMemory()) }
    val levelText = levelStore.value
    val level = levelText.trim().toIntOrNull()
    val levelValid = levelText.isBlank() || (level != null && level in 0..maxLevel)
    val effectiveLevel = if (levelText.isBlank()) minOf(BackupFormat.DEFAULT_PRESET, maxLevel) else (level ?: 0)

    var op by remember { mutableStateOf<BackupOp?>(null) }
    var job by remember { mutableStateOf<Job?>(null) }
    var lastFileName by remember { mutableStateOf<String?>(null) }

    fun progress(restore: Boolean): (BackupManager.Progress) -> Unit {
        var last = 0L
        return { p ->
            val now = System.currentTimeMillis()
            // at most ~10 updates per second
            if (now - last > 100 || p.stage != BackupManager.Stage.MODEL_FILES) {
                last = now
                scope.launch { if (op is BackupOp.Running) op = BackupOp.Running(restore, p) }
            }
        }
    }

    val createDoc = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/x-xz")) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        op = BackupOp.Running(false, null)
        job = scope.launch {
            val report = BackupManager.backup(context, uri, selected, effectiveLevel, progress(false))
            op = BackupOp.Done(false, report, lastFileName)
        }
    }

    fun startRestore(inspection: BackupManager.Inspection, source: android.net.Uri, folder: android.net.Uri?) {
        op = BackupOp.Running(true, null)
        job = scope.launch {
            val report = BackupManager.restore(context, source, selected intersect inspection.items, folder, progress(true))
            op = BackupOp.Done(true, report, null)
            models = withContext(Dispatchers.IO) { BackupManager.modelSources(context) }
        }
    }

    var pendingFolder by remember { mutableStateOf<BackupOp.AskFolder?>(null) }
    val openTree = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { tree ->
        val p = pendingFolder ?: return@rememberLauncherForActivityResult
        pendingFolder = null
        if (tree == null) { op = null; return@rememberLauncherForActivityResult }
        startRestore(p.inspection, p.source, tree)
    }

    val openDoc = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        op = BackupOp.Running(true, BackupManager.Progress(BackupManager.Stage.PREPARING))
        job = scope.launch {
            op = try {
                BackupOp.Confirm(BackupManager.inspect(context, uri), uri)
            } catch (e: Exception) {
                BackupOp.Done(true, BackupManager.Report(false, emptySet(), error = e.message ?: e.javaClass.simpleName), null)
            }
        }
    }

    Column(Modifier.fillMaxSize()) {
        Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
            Spacer(Modifier.windowInsetsTopHeight(WindowInsets.systemBars))
            ScreenTitle(stringResource(R.string.lynx_backup_title), showBack = true, navController = navController)
            BackupContent(
                selected = selected,
                onToggle = { item, on ->
                    val ids = (if (on) selected + item else selected - item).map { it.id }.toSet()
                    itemsStore.setValue(ids)
                },
                modelInfo = models?.let { list -> list.size to list.sumOf { it.size } },
                dictionaryEntries = dictCount,
                levelText = levelText,
                onLevel = { levelStore.setValue(it.filter { c -> c.isDigit() }.take(1)) },
                maxLevel = maxLevel,
                levelValid = levelValid,
            )
        }
        BackupActions(
            backupEnabled = selected.isNotEmpty() && levelValid,
            onRestore = { openDoc.launch(arrayOf("*/*")) },
            onBackup = {
                val c = Calendar.getInstance()
                val name = BackupFormat.fileName(c.get(Calendar.YEAR), c.get(Calendar.MONTH) + 1, c.get(Calendar.DAY_OF_MONTH),
                    c.get(Calendar.HOUR_OF_DAY), c.get(Calendar.MINUTE), c.get(Calendar.SECOND))
                lastFileName = name
                createDoc.launch(name)
            },
        )
    }

    when (val o = op) {
        null -> {}
        is BackupOp.Running -> {
            // the dialog appears only if the work takes a moment (no flash for a quick settings backup)
            var visible by remember { mutableStateOf(false) }
            LaunchedEffect(Unit) { delay(350); visible = true }
            if (visible) AlertDialog(
                onDismissRequest = {},
                properties = DialogProperties(dismissOnBackPress = false, dismissOnClickOutside = false),
                title = { Text(stringResource(if (o.restore) R.string.lynx_restore_running else R.string.lynx_backup_running)) },
                text = { BackupProgressContent(o.progress) },
                confirmButton = {},
                dismissButton = {
                    TextButton(onClick = { job?.cancel(); op = null }) { Text(stringResource(android.R.string.cancel)) }
                },
            )
        }
        is BackupOp.Confirm -> AlertDialog(
            onDismissRequest = { op = null },
            title = { Text(stringResource(R.string.lynx_restore_confirm_title)) },
            text = { Column(Modifier.verticalScroll(rememberScrollState())) { RestoreConfirmContent(o.inspection, selected) } },
            confirmButton = {
                val toRestore = selected intersect o.inspection.items
                TextButton(enabled = toRestore.isNotEmpty(), onClick = {
                    if (BackupItem.MODEL_FILES in toRestore) op = BackupOp.AskFolder(o.inspection, o.source)
                    else startRestore(o.inspection, o.source, null)
                }) { Text(stringResource(R.string.lynx_restore_action)) }
            },
            dismissButton = { TextButton(onClick = { op = null }) { Text(stringResource(android.R.string.cancel)) } },
        )
        is BackupOp.AskFolder -> AlertDialog(
            onDismissRequest = { op = null },
            title = { Text(stringResource(R.string.lynx_restore_folder_title)) },
            text = { Text(stringResource(R.string.lynx_restore_folder_body)) },
            confirmButton = {
                TextButton(onClick = { pendingFolder = o; openTree.launch(null) }) { Text(stringResource(R.string.lynx_restore_folder_choose)) }
            },
            dismissButton = {
                TextButton(onClick = {
                    // restore everything else, without the model files
                    startRestore(o.inspection.copy(items = o.inspection.items - BackupItem.MODEL_FILES), o.source, null)
                }) { Text(stringResource(R.string.lynx_restore_folder_skip)) }
            },
        )
        is BackupOp.Done -> AlertDialog(
            onDismissRequest = { op = null },
            title = { Text(stringResource(if (!o.report.ok) R.string.lynx_backup_failed else if (o.restore) R.string.lynx_restore_done else R.string.lynx_backup_done)) },
            text = { BackupResultContent(o.restore, o.report, o.fileName) },
            confirmButton = { TextButton(onClick = { op = null }) { Text(stringResource(android.R.string.ok)) } },
        )
    }
}

/** The page body (stateless, used by the screenshot tests). */
@Composable
fun BackupContent(
    selected: Set<BackupItem>,
    onToggle: (BackupItem, Boolean) -> Unit,
    modelInfo: Pair<Int, Long>?,
    dictionaryEntries: Int,
    levelText: String,
    onLevel: (String) -> Unit,
    maxLevel: Int,
    levelValid: Boolean,
) {
    val context = LocalContext.current
    Text(
        stringResource(R.string.lynx_backup_intro),
        style = Typography.Body.RegularMl, color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp)
    )
    SettingsSeparator(stringResource(R.string.lynx_backup_include))
    for (item in BACKUP_ORDER) {
        val subtitle = when (item) {
            BackupItem.MODEL_FILES -> when {
                modelInfo == null -> stringResource(R.string.lynx_backup_item_model_files_sub_loading)
                modelInfo.first == 0 -> stringResource(R.string.lynx_backup_item_model_files_none)
                else -> stringResource(R.string.lynx_backup_item_model_files_sub, pluralStringResource(R.plurals.lynx_backup_model_file_count, modelInfo.first, modelInfo.first), Formatter.formatShortFileSize(context, modelInfo.second))
            }
            BackupItem.MODELS -> stringResource(R.string.lynx_backup_item_models_sub)
            BackupItem.THEMES -> stringResource(R.string.lynx_backup_item_themes_sub)
            BackupItem.LANGUAGES -> stringResource(R.string.lynx_backup_item_languages_sub)
            BackupItem.DICTIONARY -> stringResource(R.string.lynx_backup_item_dictionary_sub, pluralStringResource(R.plurals.lynx_backup_dictionary_entries, dictionaryEntries, dictionaryEntries))
            BackupItem.GENERAL -> stringResource(R.string.lynx_backup_item_general_sub)
        }
        CheckRow(itemTitle(item), subtitle, item in selected) { onToggle(item, it) }
    }
    SettingsSeparator(stringResource(R.string.lynx_backup_level_label, maxLevel))
    val defaultLevel = minOf(BackupFormat.DEFAULT_PRESET, maxLevel)
    OutlinedTextField(
        value = levelText,
        onValueChange = onLevel,
        placeholder = { Text(stringResource(R.string.lynx_backup_level_default, defaultLevel)) },
        singleLine = true,
        isError = !levelValid,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
        supportingText = {
            Text(
                if (!levelValid) stringResource(R.string.lynx_backup_level_invalid, maxLevel)
                else if (BackupItem.MODEL_FILES in selected) stringResource(R.string.lynx_backup_level_hint_models)
                else stringResource(R.string.lynx_backup_level_hint)
            )
        },
        modifier = Modifier.fillMaxWidth().padding(start = 76.dp, end = 16.dp, top = 4.dp)
    )
    Spacer(Modifier.height(16.dp))
}

@Composable
internal fun CheckRow(title: String, subtitle: String?, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        Modifier
            .fillMaxWidth()
            .toggleable(value = checked, role = Role.Checkbox, onValueChange = onChange)
            .padding(horizontal = 16.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Checkbox(checked = checked, onCheckedChange = null, modifier = Modifier.size(48.dp))
        Spacer(Modifier.width(12.dp))
        Column(Modifier.weight(1f)) {
            Text(title, style = Typography.Body.MediumMl, color = MaterialTheme.colorScheme.onBackground)
            if (subtitle != null) Text(subtitle, style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

/** Fixed at the bottom: Restore (left), Backup (right). */
@Composable
fun BackupActions(backupEnabled: Boolean, onRestore: () -> Unit, onBackup: () -> Unit) {
    Surface(tonalElevation = 3.dp, color = MaterialTheme.colorScheme.surfaceContainer) {
        Column {
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
            Row(
                Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 12.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                OutlinedButton(onClick = onRestore) { Text(stringResource(R.string.lynx_restore_button)) }
                Button(onClick = onBackup, enabled = backupEnabled) { Text(stringResource(R.string.lynx_backup_button)) }
            }
            Spacer(Modifier.windowInsetsBottomHeight(WindowInsets.navigationBars))
        }
    }
}

/** Progress: what is happening, a bar (determinate when the size is known), amount and time left. */
@Composable
fun BackupProgressContent(p: BackupManager.Progress?, nowMillis: Long? = null) {
    val context = LocalContext.current
    var now by remember { mutableLongStateOf(System.currentTimeMillis()) }
    LaunchedEffect(nowMillis) { if (nowMillis == null) while (true) { now = System.currentTimeMillis(); delay(500) } }
    val t = nowMillis ?: now
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        val stage = p?.stage ?: BackupManager.Stage.PREPARING
        Text(
            when (stage) {
                BackupManager.Stage.PREPARING -> stringResource(R.string.lynx_backup_stage_preparing)
                BackupManager.Stage.SETTINGS -> stringResource(R.string.lynx_backup_stage_settings)
                BackupManager.Stage.MODEL_FILES -> stringResource(R.string.lynx_backup_stage_models, p?.file ?: "")
                BackupManager.Stage.VERIFYING -> stringResource(R.string.lynx_backup_stage_verifying)
                BackupManager.Stage.FINISHING -> stringResource(R.string.lynx_backup_stage_finishing)
            },
            style = Typography.Body.RegularMl,
        )
        val fraction = if (p != null && p.total > 0 && stage != BackupManager.Stage.PREPARING) (p.done.toFloat() / p.total).coerceIn(0f, 1f) else null
        if (fraction != null) LinearProgressIndicator(progress = { fraction }, modifier = Modifier.fillMaxWidth())
        else LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
        if (p != null && p.total > 0 && fraction != null) {
            val elapsed = (t - p.startedAt).coerceAtLeast(1)
            val left = if (fraction in 0.02f..0.999f && p.startedAt > 0) ((elapsed / fraction) - elapsed).toLong() / 1000 else -1
            val amount = stringResource(R.string.lynx_backup_amount,
                Formatter.formatShortFileSize(context, p.done), Formatter.formatShortFileSize(context, p.total), (fraction * 100).toInt())
            Text(
                if (left >= 0) amount + " · " + formatLeft(left) else amount,
                style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        Text(stringResource(R.string.lynx_backup_keep_open), style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

@Composable
private fun formatLeft(seconds: Long): String = when {
    seconds < 60 -> stringResource(R.string.lynx_backup_left_seconds, maxOf(1, seconds.toInt()))
    else -> stringResource(R.string.lynx_backup_left_minutes, ((seconds + 30) / 60).toInt())
}

@Composable
fun RestoreConfirmContent(inspection: BackupManager.Inspection, selected: Set<BackupItem>) {
    val context = LocalContext.current
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        val idx = inspection.index
        if (idx != null) Text(
            stringResource(R.string.lynx_restore_from, prettyDate(idx.created), idx.appVersion),
            style = Typography.Body.RegularMl,
        ) else Text(stringResource(R.string.lynx_restore_no_index), style = Typography.Body.RegularMl)
        for (item in BACKUP_ORDER) {
            val inBackup = item in inspection.items
            val willRestore = inBackup && item in selected
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(
                    if (willRestore) Icons.Default.Check else Icons.Default.Close, contentDescription = null,
                    tint = if (willRestore) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline,
                    modifier = Modifier.size(20.dp)
                )
                Spacer(Modifier.width(10.dp))
                Column {
                    Text(itemTitle(item), style = Typography.Body.RegularMl,
                        color = if (willRestore) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.outline)
                    val note = when {
                        !inBackup -> stringResource(R.string.lynx_restore_not_in_backup)
                        item !in selected -> stringResource(R.string.lynx_restore_not_selected)
                        item == BackupItem.MODEL_FILES -> inspection.modelFiles.map { it.path }.distinct().size.let { n ->
                            stringResource(R.string.lynx_restore_model_files_note,
                            pluralStringResource(R.plurals.lynx_backup_model_file_count, n, n),
                            Formatter.formatShortFileSize(context, inspection.modelFiles.distinctBy { it.path }.sumOf { it.size })) }
                        else -> null
                    }
                    if (note != null) Text(note, style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
        }
        Row(verticalAlignment = Alignment.Top) {
            Icon(Icons.Default.Warning, contentDescription = null, tint = MaterialTheme.colorScheme.error, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(10.dp))
            Text(stringResource(R.string.lynx_restore_replace_warning), style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

private fun prettyDate(iso: String): String = try {
    val d = java.text.SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss.SSSXXX", java.util.Locale.ROOT).parse(iso)
    java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.MEDIUM, java.text.DateFormat.SHORT).format(d!!)
} catch (_: Exception) {
    iso
}

@Composable
fun BackupResultContent(restore: Boolean, report: BackupManager.Report, fileName: String?) {
    val context = LocalContext.current
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (!report.ok) {
            Text(stringResource(if (restore) R.string.lynx_restore_failed_body else R.string.lynx_backup_failed_body, report.error ?: "?"),
                style = Typography.Body.RegularMl)
            return@Column
        }
        if (!restore) {
            Text(stringResource(R.string.lynx_backup_done_body, Formatter.formatShortFileSize(context, report.bytes)), style = Typography.Body.RegularMl)
            // own line, small enough that the timestamped name fits a phone dialog without breaking inside it
            Text(fileName ?: "", style = Typography.SmallMl, color = MaterialTheme.colorScheme.primary)
            Text(stringResource(R.string.lynx_backup_done_contains), style = Typography.Body.RegularMl)
        } else Text(stringResource(R.string.lynx_restore_done_body), style = Typography.Body.RegularMl)
        for (item in BACKUP_ORDER.filter { it in report.items }) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Default.Check, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp))
                Spacer(Modifier.width(10.dp))
                Text(itemTitle(item), style = Typography.Body.RegularMl)
            }
        }
        report.notes.forEach { n ->
            Text(
                when (n) {
                    "no model files chosen" -> stringResource(R.string.lynx_backup_note_no_models)
                    "model files must be chosen again" -> stringResource(R.string.lynx_restore_note_pick_again)
                    else -> n
                },
                style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

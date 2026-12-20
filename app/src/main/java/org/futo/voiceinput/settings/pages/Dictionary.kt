package org.futo.voiceinput.settings.pages

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.ArrowDropDown
import androidx.compose.material.icons.filled.Clear
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Edit
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.res.painterResource
import org.futo.voiceinput.theme.Typography
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.toMutableStateList
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.navigation.NavHostController
import androidx.navigation.compose.rememberNavController
import org.futo.voiceinput.R
import org.futo.voiceinput.settings.DICTIONARY_V2
import org.futo.voiceinput.settings.LANGUAGE_TOGGLES
import org.futo.voiceinput.settings.PERSONAL_DICTIONARY
import org.futo.voiceinput.settings.ScreenTitle
import org.futo.voiceinput.settings.SettingItem
import org.futo.voiceinput.settings.SettingsRootList
import org.futo.voiceinput.settings.useDataStore
import org.futo.voiceinput.shared.whisper.DictKind
import org.futo.voiceinput.shared.whisper.DictionaryEntry
import org.futo.voiceinput.shared.whisper.DictionaryJson
import java.util.Locale

private fun langName(code: String) =
    if (code == DictionaryEntry.ALL) "" else Locale(code).getDisplayLanguage(Locale.getDefault()).replaceFirstChar { it.uppercase() }

/**
 * One list for everything: words that help recognition (per language, for all languages, or linked spellings
 * across languages such as "Venlafaxin" / "venlafaxine") and blocked words/phrases.
 */
@Composable
fun DictionaryScreen(navController: NavHostController = rememberNavController()) {
    val store = useDataStore(DICTIONARY_V2.key, DICTIONARY_V2.default)
    val legacy = useDataStore(PERSONAL_DICTIONARY.key, PERSONAL_DICTIONARY.default)
    val enabled = useDataStore(LANGUAGE_TOGGLES.key, LANGUAGE_TOGGLES.default).value.sorted()

    val entries = remember(store.value) { DictionaryJson.parse(store.value).toMutableStateList() }
    fun save() = store.setValue(DictionaryJson.toJson(entries.toList()))

    // One-time import of the old plain-text dictionary: each word becomes an entry for all languages.
    LaunchedEffect(legacy.value) {
        if (legacy.value.isNotBlank()) {
            val words = legacy.value.split("\n", ",").map { it.trim() }.filter { it.isNotEmpty() }
            val known = entries.flatMap { it.variants.values }.toSet()
            words.filter { it !in known }.forEach {
                entries.add(DictionaryEntry(DictKind.WORD, mapOf(DictionaryEntry.ALL to it)))
            }
            save()
            legacy.setValue("")
        }
    }

    var editing by remember { mutableStateOf<Int?>(null) } // index, or -1 for new
    var newKind by remember { mutableStateOf(DictKind.WORD) }
    var importOp by remember { mutableStateOf<ImportOp?>(null) }   // 1.13.0

    SettingsRootList {
        ScreenTitle(stringResource(R.string.lynx_dictionary), showBack = true, navController = navController)
        DictionaryList(
            entries = entries,
            onAdd = { kind -> newKind = kind; editing = -1 },
            onEdit = { editing = it },
            onImport = { importOp = ImportOp.ChooseSource },
        )
    }

    DictionaryImportFlow(importOp, { importOp = it }, entries.toList()) { merged ->
        entries.clear()
        entries.addAll(merged)
        save()
    }

    val idx = editing
    if (idx != null) {
        val base = if (idx >= 0) entries[idx] else DictionaryEntry(newKind, emptyMap())
        val state = remember(idx) { DictEditState(base) }
        // languages of this entry that are not enabled stay visible so nothing is lost silently
        val codes = (enabled + base.variants.keys + base.heardAsLang.keys)
            .filter { it != DictionaryEntry.ALL }.distinct()
            .sortedBy { if (it in enabled) enabled.indexOf(it) else Int.MAX_VALUE }

        AlertDialog(
            onDismissRequest = { editing = null },
            title = { Text(stringResource(if (idx >= 0) R.string.lynx_dict_edit else R.string.lynx_dict_new)) },
            text = {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                    DictionaryEditContent(state, codes)
                }
            },
            confirmButton = {
                TextButton(onClick = {
                    val entry = state.toEntry()
                    if (entry.variants.isEmpty()) {
                        if (idx >= 0) entries.removeAt(idx)
                    } else if (idx >= 0) entries[idx] = entry else entries.add(entry)
                    save()
                    editing = null
                }) { Text(stringResource(android.R.string.ok)) }
            },
            dismissButton = {
                Row {
                    if (idx >= 0) TextButton(onClick = { entries.removeAt(idx); save(); editing = null }) {
                        Text(stringResource(R.string.lynx_dict_delete))
                    }
                    TextButton(onClick = { editing = null }) { Text(stringResource(android.R.string.cancel)) }
                }
            }
        )
    }
}

/** Short label for a dictionary language key: "All" or the language's own code in upper case. */
@Composable
private fun langLabel(code: String) =
    if (code == DictionaryEntry.ALL) stringResource(R.string.lynx_dict_lang_all) else code.uppercase()

/** The entry list (stateless, so the screenshot tests can show it with sample entries). */
@Composable
internal fun DictionaryList(entries: List<DictionaryEntry>, onAdd: (DictKind) -> Unit, onEdit: (Int) -> Unit, onImport: (() -> Unit)? = null) {
    SettingItem(
        title = stringResource(R.string.lynx_dict_add_word),
        subtitle = stringResource(R.string.lynx_dict_add_word_subtitle),
        onClick = { onAdd(DictKind.WORD) },
        icon = { Icon(Icons.Default.Add, contentDescription = null) }
    ) { }
    SettingItem(
        title = stringResource(R.string.lynx_dict_add_block),
        subtitle = stringResource(R.string.lynx_dict_add_block_subtitle),
        onClick = { onAdd(DictKind.BLOCK) },
        icon = { Icon(Icons.Default.Clear, contentDescription = null) }
    ) { }
    if (onImport != null) SettingItem(
        title = stringResource(R.string.lynx_import_title),
        subtitle = stringResource(R.string.lynx_import_subtitle),
        onClick = onImport,
        icon = { Icon(painterResource(R.drawable.archive), contentDescription = null) }
    ) { }

    if (entries.isEmpty()) {
        Text(
            stringResource(R.string.lynx_dict_empty),
            style = Typography.Body.Regular,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(start = 76.dp, end = 24.dp, top = 24.dp)
        )
    }

    for (kind in DictKind.values()) {
        val items = entries.withIndex().filter { it.value.kind == kind }
        if (items.isEmpty()) continue
        SettingsSeparator(stringResource(if (kind == DictKind.WORD) R.string.lynx_dict_words else R.string.lynx_dict_blocked))
        items.forEach { (i, e) ->
            val title = e.variants.entries.joinToString("  ·  ") { (k, v) ->
                if (k == DictionaryEntry.ALL) v else "${k.uppercase()}: $v"
            }
            val sub = when {
                DictionaryEntry.ALL in e.variants && e.excluded.isNotEmpty() ->
                    stringResource(R.string.lynx_dict_all_except, e.excluded.sorted().joinToString { it.uppercase() })
                DictionaryEntry.ALL in e.variants -> stringResource(R.string.lynx_dict_all_languages)
                else -> null
            }
            val heard = buildList {
                if (e.heardAs.isNotEmpty()) add(e.heardAs.joinToString(", "))
                e.heardAsLang.toSortedMap().forEach { (l, v) -> if (v.isNotEmpty()) add("${l.uppercase()}: " + v.joinToString(", ")) }
            }
            val heardSub = if (heard.isNotEmpty()) stringResource(R.string.lynx_dict_heard_as_list, heard.joinToString("  ·  ")) else null
            SettingItem(
                title = title,
                subtitle = listOfNotNull(sub, heardSub).joinToString("\n").ifEmpty { null },
                onClick = { onEdit(i) },
            ) {
                Icon(Icons.Default.Edit, contentDescription = stringResource(R.string.lynx_dict_edit),
                    tint = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
    Spacer(Modifier.height(24.dp))
}

/** One "heard as" spelling and the language it applies to (ALL = every language). */
internal class HeardRow(lang: String, text: String) {
    var lang by mutableStateOf(lang)
    var text by mutableStateOf(text)
}

/** Editable copy of an entry for the dialog. */
internal class DictEditState(base: DictionaryEntry) {
    var kind by mutableStateOf(base.kind)
    var fields by mutableStateOf(base.variants)
    var excluded by mutableStateOf(base.excluded)
    val heard = (base.heardAs.map { HeardRow(DictionaryEntry.ALL, it) } +
        base.heardAsLang.toSortedMap().flatMap { (l, v) -> v.map { HeardRow(l, it) } }).toMutableStateList()

    fun toEntry(): DictionaryEntry {
        val cleaned = fields.mapValues { it.value.trim() }.filterValues { it.isNotEmpty() }
        val rows = if (kind == DictKind.WORD) heard.map { it.lang to it.text.trim() }.filter { it.second.isNotEmpty() } else emptyList()
        val general = rows.filter { it.first == DictionaryEntry.ALL }.map { it.second }.distinct()
        val perLang = rows.filter { it.first != DictionaryEntry.ALL }.groupBy({ it.first }, { it.second })
            .mapValues { it.value.distinct() }
        return DictionaryEntry(kind, cleaned, if (DictionaryEntry.ALL in cleaned) excluded else emptySet(), general, perLang)
    }
}

/** Dialog body: kind, spellings per language, any number of "heard as" spellings with their language. */
@Composable
internal fun DictionaryEditContent(state: DictEditState, codes: List<String>) {
    Column(Modifier.selectableGroup()) {
        listOf(DictKind.WORD to R.string.lynx_dict_kind_word, DictKind.BLOCK to R.string.lynx_dict_kind_block).forEach { (k, label) ->
            Row(
                Modifier.fillMaxWidth().selectable(selected = state.kind == k, role = Role.RadioButton) { state.kind = k },
                verticalAlignment = Alignment.CenterVertically
            ) {
                RadioButton(selected = state.kind == k, onClick = null, modifier = Modifier.padding(12.dp))
                Text(stringResource(label))
            }
        }
    }
    Text(
        stringResource(if (state.kind == DictKind.WORD) R.string.lynx_dict_hint_word else R.string.lynx_dict_hint_block),
        style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(vertical = 8.dp)
    )
    (listOf(DictionaryEntry.ALL) + codes).forEach { code ->
        OutlinedTextField(
            value = state.fields[code] ?: "",
            onValueChange = { v -> state.fields = state.fields + (code to v) },
            label = { Text(if (code == DictionaryEntry.ALL) stringResource(R.string.lynx_dict_all_languages) else langName(code)) },
            singleLine = true,
            modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp)
        )
    }
    if (state.kind == DictKind.WORD) {
        // 1.11.0: what the model writes instead of this word -> replaced by it; 1.12.0: several, per language
        Text(
            stringResource(R.string.lynx_dict_heard_as),
            style = Typography.Body.Medium, color = MaterialTheme.colorScheme.primary,
            modifier = Modifier.padding(top = 16.dp)
        )
        Text(
            stringResource(R.string.lynx_dict_heard_as_hint),
            style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(top = 2.dp, bottom = 4.dp)
        )
        state.heard.forEachIndexed { i, row ->
            Row(verticalAlignment = Alignment.CenterVertically) {
                OutlinedTextField(
                    value = row.text,
                    onValueChange = { row.text = it },
                    singleLine = true,
                    placeholder = { Text(stringResource(R.string.lynx_dict_heard_as_placeholder)) },
                    modifier = Modifier.weight(1f).padding(vertical = 4.dp)
                )
                var open by remember(row) { mutableStateOf(false) }
                Box {
                    TextButton(onClick = { open = true }, modifier = Modifier.padding(start = 4.dp)) {
                        Text(langLabel(row.lang))
                        Icon(Icons.Default.ArrowDropDown, contentDescription = stringResource(R.string.lynx_dict_heard_lang))
                    }
                    DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
                        (listOf(DictionaryEntry.ALL) + codes).forEach { c ->
                            DropdownMenuItem(
                                text = { Text(if (c == DictionaryEntry.ALL) stringResource(R.string.lynx_dict_all_languages) else langName(c)) },
                                onClick = { row.lang = c; open = false }
                            )
                        }
                    }
                }
                IconButton(onClick = { state.heard.removeAt(i) }) {
                    Icon(Icons.Default.Close, contentDescription = stringResource(R.string.lynx_dict_heard_remove))
                }
            }
        }
        TextButton(onClick = { state.heard.add(HeardRow(DictionaryEntry.ALL, "")) }) {
            Icon(Icons.Default.Add, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(6.dp))
            Text(stringResource(if (state.heard.isEmpty()) R.string.lynx_dict_heard_add_first else R.string.lynx_dict_heard_add))
        }
    }
    if (!state.fields[DictionaryEntry.ALL].isNullOrBlank() && codes.isNotEmpty()) {
        Text(stringResource(R.string.lynx_dict_except), modifier = Modifier.padding(top = 8.dp))
        codes.forEach { code ->
            Row(
                Modifier.fillMaxWidth().toggleable(value = code in state.excluded, role = Role.Checkbox) { on ->
                    state.excluded = if (on) state.excluded + code else state.excluded - code
                },
                verticalAlignment = Alignment.CenterVertically
            ) {
                Checkbox(checked = code in state.excluded, onCheckedChange = null, modifier = Modifier.padding(12.dp))
                Text(langName(code))
            }
        }
    }
}

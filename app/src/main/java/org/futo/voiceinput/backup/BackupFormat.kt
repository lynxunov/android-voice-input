package org.futo.voiceinput.backup

import org.json.JSONArray
import org.json.JSONObject

/**
 * 1.13.0: what a backup contains and how each part is written. Pure Kotlin + org.json (tested on the JVM).
 *
 * Archive layout (tar.xz):
 *   index.json                      what this backup contains (the restore also works without it)
 *   settings/models.json            selected models (+ which file was picked, as a hint)
 *   settings/themes.json            the theme
 *   settings/languages.json         enabled languages, primary language pair
 *   settings/general.json           every other setting
 *   dictionary/dictionary.json      the dictionary (words, spellings per language, "heard as", blocked words)
 *   dictionary/personal_dictionary.txt   upstream's old one-word-per-line dictionary, if any
 *   models/models.json              which model uses which file
 *   models/<file name>              the model files (optional)
 *   models/SHA256SUMS               their checksums (`sha256sum -c` format)
 */
enum class BackupItem(val id: String, val file: String?, val defaultOn: Boolean) {
    MODEL_FILES("modelFiles", null, false),
    MODELS("models", "settings/models.json", true),
    THEMES("themes", "settings/themes.json", true),
    LANGUAGES("languages", "settings/languages.json", true),
    DICTIONARY("dictionary", "dictionary/dictionary.json", true),
    GENERAL("general", "settings/general.json", true);

    companion object {
        fun byId(id: String) = values().firstOrNull { it.id == id }
    }
}

object BackupFormat {
    const val FORMAT = "lynx-voice-input-backup"
    const val VERSION = 1
    const val INDEX = "index.json"
    const val MODELS_DIR = "models/"
    const val CHECKSUMS = "models/SHA256SUMS"
    const val MODEL_MAP = "models/models.json"
    const val LEGACY_DICTIONARY = "dictionary/personal_dictionary.txt"

    const val KEY_DICTIONARY = "lynx_dictionary_v2"
    const val KEY_LEGACY_DICTIONARY = "personal_dict"
    const val MODEL_URI_PREFIX = "model_uri_"

    private val MODEL_KEYS = setOf("model_options_v2.5", "english_model_index", "migrated_english_model", "multilingual_model_index")
    private val THEME_KEYS = setOf("activeThemeOption")
    private val LANGUAGE_KEYS = setOf("enabled_languages", "lynx_primary_languages")

    /** Which item a stored setting belongs to (the dictionary keys are written as files of their own). */
    fun itemOf(key: String): BackupItem = when {
        key in MODEL_KEYS || key.startsWith(MODEL_URI_PREFIX) -> BackupItem.MODELS
        key in THEME_KEYS -> BackupItem.THEMES
        key in LANGUAGE_KEYS -> BackupItem.LANGUAGES
        key == KEY_DICTIONARY || key == KEY_LEGACY_DICTIONARY -> BackupItem.DICTIONARY
        else -> BackupItem.GENERAL
    }

    // ---------- settings files: {"format": "lynx-settings", "version": 1, "item": "...", "values": {key: {type, value}}}

    fun settingsJson(item: BackupItem, values: Map<String, Any>): String {
        val v = JSONObject()
        values.toSortedMap().forEach { (k, value) -> encode(value)?.let { v.put(k, it) } }
        return JSONObject().put("format", "lynx-settings").put("version", 1).put("item", item.id).put("values", v).toString(2)
    }

    /** Typed values back; unknown types are skipped. */
    fun parseSettings(json: String): Map<String, Any> {
        val values = JSONObject(json).optJSONObject("values") ?: return emptyMap()
        val out = LinkedHashMap<String, Any>()
        for (k in values.keys()) {
            val o = values.optJSONObject(k) ?: continue
            decode(o)?.let { out[k] = it }
        }
        return out
    }

    private fun encode(value: Any): JSONObject? = when (value) {
        is Boolean -> JSONObject().put("type", "boolean").put("value", value)
        is Int -> JSONObject().put("type", "int").put("value", value)
        is Long -> JSONObject().put("type", "long").put("value", value.toString())
        is Float -> JSONObject().put("type", "float").put("value", value.toString())
        is Double -> JSONObject().put("type", "double").put("value", value.toString())
        is String -> JSONObject().put("type", "string").put("value", value)
        is Set<*> -> JSONObject().put("type", "stringSet").put("value", JSONArray(value.filterIsInstance<String>().sorted()))
        else -> null
    }

    private fun decode(o: JSONObject): Any? = try {
        when (o.optString("type")) {
            "boolean" -> o.getBoolean("value")
            "int" -> o.getInt("value")
            "long" -> o.get("value").toString().toLong()
            "float" -> o.get("value").toString().toFloat()
            "double" -> o.get("value").toString().toDouble()
            "string" -> o.getString("value")
            "stringSet" -> o.getJSONArray("value").let { a -> (0 until a.length()).map { a.getString(it) }.toSet() }
            else -> null
        }
    } catch (_: Exception) {
        null
    }

    // ---------- index

    data class ModelFile(val modelId: String, val name: String, val path: String, val size: Long)

    data class Index(
        val created: String,
        val appVersion: String,
        val appVersionCode: Long,
        val preset: Int,
        val items: Set<BackupItem>,
        val modelFiles: List<ModelFile>,
        val counts: Map<BackupItem, Int>,
    )

    fun indexJson(index: Index): String {
        val items = JSONArray()
        BackupItem.values().filter { it in index.items }.forEach { item ->
            val o = JSONObject().put("id", item.id)
            if (item.file != null) o.put("file", item.file)
            index.counts[item]?.let { o.put("count", it) }
            if (item == BackupItem.MODEL_FILES) {
                o.put("dir", MODELS_DIR).put("checksums", CHECKSUMS)
                o.put("files", JSONArray().apply {
                    index.modelFiles.forEach { f ->
                        put(JSONObject().put("model", f.modelId).put("name", f.name).put("path", f.path).put("size", f.size))
                    }
                })
            }
            items.put(o)
        }
        return JSONObject()
            .put("format", FORMAT).put("version", VERSION)
            .put("app", JSONObject().put("name", "Lynx Voice Input").put("id", "com.lynxunov.voiceinput")
                .put("versionName", index.appVersion).put("versionCode", index.appVersionCode))
            .put("created", index.created)
            .put("compression", JSONObject().put("format", "xz").put("preset", index.preset))
            .put("items", items)
            .toString(2)
    }

    fun parseIndex(json: String): Index? = try {
        val o = JSONObject(json)
        if (o.optString("format") != FORMAT) null else {
            val arr = o.optJSONArray("items") ?: JSONArray()
            val items = LinkedHashSet<BackupItem>()
            val counts = HashMap<BackupItem, Int>()
            val files = ArrayList<ModelFile>()
            for (i in 0 until arr.length()) {
                val it = arr.optJSONObject(i) ?: continue
                val item = BackupItem.byId(it.optString("id")) ?: continue
                items.add(item)
                if (it.has("count")) counts[item] = it.optInt("count")
                if (item == BackupItem.MODEL_FILES) {
                    val fa = it.optJSONArray("files") ?: JSONArray()
                    for (j in 0 until fa.length()) {
                        val f = fa.optJSONObject(j) ?: continue
                        files.add(ModelFile(f.optString("model"), f.optString("name"), f.optString("path"), f.optLong("size")))
                    }
                }
            }
            val app = o.optJSONObject("app")
            Index(
                o.optString("created"), app?.optString("versionName") ?: "", app?.optLong("versionCode") ?: 0,
                o.optJSONObject("compression")?.optInt("preset", -1) ?: -1, items, files, counts,
            )
        }
    } catch (_: Exception) {
        null
    }

    /** Without an index (or a damaged one): the items are recognised by their file names. */
    fun itemsFromPaths(paths: Collection<String>): Set<BackupItem> {
        val items = LinkedHashSet<BackupItem>()
        for (p in paths) {
            BackupItem.values().firstOrNull { it.file == p }?.let { items.add(it) }
            if (p == LEGACY_DICTIONARY) items.add(BackupItem.DICTIONARY)
            if (p.startsWith(MODELS_DIR) && p != CHECKSUMS && p != MODEL_MAP) items.add(BackupItem.MODEL_FILES)
        }
        return items
    }

    // ---------- model files

    /** File name inside the archive: the picked file's own name, made safe and unique. */
    fun archiveName(displayName: String, taken: Set<String>): String {
        var base = displayName.substringAfterLast('/').substringAfterLast('\\')
            .replace(Regex("[\\u0000-\\u001f\"*:<>?|]"), "_").trim().trim('.')
        if (base.isEmpty()) base = "model.bin"
        var name = base
        var n = 2
        while (MODELS_DIR + name in taken) {
            val dot = base.lastIndexOf('.')
            name = if (dot > 0) base.substring(0, dot) + "-" + n + base.substring(dot) else "$base-$n"
            n++
        }
        return MODELS_DIR + name
    }

    /** Mapping model id -> archive path, written next to the files (models/models.json) for restores without index. */
    fun modelMapJson(files: List<ModelFile>): String = JSONObject().put("files", JSONArray().apply {
        files.forEach { put(JSONObject().put("model", it.modelId).put("name", it.name).put("path", it.path).put("size", it.size)) }
    }).toString(2)

    fun parseModelMap(json: String): List<ModelFile> = try {
        val a = JSONObject(json).optJSONArray("files") ?: JSONArray()
        (0 until a.length()).mapNotNull { i ->
            a.optJSONObject(i)?.let { ModelFile(it.optString("model"), it.optString("name"), it.optString("path"), it.optLong("size")) }
        }
    } catch (_: Exception) {
        emptyList()
    }

    fun checksumsText(sums: Map<String, String>): String =
        sums.entries.joinToString("") { (path, hex) -> "$hex  ${path.removePrefix(MODELS_DIR)}\n" }

    fun parseChecksums(text: String): Map<String, String> =
        text.lines().mapNotNull { l ->
            val m = Regex("^([0-9a-fA-F]{64}) [ *](.+)$").find(l.trim()) ?: return@mapNotNull null
            MODELS_DIR + m.groupValues[2] to m.groupValues[1].lowercase()
        }.toMap()

    /** "Lynx-Voice-Input_2026-12-19_14-03-22.tar.xz" */
    fun fileName(year: Int, month: Int, day: Int, hour: Int, minute: Int, second: Int): String =
        "Lynx-Voice-Input_%04d-%02d-%02d_%02d-%02d-%02d.tar.xz".format(year, month, day, hour, minute, second)

    /** xz presets 0..9: encoder memory in KiB (org.tukaani.xz 1.10, LZMA2Options(preset).encoderMemoryUsage). */
    val ENCODER_KIB = intArrayOf(2610, 8370, 16050, 31410, 48058, 95162, 95162, 189370, 377786, 689082)
    const val DEFAULT_PRESET = 6

    fun maxPreset(maxHeapBytes: Long): Int {
        // keep at least half of the app's memory for everything else
        val budgetKib = maxHeapBytes / 1024 / 2
        return (9 downTo 0).firstOrNull { ENCODER_KIB[it] <= budgetKib } ?: 0
    }
}

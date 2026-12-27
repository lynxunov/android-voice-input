package org.futo.voiceinput.settings

import android.content.Context
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.longPreferencesKey
import androidx.datastore.preferences.core.preferencesOf
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.core.stringSetPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import kotlinx.coroutines.DelicateCoroutinesApi
import kotlinx.coroutines.GlobalScope
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.futo.voiceinput.BuildConfig
import org.futo.voiceinput.theme.presets.DevThemeYellow
import org.futo.voiceinput.theme.presets.VoiceInputTheme

class DataStoreHelper {
    @OptIn(DelicateCoroutinesApi::class)
    companion object {
        private var initialized: Boolean = false
        private var currentPreferences: Preferences = preferencesOf()

        @JvmStatic
        fun init(context: Context) {
            if(initialized) return
            initialized = true

            runBlocking {
                context.dataStore.data.first().let {
                    currentPreferences = it
                }
            }

            GlobalScope.launch {
                context.dataStore.data.collect {
                    currentPreferences = it
                }
            }
        }

        @JvmStatic
        fun<T> getSettingOrNull(key: Preferences.Key<T>): T? = currentPreferences[key]

        @JvmStatic
        fun<T> getSetting(key: Preferences.Key<T>, default: T): T = getSettingOrNull(key) ?: default

        @JvmStatic
        fun<T> getSettingOrNull(setting: SettingsKey<T>): T? = getSettingOrNull(setting.key)

        @JvmStatic
        fun<T> getSetting(setting: SettingsKey<T>): T = getSettingOrNull(setting.key) ?: setting.default
    }
}

data class SettingsKey<T>(
    val key: Preferences.Key<T>,
    val default: T
)

fun <T> Context.getSetting(key: Preferences.Key<T>, default: T): T {
    return DataStoreHelper.getSetting(key, default)
}

fun <T> Context.getSettingFlow(key: Preferences.Key<T>, default: T): Flow<T> {
    return dataStore.data.map { preferences -> preferences[key] ?: default }.distinctUntilChanged()
}

fun <T> Context.getSetting(key: SettingsKey<T>): T {
    return getSetting(key.key, key.default)
}

fun <T> Context.getSettingFlow(key: SettingsKey<T>): Flow<T> {
    return getSettingFlow(key.key, key.default)
}

suspend fun <T> Context.setSetting(key: Preferences.Key<T>, value: T) {
    this.dataStore.edit { preferences ->
        preferences[key] = value
    }
}

suspend fun <T> Context.setSetting(key: SettingsKey<T>, value: T) {
    return setSetting(key.key, value)
}


val Context.dataStore: DataStore<Preferences> by preferencesDataStore(name = "settings")
val ENABLE_SOUND = SettingsKey(booleanPreferencesKey("enable_sounds"), true)
val ENABLE_ANIMATIONS = SettingsKey(booleanPreferencesKey("enable_animations"), true)
val VERBOSE_PROGRESS = SettingsKey(booleanPreferencesKey("verbose_progress"), false)
val DISALLOW_SYMBOLS = SettingsKey(booleanPreferencesKey("disallow_symbols"), true)
val ENABLE_30S_LIMIT = SettingsKey(booleanPreferencesKey("enable_30s_limit"), false)

val LEGACY_ENGLISH_MODEL_INDEX = SettingsKey(intPreferencesKey("english_model_index"), -1)
val MIGRATED_ENGLISH_MODEL = SettingsKey(intPreferencesKey("migrated_english_model"), 0)
val CURRENT_MIGRATION_LEVEL = 2

val LEGACY_MULTILINGUAL_MODEL_INDEX = SettingsKey(intPreferencesKey("multilingual_model_index"), -1)

val MODEL_OPTIONS = SettingsKey(stringSetPreferencesKey("model_options_v2.5"), setOf())

val LANGUAGE_TOGGLES = SettingsKey(stringSetPreferencesKey("enabled_languages"), setOf("en"))

val IS_VAD_ENABLED = SettingsKey(booleanPreferencesKey("enable_vad"), true)
val LEGACY_USE_LANGUAGE_SPECIFIC_MODELS = SettingsKey(booleanPreferencesKey("USE_LANGUAGE_SPECIFIC_MODELS"), true)

val ALLOW_UNDERTRAINED_LANGUAGES = SettingsKey(booleanPreferencesKey("allow_undertrained_languages"), false)
val MANUALLY_SELECT_LANGUAGE = SettingsKey(booleanPreferencesKey("manually_select_language"), false)

// Fork: mixed-language dictation (split at pauses, detect language per chunk)
val MULTI_LANGUAGE_IN_RECORDING = SettingsKey(booleanPreferencesKey("lynx_multi_language_in_recording"), true)
val PER_LANGUAGE_MODELS_IN_MIXED = SettingsKey(booleanPreferencesKey("lynx_per_language_models_in_mixed"), false)

val IGNORE_NON_SPEECH = SettingsKey(booleanPreferencesKey("lynx_ignore_non_speech"), true)
val USE_CHUNK_CONTEXT = SettingsKey(booleanPreferencesKey("lynx_use_chunk_context"), true)
val PRIMARY_LANGUAGES = SettingsKey(stringSetPreferencesKey("lynx_primary_languages"), setOf())
val SHOW_DETECTED_LANGUAGES = SettingsKey(booleanPreferencesKey("lynx_show_detected_languages"), false)
val CUT_LONG_PAUSES = SettingsKey(booleanPreferencesKey("lynx_cut_long_pauses"), true)
val PAUSE_GAP_MS = SettingsKey(intPreferencesKey("lynx_pause_gap_ms"), 350)
// 1.11.0: shorter pause under background sound (music, noise), the slider value in quiet surroundings
val PAUSE_GAP_AUTO = SettingsKey(booleanPreferencesKey("lynx_pause_gap_auto"), true)
// Text polish (pure text rules, applied after recognition)
val PAUSE_SENTENCE_FIX = SettingsKey(booleanPreferencesKey("lynx_pause_sentence_fix"), true)
val CLEANUP_LEVEL = SettingsKey(intPreferencesKey("lynx_cleanup_level"), 2) // 0 off, 1 fillers+stutters, 2 smart (+ explicit self-corrections)
val SPOKEN_PUNCTUATION = SettingsKey(booleanPreferencesKey("lynx_spoken_punctuation"), false)
// 1.13.0: "command plus" -> "+"; keywords / escape words as comma-separated lists
// 1.13.0: engine CPU threads, 0 = auto (cores outside the slowest group)
val CPU_THREADS = SettingsKey(intPreferencesKey("lynx_cpu_threads"), 0)
// 1.13.0 backup page: chosen items (ids of BackupItem) and the xz level ("" = default)
val BACKUP_ITEMS = SettingsKey(stringSetPreferencesKey("lynx_backup_items"),
    org.futo.voiceinput.backup.BackupItem.values().filter { it.defaultOn }.map { it.id }.toSet())
val BACKUP_LEVEL = SettingsKey(stringPreferencesKey("lynx_backup_level"), "")
val SPOKEN_SYMBOLS = SettingsKey(booleanPreferencesKey("lynx_spoken_symbols"), false)
val SPOKEN_KEYWORDS = SettingsKey(stringPreferencesKey("lynx_spoken_keywords"), "command")
val SPOKEN_ESCAPES = SettingsKey(stringPreferencesKey("lynx_spoken_escapes"),
    org.futo.voiceinput.shared.whisper.SpokenOptions.DEFAULT_ESCAPES.joinToString(", "))
/** 1.15.0: phrases of one language are recognised together (whole sentences). */
val GROUP_PHRASES = SettingsKey(booleanPreferencesKey("lynx_group_phrases"), true)
/** 1.15.0: number words -> digits (German, English). */
val SPOKEN_NUMBERS = SettingsKey(booleanPreferencesKey("lynx_spoken_numbers"), true)
val FUZZY_DICTIONARY = SettingsKey(booleanPreferencesKey("lynx_fuzzy_dictionary"), true)

val ALWAYS_PRIVATE_COPY = SettingsKey(booleanPreferencesKey("lynx_always_private_copy"), false)
val PREFER_BT_MIC = SettingsKey(booleanPreferencesKey("prefer_bt_mic"), false)
val REQUEST_AUDIO_FOCUS = SettingsKey(booleanPreferencesKey("request_audio_focus"), true)
val PAUSE_BUTTON_RIGHT = SettingsKey(booleanPreferencesKey("lynx_pause_button_right"), true)
val DOUBLE_BACK_EXIT = SettingsKey(booleanPreferencesKey("lynx_double_back_exit"), true)
val STOP_GRACE_MS = SettingsKey(intPreferencesKey("lynx_stop_grace_ms"), 600)
val DICTIONARY_V2 = SettingsKey(stringPreferencesKey("lynx_dictionary_v2"), "")

val PERSONAL_DICTIONARY = SettingsKey(stringPreferencesKey("personal_dict"), "")

val THEME_KEY = SettingsKey(
    key = stringPreferencesKey("activeThemeOption"),
    default = if(BuildConfig.FLAVOR == "dev" || BuildConfig.FLAVOR == "devSameId") { DevThemeYellow.key } else { VoiceInputTheme.key }
)

val BEAM_SEARCH = SettingsKey(key = booleanPreferencesKey("use_beam_search"), default = true)
val STREAMING_TIER = SettingsKey(intPreferencesKey("streaming_tier"), 1)
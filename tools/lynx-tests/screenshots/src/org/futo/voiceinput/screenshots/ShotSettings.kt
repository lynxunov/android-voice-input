package org.futo.voiceinput.screenshots

import android.content.Context
import androidx.datastore.preferences.core.edit
import kotlinx.coroutines.runBlocking
import org.futo.voiceinput.settings.CURRENT_MIGRATION_LEVEL
import org.futo.voiceinput.settings.DataStoreHelper
import org.futo.voiceinput.settings.MIGRATED_ENGLISH_MODEL
import org.futo.voiceinput.settings.MODEL_OPTIONS
import org.futo.voiceinput.settings.dataStore

/**
 * Same settings before every test (1.14.0). Screens read settings twice: a blocking snapshot for the first frame
 * (DataStoreHelper, empty unless initialised) and the DataStore flow a moment later. Without this, a screenshot
 * caught either state depending on timing (the Models screen showed the multilingual card in some runs), and a
 * migration on a fresh machine rewrote the file during the run.
 */
object ShotSettings {
    val MODELS = setOf("multi:whisper-multi-base", "en:asr4all-m", "es:asr4all-m-spanish")

    fun seed(context: Context) {
        runBlocking {
            context.dataStore.edit {
                it.clear()
                it[MODEL_OPTIONS.key] = MODELS
                it[MIGRATED_ENGLISH_MODEL.key] = CURRENT_MIGRATION_LEVEL
            }
        }
        DataStoreHelper.init(context)
        // the helper follows the store on another thread: wait until it has the seeded state
        val end = System.currentTimeMillis() + 5_000
        while (System.currentTimeMillis() < end &&
            (DataStoreHelper.getSetting(MODEL_OPTIONS) != MODELS || DataStoreHelper.getSetting(MIGRATED_ENGLISH_MODEL) != CURRENT_MIGRATION_LEVEL)
        ) Thread.sleep(10)
    }
}

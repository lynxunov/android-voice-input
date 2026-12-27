package org.futo.voiceinput.shared.whisper

import android.content.Context
import org.futo.voiceinput.shared.ggml.WhisperGGML
import org.futo.voiceinput.shared.types.ModelLoader
import kotlinx.coroutines.launch


class ModelManager(
    val context: Context
) {
    private val loadedModels: HashMap<Any, WhisperGGML> = hashMapOf()

    // Fork: loads can run in parallel (preload) and cleanUp() can run from onTrimMemory; guard the map.
    private val lock = Any()

    fun obtainModel(model: ModelLoader): WhisperGGML = synchronized(lock) {
        val key = model.key(context)
        // 1.13.0: the CPU thread setting changed since this model was loaded -> load it again with the new count
        loadedModels[key]?.let { old ->
            if (old.threadsUsed != WhisperGGML.threads) {
                loadedModels.remove(key)
                old.cancel()
                @OptIn(kotlinx.coroutines.DelicateCoroutinesApi::class)
                kotlinx.coroutines.GlobalScope.launch { old.close() }   // close() waits for its inference thread
            }
        }
        loadedModels.getOrPut(key) { model.loadGGML(context) }
    }

    fun cancelAll() {
        val models = synchronized(lock) { loadedModels.values.toList() }
        models.forEach { it.cancel() }
    }

    // Upstream 0f49cb6: never free models while a recognizer is (about to be) in use.
    private val users = mutableSetOf<Any>()
    fun startUse(sentinel: Any) = synchronized(lock) { users.add(sentinel) }
    fun finishUse(sentinel: Any) = synchronized(lock) { users.remove(sentinel) }

    /** Fork 1.15.0: before a retry - frees every loaded model although a recognizer is open (it is not decoding now). */
    suspend fun releaseAll() {
        val models = synchronized(lock) { loadedModels.values.toList().also { loadedModels.clear() } }
        for (model in models) { model.cancel(); model.close() }
    }

    suspend fun cleanUp() {
        val models = synchronized(lock) {
            if (users.isNotEmpty()) return
            loadedModels.values.toList().also { loadedModels.clear() }
        }
        for (model in models) {
            model.cancel()
            model.close()
        }
    }
}

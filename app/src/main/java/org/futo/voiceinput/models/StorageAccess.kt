package org.futo.voiceinput.models

import android.Manifest
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.DocumentsContract
import android.provider.Settings
import java.io.File

/**
 * Fork 1.12.0: optional "All files access" so the engine can open a picked model file in place.
 *
 * The engine opens models by path. A file picked with the system picker is handed over as `/proc/self/fd/N`;
 * re-opening that path goes through Android's storage layer (FUSE), which on Android 11+ refuses it for a
 * non-media file (a .bin/.gguf in Download) unless the app has "All files access" (MANAGE_EXTERNAL_STORAGE).
 * Without it the app has to keep a private copy of every model (hundreds of MB). The permission is optional:
 * the app has no internet permission, so it cannot send anything anywhere; it only reads the files you pick.
 */
object StorageAccess {
    /** True if model files can be opened in place (Android 11+: All files access; older: storage read permission). */
    fun hasFileAccess(context: Context): Boolean = try {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) Environment.isExternalStorageManager()
        else context.checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
    } catch (_: Exception) {
        false   // no storage service (screenshot tests); treat as "no access"
    }

    /** Android 11+: the system page with this app's "All files access" switch. Returns false if it could not be opened. */
    fun openAllFilesSettings(context: Context): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return false
        val intents = listOf(
            Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:${context.packageName}")),
            Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION),
        )
        for (intent in intents) {
            try {
                context.startActivity(intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                return true
            } catch (_: ActivityNotFoundException) {
            } catch (_: SecurityException) {
            }
        }
        return false
    }

    /**
     * Real path of a file picked from the device storage provider ("primary:Download/x.bin" ->
     * /storage/emulated/0/Download/x.bin; "1A2B-3C4D:Models/x.bin" -> /storage/1A2B-3C4D/Models/x.bin).
     * Null for other providers. Only usable with [hasFileAccess].
     */
    fun realPath(context: Context, uri: Uri): File? = try {
        if (!DocumentsContract.isDocumentUri(context, uri)) null
        else when (uri.authority) {
            "com.android.externalstorage.documents" ->
                realPathFromDocumentId(DocumentsContract.getDocumentId(uri), Environment.getExternalStorageDirectory().path)
            // the picker's "Downloads" entry: ids are "raw:/storage/…" for plain files ("msf:N" ids are not resolved here;
            // with All files access the /proc/self/fd path works for them anyway)
            "com.android.providers.downloads.documents" -> rawPathFromDocumentId(DocumentsContract.getDocumentId(uri))
            else -> null
        }
    } catch (_: Exception) {
        null
    }

    internal fun rawPathFromDocumentId(docId: String): File? {
        if (!docId.startsWith("raw:")) return null
        val path = docId.removePrefix("raw:")
        if (!path.startsWith("/storage/") || path.split('/').any { it == ".." }) return null
        return File(path)
    }

    internal fun realPathFromDocumentId(docId: String, primaryRoot: String): File? {
        val colon = docId.indexOf(':')
        if (colon <= 0) return null
        val volume = docId.substring(0, colon)
        val rel = docId.substring(colon + 1)
        if (rel.isEmpty() || rel.split('/').any { it == ".." }) return null
        val root = if (volume.equals("primary", ignoreCase = true)) primaryRoot
        else if (volume.matches(Regex("[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}"))) "/storage/$volume" else return null
        return File(root, rel)
    }
}

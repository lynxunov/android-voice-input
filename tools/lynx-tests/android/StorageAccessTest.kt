// 1.12.0: document id of the device storage provider -> real path (the "use model files in place" path).
import org.futo.voiceinput.models.StorageAccess
import java.io.File

private var failed = 0
private fun check(name: String, got: File?, want: String?) {
    val ok = got?.path == want
    if (!ok) failed++
    println("${if (ok) "ok  " else "FAIL"} $name: ${got?.path} (want $want)")
}

fun main() {
    val p = "/storage/emulated/0"
    check("primary", StorageAccess.realPathFromDocumentId("primary:Download/ggml-small.bin", p), "/storage/emulated/0/Download/ggml-small.bin")
    check("primary upper case", StorageAccess.realPathFromDocumentId("PRIMARY:Models/a b.gguf", p), "/storage/emulated/0/Models/a b.gguf")
    check("sd card", StorageAccess.realPathFromDocumentId("1A2B-3C4D:Models/x.bin", p), "/storage/1A2B-3C4D/Models/x.bin")
    check("parent escape", StorageAccess.realPathFromDocumentId("primary:../../data/x", p), null)
    check("inner parent escape", StorageAccess.realPathFromDocumentId("primary:Download/../../x", p), null)
    check("no colon", StorageAccess.realPathFromDocumentId("Download/x.bin", p), null)
    check("empty path", StorageAccess.realPathFromDocumentId("primary:", p), null)
    check("unknown volume", StorageAccess.realPathFromDocumentId("home:x.bin", p), null)
    check("raw path id", StorageAccess.realPathFromDocumentId("raw:/storage/emulated/0/Download/x.bin", p), null)
    check("downloads raw", StorageAccess.rawPathFromDocumentId("raw:/storage/emulated/0/Download/x.bin"), "/storage/emulated/0/Download/x.bin")
    check("downloads raw escape", StorageAccess.rawPathFromDocumentId("raw:/storage/emulated/0/../../data/x"), null)
    check("downloads raw outside storage", StorageAccess.rawPathFromDocumentId("raw:/data/data/x"), null)
    check("downloads msf", StorageAccess.rawPathFromDocumentId("msf:1234"), null)
    if (failed > 0) { println("$failed failed"); kotlin.system.exitProcess(1) }
    println("StorageAccess: all ok")
}

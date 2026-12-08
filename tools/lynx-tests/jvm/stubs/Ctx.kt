package android.content
open class Context {
    open val codeCacheDir: java.io.File = java.io.File(".")
    open val filesDir: java.io.File = java.io.File(".")
    open val assets: android.content.res.AssetManager = android.content.res.AssetManager()
}

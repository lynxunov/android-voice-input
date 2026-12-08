package androidx.collection
class LruCache<K : Any, V : Any>(maxSize: Int) {
    private val m = LinkedHashMap<K, V>()
    operator fun get(k: K): V? = m[k]
    fun put(k: K, v: V): V? = m.put(k, v)
}

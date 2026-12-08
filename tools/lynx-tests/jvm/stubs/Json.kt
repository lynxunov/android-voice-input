package org.json
class JSONObject() {
    constructor(s: String) : this()
    fun getJSONArray(n: String): JSONArray = JSONArray()
    fun getJSONObject(n: String): JSONObject = JSONObject()
    fun optJSONArray(n: String): JSONArray? = null
    fun optString(n: String, d: String = ""): String = d
    fun getString(n: String): String = ""
    fun put(n: String, v: Any?): JSONObject = this
    fun keys(): Iterator<String> = emptyList<String>().iterator()
    override fun toString() = "{}"
}
class JSONArray() {
    constructor(c: Collection<*>) : this()
    fun length(): Int = 0
    fun getJSONObject(i: Int): JSONObject = JSONObject()
    fun getString(i: Int): String = ""
    fun put(v: Any?): JSONArray = this
}
